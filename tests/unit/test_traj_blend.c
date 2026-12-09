// SOURCES: qnx/plan/traj.c
/* Via-point blending (traj_build_blended). The same sampled-limit measures as test_traj_limits.c
 * (speed, acceleration, finite-difference jerk and speed, joint range, position-versus-velocity
 * consistency), now over random paths with random via points; plus: every waypoint is hit
 * exactly at the tick the segment lengths predict, with continuous velocity and zero
 * acceleration there; a via point is passed at speed on a straight path and at rest where the
 * path turns round or the gripper changes; a blocked curve falls back to the rest-to-rest
 * segment; and the collision callback sees the curve that is output, at most
 * WFS_PATH_CHECK_RAD apart. Tolerances are as in test_traj_limits.c: 1e-9 on the limits, 1e-4
 * rad/s on the position-versus-velocity check. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/traj.h"

#define SLACK 1e-9
#define NJ WFS_ARM_NJOINTS
#define MAX_WP 10
#define CAP 40000
#define LOG_MAX 4000

static uint64_t rng_state = 0x9E3779B97F4A7C15ull;
static double rnd(double lo, double hi) {
    rng_state ^= rng_state >> 12; rng_state ^= rng_state << 25; rng_state ^= rng_state >> 27;
    uint64_t x = rng_state * 0x2545F4914F6CDD1Dull;
    return lo + (hi - lo) * ((double)(x >> 11) / 9007199254740992.0);
}

static wfs_traj_sample_t g_out[CAP], g_ref[CAP];

typedef struct {
    unsigned char via[MAX_WP];
    double        vel[MAX_WP][NJ];
    int           ticks[MAX_WP];
} work_t;

static wfs_traj_blend_t blend_of(work_t *w, wfs_traj_free_fn_t fn, void *ctx) {
    wfs_traj_blend_t b = {.via = w->via, .is_free = fn, .free_ctx = ctx,
                          .vel = w->vel, .ticks = w->ticks};
    return b;
}

static void random_waypoints(wfs_traj_wp_t *wp, int n) {
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < NJ; j++) {
            double lo = WFS_ARM_Q_MIN[j] + 0.02 * (WFS_ARM_Q_MAX[j] - WFS_ARM_Q_MIN[j]);
            double hi = WFS_ARM_Q_MAX[j] - 0.02 * (WFS_ARM_Q_MAX[j] - WFS_ARM_Q_MIN[j]);
            double q = i == 0 ? rnd(lo, hi) : wp[i - 1].q[j] + rnd(-0.8, 0.8);
            q = q < lo ? lo : (q > hi ? hi : q);
            wp[i].q[j] = (i > 0 && rnd(0, 1) < 0.2) ? wp[i - 1].q[j] : q;
        }
        wp[i].grip_m = rnd(0, 1) < 0.3 ? WFS_ARM_GRIP_MAX_M : WFS_ARM_GRIP_MIN_M;
    }
}

/* Number of sampled-limit violations in out[0..n-1]: the measures of test_traj_limits.c. */
static int limit_violations(const wfs_traj_sample_t *o, int n, double speed_frac) {
    const double dt = WFS_CTRL_PERIOD_US * 1e-6;
    int bad = 0;
    for (int k = 0; k < n; k++) {
        const wfs_traj_sample_t *s = &o[k];
        for (int j = 0; j < NJ; j++) {
            double v_lim = speed_frac * WFS_TRAJ_SPEED_FRAC * WFS_ARM_QD_MAX[j];
            double a_lim = speed_frac * WFS_TRAJ_ACC_FRAC * WFS_ARM_QDD_MAX[j];
            if (fabs(s->qd[j]) > v_lim + SLACK) bad++;
            if (fabs(s->qdd[j]) > a_lim + SLACK) bad++;
            if (!(s->q[j] >= WFS_ARM_Q_MIN[j] && s->q[j] <= WFS_ARM_Q_MAX[j])) bad++;
            if (k + 1 < n) {
                const wfs_traj_sample_t *t = &o[k + 1];
                double jerk = (t->qdd[j] - s->qdd[j]) / dt;
                double fd_speed = (t->q[j] - s->q[j]) / dt;
                double mean_qd = 0.5 * (s->qd[j] + t->qd[j]);
                if (!(fabs(jerk) <= WFS_ARM_QDDD_MAX[j] + SLACK)) bad++;
                if (!(fabs(fd_speed) <= v_lim + SLACK)) bad++;
                if (!(fabs(fd_speed - mean_qd) <= 1e-4)) bad++;
            }
        }
    }
    return bad;
}

