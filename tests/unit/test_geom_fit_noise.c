// SOURCES: qnx/eyes/fit.c qnx/eyes/plane.c qnx/eyes/backproject.c tests/synth/synth.c
/* tests/unit/test_geom_fit_noise.c -- box or cylinder under depth noise (technical-doc 5.4).
 *
 * The same clouds as test_geom_fit.c (one primitive on z = 0, a camera 0.8 to 1.2 m away looking
 * down 45 to 60 degrees), but with zero-mean depth noise of 0 to 1 mm standard deviation (the
 * level the chain test uses; the fit reads heights from a band WFS_PLANE_TOL_M wide, which holds
 * the whole top face only up to about 1.15 mm). With
 * noise every shape's residual sits on the floor the noise sets, so a cylinder no longer beats
 * the box by the box bias; the fit must still call the shape right, by the top face's outline
 * (a circle against a rectangle, with a margin scaled by the measured noise). Cylinders of 12 mm
 * to 35 mm radius and boxes from 25 mm are tried. Tolerances are the worst errors seen over the
 * views below, rounded up. */
#include <stdint.h>
#include <stdio.h>

#include "../../qnx/eyes/geom.h"
#include "../synth/synth.h"
#include "math3d.h"
#include "ut.h"

#define W WFS_CAM_W
#define H WFS_CAM_H
#define DEG (WFS_GEOM_PI / 180.0)
#define VIEWS 6

static uint16_t g_depth[W * H];
static wfs_pt_t g_all[W * H];
static wfs_pt_t g_obj[W * H];
static const wfs_intrinsics_t K = { 525.0, 525.0, 319.5, 239.5 };
static const wfs_plane_t FLOOR = { { 0.0, 0.0, 1.0 }, 0.0, 0, 0, { 0, 0 }, { 0, 0 } };

static size_t cloud(const synth_prim_t *o, double az, double elev_deg, double dist, double sigma,
                    uint64_t seed) {
    double e = elev_deg * DEG;
    double tgt[3] = { o->c[0], o->c[1], 0.0 };
    double eye[3] = { tgt[0] - dist * cos(e) * cos(az), tgt[1] - dist * cos(e) * sin(az),
                      dist * sin(e) };
    wfs_pose_t cam;
    synth_look_at(eye, tgt, &cam);
    synth_render_depth(g_depth, NULL, W, H, &K, &cam, o, 1, sigma, seed);
    size_t n = backproject_depth_image(g_depth, W, H, &K, &cam, 1, g_all, (size_t)W * H), m = 0;
    for (size_t i = 0; i < n; i++) {
        if (g_all[i].z > WFS_PLANE_TOL_M) {
            g_obj[m++] = g_all[i];
        }
    }
    return m;
}

static double g_worst_centre, g_worst_size;
static int g_fits, g_wrong_shape;

static void try_prim(uint32_t shape, double a, double b, double c, double yaw, double sigma,
                     uint64_t *rng) {
    synth_prim_t o = { shape, { a, b, c }, { 0.5, 0.0, 0.5 * c }, yaw };
    for (int v = 0; v < VIEWS; v++) {
        double az = 6.2 * synth_rand(rng), el = 45.0 + 15.0 * synth_rand(rng);
        double dist = 0.8 + 0.4 * synth_rand(rng);
        size_t n = cloud(&o, az, el, dist, sigma, 1000 + (uint64_t)v * 77);
        wfs_fit_t f;
        CHECK_EQ_INT(fit_cluster_shape(g_obj, (uint32_t)n, &FLOOR, 1, &f), 0);
        g_fits++;
        if (f.shape != shape) {
            g_wrong_shape++;
            fprintf(stderr, "fit: shape %u read as %u (size %g %g %g, sigma %g mm, view %d); "
                    "outline circle %.2f rect %.2f mm, noise %.2f mm, residual box %.2f cyl %.2f "
                    "mm\n", shape, f.shape, a, b, c, 1e3 * sigma, v, 1e3 * f.rim_circ_m,
                    1e3 * f.rim_rect_m, 1e3 * f.noise_m, 1e3 * f.res_box_m, 1e3 * f.res_cyl_m);
            CHECK_EQ_INT(f.shape, shape);
            continue;
        }
        double d[3] = { f.pose.p[0] - o.c[0], f.pose.p[1] - o.c[1], f.pose.p[2] - o.c[2] };
        double ce = math3d_norm_v3(d), se;
        if (shape == SHAPE_CYLINDER) {
            se = fmax(fabs(f.size[0] - a), fmax(fabs(f.size[1] - a), fabs(f.size[2] - c)));
        } else {
            double lw = fmax(a, b), sd = fmin(a, b);
            se = fmax(fabs(f.size[0] - lw), fmax(fabs(f.size[1] - sd), fabs(f.size[2] - c)));
        }
        g_worst_centre = fmax(g_worst_centre, ce);
        g_worst_size = fmax(g_worst_size, se);
        CHECK(ce < 0.004);
        CHECK(se < 0.006);
    }
}

int main(void) {
    static const double SIGMA[] = { 0.0, 0.0005, 0.001 };
    uint64_t rng = 20261209;
    for (size_t s = 0; s < sizeof SIGMA / sizeof SIGMA[0]; s++) {
        try_prim(SHAPE_CYLINDER, 0.0125, 0.0125, 0.060, 0.0, SIGMA[s], &rng);   /* the vial */
        try_prim(SHAPE_CYLINDER, 0.030, 0.030, 0.020, 0.0, SIGMA[s], &rng);     /* a gear */
        try_prim(SHAPE_CYLINDER, 0.030, 0.030, 0.100, 0.0, SIGMA[s], &rng);     /* a bottle */
        try_prim(SHAPE_CYLINDER, 0.035, 0.035, 0.120, 0.0, SIGMA[s], &rng);     /* the solvent */
        try_prim(SHAPE_BOX, 0.025, 0.025, 0.030, 0.3, SIGMA[s], &rng);          /* a small cube */
        try_prim(SHAPE_BOX, 0.040, 0.060, 0.050, 1.1, SIGMA[s], &rng);
        try_prim(SHAPE_BOX, 0.100, 0.080, 0.080, 0.0, SIGMA[s], &rng);
        try_prim(SHAPE_BOX, 0.080, 0.080, 0.020, 0.7, SIGMA[s], &rng);          /* a flat square */
    }
    printf("test_geom_fit_noise: %d fits, %d wrong shape, worst centre error %.2f mm, worst size "
           "error %.2f mm\n", g_fits, g_wrong_shape, 1e3 * g_worst_centre, 1e3 * g_worst_size);
    return UT_DONE();
}
