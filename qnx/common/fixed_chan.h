/* qnx/common/fixed_chan.h -- channels whose receiver keeps its own priority.
 *
 * Why: on a QNX channel the receiving thread takes the priority of the message or pulse it
 * receives. A pulse is never replied to, so the thread stays at that priority until the next
 * receive. Measured in QEMU on the laptop (pidin, 2026-12-10): wfs-safety, started at
 * WFS_PRIO_SAFETY (62), sat at 58, the priority of wfs-ctrl's heartbeat pulse; wfs-referee, at
 * WFS_PRIO_REFEREE (28), sat at 10, its caller's. prio.h said one thing and the kernel did
 * another. _NTO_CHF_FIXED_PRIORITY on the channel stops the adoption: the thread stays where
 * prio.h put it.
 *
 * UNVERIFIED on QNX 8.0 beyond the header: see the VERIFY markers.
 */
#ifndef WFS_FIXED_CHAN_H
#define WFS_FIXED_CHAN_H

#include <stddef.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

/* The flags every server here relies on: DISCONNECT gives _PULSE_CODE_DISCONNECT when a client
 * process goes away, UNBLOCK gives _PULSE_CODE_UNBLOCK. FIXED_PRIORITY is the addition. */
// VERIFY IN QNX 8.0: _NTO_CHF_FIXED_PRIORITY, _NTO_CHF_DISCONNECT and _NTO_CHF_UNBLOCK are in
// $QNX_TARGET/usr/include/sys/neutrino.h (checked: 0x0001u, 0x0008u, 0x0002u). That the old
// default of name_attach(NULL, ...) and dispatch_create() was DISCONNECT|UNBLOCK: not checked.
#define WFS_CHANNEL_FLAGS_FIXED \
    (_NTO_CHF_FIXED_PRIORITY | _NTO_CHF_DISCONNECT | _NTO_CHF_UNBLOCK)

/* A dispatch handle on a fixed-priority channel; NULL on failure. flags: DISPATCH_FLAG_NOLOCK
 * for a handle one thread uses, 0 for a resource manager's thread pool. */
static inline dispatch_t *wfs_dispatch_create_fixed(unsigned flags) {
    // VERIFY IN QNX 8.0 (header): dispatch_create_channel(int chid, unsigned flags) in dispatch.h
    int chid = ChannelCreate(WFS_CHANNEL_FLAGS_FIXED);
    if (chid == -1) return NULL;
    dispatch_t *dpp = dispatch_create_channel(chid, flags);
    if (dpp == NULL) ChannelDestroy(chid);
    return dpp;
}

/* name_attach() on such a channel, for a server that receives with MsgReceive(att->chid). */
static inline name_attach_t *wfs_name_attach_fixed(const char *name) {
    // VERIFY IN QNX 8.0: name_attach(dpp, ...) with a dispatch handle made by
    // dispatch_create_channel() leaves the channel's flags alone and sets att->chid to it
    dispatch_t *dpp = wfs_dispatch_create_fixed(DISPATCH_FLAG_NOLOCK);
    if (dpp == NULL) return NULL;
    name_attach_t *att = name_attach(dpp, name, 0);
    if (att == NULL) dispatch_destroy(dpp);
    return att;
}

#endif /* WFS_FIXED_CHAN_H */