/* Every waypoint at the tick the lengths in w->ticks predict: q exact, qd the via velocity
 * (zero at the ends and wherever via is off), qdd zero, and the gripper of the segment that
 * ends there. Returns the number of misses. */
static int hit_misses(const wfs_traj_wp_t *wp, int n_wp, const work_t *w,
                      const wfs_traj_sample_t *o, int n) {
    int bad = 0;
    long long tick = 0;
    for (int i = 0; i < n_wp; i++) {
        if (i > 0) {
            tick += w->ticks[i - 1];
        }
        if (tick >= n) {
            return bad + 1;
        }
        for (int j = 0; j < NJ; j++) {
            if (o[tick].q[j] != wp[i].q[j]) bad++;
            if (o[tick].qd[j] != w->vel[i][j]) bad++;
            if (o[tick].qdd[j] != 0.0) bad++;
            if ((i == 0 || i == n_wp - 1 || !w->via[i]) && w->vel[i][j] != 0.0) bad++;
        }
        if (i > 0) {
            for (long long k = tick - w->ticks[i - 1]; k < tick; k++) {
                if (o[k].grip_m != wp[i].grip_m) bad++;
            }
        }
    }
    return bad + (tick != n - 1);
}

static int has_speed(const double *v) {
    for (int j = 0; j < NJ; j++) {
        if (v[j] != 0.0) {
            return 1;
        }
    }
    return 0;
}

static void test_random_paths(void) {
    static const double fracs[] = {1.0, 0.5, WFS_FRAGILE_SPEED_FRAC};
    int bad = 0, longer = 0, runs = 0, moving_vias = 0;
    long long total_b = 0, total_r = 0;
    for (int run = 0; run < 90; run++) {
        wfs_traj_wp_t wp[MAX_WP];
        work_t w;
        int n_wp = 3 + run % (MAX_WP - 2);
        double frac = fracs[run % 3];
        random_waypoints(wp, n_wp);
        for (int i = 0; i < n_wp; i++) {
            w.via[i] = i > 0 && i < n_wp - 1 && rnd(0, 1) < 0.8;
        }
        wfs_traj_blend_t bl = blend_of(&w, NULL, NULL);
        int n_b = traj_build_blended(wp, n_wp, frac, &bl, g_out, CAP);
        int n_r = traj_build(wp, n_wp, frac, g_ref, CAP);
        if (n_b < 1 || n_r < 1) {
            bad++;
            continue;
        }
        runs++;
        total_b += n_b;
        total_r += n_r;
        longer += n_b > n_r;
        bad += limit_violations(g_out, n_b, frac) + hit_misses(wp, n_wp, &w, g_out, n_b);
        for (int i = 1; i < n_wp - 1; i++) {
            moving_vias += has_speed(w.vel[i]);
        }
    }
    CHECK_EQ_INT(runs, 90);
    CHECK_EQ_INT(bad, 0);
    CHECK_EQ_INT(longer, 0);              /* never slower than stopping at every waypoint */
    CHECK(moving_vias > 100);             /* the blending did happen */
    CHECK(total_b < total_r);
    printf("blended: %lld samples over 90 random paths, rest-to-rest %lld (%.1f %%); "
           "%d via points passed at speed\n", total_b, total_r, 100.0 * total_b / total_r,
           moving_vias);
}

/* Four waypoints on one straight joint-space line, the two inside via points. */
static void line_waypoints(wfs_traj_wp_t *wp, int n, double step) {
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < NJ; j++) {
            double mid = 0.5 * (WFS_ARM_Q_MIN[j] + WFS_ARM_Q_MAX[j]);
            double dir = (j % 2) ? -1.0 : 1.0;
            wp[i].q[j] = mid + dir * step * (i - 0.5 * (n - 1)) * (1.0 + 0.1 * j);
        }
        wp[i].grip_m = WFS_ARM_GRIP_MAX_M;
    }
}

