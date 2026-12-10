// SOURCES: qnx/eyes/fit.c qnx/eyes/plane.c qnx/eyes/backproject.c tests/synth/synth.c
/* tests/unit/test_geom_fit_rest.c -- a ball stands on its support (technical-doc 5.4).
 *
 * The bench scene's gear is a disc 2.2 cm across and 1.9 cm tall. Seen from the camera only its top and
 * a little of its side are in the depth image, and a sphere fits that cap about as well as a
 * cylinder does, with its centre BELOW the shelf the gear stands on. The fit chose the sphere,
 * the class table read "sphere grey" as a ball-bearing, and the gears were not seen. A sphere is
 * a candidate only if its lowest point is on the support plane.
 *
 * Two kinds of cloud: (1) a spherical cap that a sphere fits exactly but whose centre is under the
 * plane, which must not come out as a sphere, and a whole ball standing on the plane, which must;
 * (2) the gear and the ball-bearing of the bench scene from the synthetic renderer, seen from the
 * camera heights and distances of the real bench. */
#include <stdint.h>

#include "../../qnx/eyes/geom.h"
#include "../synth/synth.h"
#include "math3d.h"
#include "ut.h"

#define W WFS_CAM_W
#define H WFS_CAM_H
#define DEG (WFS_GEOM_PI / 180.0)

static uint16_t g_depth[W * H];
static wfs_pt_t g_all[W * H];
static wfs_pt_t g_obj[W * H];
static wfs_pt_t g_cap[4096];
static const wfs_intrinsics_t K = { 525.0, 525.0, 319.5, 239.5 };
static const wfs_plane_t FLOOR = { { 0.0, 0.0, 1.0 }, 0.0, 0, 0, { 0, 0 }, { 0, 0 } };

/* Points on the sphere of radius r centred at height zc above the plane, those above z_min, on
 * a golden-angle spiral (no noise: the residual of the sphere is then only the fit's own). */
static uint32_t sphere_points(double r, double zc, double z_min, uint32_t want) {
    uint32_t m = 0;
    for (uint32_t i = 0; i < 20u * want && m < want; i++) {
        double u = 1.0 - 2.0 * ((double)i + 0.5) / (20.0 * want);        /* cos(polar) */
        double s = sqrt(1.0 - u * u), phi = 2.399963229728653 * (double)i;
        double z = zc + r * u;
        if (z > z_min) {
            g_cap[m].x = (float)(0.5 + r * s * cos(phi));
            g_cap[m].y = (float)(r * s * sin(phi));
            g_cap[m].z = (float)z;
            m++;
        }
    }
    return m;
}

static void test_cap_below_the_plane_is_not_a_ball(void) {
    /* r 3 cm, centre 1 cm under the plane: a cap 2 cm tall and 5.6 cm across. */
    uint32_t n = sphere_points(0.030, -0.010, WFS_PLANE_TOL_M, 600);
    CHECK(n >= WFS_CLUSTER_MIN_PTS);
    wfs_fit_t f;
    CHECK_EQ_INT(fit_cluster_shape(g_cap, n, &FLOOR, 1, &f), 0);
    CHECK(f.shape != SHAPE_SPHERE);
    CHECK(isinf(f.res_sph_m));                           /* not a candidate, so no residual */
}

static void test_ball_on_the_plane_is_a_ball(void) {
    /* r 2 cm, centre 2 cm above the plane: the whole upper half is visible. */
    uint32_t n = sphere_points(0.020, 0.020, WFS_PLANE_TOL_M, 600);
    CHECK(n >= WFS_CLUSTER_MIN_PTS);
    wfs_fit_t f;
    CHECK_EQ_INT(fit_cluster_shape(g_cap, n, &FLOOR, 1, &f), 0);
    CHECK_EQ_INT(f.shape, SHAPE_SPHERE);
    CHECK_NEAR(f.size[0], 0.020, 0.001);
    CHECK_NEAR(f.pose.p[2], 0.020, 0.001);
}

/* The cloud the renderer gives for prim from dist metres away, elev degrees down, azimuth az. */
static size_t cloud(const synth_prim_t *o, double az, double elev_deg, double dist) {
    double e = elev_deg * DEG;
    double tgt[3] = { o->c[0], o->c[1], 0.0 };
    double eye[3] = { tgt[0] - dist * cos(e) * cos(az), tgt[1] - dist * cos(e) * sin(az),
                      dist * sin(e) };
    wfs_pose_t cam;
    synth_look_at(eye, tgt, &cam);
    synth_render_depth(g_depth, NULL, W, H, &K, &cam, o, 1, 0.0, 1);
    size_t n = backproject_depth_image(g_depth, W, H, &K, &cam, 1, g_all, (size_t)W * H), m = 0;
    for (size_t i = 0; i < n; i++) {
        if (g_all[i].z > WFS_PLANE_TOL_M) {
            g_obj[m++] = g_all[i];
        }
    }
    return m;
}

static void test_scene_gear_is_a_cylinder_and_the_bearing_a_ball(void) {
    const double elev[] = { 35.0, 45.0, 60.0, 75.0 };
    const double dist[] = { 0.8, 1.0, 1.2 };
    for (size_t i = 0; i < sizeof elev / sizeof elev[0]; i++) {
        for (size_t j = 0; j < sizeof dist / sizeof dist[0]; j++) {
            synth_prim_t gear = { SHAPE_CYLINDER, { 0.011, 0.011, 0.019 }, { 0.5, 0.0, 0.0095 },
                                  0.0 };
            synth_prim_t ball = { SHAPE_SPHERE, { 0.0163, 0.0163, 0.0163 }, { 0.5, 0.1, 0.0163 },
                                  0.0 };
            wfs_fit_t f;
            size_t n = cloud(&gear, 0.2, elev[i], dist[j]);
            CHECK(n >= WFS_CLUSTER_MIN_PTS);
            CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, &FLOOR, 1, &f), 0);
            CHECK_EQ_INT(f.shape, SHAPE_CYLINDER);
            n = cloud(&ball, 0.2, elev[i], dist[j]);
            CHECK(n >= WFS_CLUSTER_MIN_PTS);
            CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, &FLOOR, 1, &f), 0);
            CHECK_EQ_INT(f.shape, SHAPE_SPHERE);
        }
    }
}

int main(void) {
    test_cap_below_the_plane_is_not_a_ball();
    test_ball_on_the_plane_is_a_ball();
    test_scene_gear_is_a_cylinder_and_the_bearing_a_ball();
    return UT_DONE();
}
