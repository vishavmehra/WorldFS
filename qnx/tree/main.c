/* qnx/tree/main.c -- wfs-tree: attach /world, serve it. PROTECTED neighbour.
 *
 * Start-up order step 7 (technical-doc 7.3): everything behind /world must be ready first
 * (FS-2), so this process waits for the scene block and the referee, planner, controller and
 * monitor, and only then attaches. It starts in mode observe (FS-3).
 *
 * This file is the OS side of the tree: the clocks, the user table, messages to the peers, the
 * credentials of a sender, the timer that serves the live files, and the start-up. Everything the
 * tree decides is in the pure files beside it (tree_ctx.h lists the calls they make back here).
 *
 * Usage: wfs-tree [--audit <file>]
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/netmgr.h>
#include <sys/siginfo.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "prio.h"
#include "../safety/status.h"
#include "tl_log.h"
#include "tl_view.h"
#include "tree.h"
#include "actuate_net.h"

/* CONFIG-REQUEST (all four): tunables, move to config.h. Start-up wait for its servers. */
#define WFS_TREE_WAIT_TRIES    60
#define WFS_TREE_WAIT_S        1
#define WFS_TREE_AUDIT_DEFAULT "/var/log/worldfs.log"
#define WFS_TREE_THUMB_RETRY   20      /* stream ticks between looks for wfs-eyes's thumbnail block */

static tree_ctx_t ctx;
static struct tree_mount mount_attr;
static iofunc_mount_t io_mount;
static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t io_funcs;
const resmgr_io_funcs_t *tree_io_table = &io_funcs;       /* connect.c hands it to the OCB */

/* ---- the clocks, the user table, the stop latch ------------------------------------------ */

uint64_t tree_now_ns(void) {
    struct timespec ts;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/clock_gettime.html): clock_gettime(CLOCK_REALTIME) is the wall clock for the audit stamps
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

uint64_t tree_mono_ns(void) {
    return wfs_mono_ns();
}

int tree_stop_latched(const tree_ctx_t *c) {
    const wfs_safety_status_t *s = c->safety;
    return s != NULL && atomic_load(&s->latched) != 0;
}

uint64_t tree_stop_wall_ns(const tree_ctx_t *c) {
    const wfs_safety_status_t *s = c->safety;
    return s != NULL ? atomic_load(&s->t_set_wall_ns) : 0u;
}

/* Local civil time of a wall-clock stamp, for the audit line and the event stream (tl_log.h). The
 * offset is the difference between the local and the UTC reading of the same second, a day apart
 * at most. localtime_r and gmtime_r: QNX 8.0 time.h:254 and time.h:253. */
int tree_civil_of(uint64_t t_ns, wfs_civil_t *c, uint32_t *ms_of_day) {
    time_t t = (time_t)(t_ns / 1000000000ULL);
    struct tm lt, gt;
    memset(&lt, 0, sizeof lt);
    memset(&gt, 0, sizeof gt);
    memset(c, 0, sizeof *c);
    *ms_of_day = 0;
    if (localtime_r(&t, &lt) == NULL || gmtime_r(&t, &gt) == NULL) {
        c->year = 1970; c->mon = 1; c->day = 1;
        return -1;
    }
    c->year = lt.tm_year + 1900;
    c->mon = lt.tm_mon + 1;
    c->day = lt.tm_mday;
    c->hour = lt.tm_hour;
    c->min = lt.tm_min;
    c->sec = lt.tm_sec;
    int off = (lt.tm_hour * 60 + lt.tm_min) - (gt.tm_hour * 60 + gt.tm_min);
    int day = (lt.tm_year * 366 + lt.tm_yday) - (gt.tm_year * 366 + gt.tm_yday);
    c->utc_off_min = off + (day > 0 ? 1440 : (day < 0 ? -1440 : 0));
    *ms_of_day = (uint32_t)(((lt.tm_hour * 60 + lt.tm_min) * 60 + lt.tm_sec) * 1000u +
                            (uint32_t)((t_ns % 1000000000ULL) / 1000000ULL));
    return 0;
}

/* The name of id: the first "name:x:id:" line of a passwd-style file (/etc/passwd and /etc/group
 * have the same first three fields). pwd.h and grp.h are not on the list of headers this project
 * may include (tools/check_includes.sh), so the file is read directly. */
