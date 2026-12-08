/* qnx/plan/ik.h -- inverse kinematics of the 7-joint arm (pure).
 *
 * Frozen interface from Phase 0 (2026-12-08). Lane L1 implements ik.c; it may add functions,
 * never change this one. Poses are tool-point poses in the bench frame (kin.h).
 */
#ifndef WFS_IK_H
#define WFS_IK_H

#include "config.h"
#include "shm.h"

/* The solver tunables (WFS_IK_*) are in config.h section 7. */

typedef struct {
    int    iters;         /* iterations used, over all attempts      */
    int    attempts;      /* 1 + restarts from other seeds          */
    double pos_err_m;     /* final tool position error              */
    double rot_err_rad;   /* final tool orientation error           */
} wfs_ik_result_t;

/* Damped least squares with joint limits and a null-space pull toward mid-range.
 * Returns 0 when the tool pose is within WFS_IK_POS_TOL_M and WFS_IK_ROT_TOL_RAD of target,
 * else -1, and q_out then holds the best attempt. q_out always lies inside the joint limits.
 * res may be NULL. No allocation; deterministic for the same inputs. */
int ik_solve_pose(const wfs_pose_t *target, const double q_seed[WFS_ARM_NJOINTS],
                  double q_out[WFS_ARM_NJOINTS], wfs_ik_result_t *res);

#endif /* WFS_IK_H */
