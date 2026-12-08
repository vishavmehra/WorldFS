// SOURCES: qnx/plan/grasp.c qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c
/* The grasp convention (tool z down, tool y along the finger closing axis) against the real
 * tool frame of kin.c, and a grasp pose reached through ik_solve_pose. If this fails, grasp.c
 * adapts, not kin.c. */
#include <stdint.h>

#include "ut.h"
#include "../../qnx/plan/grasp.h"
#include "../../qnx/plan/kin.h"
#include "../../qnx/plan/ik.h"
#include "../../qnx/plan/arm_capsules.gen.h"
#include "math3d.h"

static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};

static uint64_t rng_state = 0x243F6A8885A308D3ull;
static double rnd(double lo, double hi) {
    rng_state ^= rng_state >> 12; rng_state ^= rng_state << 25; rng_state ^= rng_state >> 27;
    uint64_t x = rng_state * 0x2545F4914F6CDD1Dull;
    return lo + (hi - lo) * ((double)(x >> 11) / 9007199254740992.0);
}

static void axis_of(const wfs_pose_t *p, int k, double out[3]) {
    double e[3] = {0, 0, 0};
    e[k] = 1.0;
    math3d_rotate_v3(p->q, e, out);
}

/* The tool of kin.c is the grasp convention: z down at home, and the same tool frame at every
 * configuration is the hand frame (link 7 turned by a fixed rotation, shifted along link 7's
 * z by 0.219258 m), with y along the line from the right fingertip to the left. */
static void test_tool_frame_is_the_hand_frame(void) {
    wfs_pose_t f[WFS_KIN_NFRAMES], tool;
    kin_compute_frames(HOME, f);
    kin_compute_tool(HOME, &tool);
    double z[3];
    axis_of(&tool, 2, z);
    CHECK_NEAR(z[0], 0.0, 1e-4);
    CHECK_NEAR(z[1], 0.0, 1e-4);
    CHECK_NEAR(z[2], -1.0, 1e-4);
    CHECK_NEAR(math3d_dist_v3(tool.p, f[WFS_KIN_NFRAMES - 1].p), 0.0, 1e-12);

    const wfs_arm_capsule_def_t *left = &WFS_ARM_CAPSULES[WFS_ARM_NCAPSULES - 2];
    const wfs_arm_capsule_def_t *right = &WFS_ARM_CAPSULES[WFS_ARM_NCAPSULES - 1];
    for (int k = 0; k < 20; k++) {
        double q[7];
        for (int j = 0; j < 7; j++) {
            q[j] = rnd(WFS_ARM_Q_MIN[j], WFS_ARM_Q_MAX[j]);
        }
        kin_compute_frames(q, f);
        kin_compute_tool(q, &tool);
        double z7[3], zt[3], yt[3], expect[3], d[3];
        axis_of(&f[7], 2, z7);
        axis_of(&tool, 2, zt);
        axis_of(&tool, 1, yt);
        CHECK_NEAR(math3d_dist_v3(z7, zt), 0.0, 1e-9);              /* z out of the gripper */
        math3d_axpy_v3(f[7].p, 0.219258, z7, expect);
        CHECK_NEAR(math3d_dist_v3(expect, tool.p), 0.0, 1e-6);       /* 0.219258 m from link 7 */
        /* y from right fingertip to left fingertip, both fitted on frame 7 */
        double lc[3], rc[3];
        for (int i = 0; i < 3; i++) {
            lc[i] = 0.5 * (left->a[i] + left->b[i]);
            rc[i] = 0.5 * (right->a[i] + right->b[i]);
        }
        double lw[3], rw[3];
        math3d_apply_pose(&f[7], lc, lw);
        math3d_apply_pose(&f[7], rc, rw);
        math3d_sub_v3(lw, rw, d);
        math3d_normalize_v3(d);
        CHECK(math3d_dot_v3(d, yt) > cos(0.02));                     /* within about 1 degree */
        CHECK_NEAR(math3d_dot_v3(zt, yt), 0.0, 1e-9);
    }
}

/* Every grasp candidate of boxes and cylinders in front of the arm is reachable, and the tool
 * frame of the solution is the tool frame of the grasp. */
static void test_grasp_poses_are_reachable_through_ik(void) {
    const double ez[3] = {0, 0, 1};
    const double yaws[3] = {0.0, 0.5, -1.0};
    int reached = 0, total = 0;
    for (int shape = 0; shape < 2; shape++) {
        for (int k = 0; k < 3; k++) {
            wfs_object_t o = {0};
            o.shape = shape == 0 ? SHAPE_BOX : SHAPE_CYLINDER;
            if (shape == 0) {
                math3d_set_v3(o.size, 0.05, 0.04, 0.06);
            } else {
                math3d_set_v3(o.size, 0.025, 0.025, 0.08);
            }
            math3d_set_v3(o.pose.p, 0.45, 0.10 * (k - 1), 0.04);
            math3d_make_quat(ez, yaws[k], o.pose.q);
            wfs_grasp_t g[WFS_GRASP_CANDIDATES];
            int n = grasp_list_candidates(&o, 0.0, g);
            CHECK(n > 0);
            for (int i = 0; i < n; i++) {
                double q[7];
                wfs_ik_result_t res;
                total++;
                if (ik_solve_pose(&g[i].tool, HOME, q, &res) != 0) {
                    continue;
                }
                reached++;
                wfs_pose_t got;
                kin_compute_tool(q, &got);
                CHECK(math3d_dist_v3(got.p, g[i].tool.p) <= WFS_IK_POS_TOL_M);
                CHECK(math3d_angle_quat(got.q, g[i].tool.q) <= WFS_IK_ROT_TOL_RAD);
                double yt[3];
                axis_of(&got, 1, yt);              /* the closing axis the arm really has */
                CHECK_NEAR(yt[0], cos(g[i].yaw_rad), 0.01);
                CHECK_NEAR(yt[1], sin(g[i].yaw_rad), 0.01);
            }
        }
    }
    CHECK(total > 10);
    CHECK_EQ_INT(reached, total);
    printf("grasp reach: %d of %d candidate poses solved\n", reached, total);
}

int main(void) {
    test_tool_frame_is_the_hand_frame();
    test_grasp_poses_are_reachable_through_ik();
    return UT_DONE();
}
