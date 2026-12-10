/* qnx/safety/monitor.c -- limit and workspace checks (pure, PROTECTED). See monitor.h. */
#include "monitor.h"

#include <math.h>
#include <stddef.h>

static mon_result_t result(mon_verdict_e v, int joint) {
    mon_result_t r = { v, joint };
    return r;
}

mon_result_t monitor_check_state(const wfs_arm_state_t *s) {
    if (s == NULL) {
        return result(MON_NOT_FINITE, -1);
    }
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        if (!isfinite(s->q[i]) || !isfinite(s->qd[i])) {
            return result(MON_NOT_FINITE, i);
        }
    }
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        if (s->q[i] < WFS_ARM_Q_MIN[i] + WFS_SAFE_JOINT_MARGIN_RAD ||
            s->q[i] > WFS_ARM_Q_MAX[i] - WFS_SAFE_JOINT_MARGIN_RAD) {
            return result(MON_JOINT_LIMIT, i);
        }
    }
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        if (fabs(s->qd[i]) > WFS_SAFE_VEL_LIMIT_FRAC * WFS_ARM_QD_MAX[i]) {
            return result(MON_JOINT_SPEED, i);
        }
    }
    return result(MON_OK, -1);
}

mon_result_t monitor_check_workspace(const double p[3]) {
    if (p == NULL) {
        return result(MON_NOT_FINITE, -1);
    }
    for (int a = 0; a < 3; a++) {
        if (!isfinite(p[a])) {
            return result(MON_NOT_FINITE, a);
        }
        if (p[a] < WFS_SAFE_WORKSPACE_MIN[a] || p[a] > WFS_SAFE_WORKSPACE_MAX[a]) {
            return result(MON_WORKSPACE, a);        /* here "joint" holds the offending axis */
        }
    }
    return result(MON_OK, -1);
}
