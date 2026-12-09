// SOURCES: qnx/plan/collide.c qnx/plan/kin.c qnx/common/math3d.c
/* Contact stages: the hand, the fingers and the held object may be next to the support, the
 * links may not, and the lowest fingertip is found exactly. */
#include "ut.h"
#include "../../qnx/plan/collide.h"
#include "../../qnx/plan/arm_capsules.gen.h"
#include "math3d.h"

#define PI 3.14159265358979323846

static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};

/* Home: tool z points straight down, so the lowest fingertip is the fingertip of the model,
 * WFS_ARM_FINGERTIP_BELOW_TOOL_M = 0.009358 below the tool point (the tool point is the pad
 * centre, tests/gen_kin.py). The finger capsule (table) reaches further: far end at z
 * 0.206633963 on link 7, radius 0.018501472, tool point 0.2099 from link 7, so its round end is
 * 0.015235435 below the tool point; the function takes the 0.005877 the end is past the tip
 * off that. */
static void test_lowest_finger_z(void) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(HOME, f);
    CHECK_NEAR(collide_lowest_finger_z(f), f[WFS_KIN_NFRAMES - 1].p[2] - 0.009358, 1e-5);
    /* the finger tilted to lie on its side: the lowest point is then a radius under the axis,
     * found from the far end and the near end alike */
    wfs_pose_t g[WFS_KIN_NFRAMES];
    for (int i = 0; i < WFS_KIN_NFRAMES; i++) {
        g[i] = f[i];
    }
    const double qid[4] = {1, 0, 0, 0};
    for (int i = 0; i < 4; i++) {
        g[7].q[i] = qid[i];                        /* link 7 axes = bench axes */
    }
    math3d_set_v3(g[7].p, 0.0, 0.0, 1.0);
    double lo = 1.0e9;
    for (int i = WFS_ARM_FIRST_FINGER_CAPSULE; i < WFS_ARM_NCAPSULES; i++) {
        double za = 1.0 + WFS_ARM_CAPSULES[i].a[2], zb = 1.0 + WFS_ARM_CAPSULES[i].b[2];
        lo = fmin(lo, fmin(za, zb) - WFS_ARM_CAPSULES[i].r);
    }
    CHECK_NEAR(collide_lowest_finger_z(g), lo, 1e-12);
    CHECK_NEAR(lo, 1.0 + 0.168065800 - 0.018501472, 1e-9);   /* near end, a radius below */
}

static wfs_obb_t box_at(const wfs_pose_t *pose, double hx, double hy, double hz) {
    wfs_obb_t b = {*pose, {hx, hy, hz}};
    return b;
}

/* A box 0.02 thick that covers both fingers (along the tool y axis, 0.07 each way) but nothing
 * else: the hand is 0.032 clear of it, further than the margin. As an obstacle it blocks;
 * as the support it does not. */
static void test_fingers_may_touch_the_support(void) {
    wfs_pose_t f[WFS_KIN_NFRAMES], tool;
    kin_compute_frames(HOME, f);
    tool = f[WFS_KIN_NFRAMES - 1];
    wfs_obb_t box = box_at(&tool, 0.01, 0.07, 0.01);
    double d = 0.0;
    CHECK_EQ_INT(collide_check_arm_held(f, NULL, &box, 1, &d), COLLIDE_BLOCKED);
    CHECK(d < 0.0);
    CHECK_EQ_INT(collide_check_arm_contact(f, NULL, NULL, 0, &box, &d), 0);
    CHECK(d > WFS_COLLISION_MARGIN_M && d < 1.0e8);  /* the links are measured against it */
    CHECK_EQ_INT(collide_check_arm_contact(f, NULL, &box, 1, NULL, NULL), COLLIDE_BLOCKED);
    /* a far obstacle changes nothing */
    wfs_pose_t far = {{3, 3, 3}, {1, 0, 0, 0}};
    wfs_obb_t other = box_at(&far, 0.1, 0.1, 0.1);
    CHECK_EQ_INT(collide_check_arm_contact(f, NULL, &other, 1, &box, &d), 0);
}

/* The hand's own capsule is let past too. A 0.02 cube on link 7's frame at (0.0918, 0.0911,
 * 0.1313): 0.0071 beyond the end of the hand capsule (0.0508, 0.0501, 0.1313) along the
 * diagonal, which has a radius of 0.0484, so it dips 0.003 into the hand; link 7's capsule and
 * the fingers stay further than the margin from it (asserted below). */
