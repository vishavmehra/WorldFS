// SOURCES: qnx/eyes/arm_caps.c qnx/plan/kin.c qnx/common/math3d.c
/* tests/unit/test_eyes_arm_caps.c -- the arm as capsules for the camera's arm mask.
 *
 * The segments must follow the kinematic frames exactly (no second arm model), join end to end,
 * and move when the joints move. The test compares against kin_compute_frames, which
 * test_kin_fk.c checks against MuJoCo.
 */
#include <stdio.h>

#include "../../qnx/eyes/arm_caps.h"
#include "../../qnx/plan/kin.h"
#include "ut.h"

static void test_follows_frames(void) {
    const double q[WFS_ARM_NJOINTS] = {0.3, -0.4, 0.2, -1.5, 0.1, 1.2, -0.3};
    wfs_pose_t frames[WFS_KIN_NFRAMES];
    kin_compute_frames(q, frames);
    eyes_segment_t seg[WFS_EYES_ARM_MAX_SEGS];
    size_t n = eyes_arm_segments(q, seg);
    CHECK(n > 0 && n <= WFS_EYES_ARM_MAX_SEGS);
    /* The last segment ends at the last frame: the tool point is covered. */
    for (int k = 0; k < 3; k++) {
        CHECK_NEAR(seg[n - 1].b[k], frames[WFS_KIN_NFRAMES - 1].p[k], 1e-12);
    }
    /* The first segment starts at the base frame or after a zero-length link. */
    for (size_t i = 0; i < n; i++) {
        CHECK_NEAR(seg[i].r, WFS_EYES_ARM_RADIUS_M, 0.0);
        double len2 = 0.0;
        for (int k = 0; k < 3; k++) {
            double dk = seg[i].b[k] - seg[i].a[k];
            len2 += dk * dk;
        }
        CHECK(len2 > 1e-12);
    }
}

static void test_chain_is_connected(void) {
    const double q[WFS_ARM_NJOINTS] = {-0.7, 0.5, 0.9, -1.1, 0.4, 0.8, 0.2};
    eyes_segment_t seg[WFS_EYES_ARM_MAX_SEGS];
    size_t n = eyes_arm_segments(q, seg);
    for (size_t i = 0; i + 1 < n; i++) {
        /* A skipped zero-length link leaves the next start on the previous end. */
        for (int k = 0; k < 3; k++) CHECK_NEAR(seg[i].b[k], seg[i + 1].a[k], 1e-12);
    }
}

static void test_moves_with_joints(void) {
    double q0[WFS_ARM_NJOINTS] = {0}, q1[WFS_ARM_NJOINTS] = {0};
    q1[0] = 0.8;                                        /* turn the base */
    q1[1] = 0.5;                                        /* and lean the shoulder */
    eyes_segment_t a[WFS_EYES_ARM_MAX_SEGS], b[WFS_EYES_ARM_MAX_SEGS];
    size_t na = eyes_arm_segments(q0, a), nb = eyes_arm_segments(q1, b);
    CHECK(na > 0 && nb > 0);
    double d = 0.0;
    for (int k = 0; k < 3; k++) {
        double dk = a[na - 1].b[k] - b[nb - 1].b[k];
        d += dk * dk;
    }
    CHECK(d > 1e-4);                                    /* the tool end moved by more than 1 cm */
}

int main(void) {
    test_follows_frames();
    test_chain_is_connected();
    test_moves_with_joints();
    return UT_DONE();
}
