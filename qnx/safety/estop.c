/* qnx/safety/estop.c -- emergency-stop latch (pure, PROTECTED). See estop.h. */
#include "estop.h"

#include <errno.h>
#include <string.h>

void estop_init(estop_t *e) {
    memset(e, 0, sizeof *e);
    e->latched = 1;
    e->reason = ESTOP_STARTUP;
}

int estop_set(estop_t *e, estop_reason_e reason, uint64_t now_ns) {
    if (e->latched) {
        return 0;
    }
    e->latched = 1;
    e->reason = reason;
    e->t_set_ns = now_ns;
    e->sets++;
    return 1;
}

int estop_may_rearm(uint32_t uid, uint32_t gid, const uint32_t *groups, uint32_t ngroups) {
    if (uid == 0 || gid == WFS_GID_OPERATOR) {
        return 1;
    }
    if (groups == NULL) {
        return 0;
    }
    if (ngroups > WFS_IPC_MAX_GROUPS) {
        ngroups = WFS_IPC_MAX_GROUPS;
    }
    for (uint32_t i = 0; i < ngroups; i++) {
        if (groups[i] == WFS_GID_OPERATOR) {
            return 1;
        }
    }
    return 0;
}

int estop_rearm(estop_t *e, int caller_may_rearm, int conditions_ok) {
    if (!e->latched) {
        return 0;
    }
    if (!caller_may_rearm) {
        return EPERM;
    }
    if (!conditions_ok) {
        return EBUSY;
    }
    e->latched = 0;
    e->reason = ESTOP_NONE;
    return 0;
}