static void test_hand_may_touch_the_support(void) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(HOME, f);
    const double local[3] = {0.0918, 0.0911, 0.1313};
    wfs_pose_t at = {{0, 0, 0}, {0, 0, 0, 0}};
    math3d_apply_pose(&f[7], local, at.p);
    for (int i = 0; i < 4; i++) {
        at.q[i] = f[7].q[i];
    }
    wfs_obb_t box = box_at(&at, 0.01, 0.01, 0.01);
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        wfs_capsule_t c;
        math3d_apply_pose(&f[WFS_ARM_CAPSULES[i].frame], WFS_ARM_CAPSULES[i].a, c.a);
        math3d_apply_pose(&f[WFS_ARM_CAPSULES[i].frame], WFS_ARM_CAPSULES[i].b, c.b);
        c.r = WFS_ARM_CAPSULES[i].r;
        double clear = collide_clear_capsule_box(&c, &box);
        if (i == WFS_ARM_FIRST_HAND_CAPSULE) {
            CHECK(clear < 0.0);                        /* the hand is in it */
        } else if (WFS_ARM_CAPSULES[i].frame != 0) {
            CHECK(clear > WFS_COLLISION_MARGIN_M);     /* nothing else is near */
        }
    }
    CHECK_EQ_INT(collide_check_arm_held(f, NULL, &box, 1, NULL), COLLIDE_BLOCKED);
    CHECK_EQ_INT(collide_check_arm_contact(f, NULL, NULL, 0, &box, NULL), 0);
}

/* A link is never let past the support. */
static void test_links_may_not_touch_the_support(void) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(HOME, f);
    const wfs_arm_capsule_def_t *c5 = &WFS_ARM_CAPSULES[5];
    double a[3];
    math3d_apply_pose(&f[c5->frame], c5->a, a);
    wfs_pose_t at = {{a[0], a[1], a[2]}, {1, 0, 0, 0}};
    wfs_obb_t box = box_at(&at, 0.01, 0.01, 0.01);
    double d = 0.0;
    CHECK_EQ_INT(collide_check_arm_contact(f, NULL, NULL, 0, &box, &d), COLLIDE_BLOCKED);
    CHECK(d < 0.0);
}

/* The held object is let past the support; as an ordinary obstacle it is not. */
static void test_held_object_may_touch_the_support(void) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(HOME, f);
    const wfs_pose_t *tool = &f[WFS_KIN_NFRAMES - 1];
    wfs_capsule_t held = {{0, 0, 0.05}, {0, 0, 0.09}, 0.03};
    double p[3], q[3] = {0, 0, 0.07};
    math3d_apply_pose(tool, q, p);
    wfs_pose_t at = {{p[0], p[1], p[2]}, {1, 0, 0, 0}};
    wfs_obb_t box = box_at(&at, 0.1, 0.1, 0.01);        /* the capsule's middle is inside it */
    CHECK_EQ_INT(collide_check_arm_held(f, &held, &box, 1, NULL), COLLIDE_BLOCKED);
    CHECK_EQ_INT(collide_check_arm_contact(f, &held, NULL, 0, &box, NULL), 0);
}

/* Highest point of a box: half sizes 0.1, 0.2, 0.05 at z 0.3. Upright: 0.35. Turned 90 degrees
 * about x, the 0.2 half size is vertical: 0.5. At 45 degrees: 0.3 + (0.2 + 0.05) cos 45. */
static void test_box_top(void) {
    const double ex[3] = {1, 0, 0};
    wfs_obb_t b = {{{1.0, 2.0, 0.3}, {1, 0, 0, 0}}, {0.1, 0.2, 0.05}};
    CHECK_NEAR(collide_box_top_z(&b), 0.35, 1e-12);
    math3d_make_quat(ex, PI / 2, b.pose.q);
    CHECK_NEAR(collide_box_top_z(&b), 0.5, 1e-12);
    math3d_make_quat(ex, PI / 4, b.pose.q);
    CHECK_NEAR(collide_box_top_z(&b), 0.3 + 0.25 * sqrt(0.5), 1e-12);
}

int main(void) {
    test_lowest_finger_z();
    test_fingers_may_touch_the_support();
    test_hand_may_touch_the_support();
    test_links_may_not_touch_the_support();
    test_held_object_may_touch_the_support();
    test_box_top();
    return UT_DONE();
}
