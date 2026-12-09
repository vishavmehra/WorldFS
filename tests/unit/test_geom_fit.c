// SOURCES: qnx/eyes/fit.c qnx/eyes/plane.c qnx/eyes/backproject.c tests/synth/synth.c
/* tests/unit/test_geom_fit.c -- box, cylinder and sphere fits (technical-doc 5.4).
 *
 * Clouds come from the synthetic renderer: one primitive on the plane z = 0, seen from a
 * camera 0.8 to 1.2 m away looking down 45 to 60 degrees, back-projected, with the points
 * inside the plane's tolerance band dropped as the pipeline does. The tolerances below are the
 * worst errors seen over 9000 such views, rounded up. */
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
static const wfs_intrinsics_t K = { 525.0, 525.0, 319.5, 239.5 };
static const wfs_plane_t FLOOR = { { 0.0, 0.0, 1.0 }, 0.0, 0, 0, { 0, 0 }, { 0, 0 } };

/* Renders prim from dist metres away, elev degrees down, azimuth az radians; returns the
 * number of object points left in g_obj. */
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

static synth_prim_t make_prim(uint32_t shape, double a, double b, double c, double yaw) {
    synth_prim_t o = { shape, { a, b, c }, { 0.5, 0.0, 0.0 }, yaw };
    o.c[2] = shape == SHAPE_SPHERE ? a : 0.5 * c;          /* resting on the plane */
    return o;
}

static double centre_err(const wfs_fit_t *f, const synth_prim_t *o) {
    double d[3] = { f->pose.p[0] - o->c[0], f->pose.p[1] - o->c[1], f->pose.p[2] - o->c[2] };
    return math3d_norm_v3(d);
}

/* Yaw of a fitted box about the plane normal, radians. */
static double fit_yaw(const wfs_fit_t *f) {
    return 2.0 * atan2(f->pose.q[3], f->pose.q[0]);
}

/* Smallest difference between two angles that are the same modulo 180 degrees. */
static double yaw_diff(double a, double b) {
    double d = fmod(fabs(a - b), WFS_GEOM_PI);
    return d > 0.5 * WFS_GEOM_PI ? WFS_GEOM_PI - d : d;
}

static void check_fit(const synth_prim_t *o, double az, double elev, double dist) {
    size_t n = cloud(o, az, elev, dist);
    wfs_fit_t f;
    CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, &FLOOR, 1, &f), 0);
    CHECK_EQ_INT(f.shape, o->shape);
    CHECK_EQ_INT(f.npts, n);
    CHECK_EQ_INT(f.support, 0);
    if (f.shape != o->shape) {
        return;
    }
    if (o->shape == SHAPE_BOX) {
        double lw = fmax(o->size[0], o->size[1]), sd = fmin(o->size[0], o->size[1]);
        CHECK(centre_err(&f, o) < 0.003);
        CHECK_NEAR(f.size[0], lw, 0.004);               /* w is the long side */
        CHECK_NEAR(f.size[1], sd, 0.004);
        CHECK_NEAR(f.size[2], o->size[2], 0.002);
        if (lw - sd > 0.01) {                            /* yaw is only defined for a rectangle */
            double along = o->size[0] >= o->size[1] ? o->yaw : o->yaw + 0.5 * WFS_GEOM_PI;
            CHECK(yaw_diff(fit_yaw(&f), along) < 2.5 * DEG);
        }
    } else {
        CHECK(centre_err(&f, o) < 0.001);
        CHECK_NEAR(f.size[0], o->size[0], 0.001);
        CHECK_NEAR(f.size[1], o->size[0], 0.001);
        CHECK_NEAR(f.size[2], o->size[2], 0.001);
    }
}

static void test_random_views(void) {
    uint64_t rng = 20261208;
    for (int shape = 0; shape < 3; shape++) {
        for (int k = 0; k < 40; k++) {
            double a = 0.03 + 0.12 * synth_rand(&rng), b = 0.03 + 0.12 * synth_rand(&rng);
            double c = 0.03 + 0.12 * synth_rand(&rng);
            synth_prim_t o = shape == SHAPE_BOX ? make_prim(SHAPE_BOX, a, b, c, 3.0 * synth_rand(&rng))
                : shape == SHAPE_CYLINDER ? make_prim(SHAPE_CYLINDER, a / 2, a / 2, c, 0.0)
                : make_prim(SHAPE_SPHERE, a / 2, a / 2, a / 2, 0.0);
            o.c[1] = 0.1 * synth_rand(&rng);
            check_fit(&o, synth_rand(&rng) - 0.5, 45.0 + 15.0 * synth_rand(&rng),
                      0.8 + 0.4 * synth_rand(&rng));
        }
    }
}

