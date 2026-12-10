// SOURCES: qnx/plan/collide.c qnx/plan/kin.c qnx/common/math3d.c
/* The tools for putting an object down beside others: the gap between two boxes (collide.h,
 * collide_gap_obb_obb), the held object as a box (collide_make_held_box) and the arm check with
 * its own margin (collide_check_arm_with). All by hand-computed cases. */
#include "ut.h"
#include "../../qnx/plan/collide.h"
#include "math3d.h"

#define PI 3.14159265358979323846

static wfs_obb_t box_at(double x, double y, double z, double yaw, double hx, double hy, double hz) {
    const double ez[3] = {0, 0, 1};
    wfs_obb_t b = {{{x, y, z}, {1, 0, 0, 0}}, {hx, hy, hz}};
    math3d_make_quat(ez, yaw, b.pose.q);
    return b;
}

static void test_gap_of_aligned_boxes(void) {
    /* two 0.06 cubes, faces 0.010 apart along x: the referee's clearance */
    wfs_obb_t a = box_at(0, 0, 0, 0, 0.03, 0.03, 0.03);
    wfs_obb_t b = box_at(0.070, 0, 0, 0, 0.03, 0.03, 0.03);
    CHECK_NEAR(collide_gap_obb_obb(&a, &b), 0.010, 1e-12);
    CHECK_NEAR(collide_gap_obb_obb(&b, &a), 0.010, 1e-12);
    /* beside it diagonally: the larger of the two axis gaps, the footprint rule of the referee */
    wfs_obb_t c = box_at(0.070, 0.090, 0, 0, 0.03, 0.03, 0.03);
    CHECK_NEAR(collide_gap_obb_obb(&a, &c), 0.030, 1e-12);
    /* one on top of the other, 0.020 of air between them */
    wfs_obb_t d = box_at(0.01, -0.01, 0.08, 0, 0.02, 0.02, 0.02);
    CHECK_NEAR(collide_gap_obb_obb(&a, &d), 0.030, 1e-12);
}

static void test_gap_touching_and_overlapping(void) {
    wfs_obb_t a = box_at(0, 0, 0, 0, 0.03, 0.03, 0.03);
    wfs_obb_t touch = box_at(0.06, 0, 0, 0, 0.03, 0.03, 0.03);
    CHECK_NEAR(collide_gap_obb_obb(&a, &touch), 0.0, 1e-12);
    /* overlapping by 0.01 along x: the gap is minus the least way out, and a box inside another
     * is negative, whatever its place */
    wfs_obb_t over = box_at(0.05, 0, 0, 0, 0.03, 0.03, 0.03);
    CHECK_NEAR(collide_gap_obb_obb(&a, &over), -0.010, 1e-12);
    wfs_obb_t in = box_at(0, 0, 0, 0.3, 0.01, 0.01, 0.01);
    CHECK(collide_gap_obb_obb(&a, &in) < 0.0);
    CHECK(collide_gap_obb_obb(&in, &a) < 0.0);
}

static void test_gap_of_yawed_boxes(void) {
    /* a cube turned 45 degrees about z reaches 0.03 sqrt 2 along x: from the face of a cube at
     * 0.10 that leaves 0.10 - 0.03 - 0.0424264 */
    wfs_obb_t a = box_at(0, 0, 0, 0, 0.03, 0.03, 0.03);
    wfs_obb_t b = box_at(0.10, 0, 0, PI / 4, 0.03, 0.03, 0.03);
    CHECK_NEAR(collide_gap_obb_obb(&a, &b), 0.10 - 0.03 - 0.03 * sqrt(2.0), 1e-12);
    /* a long thin box turned 90 degrees is just a thin box along y */
    wfs_obb_t t = box_at(0.05, 0, 0, PI / 2, 0.10, 0.01, 0.01);
    CHECK_NEAR(collide_gap_obb_obb(&a, &t), 0.05 - 0.03 - 0.01, 1e-12);
}

/* Never above the true distance, which is never above a vertex's distance to the other box:
 * so for any pair, gap <= the smallest vertex-to-box distance both ways. 60 fixed pairs. */
static unsigned s_rng;
static double rnd(double lo, double hi) {
    s_rng = s_rng * 1103515245u + 12345u;
    return lo + (hi - lo) * (double)((s_rng >> 8) & 0xFFFFu) / 65535.0;
}
#define RND(lo, hi) rnd((lo), (hi))

