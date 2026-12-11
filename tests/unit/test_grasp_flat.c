// SOURCES: qnx/plan/grasp.c
/* Grasp height for objects that stand on a surface. The lowest fingertip hangs 0.009358 m
 * below the tool point (the fingertip of the model, WFS_ARM_FINGERTIP_BELOW_TOOL_M: the tool
 * point is the pad centre, 0.2099 from link 7). The tool point must be that far above the
 * surface plus WFS_GRASP_FINGER_CLEAR_M (0.003) plus the IK tolerance's room,
 * 0.0005 + 0.069948193 * 0.0087 = 0.001108544 m (0.069948193 m: the fingertip capsule's
 * farthest point from the tool point, the end (0.036426581, 0.036182901, 0.206633963) at
 * 0.051446721 m plus the radius): 0.0135 m over the surface. */
#include "ut.h"
#include "../../qnx/plan/grasp.h"
#include "math3d.h"

#define BELOW_M   0.009358000
#define SLACK_M   (0.0005 + 0.06994819323 * 0.0087)
#define LIFT_M    (BELOW_M + 0.003 + SLACK_M)

static wfs_object_t box_on(double top_of_support, double h) {
    wfs_object_t o = {0};
    o.shape = SHAPE_BOX;
    math3d_set_v3(o.size, 0.05, 0.04, h);
    math3d_set_v3(o.pose.p, 0.4, 0.0, top_of_support + 0.5 * h);
    o.pose.q[0] = 1.0;
    return o;
}

/* A 20 mm object (the warehouse's gear): middle height would be 10 mm up, the fingertips would be
 * 9.4 mm under the tool point, 0.6 mm over the surface. The tool point goes to 13.47 mm up
 * instead, 6.53 mm of the object is between the fingers. */
static void test_flat_object_is_held_high(void) {
    wfs_object_t o = box_on(0.12, 0.02);
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    CHECK_EQ_INT(grasp_list_candidates_on(&o, 0.0, 0.12, g), 2);
    CHECK_NEAR(g[0].tool.p[2], 0.12 + LIFT_M, 1e-9);
    CHECK_NEAR(g[0].depth_m, 0.14 - (0.12 + LIFT_M), 1e-9);
    CHECK(g[0].depth_m >= WFS_GRASP_MIN_DEPTH_M);
    CHECK_NEAR(g[0].tool.p[0], 0.4, 1e-12);
    CHECK_NEAR(g[0].width_m, 0.04, 1e-12);       /* margin 0.035 across y beats 0.030 across x */
    /* the lowest fingertip is then above the surface by the clearance plus the room */
    CHECK_NEAR(g[0].tool.p[2] - BELOW_M - 0.12, WFS_GRASP_FINGER_CLEAR_M + SLACK_M, 1e-9);
}

static void test_too_flat_is_refused(void) {
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    wfs_object_t five = box_on(0.12, 0.005);
    CHECK_EQ_INT(grasp_list_candidates_on(&five, 0.0, 0.12, g), 0);
    wfs_object_t twelve = box_on(0.12, 0.012);
    CHECK_EQ_INT(grasp_list_candidates_on(&twelve, 0.0, 0.12, g), 0);   /* under the lifted tool */
    wfs_object_t fifteen = box_on(0.12, 0.015);
    CHECK_EQ_INT(grasp_list_candidates_on(&fifteen, 0.0, 0.12, g), 0);   /* 1.5 mm of depth */
    wfs_object_t twenty = box_on(0.12, 0.02);
    CHECK(grasp_list_candidates_on(&twenty, 0.0, 0.12, g) > 0);
    /* the least height with a grasp: the top must be MIN_DEPTH above the lifted tool point */
    wfs_object_t edge = box_on(0.12, LIFT_M + WFS_GRASP_MIN_DEPTH_M + 1e-6);
    CHECK(grasp_list_candidates_on(&edge, 0.0, 0.12, g) > 0);
    wfs_object_t under = box_on(0.12, LIFT_M + WFS_GRASP_MIN_DEPTH_M - 1e-6);
    CHECK_EQ_INT(grasp_list_candidates_on(&under, 0.0, 0.12, g), 0);
}

/* Taller objects keep the old height: middle of the object, whatever the support. */
static void test_tall_object_unchanged(void) {
    wfs_object_t o = box_on(0.12, 0.06);
    wfs_grasp_t a[WFS_GRASP_CANDIDATES], b[WFS_GRASP_CANDIDATES];
    int na = grasp_list_candidates_on(&o, 0.3, 0.12, a);
    int nb = grasp_list_candidates(&o, 0.3, b);
    CHECK_EQ_INT(na, nb);
    CHECK_EQ_INT(na, 2);
    for (int i = 0; i < na; i++) {
        CHECK_NEAR(a[i].tool.p[2], 0.15, 1e-12);
        CHECK_NEAR(a[i].tool.p[2], b[i].tool.p[2], 0.0);
        CHECK_NEAR(a[i].depth_m, 0.03, 1e-12);
        CHECK_NEAR(a[i].yaw_rad, b[i].yaw_rad, 0.0);
    }
    /* no support given (NAN or -inf): exactly the old behaviour */
    CHECK_EQ_INT(grasp_list_candidates_on(&o, 0.3, NAN, a), nb);
    CHECK_NEAR(a[0].tool.p[2], b[0].tool.p[2], 0.0);
}

/* A 60 mm object sunk 5 mm into its support (support top 0.125, object bottom 0.12): the middle
 * (0.15) is above the fingertip limit (0.125 + 0.010 = 0.135), so it stays at the middle;
 * sunk 21 mm (support top 0.141): the limit 0.151 wins, 1 mm above the middle. */
static void test_sunk_object(void) {
    wfs_object_t o = box_on(0.12, 0.06);
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    CHECK(grasp_list_candidates_on(&o, 0.0, 0.125, g) > 0);
    CHECK_NEAR(g[0].tool.p[2], 0.15, 1e-12);
    CHECK(grasp_list_candidates_on(&o, 0.0, 0.141, g) > 0);
    CHECK_NEAR(g[0].tool.p[2], 0.141 + LIFT_M, 1e-9);
    CHECK_NEAR(g[0].depth_m, 0.18 - (0.141 + LIFT_M), 1e-9);
}

int main(void) {
    test_flat_object_is_held_high();
    test_too_flat_is_refused();
    test_tall_object_unchanged();
    test_sunk_object();
    return UT_DONE();
}
