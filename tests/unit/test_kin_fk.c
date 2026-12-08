// SOURCES: qnx/plan/kin.c qnx/common/math3d.c
/* tests/unit/test_kin_fk.c -- forward kinematics against the arm model in MuJoCo.
 *
 * kin_cases.gen.h (tests/gen_kin.py) holds 200 random joint vectors inside the limits, each with
 * the pose MuJoCo gives for link 1..7 and for the tool point after mj_kinematics, in the bench
 * frame. Every one must match within 1e-9 m and 1e-9 rad. A hand check at q = 0 does not depend
 * on MuJoCo: the arm stands straight up, link 7 is 0.088 m ahead of the base axis and
 * 0.333 + 0.316 + 0.384 m up, and the gripper points straight down. */
#include "../../qnx/plan/kin.h"
#include "kin_cases.gen.h"
#include "math3d.h"
#include "ut.h"

#define POS_TOL 1e-9
#define ROT_TOL 1e-9

static void check_pose(const wfs_pose_t *got, const double want[7]) {
    CHECK_NEAR(got->p[0], want[0], POS_TOL);
    CHECK_NEAR(got->p[1], want[1], POS_TOL);
    CHECK_NEAR(got->p[2], want[2], POS_TOL);
    CHECK_NEAR(math3d_angle_quat(got->q, &want[3]), 0.0, ROT_TOL);
}

static void test_against_mujoco(void) {
    for (int n = 0; n < KIN_NCASES; n++) {
        wfs_pose_t frames[WFS_KIN_NFRAMES], tool;
        kin_compute_frames(KIN_Q[n], frames);
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
            check_pose(&frames[i + 1], KIN_POSE[n][i]);
        }
        check_pose(&frames[WFS_KIN_NFRAMES - 1], KIN_POSE[n][7]);
        kin_compute_tool(KIN_Q[n], &tool);
        check_pose(&tool, KIN_POSE[n][7]);
        CHECK_NEAR(math3d_norm_v3(frames[0].p), 0.0, 0.0);        /* base is the bench origin */
        CHECK_NEAR(frames[0].q[0], 1.0, 0.0);
    }
}

static void test_home(void) {
    double q[WFS_ARM_NJOINTS] = {0};
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(q, f);
    CHECK_NEAR(f[1].p[2], 0.333, 1e-12);                         /* shoulder height */
    CHECK_NEAR(f[7].p[0], 0.088, 1e-12);
    CHECK_NEAR(f[7].p[1], 0.0, 1e-12);
    CHECK_NEAR(f[7].p[2], 0.333 + 0.316 + 0.384, 1e-12);
    double zhat[3] = {0, 0, 1}, zt[3];
    math3d_rotate_v3(f[WFS_KIN_NFRAMES - 1].q, zhat, zt);        /* tool z axis in the bench */
    CHECK_NEAR(zt[0], 0.0, 1e-12);
    CHECK_NEAR(zt[1], 0.0, 1e-12);
    CHECK_NEAR(zt[2], -1.0, 1e-12);                              /* points straight down */
    CHECK_NEAR(f[WFS_KIN_NFRAMES - 1].p[0], 0.088, 1e-12);
    CHECK(f[WFS_KIN_NFRAMES - 1].p[2] < f[7].p[2] - 0.2);        /* tool is below the wrist */
    CHECK(f[WFS_KIN_NFRAMES - 1].p[2] > f[7].p[2] - 0.25);
}

static void test_unit_quaternions(void) {
    for (int n = 0; n < KIN_NCASES; n++) {
        wfs_pose_t f[WFS_KIN_NFRAMES];
        kin_compute_frames(KIN_Q[n], f);
        for (int i = 0; i < WFS_KIN_NFRAMES; i++) {
            double *q = f[i].q;
            CHECK_NEAR(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3], 1.0, 1e-14);
        }
    }
}

int main(void) {
    test_against_mujoco();
    test_home();
    test_unit_quaternions();
    return UT_DONE();
}
