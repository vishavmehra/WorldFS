/* tests/py/hand_shim.c -- host stand-in that lets Python feed rendered depth frames of the plant
 * to the real hand detector (qnx/eyes/hand.c) and the real arm capsules (frame.c)
 * (tests/py/test_hand_renders.py).
 *
 * Built into a shared library with hand.c, armmask.c, frame.c and the geometry under it. One
 * detector state per library: hand_shim_reset() starts a fresh background. Not part of the QNX
 * build. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/eyes/frame.h"
#include "../../qnx/eyes/hand.h"

static wfs_hand_t g_hand;

void hand_shim_reset(void) {
    hand_init(&g_hand);
}

/* depth: WFS_CAM_W x WFS_CAM_H uint16 mm. k: fx fy cx cy. pose: x y z, then w x y z (camera to
 * bench). q: the arm's 7 joint angles, or NULL for no arm mask. out: fg_px, blobs, px_max.
 * Returns the verdict of hand_observe: 1, 0, or -1. */
int hand_shim_observe(const uint16_t *depth, const double *k, const double *pose, const double *q,
                      uint32_t *out) {
    wfs_capsule_t caps[WFS_FRAME_ARM_NCAPS];
    wfs_hand_in_t in;
    wfs_hand_stats_t st;
    memset(&in, 0, sizeof in);
    in.depth_mm = depth;
    in.w = WFS_CAM_W;
    in.h = WFS_CAM_H;
    in.k.fx = k[0];
    in.k.fy = k[1];
    in.k.cx = k[2];
    in.k.cy = k[3];
    memcpy(in.cam_to_bench.p, pose, 3 * sizeof(double));
    memcpy(in.cam_to_bench.q, pose + 3, 4 * sizeof(double));
    if (q != NULL) {
        in.ncaps = frame_arm_capsules(q, caps, WFS_FRAME_ARM_NCAPS);
        in.caps = caps;
    }
    int r = hand_observe(&g_hand, &in, &st);
    out[0] = st.fg_px;
    out[1] = st.blobs;
    out[2] = st.px_max;
    return r;
}