static int name_by_id(const char *file, uint32_t want, char *buf, size_t cap) {
    FILE *f = fopen(file, "r");
    char line[256];
    int found = -1;
    if (f == NULL || cap == 0) {
        if (f != NULL) fclose(f);
        return -1;
    }
    while (found != 0 && fgets(line, sizeof line, f) != NULL) {
        char *name_end = strchr(line, ':');
        char *pw_end = name_end != NULL ? strchr(name_end + 1, ':') : NULL;
        if (pw_end == NULL) continue;
        char *id_end = NULL;
        unsigned long id = strtoul(pw_end + 1, &id_end, 10);
        if (id_end == pw_end + 1 || *id_end != ':' || id != (unsigned long)want) continue;
        size_t n = (size_t)(name_end - line);
        if (n == 0 || n >= cap) continue;
        memcpy(buf, line, n);
        buf[n] = '\0';
        found = 0;
    }
    fclose(f);
    return found;
}

int tree_user_name(uint32_t uid, char *buf, size_t cap) {
    return name_by_id("/etc/passwd", uid, buf, cap);
}

int tree_group_name(uint32_t gid, char *buf, size_t cap) {
    return name_by_id("/etc/group", gid, buf, cap);
}

/* ---- messages --------------------------------------------------------------------------- */

int tree_send(int coid, const void *msg, size_t n, void *rep, size_t rep_cap) {
    if (coid < 0) return EIO;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgsend.html): MsgSend(coid, smsg, sbytes, rmsg, rbytes) returns -1 with errno set, or
    // the status the server passed to MsgReply (here always EOK = 0)
    long r = MsgSend(coid, msg, n, rep, rep_cap);
    return r == -1 ? errno : 0;
}

int tree_send_rules(int coid, const wfs_msg_rules_reload_req_t *hdr, const char *text, size_t len,
                    wfs_msg_rules_reload_reply_t *rep) {
    if (coid < 0) return EIO;
    iov_t siov[2], riov[1];
    SETIOV(&siov[0], (void *)hdr, sizeof *hdr);   /* SETIOV takes void *; MsgSendv only reads it */
    SETIOV(&siov[1], (void *)text, len);
    SETIOV(&riov[0], rep, sizeof *rep);
    // QNX 8.0 headers: MsgSendv sys/neutrino.h:771 (built with qcc, not run). MsgSendv(coid, siov, sparts, riov, rparts) returns -1 and sets errno
    long r = MsgSendv(coid, siov, 2, riov, 1);
    return r == -1 ? errno : 0;
}

/* ---- who is asking ---------------------------------------------------------------------- */

/* FS-46: credentials are the caller's REAL uid, gid and supplementary groups (invariant I-13).
 * The decisions that use them are tl_check_* (perm_logic); this only reads them out of the
 * kernel's record of the message sender. */
int tree_cred_from_ctp(resmgr_context_t *ctp, tl_cred_t *out) {
    struct _client_info ci;
    memset(out, 0, sizeof *out);
    // QNX 8.0 headers: ConnectClientInfo sys/neutrino.h:748; struct _cred_info ruid, rgid, ngroups, grouplist sys/neutrino.h:215-222 (built with qcc, not run). ConnectClientInfo(scoid, &info, ngroups) fills cred.ruid, cred.rgid, cred.ngroups and cred.grouplist[]
    if (ConnectClientInfo(ctp->info.scoid, &ci, (int)WFS_IPC_MAX_GROUPS) == -1) return errno;
    out->uid = (uint32_t)ci.cred.ruid;
    out->gid = (uint32_t)ci.cred.rgid;
    uint32_t n = (uint32_t)ci.cred.ngroups;
    if (n > WFS_IPC_MAX_GROUPS) n = WFS_IPC_MAX_GROUPS;
    for (uint32_t i = 0; i < n; i++) out->groups[i] = (uint32_t)ci.cred.grouplist[i];
    out->ngroups = n;
    // QNX 8.0 headers: _msg_info sys/neutrino.h:188 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/_msg_info.html] struct _msg_info has pid and priority of the sending thread
    out->pid = (uint32_t)ctp->info.pid;
    out->prio = (int)ctp->info.priority;
    return 0;
}

/* ---- the live files (FS-77, FS-79) -------------------------------------------------------- */