static void test_gap_is_a_lower_bound(void) {
    s_rng = 12345u;
    for (int n = 0; n < 60; n++) {
        double ya = RND(0, PI), ax = RND(0.01, 0.05), ay = RND(0.01, 0.05), az = RND(0.01, 0.05);
        wfs_obb_t a = box_at(0, 0, 0, ya, ax, ay, az);
        wfs_obb_t b = box_at(RND(-0.2, 0.2), RND(-0.2, 0.2), RND(-0.05, 0.05), RND(0, PI),
                             RND(0.01, 0.05), RND(0.01, 0.05), RND(0.01, 0.05));
        double near = 1e9;
        for (int k = 0; k < 8; k++) {
            double ca[3] = {(k & 1 ? 1 : -1) * a.half[0], (k & 2 ? 1 : -1) * a.half[1],
                            (k & 4 ? 1 : -1) * a.half[2]}, pa[3];
            double cb[3] = {(k & 1 ? 1 : -1) * b.half[0], (k & 2 ? 1 : -1) * b.half[1],
                            (k & 4 ? 1 : -1) * b.half[2]}, pb[3];
            math3d_apply_pose(&a.pose, ca, pa);
            math3d_apply_pose(&b.pose, cb, pb);
            near = fmin(near, fmin(collide_dist_point_box(pa, &b), collide_dist_point_box(pb, &a)));
        }
        CHECK(collide_gap_obb_obb(&a, &b) <= near + 1e-12);
        CHECK_NEAR(collide_gap_obb_obb(&a, &b), collide_gap_obb_obb(&b, &a), 1e-12);
    }
}

/* A tool pose with z down at (0.4, 0.1, 0.2) turned 0.7 rad about the vertical. */
static wfs_pose_t tool_pose(void) {
    const double ex[3] = {1, 0, 0}, ez[3] = {0, 0, 1};
    double qz[4], qx[4];
    wfs_pose_t t = {{0.4, 0.1, 0.2}, {1, 0, 0, 0}};
    math3d_make_quat(ez, 0.7, qz);
    math3d_make_quat(ex, PI, qx);
    math3d_mul_quat(qz, qx, t.q);
    return t;
}

static void test_held_box_shapes(void) {
    wfs_pose_t tool = tool_pose();
    wfs_held_box_t h;
    wfs_object_t o = {0};
    /* a gear, r 0.03, h 0.02, with its centre 0.012 along the tool's z: round, so its box is
     * upright (along the bench axes) with half extents r, r, h / 2 */
    o.shape = SHAPE_CYLINDER;
    math3d_set_v3(o.size, 0.03, 0.03, 0.02);
    wfs_pose_t in_tool = {{0, 0, 0.012}, {1, 0, 0, 0}};
    math3d_compose_pose(&tool, &in_tool, &o.pose);
    CHECK_EQ_INT(collide_make_held_box(&o, &tool, &h), 0);
    CHECK_EQ_INT(h.upright, 1);
    CHECK_NEAR(h.box.half[0], 0.03, 1e-12);
    CHECK_NEAR(h.box.half[1], 0.03, 1e-12);
    CHECK_NEAR(h.box.half[2], 0.01, 1e-12);
    CHECK_NEAR(h.box.pose.p[2], 0.012, 1e-12);
    /* a bracket 0.04 x 0.06 x 0.05: its own half sizes, turned with the tool */
    o.shape = SHAPE_BOX;
    math3d_set_v3(o.size, 0.04, 0.06, 0.05);
    CHECK_EQ_INT(collide_make_held_box(&o, &tool, &h), 0);
    CHECK_EQ_INT(h.upright, 0);
    CHECK_NEAR(h.box.half[0], 0.02, 1e-12);
    CHECK_NEAR(h.box.half[1], 0.03, 1e-12);
    CHECK_NEAR(h.box.half[2], 0.025, 1e-12);
    /* a ball of 0.0165 */
    o.shape = SHAPE_SPHERE;
    math3d_set_v3(o.size, 0.0165, 0.0165, 0.0165);
    CHECK_EQ_INT(collide_make_held_box(&o, &tool, &h), 0);
    CHECK_EQ_INT(h.upright, 1);
    for (int i = 0; i < 3; i++) {
        CHECK_NEAR(h.box.half[i], 0.0165, 1e-12);
    }
    /* bad input */
    CHECK_EQ_INT(collide_make_held_box(NULL, &tool, &h), -1);
    CHECK_EQ_INT(collide_make_held_box(&o, NULL, &h), -1);
    CHECK_EQ_INT(collide_make_held_box(&o, &tool, NULL), -1);
    o.size[1] = 0.0;
    CHECK_EQ_INT(collide_make_held_box(&o, &tool, &h), -1);
}