static void test_straight_line_is_blended(void) {
    wfs_traj_wp_t wp[4];
    static const double fracs[] = {1.0, WFS_FRAGILE_SPEED_FRAC};
    for (int f = 0; f < 2; f++) {
        work_t w;
        line_waypoints(wp, 4, 0.4);
        w.via[0] = w.via[3] = 0;
        w.via[1] = w.via[2] = 1;
        wfs_traj_blend_t bl = blend_of(&w, NULL, NULL);
        int n_b = traj_build_blended(wp, 4, fracs[f], &bl, g_out, CAP);
        int n_r = traj_build(wp, 4, fracs[f], g_ref, CAP);
        CHECK(n_b > 1 && n_r > 1);
        CHECK_EQ_INT(limit_violations(g_out, n_b, fracs[f]), 0);
        CHECK_EQ_INT(hit_misses(wp, 4, &w, g_out, n_b), 0);
        CHECK(has_speed(w.vel[1]) && has_speed(w.vel[2]));
        CHECK(n_b < 0.8 * n_r);
        /* collinear: the via velocity is along the line, joint by joint the same sign as the
         * step, and q stays on the line at every sample (the curves do not bow out) */
        double worst = 0.0;
        for (int k = 0; k < n_b; k++) {
            for (int j = 0; j < NJ; j++) {
                double d = wp[3].q[j] - wp[0].q[j];
                double s = (g_out[k].q[j] - wp[0].q[j]) / d;
                double ref = (g_out[k].q[0] - wp[0].q[0]) / (wp[3].q[0] - wp[0].q[0]);
                worst = fmax(worst, fabs(s - ref));
            }
        }
        CHECK(worst < 0.05);
        printf("straight line, speed fraction %.2f: %d samples blended, %d rest-to-rest\n",
               fracs[f], n_b, n_r);
    }
}

/* Where the path turns round or the gripper changes, a flagged via point is still a rest. */
static void test_via_rest_cases(void) {
    wfs_traj_wp_t wp[3];
    work_t w;
    line_waypoints(wp, 3, 0.4);
    wp[2] = wp[0];                          /* out and back: every joint turns round at 1 */
    w.via[0] = w.via[2] = 0;
    w.via[1] = 1;
    wfs_traj_blend_t bl = blend_of(&w, NULL, NULL);
    int n_b = traj_build_blended(wp, 3, 1.0, &bl, g_out, CAP);
    CHECK_EQ_INT(n_b, traj_build(wp, 3, 1.0, g_ref, CAP));
    CHECK(!has_speed(w.vel[1]));
    CHECK(memcmp(g_out, g_ref, (size_t)n_b * sizeof g_out[0]) == 0);

    line_waypoints(wp, 3, 0.4);
    wp[2].grip_m = WFS_ARM_GRIP_MIN_M;      /* the gripper closes during the second segment */
    w.via[1] = 1;
    n_b = traj_build_blended(wp, 3, 1.0, &bl, g_out, CAP);
    CHECK_EQ_INT(n_b, traj_build(wp, 3, 1.0, g_ref, CAP));
    CHECK(!has_speed(w.vel[1]));
    CHECK(memcmp(g_out, g_ref, (size_t)n_b * sizeof g_out[0]) == 0);

    /* a segment of 2 mrad after a long one: the arm must stop within it, so the velocity at the
     * via point is cut down until the limits hold; the limits and the hits are checked */
    line_waypoints(wp, 3, 0.4);
    for (int j = 0; j < NJ; j++) {
        wp[2].q[j] = wp[1].q[j] + (wp[1].q[j] - wp[0].q[j]) * 0.005;
    }
    n_b = traj_build_blended(wp, 3, 1.0, &bl, g_out, CAP);
    CHECK(n_b > 1);
    CHECK_EQ_INT(limit_violations(g_out, n_b, 1.0), 0);
    CHECK_EQ_INT(hit_misses(wp, 3, &w, g_out, n_b), 0);
    CHECK(n_b <= traj_build(wp, 3, 1.0, g_ref, CAP));
}

