/* qnx/plan/traj.c -- see traj.h. Pure: standard C and our own headers only. */
#include <math.h>
#include <stddef.h>

#include "traj.h"

/* Peak values of the unit quintic s(tau) (maths constants): s' = 15/8 at tau = 1/2,
 * s'' = 10/sqrt(3) at tau = 1/2 -+ sqrt(3)/6, s''' = 60 at tau = 0 and 1. */
#define PEAK_SPEED  1.875
#define PEAK_ACC    5.773502691896258
#define PEAK_JERK   60.0

/* A longer segment than this is a bad request (speed_frac near zero), not a path. */
#define MAX_SEGMENT_TICKS 1.0e9

static double period_s(void) {
    return (double)WFS_CTRL_PERIOD_US * 1.0e-6;
}

int traj_segment_ticks(const wfs_traj_wp_t *from, const wfs_traj_wp_t *to, double speed_frac) {
    if (!(speed_frac > 0.0 && speed_frac <= 1.0)) {
        return -1;
    }
    double need_s = 0.0;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        double dq = fabs(to->q[j] - from->q[j]);
        if (dq == 0.0) {
            continue;
        }
        double t_v = PEAK_SPEED * dq / (speed_frac * WFS_TRAJ_SPEED_FRAC * WFS_ARM_QD_MAX[j]);
        double t_a = sqrt(PEAK_ACC * dq / (speed_frac * WFS_TRAJ_ACC_FRAC * WFS_ARM_QDD_MAX[j]));
        double t_j = cbrt(PEAK_JERK * dq / WFS_ARM_QDDD_MAX[j]);
        need_s = fmax(need_s, fmax(t_v, fmax(t_a, t_j)));
    }
    double ticks;
    if (need_s == 0.0) {
        ticks = fabs(to->grip_m - from->grip_m) > 0.0
                    ? ceil(WFS_TRAJ_GRIP_DWELL_MS * 1.0e3 / WFS_CTRL_PERIOD_US) : 0.0;
    } else {
        ticks = ceil(need_s / period_s());
    }
    return ticks > MAX_SEGMENT_TICKS ? -1 : (int)ticks;
}

/* Writes `ticks` samples of the segment a -> b (its first sample is a, at rest; its end is
 * the first sample of the next segment). */
static void sample_segment(const wfs_traj_wp_t *a, const wfs_traj_wp_t *b, int ticks,
                           wfs_traj_sample_t *out) {
    double T = ticks * period_s();
    for (int k = 0; k < ticks; k++) {
        double tau = (double)k / ticks;
        double t2 = tau * tau, t3 = t2 * tau, t4 = t3 * tau, t5 = t4 * tau;
        double s = 10.0 * t3 - 15.0 * t4 + 6.0 * t5;
        double sd = (30.0 * t2 - 60.0 * t3 + 30.0 * t4) / T;
        double sdd = (60.0 * tau - 180.0 * t2 + 120.0 * t3) / (T * T);
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            double dq = b->q[j] - a->q[j];
            out[k].q[j] = k == 0 ? a->q[j] : a->q[j] + dq * s;
            out[k].qd[j] = dq * sd;
            out[k].qdd[j] = dq * sdd;
        }
        out[k].grip_m = b->grip_m;
    }
}

static void sample_rest(const wfs_traj_wp_t *w, wfs_traj_sample_t *s) {
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        s->q[j] = w->q[j];
        s->qd[j] = 0.0;
        s->qdd[j] = 0.0;
    }
    s->grip_m = w->grip_m;
}

int traj_build(const wfs_traj_wp_t *wp, int n_wp, double speed_frac,
               wfs_traj_sample_t *out, int capacity) {
    if (n_wp < 1 || !(speed_frac > 0.0 && speed_frac <= 1.0)) {
        return -1;
    }
    long long total = 1;                       /* the final rest sample */
    for (int i = 1; i < n_wp; i++) {
        int t = traj_segment_ticks(&wp[i - 1], &wp[i], speed_frac);
        if (t < 0) {
            return -1;
        }
        total += t;
        if (total > capacity) {
            return -1;
        }
    }
    if (total > capacity) {
        return -1;
    }
    int n = 0;
    for (int i = 1; i < n_wp; i++) {
        int t = traj_segment_ticks(&wp[i - 1], &wp[i], speed_frac);
        if (t > 0) {
            sample_segment(&wp[i - 1], &wp[i], t, &out[n]);
            n += t;
        }
    }
    sample_rest(&wp[n_wp - 1], &out[n]);
    return n + 1;
}

