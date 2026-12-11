/* qnx/safety/main.c -- wfs-safety: the stop latch and the monitor. PROTECTED. UNVERIFIED DRAFT.
 *
 * Start-up order step 2 (technical-doc 7.3): runs after wfs-armdrv, before wfs-ctrl, and starts
 * latched (stopped). One thread at the highest priority. Everything it decides is in core.c;
 * this file moves bytes.
 *
 *   timer pulse, every WFS_CTRL_PERIOD_US   read /dev/arm0, run the checks, keep the driver's
 *                                           keep-alive going, publish the latch
 *   WFS_PULSE_HEARTBEAT from wfs-ctrl       feed the watchdog
 *   WFS_MSG_ESTOP from wfs-tree             stop (anyone) or re-arm (operator group only)
 *
 * It reads the arm itself and never takes state from wfs-ctrl (architecture AQ-4).
 * It brakes through the driver, the only door to the arm (invariant I-4).
 * Usage: wfs-safety
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/netmgr.h>
#include <sys/siginfo.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../armdrv/arm_dcmd.h"
#include "../ctrl/ctrl_pulse.h"
#include "core.h"
#include "fixed_chan.h"
#include "prio.h"
#include "rtlog.h"
#include "status.h"

/* Private to this process: the monitor's own timer. */
// VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgsendpulse.html): user pulse codes lie in _PULSE_CODE_MINAVAIL.._PULSE_CODE_MAXAVAIL
#define WFS_SAFETY_PULSE_POLL     20      /* pure constant: a pulse code private to this process */

/* The driver brakes when it hears no keep-alive for WFS_SAFE_DRV_SILENCE_MS; send eight per
 * window, counted in time and not in polls: a machine that runs the poll at 400 Hz instead of
 * 1 kHz (QEMU on the laptop, measured 2026-12-10) stretches a count of 25 polls to 60 ms and
 * more, and one late poll then outlasts the window. Derived from config.h, not a tunable. */
#define WFS_SAFETY_PING_NS ((uint64_t)WFS_SAFE_DRV_SILENCE_MS * 1000000ULL / 8ULL)
/* CONFIG-REQUEST (all three): tunables, move to config.h.
 * While latched, tell the driver to brake again this often, in case it restarted and lost it. */
#define WFS_SAFETY_POLLS_PER_REBRAKE     100u
#define WFS_SAFETY_CONNECT_RETRY_S       1    /* start-up wait for armdrv */
#define WFS_SAFETY_CONNECT_TRIES         30

typedef struct {
    safety_core_t core;
    int arm_fd;
    wfs_safety_status_t *status;
    uint64_t last_ping_ns;
    uint32_t since_brake;
} safety_ctx_t;

static safety_ctx_t S;
static slog2_buffer_t logbuf;   /* slog2 handle (rtlog.h); NULL when the logger is not running */

typedef union {
    struct _pulse pulse;
    wfs_msg_hdr_t hdr;
    wfs_msg_estop_req_t estop;
} safety_msg_t;

/* ---- helpers ---------------------------------------------------------------------------- */

static uint64_t now_ns(void) {
    struct timespec ts;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/timer_create.html): clock_gettime(CLOCK_MONOTONIC) is the clock timer_create() below uses
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static const char *reason_name(uint32_t r) {
    switch (r) {
    case ESTOP_STARTUP:   return "start-up";
    case ESTOP_USER:      return "stop requested";
    case ESTOP_LIMIT:     return "limit or workspace";
    case ESTOP_HEARTBEAT: return "controller silent";
    case ESTOP_DRIVER:    return "arm driver fault";
    default:              return "none";
    }
}

static int arm_cmd(int dcmd) {
    // VERIFY IN QNX 8.0: devctl(fd, dcmd, NULL, 0, NULL) with no data returns EOK (0) or an errno
    return devctl(S.arm_fd, dcmd, NULL, 0, NULL);
}

