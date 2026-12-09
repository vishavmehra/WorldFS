/* qnx/plan/path.c -- see path.h. Pure: standard C and our own headers only. */
#include <math.h>

#include "path.h"

/* Larger than any joint move the arm can make (joint ranges are under 7 rad). */
#define MAX_JOINT_STEP_RAD 100.0

int path_steps(const double q0[WFS_ARM_NJOINTS], const double q1[WFS_ARM_NJOINTS]) {
    double widest = 0.0;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        double d = fabs(q1[j] - q0[j]);
        if (!(d < MAX_JOINT_STEP_RAD)) {       /* also true for NaN: fmax() would hide it */
            return -1;
        }
        if (d > widest) {
            widest = d;
        }
    }
    return (int)ceil(widest / WFS_PATH_CHECK_RAD);
}

void path_sample(const double q0[WFS_ARM_NJOINTS], const double q1[WFS_ARM_NJOINTS], int k, int n,
                 double q[WFS_ARM_NJOINTS]) {
    double f = (double)k / n;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        q[j] = k == n ? q1[j] : q0[j] + (q1[j] - q0[j]) * f;
    }
}

int path_check_steps(const double q0[WFS_ARM_NJOINTS], const double q1[WFS_ARM_NJOINTS], int n,
                     wfs_is_free_fn_t is_free, void *ctx) {
    double q[WFS_ARM_NJOINTS];
    for (int k = 1; k <= n; k++) {
        path_sample(q0, q1, k, n, q);
        if (!is_free(q, ctx)) {
            return 0;
        }
    }
    return 1;
}

int path_check_segment(const double q0[WFS_ARM_NJOINTS], const double q1[WFS_ARM_NJOINTS],
                       wfs_is_free_fn_t is_free, void *ctx) {
    int n = path_steps(q0, q1);
    return n >= 0 && path_check_steps(q0, q1, n, is_free, ctx);
}
