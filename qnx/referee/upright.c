/* qnx/referee/upright.c -- see upright.h. */
#include "upright.h"

#include <math.h>

int upright_ok(const double q[4], double max_tilt_rad) {
    double n2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    if (!(n2 > 1e-12) || !isfinite(n2)) {
        return 0;
    }
    /* The z-z entry of the rotation matrix: the object's up axis dotted with the world's. */
    double up = 1.0 - 2.0 * (q[1] * q[1] + q[2] * q[2]) / n2;
    return up >= cos(max_tilt_rad);       /* a NaN limit makes the test false */
}
