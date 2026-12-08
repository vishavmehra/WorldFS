/* qnx/plan/path.c -- see path.h. Pure: standard C and our own headers only. */
#include <math.h>

#include "path.h"

/* Larger than any joint move the arm can make (joint ranges are under 7 rad). */
#define MAX_JOINT_STEP_RAD 100.0

int path_check_segment(const double q0[WFS_ARM_NJOINTS], const double q1[WFS_ARM_NJOINTS],
                       wfs_is_free_fn_t is_free, void *ctx) {
    double widest = 0.0;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        double d = fabs(q1[j] - q0[j]);
        if (!(d < MAX_JOINT_STEP_RAD)) {       /* also true for NaN: fmax() would hide it */
            return 0;
        }
        if (d > widest) {
            widest = d;
        }
    }
    int n = (int)ceil(widest / WFS_PATH_CHECK_RAD);
    double q[WFS_ARM_NJOINTS];
    for (int k = 1; k <= n; k++) {
        double f = (double)k / n;
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            q[j] = k == n ? q1[j] : q0[j] + (q1[j] - q0[j]) * f;
        }
        if (!is_free(q, ctx)) {
            return 0;
        }
    }
    return 1;
}
