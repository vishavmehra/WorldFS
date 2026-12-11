/* qnx/ctrl/main.c -- wfs-ctrl set-up and request thread. UNVERIFIED DRAFT.
 *
 * Start-up order step 3 (technical-doc 7.3): armdrv and safety already run; scene, plan and tree
 * do not, so their connections are made when the first EXEC_REQ arrives.
 *
 *   main thread   name_attach("wfs/ctrl"); receives EXEC_REQ from wfs-tree; fills the mailbox.
 *   loop thread   loop.c, SCHED_FIFO at WFS_PRIO_CTRL, woken by a periodic timer pulse.
 *
 * Usage: wfs-ctrl [--torque]     default is position mode (the plant's servos close the loop).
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
#include <sys/syspage.h>
#include <time.h>
#include <unistd.h>

#include "../armdrv/arm_dcmd.h"
#include "fixed_chan.h"
#include "grip.h"
#include "loop.h"
#include "prio.h"
#include "../safety/rtlog.h"
#include "seqlock.h"
#include "shm_glue.h"

/* CONFIG-REQUEST: start-up wait for armdrv and safety, tunables (start-up only, not the loop) */
#define WFS_CTRL_CONNECT_RETRY_S   1
#define WFS_CTRL_CONNECT_TRIES     30

static loop_ctx_t ctx;
static slog2_buffer_t logbuf;   /* slog2 handle (rtlog.h); NULL when the logger is not running */

/* Start-up only: say why the process cannot start, in the log and on the console it was started
 * from. Nothing after the control loop starts may call this: c_rt_forbidden_calls waives only
 * this line and the two connect retries below. */
static void startup_fail(const char *why) {
    slog2f(logbuf, 0, SLOG2_CRITICAL, "cannot start: %s", why);
    fprintf(stderr, "wfs-ctrl: cannot start: %s\n", why);  /* rt-startup-only */
}

/* ---- start-up helpers ------------------------------------------------------------------- */

static void *map_shm(const char *name, size_t size, int prot, int create) {
    // VERIFY IN QNX 8.0: shm_open() flags and name rules; mode bits for a non-root group
    int fd = shm_open(name, create ? (O_CREAT | O_RDWR) : O_RDONLY, 0640);
    if (fd == -1) return NULL;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/f/ftruncate.html): ftruncate() sizes a shared-memory object, zero-filled
    if (create && ftruncate(fd, (off_t)size) != 0) { close(fd); return NULL; }
    // VERIFY IN QNX 8.0: mmap() of a shm fd with MAP_SHARED, read-only by a non-owner
    void *p = mmap(NULL, size, prot, MAP_SHARED, fd, 0);
    close(fd);
    return p == MAP_FAILED ? NULL : p;
}

static int open_retry_device(void) {
    for (int i = 0; i < WFS_CTRL_CONNECT_TRIES; i++) {
        int fd = open(WFS_ARM_DEV_PATH, O_RDWR);
        if (fd != -1) return fd;
        sleep(WFS_CTRL_CONNECT_RETRY_S);  /* rt-startup-only */
    }
    return -1;
}

static int name_open_retry(const char *name) {
    for (int i = 0; i < WFS_CTRL_CONNECT_TRIES; i++) {
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/n/name_open.html): name_open() returns -1 until the server has name_attach()ed
        int coid = name_open(name, 0);
        if (coid != -1) return coid;
        sleep(WFS_CTRL_CONNECT_RETRY_S);  /* rt-startup-only */
    }
    return -1;
}

static int start_timer(int chid) {
    // VERIFY IN QNX 8.0: ConnectAttach(ND_LOCAL_NODE, 0, chid, _NTO_SIDE_CHANNEL, 0)
    int coid = ConnectAttach(ND_LOCAL_NODE, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) return -1;
    struct sigevent ev;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/s/sigevent.html): SIGEV_PULSE_INIT(ev, coid, priority, code, value)
    SIGEV_PULSE_INIT(&ev, coid, WFS_PRIO_CTRL, WFS_PULSE_TICK, 0);
    timer_t tid;
    // VERIFY IN QNX 8.0: timer_create(CLOCK_MONOTONIC, SIGEV_PULSE) and a 1 ms period
    // with the configured system tick (U-05; ClockPeriod() can no longer be changed at run time)
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) != 0) return -1;
    struct itimerspec its;
    memset(&its, 0, sizeof its);
    its.it_value.tv_nsec = (long)WFS_CTRL_PERIOD_US * 1000L;
    its.it_interval = its.it_value;
    atomic_store(&ctx.t_start_cycles, ClockCycles());
    return timer_settime(tid, 0, &its, NULL);
}

