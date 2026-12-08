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

#endif /* WFS_KIN_H */
