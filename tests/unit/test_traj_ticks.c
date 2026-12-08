// SOURCES: qnx/plan/traj.c
/* Segment durations against hand-computed cases, the capacity rule, and the dwell rule.
 * One joint moves dq rad from rest to rest. With joint 0 limits QD_MAX = 2.175 rad/s,
 * QDD_MAX = 10 rad/s^2, QDDD_MAX = 100 rad/s^3 and the config fractions 0.6 and 0.5:
 *   t_speed = 1.875 dq / (0.6 * 2.175)             (0.6 and 2.175 from config.h)
 *   t_acc   = sqrt(5.7735 dq / (0.5 * 10))
 *   t_jerk  = cbrt(60 dq / 100)
 * and the segment takes the largest, rounded up to whole milliseconds. */
#include "ut.h"
#include "../../qnx/plan/traj.h"

static wfs_traj_wp_t wp_at(double q0, double grip) {
    wfs_traj_wp_t w = {{0}, grip};
    w.q[0] = q0;
    return w;
}

static void test_ticks(void) {
    wfs_traj_wp_t a = wp_at(0.0, 0.05);
    /* dq = 1.0: speed-limited. 1.875 / 1.305 = 1.43678 s -> 1437 ticks. (acc 1.0745, jerk .8434) */
    wfs_traj_wp_t b = wp_at(1.0, 0.05);
    CHECK_EQ_INT(traj_segment_ticks(&a, &b, 1.0), 1437);
    /* the same move at half speed: speed 2.87356 s, acc 1.0745 / sqrt(0.5) = 1.5195 s ->
     * speed-limited: 2874 ticks (ceil of 2873.56) */
    CHECK_EQ_INT(traj_segment_ticks(&a, &b, 0.5), 2874);
    /* dq = 0.5: acceleration-limited. sqrt(5.7735 * 0.5 / 5) = 0.759835 s -> 760 ticks.
     * (speed 0.71839 s, jerk cbrt(0.3) = 0.66943 s) */
    wfs_traj_wp_t c = wp_at(0.5, 0.05);
    CHECK_EQ_INT(traj_segment_ticks(&a, &c, 1.0), 760);
    /* dq = 0.1: jerk-limited. cbrt(0.06) = 0.391487 s -> 392 ticks.
     * (speed 0.14368 s, acc sqrt(0.11547) = 0.33981 s) */
    wfs_traj_wp_t d = wp_at(0.1, 0.05);
    CHECK_EQ_INT(traj_segment_ticks(&a, &d, 1.0), 392);
    /* direction does not matter */
    CHECK_EQ_INT(traj_segment_ticks(&d, &a, 1.0), 392);
    /* the slowest joint decides: joint 0 and joint 4 (QD_MAX 2.61) both move 1 rad */
    wfs_traj_wp_t e = wp_at(1.0, 0.05);
    e.q[4] = 1.0;
    CHECK_EQ_INT(traj_segment_ticks(&a, &e, 1.0), 1437);
    /* joint 4 alone: 1.875 / (0.6 * 2.61) = 1.19732 s -> 1198 ticks */
    wfs_traj_wp_t f = wp_at(0.0, 0.05);
    f.q[4] = 1.0;
    CHECK_EQ_INT(traj_segment_ticks(&a, &f, 1.0), 1198);
}

static void test_dwell_and_empty(void) {
    wfs_traj_wp_t open = wp_at(0.3, 0.08), closed = wp_at(0.3, 0.02);
    CHECK_EQ_INT(traj_segment_ticks(&open, &closed, 1.0), 400);   /* gripper only: dwell */
    CHECK_EQ_INT(traj_segment_ticks(&open, &open, 1.0), 0);       /* nothing at all */
    wfs_traj_sample_t out[600];
    wfs_traj_wp_t path[3] = {open, closed, closed};
    CHECK_EQ_INT(traj_build(path, 3, 1.0, out, 600), 401);        /* 400 ticks + final sample */
    CHECK_NEAR(out[0].grip_m, 0.02, 0.0);                         /* the segment's own target */
    CHECK_NEAR(out[400].grip_m, 0.02, 0.0);
    CHECK_NEAR(out[200].q[0], 0.3, 0.0);
    CHECK_NEAR(out[200].qd[0], 0.0, 0.0);
}

static void test_capacity_and_args(void) {
    wfs_traj_wp_t a = wp_at(0.0, 0.05), b = wp_at(1.0, 0.05);
    wfs_traj_wp_t path[2] = {a, b};
    static wfs_traj_sample_t out[1500];
    CHECK_EQ_INT(traj_build(path, 2, 1.0, out, 1438), 1438);   /* 1437 ticks + 1: exact fit */
    CHECK_EQ_INT(traj_build(path, 2, 1.0, out, 1437), -1);     /* one short */
    CHECK_EQ_INT(traj_build(path, 2, 1.0, out, 0), -1);
    CHECK_EQ_INT(traj_build(path, 0, 1.0, out, 1500), -1);
    CHECK_EQ_INT(traj_build(path, 2, 0.0, out, 1500), -1);
    CHECK_EQ_INT(traj_build(path, 2, 1.5, out, 1500), -1);     /* above the limits */
    CHECK_EQ_INT(traj_build(path, 2, -1.0, out, 1500), -1);
    CHECK_EQ_INT(traj_segment_ticks(&a, &b, 1e-12), -1);       /* absurdly long */
    /* one waypoint: a single sample at rest */
    CHECK_EQ_INT(traj_build(path, 1, 1.0, out, 1), 1);
    CHECK_NEAR(out[0].q[0], 0.0, 0.0);
    /* the failed builds above wrote nothing: refill the marker and try a failing call */
    out[0].q[0] = 123.0;
    CHECK_EQ_INT(traj_build(path, 2, 1.0, out, 1437), -1);
    CHECK_NEAR(out[0].q[0], 123.0, 0.0);
}

/* The mid-point of a rest-to-rest quintic is exactly half way, at peak speed 15/8 dq / T. */
static void test_shape(void) {
    wfs_traj_wp_t path[2] = {wp_at(0.0, 0.05), wp_at(1.0, 0.05)};
    static wfs_traj_sample_t out[1500];
    int n = traj_build(path, 2, 1.0, out, 1500);
    CHECK_EQ_INT(n, 1438);
    CHECK_NEAR(out[0].q[0], 0.0, 0.0);
    CHECK_NEAR(out[1437].q[0], 1.0, 0.0);
    CHECK_NEAR(out[1437].qd[0], 0.0, 0.0);
    /* 1437 ticks is odd, so the true middle falls between samples 718 and 719 */
    CHECK_NEAR(0.5 * (out[718].q[0] + out[719].q[0]), 0.5, 1e-6);
    double T = 1.437;
    CHECK_NEAR(out[718].qd[0], 1.875 / T, 1e-4);
    double tau = 1.0 / 1437.0;                                       /* s'' = 60 tau - 180 tau^2 + 120 tau^3 */
    CHECK_NEAR(out[1].qdd[0], (60.0 * tau - 180.0 * tau * tau + 120.0 * tau * tau * tau) / (T * T),
               1e-9);
}

int main(void) {
    test_ticks();
    test_dwell_and_empty();
    test_capacity_and_args();
    test_shape();
    return UT_DONE();
}
