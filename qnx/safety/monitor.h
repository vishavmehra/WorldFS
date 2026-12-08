/* qnx/safety/monitor.h -- limit and workspace checks of the safety monitor (pure, PROTECTED).
 *
 * Independent of the planner and the controller: it looks only at the measured arm state and
 * the workspace box. The tool point comes from the caller (forward kinematics is a pure
 * function in qnx/plan/kin.c; core.c passes its result in). The intruder behaviour of
 * config-thresholds section 2 (slow and pause near a person) is not drafted: it needs the
 * scene's intruder blob, and the document calls it a heuristic, not a safety function.
 *
 * Every check is false-safe: a NULL, a NaN or an infinity is a violation, never a pass.
 */
#ifndef WFS_SAFETY_MONITOR_H
#define WFS_SAFETY_MONITOR_H

#include "ipc.h"

typedef enum {
    MON_OK = 0,
    MON_NOT_FINITE,       /* NaN or infinity in the state, or no state to look at */
    MON_JOINT_LIMIT,      /* a joint is inside WFS_SAFE_JOINT_MARGIN_RAD of its hard limit */
    MON_JOINT_SPEED,      /* a joint is faster than WFS_SAFE_VEL_LIMIT_FRAC of its rating */
    MON_WORKSPACE         /* the tool point left the allowed box */
} mon_verdict_e;

typedef struct {
    mon_verdict_e verdict;
    int joint;            /* offending joint (or axis, for MON_WORKSPACE), or -1 */
} mon_result_t;

/* Joint position and speed of one state record. First violation wins, in the order above: a
 * non-finite value anywhere beats a limit, a limit beats a speed. A value exactly on a bound
 * passes. */
mon_result_t monitor_check_state(const wfs_arm_state_t *s);

/* Tool point p (metres, base frame) against WFS_SAFE_WORKSPACE_MIN/MAX. A point exactly on the
 * box passes. */
mon_result_t monitor_check_workspace(const double p[3]);

#endif /* WFS_SAFETY_MONITOR_H */