/* A parked client gets the new text; the status of MsgReply is the read() result. */
void tree_stream_reply(int rcvid, tree_open_t *op, const char *data, size_t n, void *arg) {
    (void)arg;
    tree_ocb_of(op)->base.offset = (off64_t)n;
    // QNX 8.0 headers: MsgReply sys/neutrino.h:781 (built with qcc, not run). MsgReply(rcvid, status, msg, size): status is the read() result
    MsgReply(rcvid, (long)n, data, n);
}

/* The timer pulse: look at every parked client, then wake the pollers whose file changed. */
static int stream_pulse(message_context_t *mctp, int code, unsigned flags, void *handle) {
    (void)mctp; (void)code; (void)flags;
    static unsigned tick;
    tree_ctx_t *c = handle;
    tree_props_tick(c);                          /* "low" and "short" events, the history of vanished objects */
    tv_tick(c);                                  /* a snapshot for /past, once a second at most */
    tree_actuate_poll(c);                        /* the plant's doors and switches, and the referee's copy */
    (void)tree_stream_scan(c, tree_stream_reply, NULL);
    tree_io_poll_wake(c);
    if (c->thumb == NULL && tick++ % WFS_TREE_THUMB_RETRY == 0) {
        c->thumb = wfs_shm_map(WFS_THUMB_SHM_NAME, sizeof(wfs_thumb_block_t), 0, 0);
    }
    return 0;
}

static int stream_start(tree_ctx_t *c) {
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/message_connect.html): message_connect(dpp, MSG_FLAG_SIDE_CHANNEL) gives a coid that delivers
    // pulses to this dispatch handle
    int coid = message_connect(c->dpp, MSG_FLAG_SIDE_CHANNEL);
    if (coid == -1) return -1;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/p/pulse_attach.html): pulse_attach() with MSG_FLAG_ALLOC_PULSE returns the code it allocated
    int code = pulse_attach(c->dpp, MSG_FLAG_ALLOC_PULSE, 0, stream_pulse, c);
    if (code == -1) return -1;
    struct sigevent ev;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/s/sigevent.html): SIGEV_PULSE_INIT argument order and SIGEV_PULSE_PRIO_INHERIT
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, code, 0);
    timer_t tid;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/timer_create.html): timer_create() with a SIGEV_PULSE event
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) != 0) return -1;
    struct itimerspec its;
    memset(&its, 0, sizeof its);
    its.it_value.tv_nsec = (long)WFS_TREE_STREAM_MS * 1000000L;
    its.it_interval = its.it_value;
    return timer_settime(tid, 0, &its, NULL);
}

/* ---- start-up --------------------------------------------------------------------------- */

static int wait_name(const char *name) {
    for (int i = 0; i < WFS_TREE_WAIT_TRIES; i++) {
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/n/name_open.html): name_open() returns -1 until the server has name_attach()ed
        int coid = name_open(name, 0);
        if (coid != -1) return coid;
        sleep(WFS_TREE_WAIT_S);
    }
    return -1;
}

static const void *wait_shm(const char *name, size_t size) {
    for (int i = 0; i < WFS_TREE_WAIT_TRIES; i++) {
        void *p = wfs_shm_map(name, size, 0, 0);
        if (p != NULL) return p;
        if (errno == ENOMSG) {      /* exists but another size: another layout, never map it */
            fprintf(stderr, "wfs-tree: %s has the wrong size (version mismatch)\n", name);
            return NULL;
        }
        sleep(WFS_TREE_WAIT_S);
    }
    return NULL;
}

static int connect_everything(void) {
    ctx.scene = wait_shm(WFS_SCENE_SHM_NAME, sizeof(wfs_scene_t));
    ctx.timing = wait_shm(WFS_TIMING_SHM_NAME, sizeof(wfs_timing_t));
    ctx.safety = wait_shm(WFS_SAFETY_SHM_NAME, sizeof(wfs_safety_status_t));
    ctx.referee_coid = wait_name(WFS_NAME_REFEREE);
    ctx.plan_coid = wait_name(WFS_NAME_PLAN);
    ctx.ctrl_coid = wait_name(WFS_NAME_CTRL);
    ctx.scene_coid = wait_name(WFS_NAME_SCENE);
    ctx.safety_coid = wait_name(WFS_NAME_SAFETY);
    return ctx.scene && ctx.timing && ctx.safety && ctx.referee_coid != -1 &&
           ctx.plan_coid != -1 && ctx.ctrl_coid != -1 && ctx.scene_coid != -1 &&
           ctx.safety_coid != -1;
}

