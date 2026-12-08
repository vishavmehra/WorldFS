/* qnx/common/prio.h -- process priorities.
 *
 * PROTECTED (docs/constraints.md section 1): changing a priority needs Opus review and the
 * user's yes. The order is a safety property, not a tuning knob.
 */
#ifndef WFS_PRIO_H
#define WFS_PRIO_H

// VERIFY IN QNX 8.0: the highest priority available to a non-root process
// with the abilities we grant in the security policy.
#define WFS_PRIO_SAFETY   62
#define WFS_PRIO_ARMDRV   60
#define WFS_PRIO_CTRL     58
#define WFS_PRIO_TREE     30   /* threads inherit the caller's priority */
#define WFS_PRIO_REFEREE  28
#define WFS_PRIO_PLAN     25
#define WFS_PRIO_SCENE    20
#define WFS_PRIO_EYES     12
#define WFS_PRIO_ASK       8

#endif /* WFS_PRIO_H */
