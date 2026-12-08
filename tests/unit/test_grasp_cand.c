// SOURCES: qnx/plan/grasp.c
/* Grasp candidates for hand-computed objects. Gripper range from config.h: 0.005 to 0.08 m,
 * so a width w has margin min(w - 0.005, 0.08 - w). Depth fraction 0.5: the tool point sits
 * at the object's centre height for an upright object. */
#include "ut.h"
#include "../../qnx/plan/grasp.h"
#include "math3d.h"

#define PI 3.14159265358979323846

static wfs_object_t make_obj(uint32_t shape, double s0, double s1, double s2,
                             double x, double y, double z, double yaw) {
    wfs_object_t o = {0};
    const double zaxis[3] = {0, 0, 1};
    o.shape = shape;
    math3d_set_v3(o.size, s0, s1, s2);
    math3d_set_v3(o.pose.p, x, y, z);
    math3d_make_quat(zaxis, yaw, o.pose.q);
    return o;
}


/* The grasp's tool frame: z down, y along the closing axis at the stated yaw. */
static void check_tool(const wfs_grasp_t *g) {
    const double ez[3] = {0, 0, 1}, ey[3] = {0, 1, 0}, ex[3] = {1, 0, 0};
    double z[3], y[3], x[3];
    math3d_rotate_v3(g->tool.q, ez, z);
    math3d_rotate_v3(g->tool.q, ey, y);
    math3d_rotate_v3(g->tool.q, ex, x);
    CHECK_NEAR(z[0], 0.0, 1e-12);
    CHECK_NEAR(z[1], 0.0, 1e-12);
    CHECK_NEAR(z[2], -1.0, 1e-12);
    CHECK_NEAR(y[0], cos(g->yaw_rad), 1e-12);
    CHECK_NEAR(y[1], sin(g->yaw_rad), 1e-12);
    CHECK_NEAR(y[2], 0.0, 1e-12);
    CHECK_NEAR(x[0], -sin(g->yaw_rad), 1e-12);          /* right handed: x = y cross z */
    CHECK_NEAR(x[1], cos(g->yaw_rad), 1e-12);
}

static void test_box_axis_aligned(void) {
    /* 0.04 x 0.06 x 0.10, centre (0.5, 0.1, 0.3), yaw 0. Closing along x: width 0.04,
     * margin min(0.035, 0.040) = 0.035. Along y: width 0.06, margin min(0.055, 0.020) = 0.020. */
    wfs_object_t o = make_obj(SHAPE_BOX, 0.04, 0.06, 0.10, 0.5, 0.1, 0.3, 0.0);
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    CHECK_EQ_INT(grasp_list_candidates(&o, 0.2, g), 2);
    CHECK_NEAR(g[0].width_m, 0.04, 1e-12);
    CHECK_NEAR(g[0].margin_m, 0.035, 1e-12);
    CHECK_NEAR(g[0].yaw_rad, 0.0, 1e-12);
    CHECK_NEAR(g[1].width_m, 0.06, 1e-12);
    CHECK_NEAR(g[1].margin_m, 0.020, 1e-12);
    CHECK_NEAR(g[1].yaw_rad, PI / 2, 1e-12);            /* nearest wrist yaw 0.2 */
    CHECK_NEAR(g[0].depth_m, 0.05, 1e-12);               /* half of 0.10 */
    CHECK_NEAR(g[0].tool.p[0], 0.5, 1e-12);
    CHECK_NEAR(g[0].tool.p[1], 0.1, 1e-12);
    CHECK_NEAR(g[0].tool.p[2], 0.3, 1e-12);              /* top 0.35 minus 0.05 */
    check_tool(&g[0]);
    check_tool(&g[1]);
    /* the wrist yaw changes only which half-turn representative is returned */
    CHECK_EQ_INT(grasp_list_candidates(&o, 3.0, g), 2);
    CHECK_NEAR(g[0].yaw_rad, PI, 1e-12);                 /* 0 and pi are the same grasp */
}