static int attach_world(void) {
    resmgr_connect_funcs_t *cf = &connect_funcs;
    resmgr_io_funcs_t *iof = &io_funcs;
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 2;
    rattr.msg_max_size = 4096 + WFS_RULES_MAX_BYTES;     /* a rules write is the largest */
    // QNX 8.0 headers: iofunc_func_init sys/iofunc.h:464; _RESMGR_CONNECT_NFUNCS sys/resmgr.h:166; _RESMGR_IO_NFUNCS sys/resmgr.h:209 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_func_init.html] iofunc_func_init() with the _RESMGR_*_NFUNCS counts
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, cf, _RESMGR_IO_NFUNCS, iof);
    tree_connect_init(cf);
    tree_io_init(iof);

    // QNX 8.0 headers: iofunc_mount_t sys/iofunc.h:101 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_mount_t.html] iofunc_mount_t layout {flags, conf, dev, blocksize, funcs} for ocb_calloc
    memset(&io_mount, 0, sizeof io_mount);
    io_mount.funcs = &tree_ocb_funcs;
    // QNX 8.0 headers: iofunc_attr_init sys/iofunc.h:511 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_attr_init.html] iofunc_attr_init(attr, mode, dir, client) argument list
    iofunc_attr_init(&mount_attr.attr, S_IFDIR | 0555, NULL, NULL);
    mount_attr.attr.mount = &io_mount;
    mount_attr.ctx = &ctx;
    // QNX 8.0 headers: _RESMGR_FLAG_DIR sys/resmgr.h:227 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/r/resmgr_attach.html] resmgr_attach() with _RESMGR_FLAG_DIR claims the whole subtree
    return resmgr_attach(ctx.dpp, &rattr, WFS_TREE_MOUNT, _FTYPE_ANY, _RESMGR_FLAG_DIR, cf, iof,
                         &mount_attr);
}

/* ---- /whatif and /past ------------------------------------------------------------------ */

/* The two extra mounts have path-level handlers of their own (below), so connect.c, which resolves
 * against the live scene, stays as it is. What they open is served by io.c as every open is: the
 * OCB's tree_open_t says which scene it shows (tl_view.h). */
static struct tree_mount view_attr[2];                 /* [0] /whatif, [1] /past */
static resmgr_connect_funcs_t view_connect_funcs;
static resmgr_io_funcs_t view_io_funcs;

// VERIFY IN QNX 8.0: as tree_open in connect.c: msg->connect.path is relative to the attach point,
// msg->connect.ioflag carries _IO_FLAG_RD / _IO_FLAG_WR, and iofunc_ocb_attach() takes our own OCB
static int view_open(resmgr_context_t *ctp, io_open_t *msg, struct tree_mount *h, void *extra) {
    (void)extra;
    tl_cred_t cred;
    char path[TL_MAX_PATH];
    int err = tree_cred_from_ctp(ctp, &cred);
    if (err) return err;
    if (tl_path_clean(msg->connect.path, path, sizeof path) != 0) return EINVAL;
    wfs_ocb_t *ocb = calloc(1, sizeof *ocb);
    if (ocb == NULL) return ENOMEM;
    uint32_t f = msg->connect.ioflag;
    int want = ((f & _IO_FLAG_RD) ? TL_R : 0) | ((f & _IO_FLAG_WR) ? TL_W : 0);
    err = tv_open(h->ctx, h->view, &cred, path, want, (f & O_CREAT) != 0, &ocb->o);
    if (err == 0) err = iofunc_ocb_attach(ctp, msg, &ocb->base, &h->attr, tree_io_table);
    if (err != EOK) {
        free(ocb->o.snap);
        free(ocb);
        return err;
    }
    return EOK;
}

