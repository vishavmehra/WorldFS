// SOURCES: qnx/plan/collide.c qnx/plan/kin.c qnx/common/math3d.c
/* The held-object capsule: its shape from hand-computed objects, its enclosure of the object,
 * and its use in collide_check_arm_held against obstacles. */
#include "ut.h"
#include "../../qnx/plan/collide.h"
#include "../../qnx/plan/arm_capsules.gen.h"
#include "math3d.h"

#define PI 3.14159265358979323846

static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};

/* A grasp pose with tool z down at a made-up place. */
static wfs_pose_t tool_pose(void) {
    const double ex[3] = {1, 0, 0}, ez[3] = {0, 0, 1};
    double qz[4], qx[4];
    wfs_pose_t t = {{0.4, 0.1, 0.2}, {1, 0, 0, 0}};
    math3d_make_quat(ez, 0.7, qz);
    math3d_make_quat(ex, PI, qx);
    math3d_mul_quat(qz, qx, t.q);
    return t;
}

/* The object, as the scene would hold it, so that its pose in the tool frame is `in_tool`. */
static wfs_object_t object_in_tool(uint32_t shape, double s0, double s1, double s2,
                                   const wfs_pose_t *tool, const wfs_pose_t *in_tool) {
    wfs_object_t o = {0};
    o.shape = shape;
    math3d_set_v3(o.size, s0, s1, s2);
    math3d_compose_pose(tool, in_tool, &o.pose);
    return o;
}

static wfs_pose_t pose_xyz_rot(double x, double y, double z, const double axis[3], double ang) {
    wfs_pose_t p = {{x, y, z}, {1, 0, 0, 0}};
    math3d_make_quat(axis, ang, p.q);
    return p;
}

static void test_sphere_is_a_point(void) {
    const double ez[3] = {0, 0, 1};
    wfs_pose_t tool = tool_pose(), at = pose_xyz_rot(0, 0, 0.05, ez, 0.0);
    wfs_object_t o = object_in_tool(SHAPE_SPHERE, 0.03, 0.03, 0.03, &tool, &at);
    wfs_capsule_t c;
    CHECK_EQ_INT(collide_make_held_capsule(&o, &tool, &c), 0);
    for (int i = 0; i < 3; i++) {
        CHECK_NEAR(c.a[i], i == 2 ? 0.05 : 0.0, 1e-12);
        CHECK_NEAR(c.b[i], c.a[i], 1e-12);
    }
    CHECK_NEAR(c.r, 0.03, 1e-12);
}

/* Box 0.10 x 0.04 x 0.06: half sizes 0.05, 0.02, 0.03, so the cross-section radius about the
 * long axis is rho = sqrt(0.02^2 + 0.03^2). A capsule of half length L needs
 * R^2 = rho^2 + (0.05 - L)^2. Of L = 0.05 k / 16 the least volume is at k = 13:
 * L = 0.040625, R = sqrt(0.0013 + 0.009375^2) = 0.0372544041. */
