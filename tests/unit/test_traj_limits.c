// SOURCES: qnx/plan/traj.c
/* Property test (technical-doc 5.14 guard): random waypoint sets, fixed seed. At every 1 kHz
 * sample the speed, acceleration and finite-difference jerk stay inside the limits, q stays
 * inside the joint limits, and every waypoint is hit exactly at rest.
 *
 * Tolerances, all tiny and all for rounding only: limits are compared with 1e-9 slack;
 * the position-versus-velocity consistency check allows 1e-4 rad/s, about 10 times the
 * trapezoid-rule error (h^2 / 12 * max jerk = 8e-6 rad/s at the jerk limit). */
#include <stdint.h>
#include <stdlib.h>

#include "ut.h"
#include "../../qnx/plan/traj.h"

#define SLACK 1e-9
#define MAX_WP 8
#define CAP 40000

static uint64_t rng_state = 0x243F6A8885A308D3ull;
static double rnd(double lo, double hi) {
    rng_state ^= rng_state >> 12; rng_state ^= rng_state << 25; rng_state ^= rng_state >> 27;
    uint64_t x = rng_state * 0x2545F4914F6CDD1Dull;
    return lo + (hi - lo) * ((double)(x >> 11) / 9007199254740992.0);
}

static wfs_traj_sample_t g_out[CAP];

/* Steps of up to 0.8 rad per joint, clamped inside the limits, so even the slowest factor fits
 * the buffer. A fifth of the joints stand still at each waypoint. */
static void random_waypoints(wfs_traj_wp_t *wp, int n) {
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            double lo = WFS_ARM_Q_MIN[j] + 0.02 * (WFS_ARM_Q_MAX[j] - WFS_ARM_Q_MIN[j]);
            double hi = WFS_ARM_Q_MAX[j] - 0.02 * (WFS_ARM_Q_MAX[j] - WFS_ARM_Q_MIN[j]);
            double q = i == 0 ? rnd(lo, hi) : wp[i - 1].q[j] + rnd(-0.8, 0.8);
            q = q < lo ? lo : (q > hi ? hi : q);
            wp[i].q[j] = (i > 0 && rnd(0, 1) < 0.2) ? wp[i - 1].q[j] : q;
        }
        wp[i].grip_m = rnd(0, 1) < 0.3 ? WFS_ARM_GRIP_MAX_M : WFS_ARM_GRIP_MIN_M;
    }
}

/* Returns the number of checks that failed in this run. */
static int check_one(const wfs_traj_wp_t *wp, int n_wp, double speed_frac) {
    int bad = 0;
    int n = traj_build(wp, n_wp, speed_frac, g_out, CAP);
    if (n < 1) {
        return 1;
    }
    const double dt = WFS_CTRL_PERIOD_US * 1e-6;
    for (int k = 0; k < n; k++) {
        const wfs_traj_sample_t *s = &g_out[k];
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            double v_lim = speed_frac * WFS_TRAJ_SPEED_FRAC * WFS_ARM_QD_MAX[j];
            double a_lim = speed_frac * WFS_TRAJ_ACC_FRAC * WFS_ARM_QDD_MAX[j];
            if (fabs(s->qd[j]) > v_lim + SLACK) bad++;
            if (fabs(s->qdd[j]) > a_lim + SLACK) bad++;
            if (s->q[j] < WFS_ARM_Q_MIN[j] || s->q[j] > WFS_ARM_Q_MAX[j]) bad++;
            if (k + 1 < n) {
                const wfs_traj_sample_t *t = &g_out[k + 1];
                double jerk = (t->qdd[j] - s->qdd[j]) / dt;
                double fd_speed = (t->q[j] - s->q[j]) / dt;
                double mean_qd = 0.5 * (s->qd[j] + t->qd[j]);
                if (fabs(jerk) > WFS_ARM_QDDD_MAX[j] + SLACK) bad++;
                if (fabs(fd_speed) > v_lim + SLACK) bad++;
                if (fabs(fd_speed - mean_qd) > 1e-4) bad++;
            }
        }
    }
    /* Every waypoint is hit exactly, at rest, at the tick the segment lengths predict. */
    long long tick = 0;
    for (int i = 0; i < n_wp; i++) {
        if (i > 0) {
            tick += traj_segment_ticks(&wp[i - 1], &wp[i], speed_frac);
        }
        if (tick >= n) {
            return bad + 1;
        }
        const wfs_traj_sample_t *s = &g_out[tick];
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            if (s->q[j] != wp[i].q[j] || s->qd[j] != 0.0 || s->qdd[j] != 0.0) bad++;
        }
    }
    if (tick != n - 1) bad++;
    return bad;
}

static void test_random_paths(void) {
    static const double fracs[] = {1.0, 0.5, WFS_FRAGILE_SPEED_FRAC};
    int bad = 0, paths = 0;
    for (int run = 0; run < 60; run++) {
        wfs_traj_wp_t wp[MAX_WP];
        int n_wp = 2 + run % (MAX_WP - 1);
        random_waypoints(wp, n_wp);
        bad += check_one(wp, n_wp, fracs[run % 3]);
        paths++;
    }
    CHECK_EQ_INT(paths, 60);
    CHECK_EQ_INT(bad, 0);
}

/* The longest case the planner can ask for: a full-range swing of every joint at the
 * slowest factor must either fit the 20 s buffer or be refused cleanly. */
static void test_extremes(void) {
    wfs_traj_wp_t wp[2];
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        wp[0].q[j] = WFS_ARM_Q_MIN[j];
        wp[1].q[j] = WFS_ARM_Q_MAX[j];
    }
    wp[0].grip_m = wp[1].grip_m = WFS_ARM_GRIP_MAX_M;
    CHECK_EQ_INT(check_one(wp, 2, 1.0), 0);
    CHECK_EQ_INT(check_one(wp, 2, WFS_FRAGILE_SPEED_FRAC), 0);
    /* tiny moves: a single joint, 1e-9 rad. Still hits its endpoint exactly. */
    wp[1] = wp[0];
    wp[1].q[3] += 1e-9;
    CHECK_EQ_INT(check_one(wp, 2, 1.0), 0);
}

int main(void) {
    test_random_paths();
    test_extremes();
    return UT_DONE();
}
