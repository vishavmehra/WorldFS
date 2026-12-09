/* qnx/armdrv/limits.h -- command validation for /dev/arm0 (pure).
 *
 * PROTECTED (constraints.md section 1). The driver is the last line before the motors: it
 * rejects any out-of-limit command whoever sent it (invariant I-5). No QNX header, no OS call,
 * no allocation: it builds and is tested on the host.
 */
#ifndef WFS_ARMDRV_LIMITS_H
#define WFS_ARMDRV_LIMITS_H

#include <stdint.h>

#include "config.h"
#include "ipc.h"

/* WFS_ARMDRV_TICK_GAP_MAX (config.h section 3) is the largest gap in ticks between two commands
 * that still counts as "the same stream". Past it the next command is compared with the
 * measured state, not with the stale previous one.
 *
 * Consequence for position mode: after a gap of more than this many ticks, a command must be
 * within QD_MAX * dt of the MEASURED q, so resuming position mode after a stall needs a re-plan
 * from the measured state. That is intended: a stall is a fault, and the arm may have moved.
 * (A change of mode counts as a gap too: torque and position commands are not comparable.) */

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
 * Otherwise the rejection is counted and the baseline stays.
 *
 * WHAT THE GLUE MUST DO WITH A NOT_FINITE STATE. The result cannot tell a bad command from a bad
 * state; the glue knows which it passed. When it is the STATE that is not finite (the plant or
 * the encoder gave a NaN or an infinity), the driver must NEVER build a hold command from it
 * (armdrv_limits_hold_cmd refuses it too, but the glue should not get that far). It sends no
 * command at all and raises a fault to wfs-safety, which owns the stop. This pure code cannot
 * do that; it only refuses to trust the state. */
armdrv_lim_e armdrv_limits_check(armdrv_limits_t *l, const wfs_arm_cmd_t *cmd,
                                 const wfs_arm_state_t *state);

/* errno for a rejection: EINVAL for a malformed message, ERANGE for a limit (technical-doc
 * 6.2). 0 for ARMDRV_LIM_OK. */
int armdrv_limits_errno(armdrv_lim_e reason);

/* Record cmd as the baseline: the driver calls this when it SENDS a command of its own (the
 * hold command above), which armdrv_limits_check never saw. The next command is then compared
 * with what the motors really got. A change of mode against this baseline falls back to the
 * measured state, like any other mode change. Counts nothing and does not touch the last
 * rejection. A cmd with a NaN or an infinity is not recorded: it clears the baseline instead
 * (a NaN baseline would let every later step pass the speed and rate checks). */
void armdrv_limits_note_sent(armdrv_limits_t *l, const wfs_arm_cmd_t *cmd);

/* A command that holds the arm where state says it is: position mode, joints clamped into
 * their limits, gripper kept at its opening with the full closing force. Built by the driver
 * itself when it brakes, so it skips the speed and rate checks of armdrv_limits_check.
 * Returns 0, or -1 when a joint angle or the gripper opening in state is NaN or infinite. Then
 * *out is all zero (header and mode 0, so armdrv_limits_check refuses it as BAD_MSG) and the
 * caller must send nothing and raise a fault to wfs-safety, as for a NOT_FINITE state above. */
int armdrv_limits_hold_cmd(const wfs_arm_state_t *state, wfs_arm_cmd_t *out);

/* WFS_ARM_F_REJECTED while the most recent command was rejected, else 0. */
uint32_t armdrv_limits_state_flags(const armdrv_limits_t *l);

#endif /* WFS_ARMDRV_LIMITS_H */