static void test_box_yawed(void) {
    /* 0.05 x 0.03 x 0.04 turned 30 degrees. x closing: width 0.05, margin min(.045, .030) =
     * 0.030, yaw 30 deg. y closing: width 0.03, margin min(.025, .050) = 0.025, yaw 120 deg,
     * which for a wrist at 0.5 rad is closer as -60 deg. */
    wfs_object_t o = make_obj(SHAPE_BOX, 0.05, 0.03, 0.04, 0.4, -0.2, 0.15, PI / 6);
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    CHECK_EQ_INT(grasp_list_candidates(&o, 0.5, g), 2);
    CHECK_NEAR(g[0].yaw_rad, PI / 6, 1e-12);
    CHECK_NEAR(g[0].width_m, 0.05, 1e-12);
    CHECK_NEAR(g[0].margin_m, 0.030, 1e-12);
    CHECK_NEAR(g[1].yaw_rad, -PI / 3, 1e-12);
    CHECK_NEAR(g[1].width_m, 0.03, 1e-12);
    CHECK_NEAR(g[1].margin_m, 0.025, 1e-12);
    check_tool(&g[0]);
    check_tool(&g[1]);
}

static void test_ties_rank_by_wrist(void) {
    /* a cube: both widths 0.05, equal margins, so the wrist decides. Wrist at 80 degrees is
     * 10 degrees from the 90 degree grasp and 80 degrees from the 0 degree one. */
    wfs_object_t o = make_obj(SHAPE_BOX, 0.05, 0.05, 0.05, 0.4, 0.0, 0.1, 0.0);
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    double wrist = 80.0 * PI / 180.0;
    CHECK_EQ_INT(grasp_list_candidates(&o, wrist, g), 2);
    CHECK_NEAR(g[0].yaw_rad, PI / 2, 1e-12);
    CHECK_NEAR(g[1].yaw_rad, 0.0, 1e-12);
    wrist = -0.1;
    CHECK_EQ_INT(grasp_list_candidates(&o, wrist, g), 2);
    CHECK_NEAR(g[0].yaw_rad, 0.0, 1e-12);
    CHECK_NEAR(g[1].yaw_rad, -PI / 2, 1e-12);            /* the nearer representative of 90 deg */
}

static void test_cylinder_and_sphere(void) {
    /* cylinder r 0.02, h 0.08 at z 0.2: width 0.04 for every yaw, margin min(.035, .040) =
     * 0.035; tool point at mid height; depth 0.04. The fan starts at the wrist yaw. */
    wfs_object_t c = make_obj(SHAPE_CYLINDER, 0.02, 0.02, 0.08, 0.3, 0.3, 0.2, 0.7);
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    double wrist = 0.4;
    CHECK_EQ_INT(grasp_list_candidates(&c, wrist, g), WFS_GRASP_CANDIDATES);
    CHECK_NEAR(g[0].yaw_rad, wrist, 1e-12);
    double prev = 0.0;
    for (int k = 0; k < WFS_GRASP_CANDIDATES; k++) {
        CHECK_NEAR(g[k].width_m, 0.04, 1e-12);
        CHECK_NEAR(g[k].margin_m, 0.035, 1e-12);
        CHECK_NEAR(g[k].depth_m, 0.04, 1e-12);
        CHECK_NEAR(g[k].tool.p[2], 0.2, 1e-12);
        CHECK(fabs(g[k].yaw_rad - wrist) >= prev - 1e-12);   /* nearest to the wrist first */
        CHECK(fabs(g[k].yaw_rad - wrist) <= PI / 2 + 1e-12);
        prev = fabs(g[k].yaw_rad - wrist);
        check_tool(&g[k]);
    }
    CHECK_NEAR(fabs(g[1].yaw_rad - wrist), PI / 8, 1e-12);
    CHECK_NEAR(fabs(g[2].yaw_rad - wrist), PI / 8, 1e-12);
    CHECK_NEAR(prev, PI / 2, 1e-12);                     /* the last is a quarter turn away */

    /* sphere r 0.03 at z 0.12: width 0.06, margin min(0.055, 0.020) = 0.020, tool at its centre */
    wfs_object_t s = make_obj(SHAPE_SPHERE, 0.03, 0.03, 0.03, 0.3, 0.3, 0.12, 0.0);
    CHECK_EQ_INT(grasp_list_candidates(&s, 0.0, g), WFS_GRASP_CANDIDATES);
    CHECK_NEAR(g[0].width_m, 0.06, 1e-12);
    CHECK_NEAR(g[0].margin_m, 0.020, 1e-12);
    CHECK_NEAR(g[0].depth_m, 0.03, 1e-12);
    CHECK_NEAR(g[0].tool.p[2], 0.12, 1e-12);
}

