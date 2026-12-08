/* qnx/plan/ik.h -- inverse kinematics of the 7-joint arm (pure).
 *
 * Frozen interface from Phase 0 (2026-12-08). Lane L1 implements ik.c; it may add functions,
 * never change this one. Poses are tool-point poses in the bench frame (kin.h).
 */
#ifndef WFS_IK_H
#define WFS_IK_H

#include "shm.h"

/* Tunables the solver needs that config.h does not have yet. All three are CONFIG-REQUESTs: they
 * move to config.h (planner section) when Opus merges; the names stay.
 *
 * Most attempts per call: one from the seed, then one from mid-range, then fixed
 * pseudo-random configurations inside the joint limits. */
#define WFS_IK_RESTARTS      64    /* CONFIG-REQUEST: move to config.h (was 32) */
/* Largest change of any one joint in one iteration. The whole step is scaled down to fit, so
 * its direction is kept. */
#define WFS_IK_STEP_MAX_RAD  0.3   /* CONFIG-REQUEST: move to config.h */
/* Smallest damping used anywhere. It is the floor of the task damping (which falls with the
 * error, from WFS_IK_LAMBDA far away to this near the target) and the damping of the projector
 * (I - J+ J) that keeps the pull toward mid-range out of the way of the task. It is much
 * smaller than WFS_IK_LAMBDA on purpose: with the full damping the projector leaks a part of
 * the pull into the tool motion and the solver settles millimetres short of the target. */
#define WFS_IK_DAMP_MIN      0.001 /* CONFIG-REQUEST: move to config.h */
/* Step acceptance (BUG-001). A trial step that does not shrink the error is thrown away and the
 * extra damping mu is multiplied by WFS_IK_MU_UP; a kept step multiplies it by WFS_IK_MU_DOWN
 * (mu never goes below 1). Above WFS_IK_MU_MAX the attempt gives up: it is at a local minimum. */
#define WFS_IK_MU_UP         4.0     /* CONFIG-REQUEST: move to config.h */
#define WFS_IK_MU_DOWN       0.5     /* CONFIG-REQUEST: move to config.h */
#define WFS_IK_MU_MAX        1.0e4   /* CONFIG-REQUEST: move to config.h */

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