// VERIFY IN QNX 8.0: as tree_rename in connect.c: the new name is msg->connect.path and the
// original is extra->path (docs-confirmed there), both relative to the attach point
static int view_rename(resmgr_context_t *ctp, io_rename_t *msg, struct tree_mount *h,
                       io_rename_extra_t *extra) {
    tl_cred_t cr;
    char from[TL_MAX_PATH], to[TL_MAX_PATH];
    int err = tree_cred_from_ctp(ctp, &cr);
    if (err) return err;
    if (tl_path_clean(extra->path, from, sizeof from) != 0 ||
        tl_path_clean(msg->connect.path, to, sizeof to) != 0) {
        return EINVAL;
    }
    return tv_rename(h->ctx, h->view, &cr, from, to);
}

/* unlink, mknod (mkdir too) and link: nothing is created or removed in a copy or in the past. */
static int view_refuse(resmgr_context_t *ctp, struct tree_mount *h) {
    tl_cred_t cr;
    int err = tree_cred_from_ctp(ctp, &cr);
    return err ? err : tv_refuse(h->ctx, h->view, &cr);
}

static int view_unlink(resmgr_context_t *ctp, io_unlink_t *msg, struct tree_mount *h,
                       void *reserved) {
    (void)msg; (void)reserved;
    return view_refuse(ctp, h);
}

static int view_mknod(resmgr_context_t *ctp, io_mknod_t *msg, struct tree_mount *h,
                      void *reserved) {
    (void)msg; (void)reserved;
    return view_refuse(ctp, h);
}

static int view_link(resmgr_context_t *ctp, io_link_t *msg, struct tree_mount *h,
                     io_link_extra_t *extra) {
    (void)msg; (void)extra;
    return view_refuse(ctp, h);
}

// VERIFY IN QNX 8.0: as tree_readlink in connect.c: a thread-local buffer outlives the handler,
// and the reply is the target text from the IOV, not NUL-ended
static int view_readlink(resmgr_context_t *ctp, io_readlink_t *msg, struct tree_mount *h,
                         void *reserved) {
    (void)reserved;
    tl_cred_t cr;
    char path[TL_MAX_PATH];
    static __thread char target[TL_MAX_PATH];
    size_t len = 0;
    int err = tree_cred_from_ctp(ctp, &cr);
    if (err) return err;
    if (tl_path_clean(msg->connect.path, path, sizeof path) != 0) return EINVAL;
    err = tv_readlink(h->ctx, h->view, &cr, path, target, sizeof target, &len);
    if (err) return err;
    SETIOV(ctp->iov, target, len);
    return _RESMGR_NPARTS(1);
}