/* The smallest and the awkward: 3 cm things at 1.2 m and 45 degrees, thin and flat ones. */
static void test_extremes(void) {
    synth_prim_t objs[] = {
        make_prim(SHAPE_BOX, 0.03, 0.03, 0.03, 0.4),
        make_prim(SHAPE_CYLINDER, 0.015, 0.015, 0.03, 0.0),
        make_prim(SHAPE_SPHERE, 0.015, 0.015, 0.015, 0.0),
        make_prim(SHAPE_BOX, 0.03, 0.03, 0.15, 1.0),         /* tall thin box */
        make_prim(SHAPE_CYLINDER, 0.015, 0.015, 0.15, 0.0),  /* tall thin cylinder */
        make_prim(SHAPE_BOX, 0.15, 0.15, 0.03, 0.7),         /* plate */
        make_prim(SHAPE_CYLINDER, 0.075, 0.075, 0.03, 0.0),  /* puck */
        make_prim(SHAPE_SPHERE, 0.075, 0.075, 0.075, 0.0),
        make_prim(SHAPE_BOX, 0.15, 0.15, 0.15, 0.785),       /* big cube turned 45 degrees */
    };
    for (size_t i = 0; i < sizeof objs / sizeof objs[0]; i++) {
        check_fit(&objs[i], 0.0, 45.0, 1.2);
        check_fit(&objs[i], 0.3, 60.0, 0.8);
    }
}

/* A square top has no principal axis: PCA would give any yaw. The fit still finds a cube. */
static void test_cube_any_yaw(void) {
    for (int k = 0; k < 8; k++) {
        synth_prim_t o = make_prim(SHAPE_BOX, 0.08, 0.08, 0.06, k * 0.2);
        size_t n = cloud(&o, 0.0, 50.0, 1.0);
        wfs_fit_t f;
        CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, &FLOOR, 1, &f), 0);
        CHECK_EQ_INT(f.shape, SHAPE_BOX);
        CHECK_NEAR(f.size[0], 0.08, 0.004);
        CHECK_NEAR(f.size[1], 0.08, 0.004);
        CHECK(centre_err(&f, &o) < 0.003);
        /* A square repeats every 90 degrees: compare twice the angle modulo 180. */
        CHECK(yaw_diff(2.0 * fit_yaw(&f), 2.0 * o.yaw) < 6.0 * DEG);
    }
}

/* A support tilted 6 degrees: the object is rebuilt in the plane's frame, so its pose comes
 * out tilted with it and its centre is half its height along the plane normal. */
static void test_tilted_support(void) {
    const double ay[3] = { 0.0, 1.0, 0.0 };
    double qt[4];
    math3d_make_quat(ay, 6.0 * DEG, qt);
    wfs_plane_t pl = { { 0.0, 0.0, 1.0 }, 0.0, 0, 0, { 0, 0 }, { 0, 0 } };
    math3d_rotate_v3(qt, FLOOR.n, pl.n);
    synth_prim_t o = make_prim(SHAPE_BOX, 0.10, 0.06, 0.08, 0.5);
    size_t n = cloud(&o, 0.0, 50.0, 1.0);
    for (size_t i = 0; i < n; i++) {
        double p[3] = { g_obj[i].x, g_obj[i].y, g_obj[i].z }, r[3];
        math3d_rotate_v3(qt, p, r);
        g_obj[i].x = (float)r[0]; g_obj[i].y = (float)r[1]; g_obj[i].z = (float)r[2];
    }
    double want[3];
    math3d_rotate_v3(qt, o.c, want);
    wfs_fit_t f;
    CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, &pl, 1, &f), 0);
    CHECK_EQ_INT(f.shape, SHAPE_BOX);
    CHECK(math3d_dist_v3(f.pose.p, want) < 0.003);
    CHECK_NEAR(f.size[2], 0.08, 0.002);
    double up[3] = { 0.0, 0.0, 1.0 }, got[3];
    math3d_rotate_v3(f.pose.q, up, got);                  /* the box's up is the plane normal */
    CHECK(math3d_dist_v3(got, pl.n) < 0.002);
    /* Undo the tilt and the yaw is the one we drew. */
    double qi[4], qy[4];
    math3d_conj_quat(qt, qi);
    math3d_mul_quat(qi, f.pose.q, qy);
    CHECK(yaw_diff(2.0 * atan2(qy[3], qy[0]), 0.5) < 2.5 * DEG);
}