/* ---- Via-point blending (see traj.h) -------------------------------------------------- */

/* One segment as a quintic Hermite curve per joint, from (q0, v0, 0) to (q1, v1, 0) in T:
 *   q(s) = q0 + v0 T s + c3 s^3 + c4 s^4 + c5 s^5,  s = t / T,
 * with P = q1 - q0 - v0 T and Pv = T (v1 - v0):  c3 = 10 P - 4 Pv, c4 = -15 P + 7 Pv,
 * c5 = 6 P - 3 Pv. With v0 = v1 = 0 this is the rest-to-rest quintic of traj_build. */
typedef struct {
    double q0[WFS_ARM_NJOINTS], v0[WFS_ARM_NJOINTS], l[WFS_ARM_NJOINTS];
    double c3[WFS_ARM_NJOINTS], c4[WFS_ARM_NJOINTS], c5[WFS_ARM_NJOINTS];
    double T;
} hermite_t;

static void hermite_set(hermite_t *h, const double *q0, const double *v0, const double *q1,
                        const double *v1, int ticks) {
    h->T = ticks * period_s();
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        double P = q1[j] - q0[j] - v0[j] * h->T;
        double Pv = h->T * (v1[j] - v0[j]);
        h->q0[j] = q0[j];
        h->v0[j] = v0[j];
        h->l[j] = v0[j] * h->T;
        h->c3[j] = 10.0 * P - 4.0 * Pv;
        h->c4[j] = -15.0 * P + 7.0 * Pv;
        h->c5[j] = 6.0 * P - 3.0 * Pv;
    }
}

/* Joint j at s = tau; any output may be NULL. */
static void hermite_at(const hermite_t *h, int j, double tau, double *q, double *qd,
                       double *qdd) {
    double t2 = tau * tau, t3 = t2 * tau, t4 = t3 * tau, t5 = t4 * tau;
    if (q) {
        *q = h->q0[j] + h->l[j] * tau + h->c3[j] * t3 + h->c4[j] * t4 + h->c5[j] * t5;
    }
    if (qd) {
        *qd = h->v0[j] + (3.0 * h->c3[j] * t2 + 4.0 * h->c4[j] * t3 + 5.0 * h->c5[j] * t4) / h->T;
    }
    if (qdd) {
        *qdd = (6.0 * h->c3[j] * tau + 12.0 * h->c4[j] * t2 + 20.0 * h->c5[j] * t3) /
               (h->T * h->T);
    }
}

static int is_rest(const double *v) {
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        if (v[j] != 0.0) {
            return 0;
        }
    }
    return 1;
}

/* The velocity at which waypoint i is passed. Each side is timed as if its slowest joint ran at
 * WFS_TRAJ_BLEND_SPEED_FRAC of its speed limit; a joint's velocity is the mean of its speeds on
 * the two sides, and 0 when it turns round or stands still on either side. */
static void via_velocity(const wfs_traj_wp_t *wp, int i, double speed_frac, double *v) {
    double t_prev = 0.0, t_next = 0.0;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        double vmax = WFS_TRAJ_BLEND_SPEED_FRAC * speed_frac * WFS_TRAJ_SPEED_FRAC *
                      WFS_ARM_QD_MAX[j];
        t_prev = fmax(t_prev, fabs(wp[i].q[j] - wp[i - 1].q[j]) / vmax);
        t_next = fmax(t_next, fabs(wp[i + 1].q[j] - wp[i].q[j]) / vmax);
    }
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        double d_prev = wp[i].q[j] - wp[i - 1].q[j];
        double d_next = wp[i + 1].q[j] - wp[i].q[j];
        v[j] = d_prev * d_next > 0.0 ? 0.5 * (d_prev / t_prev + d_next / t_next) : 0.0;
    }
}

/* Does the Hermite segment q0 -> q1 in `ticks` keep every 1 kHz sample inside the limits of
 * traj_build: speed, acceleration, joint range, and between two samples the finite-difference
 * jerk and speed (the tests' measures)? The sample after the last one is the next segment's
 * first: (q1, v1, 0). */