static void brake(void) {
    int err = arm_cmd(WFS_ARM_DCMD_BRAKE);
    if (err != 0) slog2f(logbuf, 0, SLOG2_ERROR, "brake command failed (%d)", err);
    S.since_brake = 0;
}

static void announce_stop(void) {
    slog2f(logbuf, 0, SLOG2_WARNING, "STOP, %s (mon verdict %d, joint/axis %d)",
           reason_name((uint32_t)S.core.estop.reason), (int)S.core.last_mon.verdict,
           S.core.last_mon.joint);
}

static uint64_t wall_ns(void) {
    struct timespec ts;
    // VERIFY IN QNX 8.0: clock_gettime(CLOCK_REALTIME) is the wall clock (set from the RTC)
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void publish(uint64_t t_ns) {
    safety_snapshot_t n;
    safety_snapshot(&S.core, t_ns, &n);
    wfs_safety_status_t *p = S.status;
    if (n.sets != atomic_load(&p->sets)) atomic_store(&p->t_set_wall_ns, wall_ns());
    atomic_store(&p->reason, n.reason);
    atomic_store(&p->sets, n.sets);
    atomic_store(&p->verdict, n.verdict);
    atomic_store(&p->joint, n.joint);
    atomic_store(&p->hb_missed, n.hb_missed);
    atomic_store(&p->latched, n.latched);       /* after the reason, so a reader finds it */
    atomic_store(&p->polls, n.polls);
}

/* ---- the three inputs ------------------------------------------------------------------- */

static void on_poll(void) {
    wfs_arm_state_t st;
    // VERIFY IN QNX 8.0: read() of /dev/arm0 returns exactly one fresh record on every call
    // (the resource manager keeps no file offset; there is no EOF)
    ssize_t n = read(S.arm_fd, &st, sizeof st);
    int good = n == (ssize_t)sizeof st && wfs_hdr_ok(&st.hdr, WFS_MSG_ARM_STATE);

    uint64_t t = now_ns();
    if (good) wfs_safety_pose_store(S.status, st.q, t);        /* mirror for wfs-eyes */
    /* Time this process or the machine was not running is not the controller's silence. */
    (void)safety_note_poll(&S.core, t);
    if (safety_poll(&S.core, good ? &st : NULL, t)) {
        brake();
        announce_stop();
    }

    /* Keep-alive first, so the driver never brakes because of this process's own work. */
    if (t - S.last_ping_ns >= WFS_SAFETY_PING_NS) {
        S.last_ping_ns = t;
        int err = arm_cmd(WFS_ARM_DCMD_PING);
        if (err != 0) slog2f(logbuf, 0, SLOG2_ERROR, "keep-alive failed (%d)", err);
    }
    if (S.core.estop.latched && ++S.since_brake >= WFS_SAFETY_POLLS_PER_REBRAKE) brake();
    publish(t);
}

static void on_heartbeat(const struct _pulse *p) {
    safety_heartbeat(&S.core, (uint32_t)p->value.sival_int, now_ns());
}

/* wfs-ctrl has no safe command to send (law_compute returned 2) and sent nothing: the arm is
 * not being driven, so stop. estop.h has no reason of its own for this; ESTOP_HEARTBEAT, "wfs-ctrl
 * went quiet", is the closest and is what the arm is experiencing. */
static void on_ctrl_fault(void) {
    uint64_t t = now_ns();
    if (estop_set(&S.core.estop, ESTOP_HEARTBEAT, t)) {
        slog2c(logbuf, 0, SLOG2_WARNING, "wfs-ctrl reported no safe command");
        brake();
        announce_stop();
    }
    publish(t);
}

/* Returns the errno for the reply. Every path ends in exactly one MsgReply (I-10). */
static int do_estop(const wfs_msg_estop_req_t *req, size_t got) {
    if (got < sizeof *req || !wfs_hdr_ok(&req->hdr, WFS_MSG_ESTOP)) return EINVAL;
    if (req->ngroups > WFS_IPC_MAX_GROUPS) return EINVAL;
    uint64_t t = now_ns();
    if (req->set == 1) {
        if (safety_user_stop(&S.core, t)) {
            brake();
            announce_stop();
        }
        return 0;
    }
    if (req->set != 0) return EINVAL;

    int enable = 0;
    /* safety_rearm checks the state afresh, so it reads it the way on_poll does. */
    wfs_arm_state_t st;
    ssize_t n = read(S.arm_fd, &st, sizeof st);
    int good = n == (ssize_t)sizeof st && wfs_hdr_ok(&st.hdr, WFS_MSG_ARM_STATE);
    int err = safety_rearm(&S.core, good ? &st : NULL, req->uid, req->gid, req->groups,
                           req->ngroups, t, &enable);
    if (err == 0 && enable) {
        int e = arm_cmd(WFS_ARM_DCMD_ENABLE);
        if (e != 0) {                      /* the driver did not take it: stay stopped */
            estop_set(&S.core.estop, ESTOP_DRIVER, t);
            brake();
            err = EIO;
        } else {
            slog2f(logbuf, 0, SLOG2_INFO, "re-armed by uid %u", (unsigned)req->uid);
        }
    }
    publish(t);
    return err;
}

static void on_estop(int rcvid, const safety_msg_t *m, size_t got) {
    wfs_msg_estop_reply_t rep;
    memset(&rep, 0, sizeof rep);
    wfs_hdr_init(&rep.hdr, WFS_MSG_ESTOP | WFS_MSG_REPLY_BIT, m->hdr.req_id);
    rep.err = do_estop(&m->estop, got);
    rep.latched = (uint32_t)S.core.estop.latched;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreply.html): MsgReply(rcvid, status, msg, size)
    MsgReply(rcvid, EOK, &rep, sizeof rep);
}

