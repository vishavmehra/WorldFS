/* qnx/plan/traj.h -- time parametrisation: quintic rest-to-rest segments sampled at 1 kHz
 * (technical-doc 5.14, decision D-50). Pure: no allocation, no OS calls.
 *
 * Each path segment moves every joint along s(tau) = 10 tau^3 - 15 tau^4 + 6 tau^5, tau = t / T.
 * It starts and ends at rest (qd = qdd = 0), so segments join without a step in velocity or
 * acceleration. A trapezoid was rejected: its jerk is unbounded at the corners and the
 * limit test includes jerk. For a joint that moves dq in time T the peaks are
 *     speed 15/8 |dq| / T,   acceleration 10/sqrt(3) |dq| / T^2,   jerk 60 |dq| / T^3.
 */
#ifndef WFS_TRAJ_H
#define WFS_TRAJ_H

#include "shm.h"

/* How long the arm stands still while the gripper opens or closes. A segment with no joint
 * motion but a different gripper opening lasts this long. Not measured on any gripper yet. */
#define WFS_TRAJ_GRIP_DWELL_MS  400   /* CONFIG-REQUEST: move to config.h */

typedef struct {
    double q[WFS_ARM_NJOINTS];   /* joint angles at the waypoint, rad                       */
    double grip_m;               /* gripper opening commanded during the segment that ENDS
                                  * here (for waypoint 0: the opening held at the start), m */
} wfs_traj_wp_t;

/* Control ticks (WFS_CTRL_PERIOD_US each) of the segment from -> to at speed_frac, the
 * referee's factor for fragile or loaded objects (1.0 = normal; must be in (0, 1]).
 * T is the smallest whole number of ticks such that every joint keeps
 *   peak speed        <= speed_frac * WFS_TRAJ_SPEED_FRAC * QD_MAX,
 *   peak acceleration <= speed_frac * WFS_TRAJ_ACC_FRAC   * QDD_MAX,
 *   peak jerk         <= QDDD_MAX.
 * A segment with no joint motion lasts WFS_TRAJ_GRIP_DWELL_MS if the gripper opening
 * differs, else 0 ticks. Returns -1 for a bad speed_frac or an absurdly long segment. */
int traj_segment_ticks(const wfs_traj_wp_t *from, const wfs_traj_wp_t *to, double speed_frac);

/* Samples the whole path through wp[0..n_wp-1] into out[0..capacity-1], one sample per tick.
 * Sample 0 is wp[0] at rest and the last sample is wp[n_wp-1] at rest, both exact; every
 * waypoint in between is also hit exactly, at rest. Returns the number of samples written
 * (duration = (count - 1) * WFS_CTRL_PERIOD_US), or -1, writing nothing, if the path does
 * not fit in `capacity` samples or the arguments are bad (n_wp < 1, speed_frac outside (0, 1]). */
int traj_build(const wfs_traj_wp_t *wp, int n_wp, double speed_frac,
               wfs_traj_sample_t *out, int capacity);

#endif /* WFS_TRAJ_H */
