/* qnx/safety/estop.h -- emergency-stop latch and re-arm (pure, PROTECTED).
 *
 * Invariant I-8: a stop latches, and only the operator group may re-arm it. Anyone may stop
 * (FS-81). The latch starts set, so nothing moves before an operator arms the world
 * (technical-doc 7.3, step 2).
 *
 * States: LATCHED and CLEAR. estop_init -> LATCHED. estop_set: CLEAR -> LATCHED (a set on a
 * latch changes nothing). estop_rearm is the ONLY function that goes LATCHED -> CLEAR, and
 * only for an operator when the conditions hold.
 */
#ifndef WFS_SAFETY_ESTOP_H
#define WFS_SAFETY_ESTOP_H

#include <stdint.h>

#include "ipc.h"

/* Group id of "operator". PLACEHOLDER: the real id comes from the image's /etc/group. */
#define WFS_GID_OPERATOR  100   /* CONFIG-REQUEST: move to config.h */

typedef enum {
    ESTOP_NONE = 0,
    ESTOP_STARTUP,        /* latched at start */
    ESTOP_USER,           /* someone wrote 1 to .wfs/estop */
    ESTOP_LIMIT,          /* a monitor check failed */
    ESTOP_HEARTBEAT,      /* wfs-ctrl went quiet */
    ESTOP_DRIVER          /* the arm driver reported a fault */
} estop_reason_e;

typedef struct {
    int            latched;
    estop_reason_e reason;       /* of the first stop since the last re-arm */
    uint64_t       t_set_ns;
    uint32_t       sets;         /* stops since start; wraps, and the wrap changes nothing else */
} estop_t;

void estop_init(estop_t *e);

/* Latch. Returns 1 when this call changed the state (so the caller brakes once), 0 when the
 * latch was already set; the first reason is kept. */
int estop_set(estop_t *e, estop_reason_e reason, uint64_t now_ns);

/* May this caller re-arm? Root and members of the operator group, by real credentials. At most
 * WFS_IPC_MAX_GROUPS entries are read; groups may be NULL (then only uid and gid count). */
int estop_may_rearm(uint32_t uid, uint32_t gid, const uint32_t *groups, uint32_t ngroups);

/* Release the latch. 0, EPERM when the caller may not, EBUSY when conditions_ok is 0 (the
 * monitor still sees a violation or the controller is silent). Who may comes first: a caller
 * who may not gets EPERM whatever the conditions. A latch that is not set is left alone and
 * returns 0. */
int estop_rearm(estop_t *e, int caller_may_rearm, int conditions_ok);

#endif /* WFS_SAFETY_ESTOP_H */