/* Joint 0 runs 0.4 rad, then 50 mm more, and stops 0.1 mm under its limit. Passed at half the
 * speed the heuristic asks for, the via point would send the curve 0.6 mm past the last
 * waypoint and out of the joint range, though speed, acceleration and jerk are all fine; so
 * that velocity must be cut. (Found with the range check taken out of blend_ok.) */
static void test_overshoot_stays_in_range(void) {
    wfs_traj_wp_t wp[3];
    work_t w;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < NJ; j++) {
            wp[i].q[j] = 0.5 * (WFS_ARM_Q_MIN[j] + WFS_ARM_Q_MAX[j]);
        }
        wp[i].grip_m = WFS_ARM_GRIP_MAX_M;
    }
    wp[2].q[0] = WFS_ARM_Q_MAX[0] - 1e-4;
    wp[1].q[0] = wp[2].q[0] - 0.05;
    wp[0].q[0] = wp[1].q[0] - 0.4;
    w.via[0] = w.via[2] = 0;
    w.via[1] = 1;
    wfs_traj_blend_t bl = blend_of(&w, NULL, NULL);
    int n_b = traj_build_blended(wp, 3, 1.0, &bl, g_out, CAP);
    CHECK(n_b > 1);
    CHECK_EQ_INT(limit_violations(g_out, n_b, 1.0), 0);
    CHECK_EQ_INT(hit_misses(wp, 3, &w, g_out, n_b), 0);
    CHECK(n_b <= traj_build(wp, 3, 1.0, g_ref, CAP));
    double top = 0.0;
    for (int k = 0; k < n_b; k++) {
        top = fmax(top, g_out[k].q[0]);
    }
    CHECK(top <= WFS_ARM_Q_MAX[0]);
    printf("overshoot case: highest q %.6f of limit %.6f, via speed %.4f rad/s\n",
           top, WFS_ARM_Q_MAX[0], w.vel[1][0]);
}

/* No via flags, or none set: the result is traj_build's, sample for sample. */
static void test_no_via_is_traj_build(void) {
    for (int run = 0; run < 12; run++) {
        wfs_traj_wp_t wp[MAX_WP];
        work_t w;
        int n_wp = 2 + run % 6;
        random_waypoints(wp, n_wp);
        int n_r = traj_build(wp, n_wp, 0.5, g_ref, CAP);
        wfs_traj_blend_t none = blend_of(&w, NULL, NULL);
        none.via = NULL;
        none.vel = NULL;
        CHECK_EQ_INT(traj_build_blended(wp, n_wp, 0.5, &none, g_out, CAP), n_r);
        CHECK(memcmp(g_out, g_ref, (size_t)n_r * sizeof g_out[0]) == 0);
        for (int i = 0; i < n_wp; i++) {
            w.via[i] = 0;
        }
        wfs_traj_blend_t off = blend_of(&w, NULL, NULL);
        CHECK_EQ_INT(traj_build_blended(wp, n_wp, 0.5, &off, g_out, CAP), n_r);
        CHECK(memcmp(g_out, g_ref, (size_t)n_r * sizeof g_out[0]) == 0);
    }
}

/* A callback that keeps q within `tol` (largest joint difference) of the straight line of the
 * segment it is asked about, and logs what it is asked. */
typedef struct {
    const wfs_traj_wp_t *wp;
    double               tol;
    int                  calls, bad_seg;
    int                  seg[LOG_MAX];
    double               q[LOG_MAX][NJ];
} tube_t;

static int tube_free(int seg, const double q[NJ], void *ctx) {
    tube_t *t = ctx;
    double dd = 0.0, qd = 0.0, dev = 0.0;
    if (seg < 0 || seg > 1 || t->calls >= LOG_MAX) {
        t->bad_seg++;
        return 1;
    }
    const double *a = t->wp[seg].q, *b = t->wp[seg + 1].q;
    for (int j = 0; j < NJ; j++) {
        dd += (b[j] - a[j]) * (b[j] - a[j]);
        qd += (q[j] - a[j]) * (b[j] - a[j]);
    }
    double f = qd / dd < 0.0 ? 0.0 : (qd / dd > 1.0 ? 1.0 : qd / dd);
    for (int j = 0; j < NJ; j++) {
        dev = fmax(dev, fabs(q[j] - (a[j] + f * (b[j] - a[j]))));
    }
    t->seg[t->calls] = seg;
    for (int j = 0; j < NJ; j++) {
        t->q[t->calls][j] = q[j];
    }
    t->calls++;
    return dev <= t->tol;
}

