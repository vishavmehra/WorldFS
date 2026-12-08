// SOURCES: qnx/plan/collide.c
/* collide_check_arm: the arm's capsule table placed by caller-supplied frames, checked against
 * oriented boxes. Frames here are made up (no kinematics): frame i is turned 30 degrees about
 * x and moved to (10 i, 0, 0.2 i), so the capsules are far apart and a big slab above them has
 * a clearance that can be worked out from the table with plain trigonometry. */
#include <stdint.h>

#include "ut.h"
#include "../../qnx/plan/collide.h"
#include "../../qnx/plan/arm_capsules.gen.h"
#include "math3d.h"

#define TILT_RAD 0.5235987755982988   /* 30 degrees */

static void make_frames(wfs_pose_t frames[WFS_KIN_NFRAMES]) {
    const double xaxis[3] = {1, 0, 0};
    for (int i = 0; i < WFS_KIN_NFRAMES; i++) {
        math3d_set_v3(frames[i].p, 10.0 * i, 0.0, 0.2 * i);
        math3d_make_quat(xaxis, TILT_RAD, frames[i].q);
    }
}

/* Height of a point of a capsule, in the bench frame, worked out by hand: R_x(30deg) then
 * the frame's translation. */
static double world_z(const wfs_arm_capsule_def_t *c, const double v[3]) {
    return 0.2 * c->frame + sin(TILT_RAD) * v[1] + cos(TILT_RAD) * v[2];
}

static void world_pt(const wfs_arm_capsule_def_t *c, const double v[3], double o[3]) {
    o[0] = 10.0 * c->frame + v[0];
    o[1] = cos(TILT_RAD) * v[1] - sin(TILT_RAD) * v[2];
    o[2] = world_z(c, v);
}

static wfs_obb_t slab(double bottom_z) {
    wfs_obb_t s;
    math3d_set_v3(s.pose.p, 0, 0, bottom_z + 0.5);
    math3d_identity_quat(s.pose.q);
    math3d_set_v3(s.half, 500, 500, 0.5);
    return s;
}

/* Highest point of any moving capsule, including its radius. */
static double highest(void) {
    double top = -1e9;
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        const wfs_arm_capsule_def_t *c = &WFS_ARM_CAPSULES[i];
        if (c->frame == 0) {
            continue;
        }
        double za = world_z(c, c->a) + c->r, zb = world_z(c, c->b) + c->r;
        top = fmax(top, fmax(za, zb));
    }
    return top;
}

static void test_slab_clearance(void) {
    wfs_pose_t frames[WFS_KIN_NFRAMES];
    make_frames(frames);
    double top = highest(), d;
    double m = WFS_COLLISION_MARGIN_M;

    wfs_obb_t above = slab(top + m + 0.0005);          /* just outside the margin */
    CHECK_EQ_INT(collide_check_arm(frames, &above, 1, &d), 0);
    CHECK_NEAR(d, m + 0.0005, 1e-9);

    wfs_obb_t inside = slab(top + m - 0.0005);         /* just inside the margin */
    CHECK_EQ_INT(collide_check_arm(frames, &inside, 1, &d), -1);
    CHECK_NEAR(d, m - 0.0005, 1e-9);

    wfs_obb_t deep = slab(top - 0.05);                 /* overlapping */
    CHECK_EQ_INT(collide_check_arm(frames, &deep, 1, &d), -1);
    CHECK(d < 0.0);

    CHECK_EQ_INT(collide_check_arm(frames, &above, 1, NULL), 0);   /* NULL output allowed */
}

static void test_no_obstacles(void) {
    wfs_pose_t frames[WFS_KIN_NFRAMES];
    make_frames(frames);
    double d = 0.0;
    CHECK_EQ_INT(collide_check_arm(frames, NULL, 0, &d), 0);
    CHECK(d > 1e8);
}

/* A tiny box on one capsule's axis end: clearance is exactly -r, from that capsule. The
 * pruning must not skip it. */
static void test_hit_one_link(void) {
    wfs_pose_t frames[WFS_KIN_NFRAMES];
    make_frames(frames);
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        const wfs_arm_capsule_def_t *c = &WFS_ARM_CAPSULES[i];
        if (c->frame == 0) {
            continue;
        }
        wfs_obb_t tiny;
        world_pt(c, c->a, tiny.pose.p);
        math3d_identity_quat(tiny.pose.q);
        math3d_set_v3(tiny.half, 0.001, 0.001, 0.001);
        double d = 0.0;
        CHECK_EQ_INT(collide_check_arm(frames, &tiny, 1, &d), -1);
        CHECK_NEAR(d, -c->r, 1e-9);
    }
}

/* The base never moves, so an obstacle touching only the base capsule does not block. */
static void test_base_is_skipped(void) {
    wfs_pose_t frames[WFS_KIN_NFRAMES];
    make_frames(frames);
    wfs_obb_t on_base;
    math3d_set_v3(on_base.pose.p, 0, 0, 0);
    math3d_identity_quat(on_base.pose.q);
    math3d_set_v3(on_base.half, 0.5, 0.5, 0.5);
    double d = 0.0;
    CHECK_EQ_INT(collide_check_arm(frames, &on_base, 1, &d), 0);
    CHECK(d > 1.0);
}

/* The minimum is taken over every obstacle, not just the first or the last. */
static void test_many_obstacles(void) {
    wfs_pose_t frames[WFS_KIN_NFRAMES];
    make_frames(frames);
    double top = highest(), d;
    wfs_obb_t obs[3] = {slab(top + 0.5), slab(top + 0.03), slab(top + 0.2)};
    CHECK_EQ_INT(collide_check_arm(frames, obs, 3, &d), 0);
    CHECK_NEAR(d, 0.03, 1e-9);
    obs[0] = slab(top + 0.01);
    CHECK_EQ_INT(collide_check_arm(frames, obs, 3, &d), -1);
    CHECK_NEAR(d, 0.01, 1e-9);
}

static void test_table_sane(void) {
    CHECK(WFS_ARM_NCAPSULES >= 8);
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        const wfs_arm_capsule_def_t *c = &WFS_ARM_CAPSULES[i];
        CHECK(c->frame >= 0 && c->frame <= WFS_ARM_NJOINTS);
        CHECK(c->r > 0.0 && c->r < 0.2);
    }
}

int main(void) {
    test_table_sane();
    test_slab_clearance();
    test_no_obstacles();
    test_hit_one_link();
    test_base_is_skipped();
    test_many_obstacles();
    return UT_DONE();
}