static int start_loop_thread(void) {
    pthread_attr_t attr;
    struct sched_param sp;
    pthread_attr_init(&attr);
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.prog/topic/overview_Priority_range.html): PTHREAD_EXPLICIT_SCHED + SCHED_FIFO at WFS_PRIO_CTRL for our uid (U-07)
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = WFS_PRIO_CTRL;
    pthread_attr_setschedparam(&attr, &sp);
    pthread_t tid;
    return pthread_create(&tid, &attr, loop_thread, &ctx);
}

/* ---- the request thread ----------------------------------------------------------------- */

typedef union {
    struct _pulse pulse;
    wfs_msg_hdr_t hdr;
    wfs_msg_exec_req_t exec;
} ctrl_msg_t;

static int find_slot(const wfs_msg_exec_req_t *req) {
    const wfs_traj_buf_t *t = ctx.traj;
    if (t->version != WFS_TRAJ_VERSION) return -1;
    for (uint32_t i = 0; i < WFS_TRAJ_SLOTS; i++) {
        const wfs_traj_slot_t *s = &t->slot[i];
        if (s->handle == req->handle && s->n_samples > 0 && s->n_samples <= WFS_TRAJ_MAX_SAMPLES) {
            return (int)i;
        }
    }
    return -1;
}

static void connect_peers(void) {
    if (atomic_load(&ctx.tree_coid) < 0) atomic_store(&ctx.tree_coid, name_open(WFS_NAME_TREE, 0));
    if (atomic_load(&ctx.scene_coid) < 0) {
        atomic_store(&ctx.scene_coid, name_open(WFS_NAME_SCENE, 0));
    }
}

/* The grip force and the held mass for one move, from ONE consistent scene snapshot, taken here
 * on the request thread (never in the loop). A scene that cannot be read gives the fragile force
 * (grip.h) and the largest payload, the cautious answers. */
static void snapshot_move(uint32_t object_id, double *grip_n, double *mass_kg) {
    static const wfs_scene_t *shm;                   /* mapped by the first move that finds it */
    static wfs_scene_gate_t gate;                    /* version gate, seqlock.h */
    static wfs_scene_t snap;                         /* static: a scene is too big for a stack */
    const wfs_scene_t *s = NULL;
    if (shm == NULL) {
        wfs_seqlock_init_gate(&gate);
        shm = wfs_shm_map(WFS_SCENE_SHM_NAME, sizeof(wfs_scene_t), 0, 0);
        if (shm == NULL) {
            slog2c(logbuf, 0, SLOG2_WARNING, "scene block missing or of another size");
        }
    }
    if (shm != NULL) {
        int log_now = 0;
        if (wfs_seqlock_read_checked(&gate, shm, &snap, wfs_mono_ns(), &log_now) == 0) s = &snap;
        if (log_now) {
            slog2f(logbuf, 0, SLOG2_WARNING, "scene block has version %u, this build reads %u",
                   (unsigned)gate.seen_version, (unsigned)WFS_SCENE_VERSION);
        }
    }
    *grip_n = grip_force_for_object(s, object_id);
    *mass_kg = WFS_ARM_PAYLOAD_KG;
    for (uint32_t i = 0; s != NULL && i < s->n_objects && i < WFS_MAX_OBJECTS; i++) {
        if (s->objects[i].id == object_id) {
            *mass_kg = s->objects[i].mass_kg;
            break;
        }
    }
}

static int accept_exec(const wfs_msg_exec_req_t *req) {
    if (!wfs_hdr_ok(&req->hdr, WFS_MSG_EXEC_REQ)) return EINVAL;
    int slot = find_slot(req);
    if (slot < 0) return EINVAL;
    uint32_t rs = atomic_load(&ctx.req_seq);
    if (atomic_load(&ctx.busy) || atomic_load(&ctx.ack_seq) != rs) return EBUSY;
    connect_peers();
    snapshot_move(req->object_id, &ctx.req_grip_n, &ctx.req_mass_kg);
    atomic_store(&ctx.req_slot, (uint32_t)slot);
    atomic_store(&ctx.req_object, req->object_id);
    atomic_store_explicit(&ctx.req_seq, rs + 1, memory_order_release);
    return 0;
}