static double widest(const double *a, const double *b) {
    double w = 0.0;
    for (int j = 0; j < NJ; j++) {
        w = fmax(w, fabs(a[j] - b[j]));
    }
    return w;
}

/* Of the calls about segment `seg`, those that are samples of the output curve, in order: the
 * spacing between them, from the start waypoint to the end waypoint, never exceeds
 * WFS_PATH_CHECK_RAD, and there are some. Returns the number of spacing violations, or -1. */
static int spacing_violations(const tube_t *t, int seg, const wfs_traj_wp_t *wp, const work_t *w,
                              const wfs_traj_sample_t *o) {
    int first = 0;
    for (int i = 0; i < seg; i++) {
        first += w->ticks[i];
    }
    const double *last = wp[seg].q;
    int matched = 0, bad = 0;
    for (int c = 0; c < t->calls; c++) {
        if (t->seg[c] != seg) {
            continue;
        }
        for (int k = 1; k < w->ticks[seg]; k++) {
            if (widest(o[first + k].q, t->q[c]) <= 1e-12) {
                bad += !(widest(t->q[c], last) <= WFS_PATH_CHECK_RAD);
                last = o[first + k].q;
                matched++;
                break;
            }
        }
    }
    bad += !(widest(wp[seg + 1].q, last) <= WFS_PATH_CHECK_RAD);
    return matched > 0 ? bad : -1;
}

static void corner_waypoints(wfs_traj_wp_t *wp) {
    line_waypoints(wp, 3, 0.4);
    for (int j = 0; j < NJ; j += 2) {      /* a corner: half the joints turn round at 1 */
        wp[2].q[j] = wp[1].q[j] - 0.5 * (wp[1].q[j] - wp[0].q[j]);
    }
}

static void test_blocked_curve_falls_back(void) {
    static tube_t t;                        /* big: 4000 logged configurations */
    wfs_traj_wp_t wp[3];
    work_t w;
    corner_waypoints(wp);
    w.via[0] = w.via[2] = 0;
    w.via[1] = 1;
    int n_r = traj_build(wp, 3, 1.0, g_ref, CAP);

    /* a tube of 1e-9 rad: only the straight line is free, so the corner cannot be cut */
    memset(&t, 0, sizeof t);
    t.wp = wp;
    t.tol = 1e-9;
    wfs_traj_blend_t bl = blend_of(&w, tube_free, &t);
    int n_b = traj_build_blended(wp, 3, 1.0, &bl, g_out, CAP);
    CHECK_EQ_INT(n_b, n_r);
    CHECK(!has_speed(w.vel[1]));
    CHECK(memcmp(g_out, g_ref, (size_t)n_r * sizeof g_out[0]) == 0);
    CHECK(t.calls > 0);                     /* it was tried, and refused */
    CHECK_EQ_INT(t.bad_seg, 0);

    /* a tube of 2 rad: the blended curve is free */
    memset(&t, 0, sizeof t);
    t.wp = wp;
    t.tol = 2.0;
    n_b = traj_build_blended(wp, 3, 1.0, &bl, g_out, CAP);
    CHECK(n_b > 1 && n_b < n_r);
    int n_wide = n_b;
    CHECK(has_speed(w.vel[1]));
    /* the joints that turn round at the via point (the even ones) stop there, the others pass
     * it in the direction of their travel */
    double full[NJ];
    for (int j = 0; j < NJ; j++) {
        full[j] = w.vel[1][j];
        if (j % 2 == 0) {
            CHECK(w.vel[1][j] == 0.0);
        } else {
            CHECK(w.vel[1][j] * (wp[1].q[j] - wp[0].q[j]) > 0.0);
        }
    }
    CHECK_EQ_INT(limit_violations(g_out, n_b, 1.0), 0);
    CHECK_EQ_INT(hit_misses(wp, 3, &w, g_out, n_b), 0);
    CHECK_EQ_INT(t.bad_seg, 0);
    CHECK_EQ_INT(spacing_violations(&t, 0, wp, &w, g_out), 0);
    CHECK_EQ_INT(spacing_violations(&t, 1, wp, &w, g_out), 0);
    printf("corner: %d samples blended, %d rest-to-rest, %d configurations checked\n", n_b, n_r,
           t.calls);

    /* narrower tubes: the via velocity is halved, again and again, until the curve fits; the
     * more it is cut the nearer the duration comes to rest-to-rest, and the velocity is the
     * full one times the scale to a whole power (these tubes take 1, 2 and 3 steps) */
    static const double tols[] = {0.1, 0.05, 0.02};
    int n_prev = n_wide;
    for (int c = 0; c < 3; c++) {
        memset(&t, 0, sizeof t);
        t.wp = wp;
        t.tol = tols[c];
        n_b = traj_build_blended(wp, 3, 1.0, &bl, g_out, CAP);
        CHECK(n_b > n_prev && n_b < n_r);
        n_prev = n_b;
        CHECK_EQ_INT(limit_violations(g_out, n_b, 1.0), 0);
        CHECK_EQ_INT(hit_misses(wp, 3, &w, g_out, n_b), 0);
        CHECK_EQ_INT(t.bad_seg, 0);
        for (int j = 1; j < NJ; j += 2) {
            CHECK_NEAR(w.vel[1][j], full[j] * pow(WFS_TRAJ_VIA_VEL_SCALE, c + 1), 1e-12);
        }
    }
}