static int blend_ok(const double *q0, const double *v0, const double *q1, const double *v1,
                    int ticks, double speed_frac) {
    const double dt = period_s();
    hermite_t h;
    double pq[WFS_ARM_NJOINTS] = {0}, pa[WFS_ARM_NJOINTS] = {0};
    hermite_set(&h, q0, v0, q1, v1, ticks);
    for (int k = 0; k <= ticks; k++) {
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            double q, qd, qdd;
            if (k == ticks) {
                q = q1[j]; qd = v1[j]; qdd = 0.0;
            } else {
                hermite_at(&h, j, (double)k / ticks, &q, &qd, &qdd);
            }
            if (fabs(qd) > speed_frac * WFS_TRAJ_SPEED_FRAC * WFS_ARM_QD_MAX[j] ||
                fabs(qdd) > speed_frac * WFS_TRAJ_ACC_FRAC * WFS_ARM_QDD_MAX[j] ||
                !(q >= WFS_ARM_Q_MIN[j] && q <= WFS_ARM_Q_MAX[j])) {
                return 0;
            }
            if (k > 0 && (fabs(qdd - pa[j]) / dt > WFS_ARM_QDDD_MAX[j] ||
                          fabs(q - pq[j]) / dt > speed_frac * WFS_TRAJ_SPEED_FRAC *
                                                     WFS_ARM_QD_MAX[j])) {
                return 0;
            }
            pq[j] = q;
            pa[j] = qdd;
        }
    }
    return 1;
}

static double widest_diff(const double *a, const double *b) {
    double w = 0.0;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        w = fmax(w, fabs(a[j] - b[j]));
    }
    return w;
}

/* Is the curve free, checked at samples at most WFS_PATH_CHECK_RAD apart in any joint? The
 * ends are the waypoints, which the caller has already found free. */
static int blend_free(const double *q0, const double *v0, const double *q1, const double *v1,
                      int ticks, int seg, const wfs_traj_blend_t *bl) {
    if (!bl->is_free) {
        return 1;
    }
    hermite_t h;
    double last[WFS_ARM_NJOINTS], cur[WFS_ARM_NJOINTS], nxt[WFS_ARM_NJOINTS];
    hermite_set(&h, q0, v0, q1, v1, ticks);
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        last[j] = q0[j];
        cur[j] = q0[j];
    }
    for (int k = 1; k < ticks; k++) {
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            hermite_at(&h, j, (double)k / ticks, &cur[j], NULL, NULL);
            if (k + 1 == ticks) {
                nxt[j] = q1[j];
            } else {
                hermite_at(&h, j, (double)(k + 1) / ticks, &nxt[j], NULL, NULL);
            }
        }
        /* The next sample would be further than the spacing from the last checked one, so this
         * one is checked. A single tick moves a joint far less than the spacing. */
        if (!(widest_diff(nxt, last) <= WFS_PATH_CHECK_RAD)) {
            if (!bl->is_free(seg, cur, bl->free_ctx)) {
                return 0;
            }
            for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
                last[j] = cur[j];
            }
        }
    }
    return 1;
}

/* The shortest length in ticks, at most rest_ticks, that keeps the limits and is free; -1 if
 * even rest_ticks does not. Bisection: the upper end is always a length that was verified. */
static int fit_segment(const wfs_traj_wp_t *wp, int k, const double *v0, const double *v1,
                       int rest_ticks, double speed_frac, const wfs_traj_blend_t *bl) {
    const double *q0 = wp[k].q, *q1 = wp[k + 1].q;
    int lo = 0, hi = rest_ticks;
    if (!blend_ok(q0, v0, q1, v1, hi, speed_frac)) {
        return -1;
    }
    while (hi - lo > 1) {
        int mid = lo + (hi - lo) / 2;
        if (blend_ok(q0, v0, q1, v1, mid, speed_frac)) {
            hi = mid;
        } else {
            lo = mid;
        }
    }
    return blend_free(q0, v0, q1, v1, hi, k, bl) ? hi : -1;
}

/* A via velocity of this fraction of the speed limit or less is dropped to zero. */
#define VIA_ZERO_FRAC 0.1

/* Failed fits per waypoint after which every via is dropped. Each via takes at most 5 failures
 * to reach zero, so this is never reached; it keeps a mistake from becoming a hang. */
