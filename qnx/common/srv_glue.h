/* scratch/placeholder/srv_glue.h -- PLACEHOLDER small helpers shared by the message servers
 * (wfs-scene, wfs-referee, wfs-plan, wfs-eyes, wfs-ask, the supervisor).
 *
 * technical-doc 2 has no qnx/common glue file for this. Each helper is a thin wrapper that
 * carries its own VERIFY marker, so the list of unknowns stays complete. UNVERIFIED on QNX 8.0.
 */
#ifndef WFS_SRV_GLUE_H
#define WFS_SRV_GLUE_H

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/netmgr.h>
#include <sys/siginfo.h>      /* SIGEV_PULSE_INIT, sys/siginfo.h:170 */
#include <time.h>
#include <unistd.h>

#include "fixed_chan.h"
#include "ipc.h"
#include "shm_glue.h"

#define WFS_SRV_CONNECT_TRIES   60            /* CONFIG-REQUEST: move to config.h */
#define WFS_SRV_CONNECT_WAIT_S  1             /* CONFIG-REQUEST: move to config.h */

/* One message buffer: a pulse and a message header share their first bytes. */
typedef union {
    struct _pulse pulse;
    wfs_msg_hdr_t hdr;
} wfs_srv_head_t;

/* Name server: the dispatch-less form, one channel, receive with MsgReceive. */
static inline name_attach_t *wfs_srv_attach(const char *name) {
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/n/name_attach.html): name_attach() registers the name on a channel; the channel is made fixed-priority (fixed_chan.h) so the server keeps its prio.h priority
    return wfs_name_attach_fixed(name);
}

/* Wait for a peer to register its name. -1 after the tries run out. */
static inline int wfs_srv_open_wait(const char *name, int tries) {
    for (int i = 0; i < tries; i++) {
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/n/name_open.html): name_open() returns -1 until the server has name_attach()ed
        int coid = name_open(name, 0);
        if (coid != -1) return coid;
        sleep(WFS_SRV_CONNECT_WAIT_S);
    }
    return -1;
}

/* Wait for another process's shared block of exactly `size` bytes. NULL on timeout or on a
 * block of another size (errno ENOMSG: another layout, never map it). */
static inline void *wfs_srv_shm_wait(const char *name, size_t size, int writable, int tries) {
    for (int i = 0; i < tries; i++) {
        void *p = wfs_shm_map(name, size, writable, 0);
        if (p != NULL || errno == ENOMSG) return p;
        sleep(WFS_SRV_CONNECT_WAIT_S);
    }
    return NULL;
}

/* Give the calling thread a fixed priority (prio.h). 0 or an errno value. */
static inline int wfs_srv_set_prio(int prio) {
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.prog/topic/overview_Priority_range.html): pthread_setschedparam(self, SCHED_FIFO, ...) is allowed for this uid
    // (U-07)
    return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
}

/* The two things every server does with a message that is not its own. Returns 1 when the
 * message is finished (the caller then loops), 0 when it is a pulse or request to handle. */
static inline int wfs_srv_common(int rcvid, const wfs_srv_head_t *m) {
    if (rcvid == 0) {
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/channelcreate.html): a vanished client sends _PULSE_CODE_DISCONNECT with scoid set
        if (m->pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(m->pulse.scoid);
        return m->pulse.code == _PULSE_CODE_DISCONNECT || m->pulse.code == _PULSE_CODE_UNBLOCK;
    }
    // VERIFY IN QNX 8.0: name_open() sends _IO_CONNECT, which the server must accept
    if (m->hdr.type == _IO_CONNECT) {
        MsgReply(rcvid, EOK, NULL, 0);
        return 1;
    }
    return 0;
}

static inline void wfs_srv_reply_status(int rcvid, uint16_t req_type, uint32_t req_id, int err) {
    wfs_msg_status_t rep;
    memset(&rep, 0, sizeof rep);
    wfs_hdr_init(&rep.hdr, (uint16_t)(req_type | WFS_MSG_REPLY_BIT), req_id);
    rep.err = err;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreply.html): MsgReply(rcvid, status, msg, size) replies exactly once (I-10)
    MsgReply(rcvid, EOK, &rep, sizeof rep);
}

/* A periodic pulse into `chid`, for housekeeping. Returns the pulse code, or -1. */
static inline int wfs_srv_timer(int chid, int prio, int code, unsigned period_ms) {
    // QNX 8.0 headers: ConnectAttach sys/neutrino.h:739; ND_LOCAL_NODE sys/netmgr.h:20; _NTO_SIDE_CHANNEL sys/neutrino.h:565 (built with qcc, not run). ConnectAttach(ND_LOCAL_NODE, 0, chid, _NTO_SIDE_CHANNEL, 0)
    int coid = ConnectAttach(ND_LOCAL_NODE, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) return -1;
    struct sigevent ev;
    // QNX 8.0 headers: SIGEV_PULSE_INIT sys/siginfo.h:170 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/s/sigevent.html] SIGEV_PULSE_INIT(ev, coid, priority, code, value)
    SIGEV_PULSE_INIT(&ev, coid, prio, code, 0);
    timer_t tid;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/timer_create.html): timer_create(CLOCK_MONOTONIC, SIGEV_PULSE) and the periodic itimerspec
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) != 0) return -1;
    struct itimerspec its;
    memset(&its, 0, sizeof its);
    its.it_value.tv_sec = period_ms / 1000u;
    its.it_value.tv_nsec = (long)(period_ms % 1000u) * 1000000L;
    its.it_interval = its.it_value;
    return timer_settime(tid, 0, &its, NULL) == 0 ? code : -1;
}

#endif /* WFS_SRV_GLUE_H */