static void test_does_not_fit(void) {
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    wfs_object_t big = make_obj(SHAPE_BOX, 0.2, 0.2, 0.1, 0.4, 0, 0.1, 0.0);
    CHECK_EQ_INT(grasp_list_candidates(&big, 0.0, g), 0);
    wfs_object_t thin = make_obj(SHAPE_BOX, 0.003, 0.003, 0.1, 0.4, 0, 0.1, 0.0);
    CHECK_EQ_INT(grasp_list_candidates(&thin, 0.0, g), 0);
    /* only one side fits: 0.04 across x, 0.2 across y */
    wfs_object_t one = make_obj(SHAPE_BOX, 0.04, 0.2, 0.1, 0.4, 0, 0.1, 0.0);
    CHECK_EQ_INT(grasp_list_candidates(&one, 0.0, g), 1);
    CHECK_NEAR(g[0].width_m, 0.04, 1e-12);
    /* the limits themselves are allowed, with zero margin */
    wfs_object_t edge = make_obj(SHAPE_BOX, 0.08, 0.2, 0.1, 0.4, 0, 0.1, 0.0);
    CHECK_EQ_INT(grasp_list_candidates(&edge, 0.0, g), 1);
    CHECK_NEAR(g[0].margin_m, 0.0, 1e-12);
    wfs_object_t cyl = make_obj(SHAPE_CYLINDER, 0.05, 0.05, 0.1, 0.4, 0, 0.1, 0.0);
    CHECK_EQ_INT(grasp_list_candidates(&cyl, 0.0, g), 0);       /* 0.10 across */
}

static void test_tilt_and_bad_input(void) {
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    const double xaxis[3] = {1, 0, 0};
    /* a small tilt about the box's x axis: 0.1 rad. Closing along y then spans
     * 0.03 cos(0.1) + 0.10 sin(0.1) = 0.0398; the height is 0.03 sin(0.1) + 0.10 cos(0.1). */
    wfs_object_t t = make_obj(SHAPE_BOX, 0.05, 0.03, 0.10, 0.4, 0, 0.2, 0.0);
    math3d_make_quat(xaxis, 0.1, t.pose.q);
    CHECK_EQ_INT(grasp_list_candidates(&t, 0.2, g), 2);
    double w_y = 0.03 * cos(0.1) + 0.10 * sin(0.1);              /* margin 0.0348: ranks first */
    double h = 0.03 * sin(0.1) + 0.10 * cos(0.1);
    CHECK_NEAR(g[0].width_m, w_y, 1e-12);
    CHECK_NEAR(g[1].width_m, 0.05, 1e-12);                  /* along x: unaffected, margin 0.03 */
    CHECK_NEAR(g[0].depth_m, 0.5 * h, 1e-12);
    /* too tilted */
    math3d_make_quat(xaxis, 0.5, t.pose.q);
    CHECK_EQ_INT(grasp_list_candidates(&t, 0.0, g), -1);
    /* bad input */
    wfs_object_t o = make_obj(SHAPE_BOX, 0.04, 0.04, 0.04, 0.4, 0, 0.1, 0.0);
    CHECK_EQ_INT(grasp_list_candidates(NULL, 0.0, g), -1);
    CHECK_EQ_INT(grasp_list_candidates(&o, 0.0, NULL), -1);
    o.size[1] = 0.0;
    CHECK_EQ_INT(grasp_list_candidates(&o, 0.0, g), -1);
    o.size[1] = 0.04;
    o.shape = 99;
    CHECK_EQ_INT(grasp_list_candidates(&o, 0.0, g), -1);
}

int main(void) {
    test_box_axis_aligned();
    test_box_yawed();
    test_ties_rank_by_wrist();
    test_cylinder_and_sphere();
    test_does_not_fit();
    test_tilt_and_bad_input();
    return UT_DONE();
}