static void test_box_capsule(void) {
    const double ez[3] = {0, 0, 1};
    wfs_pose_t tool = tool_pose(), at = pose_xyz_rot(0.01, 0, 0.05, ez, PI / 2);
    wfs_object_t o = object_in_tool(SHAPE_BOX, 0.10, 0.04, 0.06, &tool, &at);
    wfs_capsule_t c;
    CHECK_EQ_INT(collide_make_held_capsule(&o, &tool, &c), 0);
    /* the box's long x axis turned a quarter turn: it lies along tool y */
    CHECK_NEAR(c.a[0], 0.01, 1e-12);
    CHECK_NEAR(c.b[0], 0.01, 1e-12);
    CHECK_NEAR(c.a[1], -0.040625, 1e-12);
    CHECK_NEAR(c.b[1], 0.040625, 1e-12);
    CHECK_NEAR(c.a[2], 0.05, 1e-12);
    CHECK_NEAR(c.b[2], 0.05, 1e-12);
    CHECK_NEAR(c.r, 0.0372544041, 1e-9);
    /* all eight corners are inside, and every one of them touches the capsule surface */
    for (int s = 0; s < 8; s++) {
        double corner[3] = {(s & 1 ? 0.05 : -0.05), (s & 2 ? 0.02 : -0.02),
                            (s & 4 ? 0.03 : -0.03)}, p[3];
        math3d_apply_pose(&at, corner, p);
        CHECK_NEAR(collide_dist_point_seg(p, c.a, c.b, NULL), c.r, 1e-12);
    }
    /* no worse than the two extremes it was chosen from */
    double rho2 = 0.02 * 0.02 + 0.03 * 0.03;
    double r0 = sqrt(rho2 + 0.05 * 0.05), v0 = (4.0 / 3.0) * r0 * r0 * r0;
    double r1 = sqrt(rho2), v1 = 2 * 0.05 * r1 * r1 + (4.0 / 3.0) * r1 * r1 * r1;
    double vc = 2 * 0.040625 * c.r * c.r + (4.0 / 3.0) * c.r * c.r * c.r;
    CHECK(vc < v0 && vc < v1);
}

/* Cylinder r 0.02, h 0.10, its axis turned from z to tool y: rho = 0.02, a = 0.05. Of
 * L = 0.05 k / 16 the least volume is at k = 15: L = 0.046875, R = sqrt(0.0004 + 0.003125^2)
 * = 0.0202426684, a hair over the cylinder's own radius, with shorter caps. */
static void test_cylinder_capsule(void) {
    const double ex[3] = {1, 0, 0};
    wfs_pose_t tool = tool_pose(), at = pose_xyz_rot(0.01, 0, 0.04, ex, -PI / 2);
    wfs_object_t o = object_in_tool(SHAPE_CYLINDER, 0.02, 0.02, 0.10, &tool, &at);
    wfs_capsule_t c;
    CHECK_EQ_INT(collide_make_held_capsule(&o, &tool, &c), 0);
    CHECK_NEAR(c.a[0], 0.01, 1e-12);
    CHECK_NEAR(c.a[1], -0.046875, 1e-12);
    CHECK_NEAR(c.a[2], 0.04, 1e-12);
    CHECK_NEAR(c.b[0], 0.01, 1e-12);
    CHECK_NEAR(c.b[1], 0.046875, 1e-12);
    CHECK_NEAR(c.b[2], 0.04, 1e-12);
    CHECK_NEAR(c.r, 0.0202426684, 1e-9);
    /* the rim of both end faces, at the four compass points, is on or inside the capsule */
    for (int s = 0; s < 8; s++) {
        double ang = (s & 3) * PI / 2, z = (s & 4) ? 0.05 : -0.05;
        double rim[3] = {0.02 * cos(ang), 0.02 * sin(ang), z}, p[3];
        math3d_apply_pose(&at, rim, p);
        CHECK(collide_dist_point_seg(p, c.a, c.b, NULL) <= c.r + 1e-12);
    }
}

static void test_bad_input(void) {
    wfs_pose_t tool = tool_pose();
    wfs_object_t o = {0};
    wfs_capsule_t c;
    o.shape = SHAPE_BOX;
    math3d_set_v3(o.size, 0.1, 0.1, 0.1);
    o.pose = tool;
    CHECK_EQ_INT(collide_make_held_capsule(NULL, &tool, &c), -1);
    CHECK_EQ_INT(collide_make_held_capsule(&o, NULL, &c), -1);
    CHECK_EQ_INT(collide_make_held_capsule(&o, &tool, NULL), -1);
    o.shape = 7;
    CHECK_EQ_INT(collide_make_held_capsule(&o, &tool, &c), -1);
    o.shape = SHAPE_BOX;
    o.size[1] = 0.0;
    CHECK_EQ_INT(collide_make_held_capsule(&o, &tool, &c), -1);
    o.size[1] = -0.02;
    CHECK_EQ_INT(collide_make_held_capsule(&o, &tool, &c), -1);
    o.size[1] = NAN;
    CHECK_EQ_INT(collide_make_held_capsule(&o, &tool, &c), -1);
}

