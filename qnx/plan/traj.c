/* qnx/plan/traj.c -- see traj.h. Pure: standard C and our own headers only. */
#include <math.h>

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
