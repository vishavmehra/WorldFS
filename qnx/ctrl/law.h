/* qnx/ctrl/law.h -- the control law of wfs-ctrl (pure, PROTECTED).
 *
 * Position mode: command the trajectory sample's joint angles; the plant's own servos close
 * the loop. Torque mode: tau = Kp (q_des - q) + Kd (qd_des - qd) + g(q) (technical-doc 5.15),
 * clamped to the torque limits and slewed so that wfs-armdrv does not reject the step.
 * g(q) is kin_compute_gravity() with the payload the gripper holds: the same function the
 * referee's payload check uses, so the two cannot drift apart.
 *
 * No QNX header, no OS call, no allocation, no lock, no clock: time comes in as the tick
 * argument. It runs in the 1 kHz loop and on the host.
 */
#ifndef WFS_CTRL_LAW_H
#define WFS_CTRL_LAW_H

#include <stdint.h>

#include "config.h"
#include "ipc.h"
#include "shm.h"

/* Torque commands change by at most WFS_CTRL_SLEW_MARGIN (config.h section 1) of what the
 * driver allows per tick, so that a command at the edge is not rejected by rounding. */

/* What the gripper holds: a point mass, kg, at com_tool, m, in the tool frame (kin.h). The loop
 * passes it while the move's gripper contact is set (exec_t.held) and NULL otherwise. */
typedef struct {
    double mass_kg;
    double com_tool[3];
} law_payload_t;

/* The mode of a command that must not be sent (law_compute returned 2). WFS_ARM_MODE_TORQUE is
 * 0 in ipc.h, so a zeroed command is NOT unsendable by its mode: this value is no
 * WFS_ARM_MODE_*, and the all-zero header fails wfs_hdr_ok too. Either way wfs-armdrv refuses
 * it as ARMDRV_LIM_BAD_MSG. */
#define LAW_MODE_NONE 0xFFFFFFFFu

/* True when every entry the law reads is a finite number: the joint angles, speeds and gripper
 * opening of the state, or of a trajectory sample. */
int law_state_finite(const wfs_arm_state_t *s);
int law_sample_finite(const wfs_traj_sample_t *t);

/* The command for this tick. mode is WFS_ARM_MODE_*; prev is the command sent on the previous
 * tick (NULL on the first); held is the payload in the gripper or NULL; grip_force_n is the
 * closing force the caller wants, WFS_ARM_GRIP_FORCE_N or WFS_ARM_GRIP_FORCE_FRAGILE_N for a
 * fragile object (the trajectory carries no force). Above WFS_ARM_GRIP_FORCE_N the law clamps
 * it down to that. A negative force or a NaN is a caller bug and is bad input (see 1 and 2): a
 * force of 0 would make the gripper let go of what it holds. tick is stored in the command.
 *
 * Returns
 *   0  a normal command in out.
 *   1  HOLD. The state, the sample, the payload or the grip force holds a NaN, an infinity, or
 *      the mass or the grip force is negative (or a finite input overflowed to a NaN). out
 *      repeats prev unchanged apart from the tick: the driver already accepted prev, so it is
 *      finite, inside the limits and a zero step.
 *   2  NO SAFE COMMAND. Same bad input, but there is no prev to repeat (the first tick, a
 *      restart of wfs-ctrl, or a prev that is itself not finite or has no valid mode). Any
 *      command built from nothing would be a lie: a zero pose drives the arm there, an open
 *      gripper drops what it holds. out is all zero (header included) with mode
 *      LAW_MODE_NONE, which wfs-armdrv refuses as ARMDRV_LIM_BAD_MSG on two counts. THE LOOP
 *      SENDS NOTHING THIS TICK and raises a fault to wfs-safety, which owns the stop. A result
 *      of 2 is never stored as the next prev.
 * Whatever the input, out is finite. */
int law_compute(const wfs_arm_state_t *s, const wfs_traj_sample_t *t, uint32_t mode,
                uint32_t tick, const wfs_arm_cmd_t *prev, const law_payload_t *held,
                double grip_force_n, wfs_arm_cmd_t *out);

/* Sample k of a slot; past the end it holds the last sample. A slot with no samples, or with a
 * corrupt sample count, gives NULL. */
const wfs_traj_sample_t *law_traj_sample(const wfs_traj_slot_t *slot, uint32_t k);

#endif /* WFS_CTRL_LAW_H */
