/* qnx/plan/path.h -- collision check along a straight joint-space segment (pure).
 *
 * Collision checking itself is the caller's: a callback says whether one joint configuration
 * is free, so this file and rrt.c build and test on the host with a toy world and need no
 * kinematics. The real callback (kin + collide) lives in segments.c.
 */
#ifndef WFS_PATH_H
#define WFS_PATH_H

#include "shm.h"

/* Nonzero when joint configuration q is collision free (and inside whatever else the caller
 * requires), zero when it is not. ctx is the caller's. */
typedef int (*wfs_is_free_fn_t)(const double q[WFS_ARM_NJOINTS], void *ctx);

/* How many equal steps path_check_segment cuts the line q0 to q1 into: the widest joint
 * difference over WFS_PATH_CHECK_RAD, rounded up (0 when q0 == q1), or -1 when a joint
 * difference is not finite, so that a NaN never reads as free. */
int path_steps(const double q0[WFS_ARM_NJOINTS], const double q1[WFS_ARM_NJOINTS]);

/* Sample k of the line q0 to q1 cut into n equal steps (0 < k <= n; k == n gives q1 exactly). */
void path_sample(const double q0[WFS_ARM_NJOINTS], const double q1[WFS_ARM_NJOINTS], int k, int n,
                 double q[WFS_ARM_NJOINTS]);

/* path_check_segment with the number of steps the caller's: checks samples 1..n, q1 last and
 * exact, q0 not. Returns 1 when every sample is free (also when n is 0), else 0 at the first
 * blocked one. */
int path_check_steps(const double q0[WFS_ARM_NJOINTS], const double q1[WFS_ARM_NJOINTS], int n,
                     wfs_is_free_fn_t is_free, void *ctx);

/* Checks the straight joint-space line from q0 to q1 at samples spaced so that no joint moves
 * more than WFS_PATH_CHECK_RAD between two consecutive samples (q0 counts as the sample
 * before the first). q0 itself is NOT checked: it is the configuration the caller already
 * holds. The samples checked are q1 and everything between, q1 last and exact.
 * Returns 1 when every sample is free, 0 at the first blocked sample. Also returns 0 if a
 * joint difference is not finite, so a NaN never reads as free. An obstacle thinner than
 * the sample spacing can be missed: that is the stated cost of WFS_PATH_CHECK_RAD. */
int path_check_segment(const double q0[WFS_ARM_NJOINTS], const double q1[WFS_ARM_NJOINTS],
                       wfs_is_free_fn_t is_free, void *ctx);

#endif /* WFS_PATH_H */