static void serve(name_attach_t *att) {
    safety_msg_t msg;
    struct _msg_info info;
    for (;;) {
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreceive.html): MsgReceive() on the name_attach channel returns 0 for a pulse, and
        // fills _msg_info.msglen with the bytes received
        int rcvid = MsgReceive(att->chid, &msg, sizeof msg, &info);
        if (rcvid == -1) continue;
        if (rcvid == 0) {
            switch (msg.pulse.code) {
            case WFS_SAFETY_PULSE_POLL:      on_poll(); break;
            case WFS_PULSE_HEARTBEAT:    on_heartbeat(&msg.pulse); break;
            case WFS_PULSE_CTRL_FAULT:   on_ctrl_fault(); break;
            // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/channelcreate.html): a client that goes away sends _PULSE_CODE_DISCONNECT with scoid
            case _PULSE_CODE_DISCONNECT: ConnectDetach(msg.pulse.scoid); break;
            default: break;
            }
            continue;
        }
        // VERIFY IN QNX 8.0: name_open() sends _IO_CONNECT, which the server must accept
        if (msg.hdr.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }
        if (msg.hdr.type != WFS_MSG_ESTOP) { MsgError(rcvid, ENOSYS); continue; }
        // VERIFY IN QNX 8.0: only wfs-tree may reach this name (security policy); the uid and
        // gid in the message are the caller's REAL ids as wfs-tree read them (invariant I-13)
        on_estop(rcvid, &msg, (size_t)info.msglen);
    }
}

/* ---- start-up --------------------------------------------------------------------------- */

/* Start-up only: say why the process cannot start, in the log and on the console it was started
 * from. Nothing after the monitor starts may call this: c_rt_forbidden_calls waives only this
 * line and the connect retry below. */
static void startup_fail(const char *why) {
    slog2f(logbuf, 0, SLOG2_CRITICAL, "cannot start: %s", why);
    fprintf(stderr, "wfs-safety: cannot start: %s\n", why);  /* rt-startup-only */
}