/* A floor box under the hand at home. The held capsule hangs 0.06 m below the tool point
 * (tool z is down at home) with radius 0.03, so its lowest point is 0.09 m under the tool. */
static void test_clearance_against_a_box(void) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(HOME, f);
    const wfs_pose_t *tool = &f[WFS_KIN_NFRAMES - 1];
    wfs_capsule_t held = {{0, 0, 0}, {0, 0, 0.06}, 0.03};
    double d = 0.0;
    wfs_obb_t floor = {{{tool->p[0], tool->p[1], tool->p[2] - 0.21 - 0.05}, {1, 0, 0, 0}},
                       {0.1, 0.1, 0.05}};
    /* top face 0.21 under the tool; segment end 0.06 under it; radius 0.03: clearance 0.12 */
    CHECK_EQ_INT(collide_check_arm_held(f, &held, &floor, 1, &d), 0);
    CHECK_NEAR(d, 0.12, 1e-6);
    /* without the held object the hand is further away: fingertips are about 0.2 above it */
    CHECK_EQ_INT(collide_check_arm(f, &floor, 1, &d), 0);
    CHECK(d > 0.19);
    /* raise the floor to 0.010 clearance: inside the 0.015 margin, held object blocks the move
     * while the bare arm does not */
    floor.pose.p[2] = tool->p[2] - 0.06 - 0.03 - 0.010 - 0.05;
    CHECK_EQ_INT(collide_check_arm_held(f, &held, &floor, 1, &d), COLLIDE_BLOCKED);
    CHECK_NEAR(d, 0.010, 1e-6);
    CHECK_EQ_INT(collide_check_arm(f, &floor, 1, &d), 0);
    /* just outside the margin it is clear again */
    floor.pose.p[2] = tool->p[2] - 0.06 - 0.03 - 0.016 - 0.05;
    CHECK_EQ_INT(collide_check_arm_held(f, &held, &floor, 1, &d), 0);
    CHECK_NEAR(d, 0.016, 1e-6);
    /* with no obstacle nothing is measured */
    CHECK_EQ_INT(collide_check_arm_held(f, &held, NULL, 0, &d), 0);
    CHECK(d > 1e8);
}

/* The object sits in the gripper, so it overlaps the fingers by design. That is not a
 * collision, and neither is it a self-collision. */
static void test_held_object_overlaps_fingers_freely(void) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(HOME, f);
    wfs_capsule_t held = {{0, 0, -0.03}, {0, 0, -0.03}, 0.05}, w;
    const wfs_arm_capsule_def_t *fin = &WFS_ARM_CAPSULES[WFS_ARM_NCAPSULES - 1];
    wfs_capsule_t finger;
    math3d_apply_pose(&f[WFS_KIN_NFRAMES - 1], held.a, w.a);
    w.b[0] = w.a[0]; w.b[1] = w.a[1]; w.b[2] = w.a[2];
    w.r = held.r;
    math3d_apply_pose(&f[fin->frame], fin->a, finger.a);
    math3d_apply_pose(&f[fin->frame], fin->b, finger.b);
    finger.r = fin->r;
    CHECK(collide_clear_capsule_capsule(&w, &finger) < -0.01);   /* it does overlap a finger */
    double d = 0.0;
    CHECK_EQ_INT(collide_check_arm_held(f, &held, NULL, 0, &d), 0);
    CHECK_EQ_INT(collide_check_arm_held(f, &held, NULL, 0, NULL), 0);
}

int main(void) {
    test_sphere_is_a_point();
    test_box_capsule();
    test_cylinder_capsule();
    test_bad_input();
    test_clearance_against_a_box();
    test_held_object_overlaps_fingers_freely();
    return UT_DONE();
}