static int attach_views(void) {
    static const char *const names[2] = { WFS_WHATIF_MOUNT, WFS_PAST_MOUNT };
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 2;
    rattr.msg_max_size = 4096;
    // QNX 8.0 headers: iofunc_func_init sys/iofunc.h:464 (built with qcc, not run); as attach_world
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &view_connect_funcs, _RESMGR_IO_NFUNCS,
                     &view_io_funcs);
    tree_connect_init(&view_connect_funcs);              /* the unblock handler stays connect.c's */
    view_connect_funcs.open = view_open;
    view_connect_funcs.rename = view_rename;
    view_connect_funcs.unlink = view_unlink;
    view_connect_funcs.mknod = view_mknod;
    view_connect_funcs.link = view_link;
    view_connect_funcs.readlink = view_readlink;
    tree_io_init(&view_io_funcs);
    for (int i = 0; i < 2; i++) {
        iofunc_attr_init(&view_attr[i].attr, S_IFDIR | 0555, NULL, NULL);
        view_attr[i].attr.mount = &io_mount;
        view_attr[i].ctx = &ctx;
        view_attr[i].view = i == 0 ? TV_WHATIF : TV_PAST;
        if (resmgr_attach(ctx.dpp, &rattr, names[i], _FTYPE_ANY, _RESMGR_FLAG_DIR,
                          &view_connect_funcs, &view_io_funcs, &view_attr[i]) == -1) {
            return -1;
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *audit = (argc > 2 && strcmp(argv[1], "--audit") == 0) ? argv[2]
                                                                      : WFS_TREE_AUDIT_DEFAULT;
    tree_ctx_init(&ctx);
    pthread_mutex_init(&ctx.lock, NULL);
    pthread_mutex_init(&ctx.audit_lock, NULL);
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/p/pthread_cond_timedwait.html)
    // Docs: the page's example sets "up the condvar attributes to use CLOCK_MONOTONIC", and
    // "Choosing the clock prevents the timeout from being affected by changes to the system time."
    pthread_condattr_t cvattr;
    pthread_condattr_init(&cvattr);
    pthread_condattr_setclock(&cvattr, CLOCK_MONOTONIC);
    pthread_cond_init(&ctx.cv, &cvattr);
    pthread_condattr_destroy(&cvattr);
    snprintf(ctx.audit_path, sizeof ctx.audit_path, "%s", audit);
    /* P1-23: verify the old log and settle the chain BEFORE the log is opened; a log that does not
     * verify is moved aside here, so the append below starts a new one (audit_seal.h). */
    int seal_st = audit_seal_open(&ctx.seal, audit, NULL);
    if (AUDIT_SEAL_IS_DEGRADED(seal_st)) {
        ctx.audit_degraded = 1;                                               /* FS-123 */
        fprintf(stderr, "wfs-tree: %s\n", audit_seal_state_text(seal_st));
    }
    // VERIFY IN QNX 8.0: open() with O_APPEND, then fdopen(fd, "a"); each audit line is one fwrite
    // and one fflush under audit_lock, so whole lines are appended
    int afd = open(audit, O_WRONLY | O_APPEND | O_CREAT, 0640);
    ctx.audit_fp = afd >= 0 ? fdopen(afd, "a") : NULL;
    if (ctx.audit_fp == NULL) ctx.audit_degraded = 1;                         /* FS-123 */

    if (!connect_everything()) {
        fprintf(stderr, "wfs-tree: a service behind /world is not ready; not mounting\n");
        return EXIT_FAILURE;
    }
    ctx.thumb = wfs_shm_map(WFS_THUMB_SHM_NAME, sizeof(wfs_thumb_block_t), 0, 0);   /* may be NULL */

    const char *rules = getenv("WFS_RULES_FILE");
    tree_control_init(&ctx, rules != NULL ? rules : "/etc/worldfs/rules");

    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/d/dispatch_create.html): dispatch_create() returns NULL on failure
    ctx.dpp = dispatch_create();
    if (ctx.dpp == NULL) return EXIT_FAILURE;

    if (attach_world() == -1) {
        fprintf(stderr, "wfs-tree: cannot attach %s\n", WFS_TREE_MOUNT);
        return EXIT_FAILURE;
    }
    if (attach_views() != 0) {                 /* /world is the product; these two are not */
        fprintf(stderr, "wfs-tree: cannot attach %s or %s; they are not served\n",
                WFS_WHATIF_MOUNT, WFS_PAST_MOUNT);
    }
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/n/name_attach.html): name_attach(dpp, name, 0) registers the name on this dispatch handle so
    // that wfs-ctrl's name_open() and its pulses reach the pulse handlers below
    if (name_attach(ctx.dpp, WFS_NAME_TREE, 0) == NULL) {
        fprintf(stderr, "wfs-tree: cannot register %s\n", WFS_NAME_TREE);
        return EXIT_FAILURE;
    }
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/p/pulse_attach.html): pulse_attach(dpp, flags, code, func, handle) with a fixed code (flag 0)
    if (pulse_attach(ctx.dpp, 0, WFS_PULSE_EXEC_DONE, tree_on_exec_done, &ctx) == -1) {
        return EXIT_FAILURE;
    }
    if (stream_start(&ctx) != 0) return EXIT_FAILURE;

    // VERIFY IN QNX 8.0: thread_pool_attr_t fields and the DISPATCH context functions; handler
    // threads run at the priority of the client they serve (FS-82)
    thread_pool_attr_t pattr;
    memset(&pattr, 0, sizeof pattr);
    pattr.handle = ctx.dpp;
    pattr.context_alloc = dispatch_context_alloc;
    pattr.context_free = dispatch_context_free;
    pattr.block_func = dispatch_block;
    pattr.unblock_func = dispatch_unblock;
    pattr.handler_func = dispatch_handler;
    pattr.lo_water = WFS_TREE_THREADS_LO;
    pattr.hi_water = WFS_TREE_THREADS_HI;
    pattr.increment = 1;
    pattr.maximum = WFS_TREE_THREADS_HI;
    thread_pool_t *pool = thread_pool_create(&pattr, POOL_FLAG_EXIT_SELF);
    if (pool == NULL) return EXIT_FAILURE;
    thread_pool_start(pool);
    return EXIT_FAILURE;
}