static wfs_safety_status_t *map_status(void) {
    // VERIFY IN QNX 8.0: shm_open() flags and name rules; mode 0644 lets wfs-tree map it read-only
    int fd = shm_open(WFS_SAFETY_SHM_NAME, O_CREAT | O_RDWR, 0644);
    if (fd == -1) return NULL;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/f/ftruncate.html): ftruncate() sizes a shared-memory object, zero-filled
    if (ftruncate(fd, (off_t)sizeof(wfs_safety_status_t)) != 0) { close(fd); return NULL; }
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/mmap.html): mmap() of a shm fd with MAP_SHARED
    void *p = mmap(NULL, sizeof(wfs_safety_status_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return NULL;
    wfs_safety_status_t *s = p;
    s->version = WFS_SAFETY_STATUS_VERSION;
    return s;
}

static int open_arm_retry(void) {
    for (int i = 0; i < WFS_SAFETY_CONNECT_TRIES; i++) {
        int fd = open(WFS_ARM_DEV_PATH, O_RDWR);
        if (fd != -1) return fd;
        sleep(WFS_SAFETY_CONNECT_RETRY_S);  /* rt-startup-only */
    }
    return -1;
}

static int start_timer(int chid) {
    // VERIFY IN QNX 8.0: ConnectAttach(ND_LOCAL_NODE, 0, chid, _NTO_SIDE_CHANNEL, 0)
    int coid = ConnectAttach(ND_LOCAL_NODE, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) return -1;
    struct sigevent ev;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/s/sigevent.html): SIGEV_PULSE_INIT(ev, coid, priority, code, value)
    SIGEV_PULSE_INIT(&ev, coid, WFS_PRIO_SAFETY, WFS_SAFETY_PULSE_POLL, 0);
    timer_t tid;
    // VERIFY IN QNX 8.0: timer_create(CLOCK_MONOTONIC, SIGEV_PULSE) and a 1 ms period with the
    // configured system tick (U-05)
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) != 0) return -1;
    struct itimerspec its;
    memset(&its, 0, sizeof its);
    its.it_value.tv_nsec = (long)WFS_CTRL_PERIOD_US * 1000L;
    its.it_interval = its.it_value;
    return timer_settime(tid, 0, &its, NULL);
}

int main(void) {
    /* First, so that its buffer is inside the mlockall() below and the stop path never faults. */
    logbuf = rtlog_open("wfs-safety");
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = WFS_PRIO_SAFETY;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.prog/topic/overview_Priority_range.html): SCHED_FIFO at WFS_PRIO_SAFETY is allowed for our uid (U-07)
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) {
        startup_fail("cannot set the SCHED_FIFO priority");
        return EXIT_FAILURE;
    }
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/abilities_reference.html): mlockall(MCL_CURRENT | MCL_FUTURE) is allowed for this uid
    if (mlockall(MCL_CURRENT | MCL_FUTURE) != 0) {
        startup_fail("cannot lock memory");
        return EXIT_FAILURE;
    }

    safety_init(&S.core);
    S.status = map_status();
    S.arm_fd = open_arm_retry();
    if (S.status == NULL || S.arm_fd == -1) {
        startup_fail("cannot map the status block or reach the arm driver");
        return EXIT_FAILURE;
    }
    publish(now_ns());                      /* latched, "start-up", before anyone can ask */
    brake();                                /* the world starts stopped (technical-doc 7.3) */

    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/n/name_attach.html): name_attach() registers the name on a channel; fixed-priority (fixed_chan.h): this process keeps WFS_PRIO_SAFETY instead of taking its senders' priority
    name_attach_t *att = wfs_name_attach_fixed(WFS_NAME_SAFETY);
    if (att == NULL) {
        startup_fail("cannot register " WFS_NAME_SAFETY);
        return EXIT_FAILURE;
    }
    if (start_timer(att->chid) != 0) {
        startup_fail("cannot start the monitor timer");
        return EXIT_FAILURE;
    }
    serve(att);
    return EXIT_FAILURE;
}
