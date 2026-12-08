/* qnx/plan/kin.h -- forward kinematics and Jacobian of the 7-joint arm (pure).
 *
 * Frozen interface from Phase 0 (2026-12-08). Lane L1 implements kin.c from parameters that
 * tests/gen_kin.py generates from the arm model; it may add functions, never change these.
 * Every pose is in the bench frame: origin at the arm's base, X forward, Y left, Z up
 * (glossary 12c). Joint angles in rad.
 */
#ifndef WFS_KIN_H
#define WFS_KIN_H

#include "shm.h"

/* frames[0] = base; frames[i] = link i after joint i turns (i = 1..7), the same body frames
 * as the arm model; frames[WFS_ARM_NJOINTS + 1] = tool point. */
#define WFS_KIN_NFRAMES (WFS_ARM_NJOINTS + 2)

/* Pose of every frame for joint angles q. */
void kin_compute_frames(const double q[WFS_ARM_NJOINTS], wfs_pose_t frames[WFS_KIN_NFRAMES]);

/* Pose of the tool point: midway between the fingertips, z axis pointing out of the gripper
 * along the approach direction. */
void kin_compute_tool(const double q[WFS_ARM_NJOINTS], wfs_pose_t *tool);

/* Geometric Jacobian of the tool point in the bench frame: rows 0-2 linear velocity (m/s per
 * rad/s), rows 3-5 angular velocity (rad/s per rad/s). */
void kin_compute_jacobian(const double q[WFS_ARM_NJOINTS], double J[6][WFS_ARM_NJOINTS]);

/* Torque each joint must supply to hold the arm still under gravity, N*m, with an optional
 * point payload in the gripper. This is the one implementation of the gravity term: the
 * controller's feed-forward and the referee's payload check both call it, so they cannot drift
 * apart.
 *
 * Sign convention: MuJoCo's qfrc_bias at zero joint velocity, that is dU/dq of the potential
 * energy U = sum(m * g * height). Positive tau[i] means joint i must push in its positive
 * direction (the turn about WFS_ARM_JOINT_AXIS[i]) to keep the arm from falling. With zero
 * acceleration, tau is also the torque the actuator reports at standstill.
 *
 * Masses and centres of mass of the seven links and of the hand with both fingers come from
 * arm_model.gen.h; gravity from the model too (WFS_ARM_GRAVITY). The gripper opening does not
 * matter: the fingers move in equal and opposite amounts.
 *
 * payload_kg is a point mass held at payload_com_tool, metres in the tool frame (origin midway
 * between the fingertips, z out of the gripper). payload_com_tool NULL means the tool point
 * itself. payload_kg 0 gives the bare arm. Units: kg, m, rad. Pure: no allocation, no OS call,
 * no globals, fixed work (about 8 pose products), so safe in the 1 kHz loop. */
void kin_compute_gravity(const double q[WFS_ARM_NJOINTS], double payload_kg,
                         const double payload_com_tool[3], double tau[WFS_ARM_NJOINTS]);

#endif /* WFS_KIN_H */
