/* qnx/eyes/arm_caps.c -- see arm_caps.h. Pure: kinematics in, segments out. */
#include "arm_caps.h"

#include <math.h>

#include "../plan/kin.h"
#include "shm.h"

size_t eyes_arm_segments(const double q[WFS_ARM_NJOINTS], eyes_segment_t *out) {
    wfs_pose_t frames[WFS_KIN_NFRAMES];
    kin_compute_frames(q, frames);
    size_t n = 0;
    for (int i = 0; i + 1 < WFS_KIN_NFRAMES && n < WFS_EYES_ARM_MAX_SEGS; i++) {
        double d2 = 0.0;
        for (int k = 0; k < 3; k++) {
            double d = frames[i + 1].p[k] - frames[i].p[k];
            d2 += d * d;
        }
        if (d2 < 1e-12) continue;                       /* a joint with no link behind it */
        for (int k = 0; k < 3; k++) {
            out[n].a[k] = frames[i].p[k];
            out[n].b[k] = frames[i + 1].p[k];
        }
        out[n].r = WFS_EYES_ARM_RADIUS_M;
        n++;
    }
    return n;
}
