/* qnx/armdrv/limits.h -- command validation for /dev/arm0 (pure).
 *
 * PROTECTED (constraints.md section 1). The driver is the last line before the motors: it
 * rejects any out-of-limit command whoever sent it (invariant I-5). No QNX header, no OS call,
 * no allocation: it builds and is tested on the host.
 */
#ifndef WFS_ARMDRV_LIMITS_H
#define WFS_ARMDRV_LIMITS_H

#include <stdint.h>

#include "ipc.h"

/* Largest gap in ticks between two commands that still counts as "the same stream". Past it
 * the next command is compared with the measured state, not with the stale previous one. */
#define WFS_ARMDRV_TICK_GAP_MAX 10   /* CONFIG-REQUEST: move to config.h */

typedef enum {
    ARMDRV_LIM_OK = 0,
    ARMDRV_LIM_BAD_MSG,       /* wrong type, version or mode          */
    ARMDRV_LIM_NOT_FINITE,    /* NaN or infinity in any field          */
    ARMDRV_LIM_POSITION,      /* joint position outside its limits     */
    ARMDRV_LIM_VELOCITY,      /* implied or measured speed too high    */
    ARMDRV_LIM_TORQUE,        /* torque outside its limits             */
    ARMDRV_LIM_RATE,          /* change per tick too large             */
    ARMDRV_LIM_GRIPPER        /* gripper opening or force outside      */
} armdrv_lim_e;

typedef struct {
    wfs_arm_cmd_t last;       /* last accepted command                 */
    int      have_last;
    uint32_t rejected;        /* commands rejected since init          */
    int      last_was_rejected;
    armdrv_lim_e last_reason; /* why the most recent rejection happened */
} armdrv_limits_t;

void armdrv_limits_init(armdrv_limits_t *l);

/* Validate cmd against the limits; state is the latest measured state (may be NULL, then the
 * checks that need it are skipped; a state with a NaN or an infinity is refused as
 * ARMDRV_LIM_NOT_FINITE, never trusted). On ARMDRV_LIM_OK the command becomes the new baseline.
 * Otherwise the rejection is counted and the baseline stays. */
armdrv_lim_e armdrv_limits_check(armdrv_limits_t *l, const wfs_arm_cmd_t *cmd,
                                 const wfs_arm_state_t *state);

/* errno for a rejection: EINVAL for a malformed message, ERANGE for a limit (technical-doc
 * 6.2). 0 for ARMDRV_LIM_OK. */
int armdrv_limits_errno(armdrv_lim_e reason);

/* A command that holds the arm where state says it is: position mode, joints clamped into
 * their limits, gripper kept at its opening with the full closing force. Built by the driver
 * itself when it brakes, so it skips the speed and rate checks of armdrv_limits_check.
 * PRECONDITION: state holds finite numbers (a NaN passes through the clamp unchanged). The
 * caller sends no hold when it does not. */
void armdrv_limits_hold_cmd(const wfs_arm_state_t *state, wfs_arm_cmd_t *out);

/* WFS_ARM_F_REJECTED while the most recent command was rejected, else 0. */
uint32_t armdrv_limits_state_flags(const armdrv_limits_t *l);

#endif /* WFS_ARMDRV_LIMITS_H */