static void serve(name_attach_t *att) {
    ctrl_msg_t msg;
    for (;;) {
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreceive.html): MsgReceive() on the name_attach channel returns 0 for a pulse
        int rcvid = MsgReceive(att->chid, &msg, sizeof msg, NULL);
        if (rcvid == -1) continue;
        if (rcvid == 0) {
            // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/channelcreate.html): a client that goes away sends _PULSE_CODE_DISCONNECT with scoid
            if (msg.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(msg.pulse.scoid);
            continue;
        }
        // VERIFY IN QNX 8.0: name_open() sends _IO_CONNECT, which the server must accept
        if (msg.hdr.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }
        if (msg.hdr.type != WFS_MSG_EXEC_REQ) { MsgError(rcvid, ENOSYS); continue; }

        wfs_msg_status_t rep;
        memset(&rep, 0, sizeof rep);
        wfs_hdr_init(&rep.hdr, WFS_MSG_EXEC_REQ | WFS_MSG_REPLY_BIT, msg.hdr.req_id);
        rep.err = accept_exec(&msg.exec);
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreply.html): MsgReply(rcvid, status, msg, size)
        MsgReply(rcvid, EOK, &rep, sizeof rep);
    }
}

int main(int argc, char **argv) {
    /* First, so that its buffer is inside the mlockall() below. */
    logbuf = rtlog_open("wfs-ctrl");
    ctx.mode = (argc > 1 && strcmp(argv[1], "--torque") == 0) ? WFS_ARM_MODE_TORQUE
                                                              : WFS_ARM_MODE_POSITION;
    atomic_init(&ctx.tree_coid, -1);
    atomic_init(&ctx.scene_coid, -1);

    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/abilities_reference.html): mlockall(MCL_CURRENT | MCL_FUTURE) is allowed for this uid
    if (mlockall(MCL_CURRENT | MCL_FUTURE) != 0) {
        startup_fail("cannot lock memory");
        return EXIT_FAILURE;
    }
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/clockcycles.html): SYSPAGE_ENTRY(qtime)->cycles_per_sec is the ClockCycles() frequency
    ctx.ns_per_cycle = 1e9 / (double)SYSPAGE_ENTRY(qtime)->cycles_per_sec;

    ctx.timing = map_shm(WFS_TIMING_SHM_NAME, sizeof *ctx.timing, PROT_READ | PROT_WRITE, 1);
    /* The planner initialises the trajectory buffer; this process only sizes it and reads. */
    ctx.traj = map_shm(WFS_TRAJ_SHM_NAME, sizeof *ctx.traj, PROT_READ, 1);
    if (ctx.timing == NULL || ctx.traj == NULL) {
        startup_fail("cannot map shared memory");
        return EXIT_FAILURE;
    }
    timing_init(ctx.timing, WFS_CTRL_PERIOD_US);

    ctx.arm_fd = open_retry_device();
    ctx.safety_coid = name_open_retry(WFS_NAME_SAFETY);
    // VERIFY IN QNX 8.0: ChannelCreate(0) flags for a pulse-only channel
    ctx.pulse_chid = ChannelCreate(0);
    if (ctx.arm_fd == -1 || ctx.safety_coid == -1 || ctx.pulse_chid == -1) {
        startup_fail("cannot reach the arm device or safety, or create a channel");
        return EXIT_FAILURE;
    }

    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/n/name_attach.html): name_attach() registers the name on a channel; fixed-priority (fixed_chan.h): this process keeps its own priority instead of taking its senders'
    name_attach_t *att = wfs_name_attach_fixed(WFS_NAME_CTRL);
    if (att == NULL) {
        startup_fail("cannot register " WFS_NAME_CTRL);
        return EXIT_FAILURE;
    }
    if (start_loop_thread() != 0 || start_timer(ctx.pulse_chid) != 0) {
        startup_fail("cannot start the control loop");
        return EXIT_FAILURE;
    }
    serve(att);
    return EXIT_FAILURE;
}