static void test_support_choice(void) {
    wfs_plane_t shelf_first[2] = { { { 0, 0, 1 }, 0.30, 0, 0, { 0, 0 }, { 0, 0 } },
                                   { { 0, 0, 1 }, 0.0, 0, 0, { 0, 0 }, { 0, 0 } } };
    wfs_plane_t floor_first[2] = { { { 0, 0, 1 }, 0.0, 0, 0, { 0, 0 }, { 0, 0 } },
                                   { { 0, 0, 1 }, 0.30, 0, 0, { 0, 0 }, { 0, 0 } } };
    synth_prim_t o = make_prim(SHAPE_CYLINDER, 0.03, 0.03, 0.06, 0.0);
    size_t n = cloud(&o, 0.0, 50.0, 1.0);
    wfs_fit_t f;
    /* On the floor: the shelf plane is above the object, so it cannot be the support. */
    CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, floor_first, 2, &f), 0);
    CHECK_EQ_INT(f.support, 0);
    CHECK_NEAR(f.pose.p[2], 0.03, 0.001);
    CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, shelf_first, 2, &f), 0);
    CHECK_EQ_INT(f.support, 1);
    /* The same object lifted onto the shelf: both planes are below it; the nearer is it. */
    for (size_t i = 0; i < n; i++) {
        g_obj[i].z += 0.30f;
    }
    CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, floor_first, 2, &f), 0);
    CHECK_EQ_INT(f.support, 1);
    CHECK_NEAR(f.pose.p[2], 0.33, 0.001);
    CHECK_NEAR(f.size[2], 0.06, 0.001);                  /* height above the shelf, not the floor */
    CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, shelf_first, 2, &f), 0);
    CHECK_EQ_INT(f.support, 0);
}

static void test_choice_rule_and_residuals(void) {
    uint64_t rng = 99;
    for (int k = 0; k < 12; k++) {
        double a = 0.03 + 0.12 * synth_rand(&rng), c = 0.03 + 0.12 * synth_rand(&rng);
        synth_prim_t o = (k % 3 == 0) ? make_prim(SHAPE_BOX, a, 0.7 * a, c, 0.3 * k)
                       : (k % 3 == 1) ? make_prim(SHAPE_CYLINDER, a / 2, a / 2, c, 0.0)
                       : make_prim(SHAPE_SPHERE, a / 2, a / 2, a / 2, 0.0);
        size_t n = cloud(&o, 0.0, 50.0, 1.0);
        wfs_fit_t f;
        CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, &FLOOR, 1, &f), 0);
        double round_res = fmin(f.res_cyl_m, f.res_sph_m);
        /* The documented rule: a round shape must beat the box by WFS_FIT_BOX_BIAS. */
        CHECK((f.shape == SHAPE_BOX) == (f.res_box_m <= WFS_FIT_BOX_BIAS * round_res));
        double chosen = f.shape == SHAPE_BOX ? f.res_box_m
                      : f.shape == SHAPE_CYLINDER ? f.res_cyl_m : f.res_sph_m;
        CHECK_NEAR(f.residual_m, chosen, 1e-12);
        CHECK(f.residual_m < 0.0015);                    /* exact data: a millimetre or so */
    }
}

static void test_failures(void) {
    wfs_fit_t f;
    synth_prim_t o = make_prim(SHAPE_BOX, 0.06, 0.06, 0.05, 0.0);
    size_t n = cloud(&o, 0.0, 50.0, 1.0);
    CHECK_EQ_INT(fit_cluster_shape(g_obj, WFS_CLUSTER_MIN_PTS - 1, &FLOOR, 1, &f), -1);
    CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, &FLOOR, 0, &f), -1);
    CHECK_EQ_INT(fit_cluster_shape(NULL, (uint32_t)n, &FLOOR, 1, &f), -1);
    CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, NULL, 1, &f), -1);
    CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, &FLOOR, 1, NULL), -1);
    /* A support plane above the whole cluster is not one it can stand on. */
    wfs_plane_t high = { { 0.0, 0.0, 1.0 }, 0.5, 0, 0, { 0, 0 }, { 0, 0 } };
    CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, &high, 1, &f), -1);
}

int main(void) {
    test_random_views();
    test_extremes();
    test_cube_any_yaw();
    test_tilted_support();
    test_support_choice();
    test_choice_rule_and_residuals();
    test_failures();
    return UT_DONE();
}