#define BLEND_MAX_FAILS_PER_WP 24

/* Halves a via velocity, or zeroes it when it is small already. */
static void via_reduce(double *v, double speed_frac) {
    double ratio = 0.0;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        ratio = fmax(ratio, fabs(v[j]) / (speed_frac * WFS_TRAJ_SPEED_FRAC * WFS_ARM_QD_MAX[j]));
    }
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        v[j] = ratio <= VIA_ZERO_FRAC ? 0.0 : 0.5 * v[j];
    }
}

static void sample_hermite(const wfs_traj_wp_t *a, const wfs_traj_wp_t *b, const double *v0,
                           const double *v1, int ticks, wfs_traj_sample_t *out) {
    hermite_t h;
    hermite_set(&h, a->q, v0, b->q, v1, ticks);
    for (int k = 0; k < ticks; k++) {
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            hermite_at(&h, j, (double)k / ticks, &out[k].q[j], &out[k].qd[j], &out[k].qdd[j]);
            if (k == 0) {
                out[k].q[j] = a->q[j];
            }
        }
        out[k].grip_m = b->grip_m;
    }
}

int traj_build_blended(const wfs_traj_wp_t *wp, int n_wp, double speed_frac,
                       const wfs_traj_blend_t *bl, wfs_traj_sample_t *out, int capacity) {
    if (!bl || !bl->ticks || n_wp < 1 || !(speed_frac > 0.0 && speed_frac <= 1.0) ||
        (bl->via && !bl->vel)) {
        return -1;
    }
    for (int i = 1; i < n_wp; i++) {
        int t = traj_segment_ticks(&wp[i - 1], &wp[i], speed_frac);
        if (t < 0 || t > capacity) {
            return -1;
        }
        bl->ticks[i - 1] = t;
    }
    /* Via velocities: only between waypoints with the same gripper opening. */
    for (int i = 0; bl->via && i < n_wp; i++) {
        int inner = i > 0 && i < n_wp - 1 && bl->via[i] &&
                    wp[i - 1].grip_m == wp[i].grip_m && wp[i].grip_m == wp[i + 1].grip_m;
        if (inner) {
            via_velocity(wp, i, speed_frac, bl->vel[i]);
        } else {
            for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
                bl->vel[i][j] = 0.0;
            }
        }
    }
    /* Fit the segments in order. A segment that cannot be fitted has the velocities at both its
     * ends reduced; the one before it, fitted with the old end velocity, is then fitted again. */
    int k = 0, fails = 0;
    while (bl->via && k < n_wp - 1) {
        int rest = traj_segment_ticks(&wp[k], &wp[k + 1], speed_frac);
        const double *v0 = bl->vel[k], *v1 = bl->vel[k + 1];
        if (is_rest(v0) && is_rest(v1)) {
            bl->ticks[k++] = rest;
            continue;
        }
        int t = fit_segment(wp, k, v0, v1, rest, speed_frac, bl);
        if (t >= 0) {
            bl->ticks[k++] = t;
            continue;
        }
        if (++fails > BLEND_MAX_FAILS_PER_WP * n_wp) {
            for (int i = 0; i < n_wp; i++) {
                for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
                    bl->vel[i][j] = 0.0;
                }
            }
            k = 0;
            continue;
        }
        int start_moved = !is_rest(v0);
        via_reduce(bl->vel[k], speed_frac);
        via_reduce(bl->vel[k + 1], speed_frac);
        if (start_moved && k > 0) {
            k--;
        }
    }
    long long total = 1;
    for (int i = 0; i < n_wp - 1; i++) {
        total += bl->ticks[i];
    }
    if (total > capacity) {
        return -1;
    }
    int n = 0;
    for (int i = 0; i < n_wp - 1; i++) {
        int t = bl->ticks[i];
        if (t <= 0) {
            continue;
        }
        if (!bl->via || (is_rest(bl->vel[i]) && is_rest(bl->vel[i + 1]))) {
            sample_segment(&wp[i], &wp[i + 1], t, &out[n]);
        } else {
            sample_hermite(&wp[i], &wp[i + 1], bl->vel[i], bl->vel[i + 1], t, &out[n]);
        }
        n += t;
    }
    sample_rest(&wp[n_wp - 1], &out[n]);
    return n + 1;
}