static void test_arguments(void) {
    wfs_traj_wp_t wp[4];
    work_t w;
    line_waypoints(wp, 4, 0.4);
    w.via[0] = w.via[3] = 0;
    w.via[1] = w.via[2] = 1;
    wfs_traj_blend_t bl = blend_of(&w, NULL, NULL);
    CHECK_EQ_INT(traj_build_blended(wp, 4, 1.0, NULL, g_out, CAP), -1);
    CHECK_EQ_INT(traj_build_blended(wp, 0, 1.0, &bl, g_out, CAP), -1);
    CHECK_EQ_INT(traj_build_blended(wp, 4, 0.0, &bl, g_out, CAP), -1);
    CHECK_EQ_INT(traj_build_blended(wp, 4, 1.5, &bl, g_out, CAP), -1);
    wfs_traj_blend_t no_ticks = bl;
    no_ticks.ticks = NULL;
    CHECK_EQ_INT(traj_build_blended(wp, 4, 1.0, &no_ticks, g_out, CAP), -1);
    wfs_traj_blend_t no_vel = bl;
    no_vel.vel = NULL;
    CHECK_EQ_INT(traj_build_blended(wp, 4, 1.0, &no_vel, g_out, CAP), -1);

    /* too small a buffer: refused, and nothing written */
    int n_b = traj_build_blended(wp, 4, 1.0, &bl, g_out, CAP);
    CHECK(n_b > 100);
    memset(g_ref, 0x5A, 10 * sizeof g_ref[0]);
    CHECK_EQ_INT(traj_build_blended(wp, 4, 1.0, &bl, g_ref, n_b - 1), -1);
    unsigned char *p = (unsigned char *)g_ref;
    int clean = 1;
    for (size_t i = 0; i < 10 * sizeof g_ref[0]; i++) {
        clean &= p[i] == 0x5A;
    }
    CHECK(clean);
    CHECK_EQ_INT(traj_build_blended(wp, 4, 1.0, &bl, g_ref, n_b), n_b);
    /* one waypoint: just the rest sample */
    CHECK_EQ_INT(traj_build_blended(wp, 1, 1.0, &bl, g_out, CAP), 1);
}

int main(void) {
    test_random_paths();
    test_straight_line_is_blended();
    test_via_rest_cases();
    test_overshoot_stays_in_range();
    test_no_via_is_traj_build();
    test_blocked_curve_falls_back();
    test_arguments();
    return UT_DONE();
}
