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

#include "config.h"
#include "shm.h"

/* A segment with no joint motion but a different gripper opening lasts WFS_TRAJ_GRIP_DWELL_MS
 * (config.h section 7). */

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

/* ---- Via-point blending ------------------------------------------------------------------
 * traj_build stops at every waypoint, which makes a long RRT path slow. traj_build_blended lets
 * the waypoints flagged in `via` be passed at speed. Each segment is then a quintic Hermite
 * curve per joint, from (q0, v0, acceleration 0) to (q1, v1, acceleration 0), so position,
 * velocity and acceleration are continuous at a via point (with v0 = v1 = 0 it is traj_build's
 * quintic, sample for sample). The via velocity of a joint is the mean of its speeds on the two
 * sides, where each side is timed as if its slowest joint ran at WFS_TRAJ_BLEND_SPEED_FRAC of
 * its speed limit; a joint that turns round or stands still on either side stops there.
 *
 * A segment's length is the shortest whole number of ticks, at most its rest-to-rest length,
 * for which EVERY 1 kHz sample keeps what traj_build keeps: speed, acceleration, joint range,
 * and between two samples the finite-difference jerk and speed. When a callback is given, the
 * curve must also be free at samples at most WFS_PATH_CHECK_RAD apart in any joint (the
 * spacing of path_check_segment); the end waypoints are not asked about. A segment that fails
 * either test has the via velocities at its ends scaled down (WFS_TRAJ_VIA_VEL_SCALE), and
 * dropped to zero once they are WFS_TRAJ_VIA_ZERO_FRAC of the speed limit; the segment before
 * it is then fitted again. With both ends at rest a segment is rest to rest, so the result is
 * never longer than traj_build's.
 *
 * Not blended, whatever `via` says: the first and last waypoint, and a waypoint whose
 * neighbours' gripper openings differ from its own (a gripper dwell). A segment whose
 * rest-to-rest length alone exceeds `capacity` is refused. */
#define WFS_TRAJ_BLEND_SPEED_FRAC  0.8   /* CONFIG-REQUEST: move to config.h; a heuristic */

/* When a segment fails, the via velocities at its ends are multiplied by this; and one that is
 * at most this fraction of the speed limit is dropped to zero instead. Heuristics. */
#define WFS_TRAJ_VIA_VEL_SCALE     0.5   /* CONFIG-REQUEST: move to config.h */
#define WFS_TRAJ_VIA_ZERO_FRAC     0.1   /* CONFIG-REQUEST: move to config.h */

/* Is joint configuration q, a sample of segment seg (waypoint seg -> seg + 1), free? */
typedef int (*wfs_traj_free_fn_t)(int seg, const double q[WFS_ARM_NJOINTS], void *ctx);

typedef struct {
    const unsigned char *via;      /* n_wp flags, or NULL: nothing is blended                  */
    wfs_traj_free_fn_t   is_free;  /* checks the curves between the waypoints, or NULL         */
    void                *free_ctx;
    double             (*vel)[WFS_ARM_NJOINTS];  /* work, and the result: velocity at each
                                                  * waypoint, rad/s; NULL when via is NULL     */
    int                 *ticks;    /* work, and the result: n_wp - 1 segment lengths in ticks  */
} wfs_traj_blend_t;

/* As traj_build, with the via points of bl. On success bl->ticks[k] is the length of segment k,
 * so the waypoint k is sample sum(ticks[0..k-1]). Returns the number of samples or -1. */
int traj_build_blended(const wfs_traj_wp_t *wp, int n_wp, double speed_frac,
                       const wfs_traj_blend_t *bl, wfs_traj_sample_t *out, int capacity);

#endif /* WFS_TRAJ_H */