/* The arm at a configuration where its hand is somewhere over the bench, a gear 40 mm tall held
 * at the tool point, and a slab below it: the gear's bottom is 0.010 above the slab (the
 * referee's clearance), the fingers' capsules 0.0148 (their round ends reach 0.0152 below the
 * tool point, arm_capsules.gen.h). */
static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};

static void test_check_with_margin_and_held_box(void) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(HOME, f);
    const wfs_pose_t *tool = &f[WFS_KIN_NFRAMES - 1];
    wfs_object_t gear = {0};
    gear.shape = SHAPE_CYLINDER;
    math3d_set_v3(gear.size, 0.03, 0.03, 0.04);
    gear.pose = *tool;
    wfs_held_box_t h;
    CHECK_EQ_INT(collide_make_held_box(&gear, tool, &h), 0);
    wfs_obb_t slab = box_at(tool->p[0], tool->p[1], tool->p[2] - 0.030 - 0.05, 0, 0.1, 0.1, 0.05);
    double d = 0.0;
    /* the gear's gap is 0.010, so the check blocks at a 15 mm margin and passes at 5 mm */
    CHECK_EQ_INT(collide_check_arm_with(f, NULL, &h, &slab, 1, NULL, 0.015, &d), COLLIDE_BLOCKED);
    CHECK_NEAR(d, 0.010, 1e-9);
    CHECK_EQ_INT(collide_check_arm_with(f, NULL, &h, &slab, 1, NULL, 0.005, &d), 0);
    CHECK_NEAR(d, 0.010, 1e-9);
    /* without the held box the nearest part is a finger, 0.0148 away: that is inside the default
     * 15 mm margin, clear at 10 mm */
    CHECK_EQ_INT(collide_check_arm_with(f, NULL, NULL, &slab, 1, NULL, 0.015, &d),
                 COLLIDE_BLOCKED);
    CHECK_EQ_INT(collide_check_arm_with(f, NULL, NULL, &slab, 1, NULL, 0.010, &d), 0);
    CHECK(d > 0.0147 && d < 0.0149);
    /* a gear looks the same whichever way the wrist is turned: its box stays along the bench
     * axes, so the gap does not change with the tool's yaw */
    wfs_pose_t fr2[WFS_KIN_NFRAMES];
    for (int i = 0; i < WFS_KIN_NFRAMES; i++) {
        fr2[i] = f[i];
    }
    const double ez[3] = {0, 0, 1};
    double qz[4];
    math3d_make_quat(ez, 0.6, qz);
    math3d_mul_quat(qz, tool->q, fr2[WFS_KIN_NFRAMES - 1].q);
    wfs_obb_t beside = box_at(tool->p[0] + 0.070, tool->p[1], tool->p[2], 0, 0.03, 0.03, 0.03);
    double d1, d2;
    collide_check_arm_with(f, NULL, &h, &beside, 1, NULL, 0.0, &d1);
    collide_check_arm_with(fr2, NULL, &h, &beside, 1, NULL, 0.0, &d2);
    CHECK_NEAR(d1, d2, 1e-9);
    /* the default margin gives what collide_check_arm gives */
    CHECK_EQ_INT(collide_check_arm_with(f, NULL, NULL, &slab, 1, NULL, WFS_COLLISION_MARGIN_M,
                                        NULL),
                 collide_check_arm(f, &slab, 1, NULL));
}

int main(void) {
    test_gap_of_aligned_boxes();
    test_gap_touching_and_overlapping();
    test_gap_of_yawed_boxes();
    test_gap_is_a_lower_bound();
    test_held_box_shapes();
    test_check_with_margin_and_held_box();
    return UT_DONE();
}
