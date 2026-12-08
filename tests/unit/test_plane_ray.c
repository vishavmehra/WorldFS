// SOURCES: qnx/eyes/plane_ray.c qnx/eyes/backproject.c qnx/common/math3d.c
/* tests/unit/test_plane_ray.c -- pixel rays and the desk plane (the real-camera path).
 *
 * A synthetic camera: known desk points are projected to pixels by a pinhole written in this
 * file (rotation matrix transposed, divide by depth), and plane_ray.c must recover them from
 * those pixels alone, to within 1 mm. The projection here is independent of the code under
 * test, and one test also cross-checks it against backproject_project_point (lane L3), so the
 * two lanes agree on the camera axes. The classification of grazing, behind and below rays is
 * checked against an elevation angle computed here from the same matrix.
 *
 * Run with -v to print the worst recovery error seen. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/plane_ray.h"
#include "math3d.h"
#include "ut.h"

#define TOL_M 1e-3        /* the brief: recover desk points to within 1 mm */
#define Z_DESK 0.0

static const wfs_intrinsics_t K = {540.0, 538.0, 322.25, 238.75};   /* fx != fy, off-centre */
static double g_worst;

typedef struct { wfs_pose_t pose; double R[3][3]; } cam_t;

/* Camera at (px, py, pz) looking along fwd, rolled by roll radians about its axis. Columns of R
 * are the camera's x (right), y (down) and z (forward) axes in the bench frame. */
static cam_t make_cam(double px, double py, double pz, const double fwd_in[3], double roll) {
    cam_t c;
    double f[3], hint[3] = {0, 0, 1}, right[3], down[3];
    math3d_copy_v3(fwd_in, f);
    math3d_normalize_v3(f);
    if (fabs(f[2]) > 0.999) {
        math3d_set_v3(hint, 1, 0, 0);
    }
    math3d_cross_v3(f, hint, right);
    math3d_normalize_v3(right);
    math3d_cross_v3(f, right, down);
    double r2[3], d2[3];
    for (int i = 0; i < 3; i++) {
        r2[i] = cos(roll) * right[i] + sin(roll) * down[i];
        d2[i] = -sin(roll) * right[i] + cos(roll) * down[i];
    }
    for (int i = 0; i < 3; i++) {
        c.R[i][0] = r2[i];
        c.R[i][1] = d2[i];
        c.R[i][2] = f[i];
    }
    math3d_quat_from_mat3(c.R, c.pose.q);
    math3d_set_v3(c.pose.p, px, py, pz);
    return c;
}

/* The pinhole, on its own: camera coordinates are R^T (P - o). Returns 0 if P is behind. */
static int project(const cam_t *c, const double P[3], double *u, double *v, double *zc) {
    double pc[3];
    for (int j = 0; j < 3; j++) {
        pc[j] = 0;
        for (int i = 0; i < 3; i++) {
            pc[j] += c->R[i][j] * (P[i] - c->pose.p[i]);
        }
    }
    if (!(pc[2] > 1e-9)) {
        return 0;
    }
    *u = K.fx * pc[0] / pc[2] + K.cx;
    *v = K.fy * pc[1] / pc[2] + K.cy;
    *zc = pc[2];
    return 1;
}

/* sin of the elevation of the ray from the camera to P (positive: looking up at it). */
static double elev_sin(const cam_t *c, const double P[3]) {
    double d[3];
    math3d_sub_v3(P, c->pose.p, d);
    return d[2] / math3d_norm_v3(d);
}

static const double SIN_MIN_EPS = 1e-9;

typedef struct { const char *name; cam_t cam; } named_cam_t;

static void cams(named_cam_t out[5]) {
    static const double f_a[3] = {1, 0, -0.8}, f_b[3] = {0.3, 0, -1}, f_c[3] = {0, 0, -1};
    static const double f_d[3] = {1, -0.7, -0.6}, f_e[3] = {1, 0, -0.12};
    out[0] = (named_cam_t){"39 deg down", make_cam(-0.30, 0.00, 0.45, f_a, 0.0)};
    out[1] = (named_cam_t){"73 deg down", make_cam(0.20, 0.10, 0.60, f_b, 0.0)};
    out[2] = (named_cam_t){"top down", make_cam(0.35, -0.05, 0.70, f_c, 0.0)};
    out[3] = (named_cam_t){"rolled and yawed", make_cam(-0.20, 0.30, 0.40, f_d, 0.26)};
    out[4] = (named_cam_t){"low", make_cam(-0.30, 0.00, 0.12, f_e, 0.0)};
}

/* ---- Round trip: desk point -> pixel -> desk point ----------------------------------------- */

static void test_round_trip(void) {
    named_cam_t nc[5];
    cams(nc);
    const double s_min = sin(WFS_PLANE_MIN_RAY_ANGLE_RAD);
    for (int ci = 0; ci < 5; ci++) {
        const cam_t *c = &nc[ci].cam;
        int recovered = 0;
        for (int ix = 0; ix <= 40; ix++) {
            for (int iy = 0; iy <= 20; iy++) {
                const double P[3] = {-0.1 + 0.025 * ix, -0.5 + 0.05 * iy, Z_DESK};
                double u, v, zc;
                if (!project(c, P, &u, &v, &zc) || u < 0 || u > 639 || v < 0 || v > 479) {
                    continue;
                }
                plane_ray_t ray;
                double hit[3], range;
                CHECK_EQ_INT(plane_pixel_ray(&K, &c->pose, u, v, &ray), PLANE_OK);
                CHECK_NEAR(math3d_norm_v3(ray.d), 1.0, 1e-12);
                const int rc = plane_intersect_z(&ray, Z_DESK, hit, &range);
                const double s = fabs(elev_sin(c, P));
                if (rc == PLANE_OK) {
                    recovered++;
                    const double err = math3d_dist_v3(hit, P);
                    g_worst = err > g_worst ? err : g_worst;
                    CHECK(err < TOL_M);
                    CHECK(s >= s_min - SIN_MIN_EPS);
                    CHECK_EQ_INT(hit[2] == Z_DESK, 1);             /* exact */
                    CHECK_NEAR(range, math3d_dist_v3(P, c->pose.p), TOL_M);
                    /* L3's projection agrees: the hit lands on the pixel it came from. */
                    double u2, v2, z2;
                    CHECK_EQ_INT(backproject_project_point(&K, &c->pose, hit, &u2, &v2, &z2), 0);
                    CHECK_NEAR(u2, u, 1e-6);
                    CHECK_NEAR(v2, v, 1e-6);
                    CHECK_NEAR(z2, zc, 1e-6);
                } else {
                    CHECK_EQ_INT(rc, PLANE_E_PARALLEL);
                    CHECK(s <= s_min + SIN_MIN_EPS);
                }
            }
        }
        if (ci != 4) {
            CHECK(recovered > 100);        /* not vacuous */
        } else {
            CHECK(recovered > 20);
        }
    }
}

/* A camera on the desk's edge, looking almost along it: the elevation of the desk points runs
 * from well above the limit down to under it. The limit is 0.05 rad = 2.865 degrees. */
static void test_grazing(void) {
    static const double fwd[3] = {cos(0.0872664626), 0, -sin(0.0872664626)};     /* 5 deg down */
    const cam_t c = make_cam(0.0, 0.0, 0.10, fwd, 0.0);
    static const double deg[] = {8.0, 6.0, 4.0, 3.2, 2.9};
    for (size_t i = 0; i < sizeof deg / sizeof deg[0]; i++) {
        const double x = 0.10 / tan(deg[i] * 3.14159265358979323846 / 180.0);
        const double P[3] = {x, 0.02, Z_DESK};
        double u, v, zc;
        CHECK_EQ_INT(project(&c, P, &u, &v, &zc), 1);
        CHECK(u >= 0 && u <= 639 && v >= 0 && v <= 479);
        plane_ray_t ray;
        double hit[3];
        CHECK_EQ_INT(plane_pixel_ray(&K, &c.pose, u, v, &ray), PLANE_OK);
        CHECK_EQ_INT(plane_intersect_z(&ray, Z_DESK, hit, NULL), PLANE_OK);
        CHECK(math3d_dist_v3(hit, P) < TOL_M);
        g_worst = math3d_dist_v3(hit, P) > g_worst ? math3d_dist_v3(hit, P) : g_worst;
    }
    static const double bad[] = {2.8, 2.0, 1.0, 0.3};      /* under 2.865 degrees: refused */
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        const double P[3] = {0.10 / tan(bad[i] * 3.14159265358979323846 / 180.0), 0.02, Z_DESK};
        double u, v, zc;
        CHECK_EQ_INT(project(&c, P, &u, &v, &zc), 1);
        plane_ray_t ray;
        double hit[3] = {7, 7, 7};
        CHECK_EQ_INT(plane_pixel_ray(&K, &c.pose, u, v, &ray), PLANE_OK);
        CHECK_EQ_INT(plane_intersect_z(&ray, Z_DESK, hit, NULL), PLANE_E_PARALLEL);
        CHECK(hit[0] == 7 && hit[1] == 7 && hit[2] == 7);   /* untouched on an error */
    }
    /* A ray exactly level, and one tilted just either side of the limit. */
    const double lim = WFS_PLANE_MIN_RAY_ANGLE_RAD;
    const plane_ray_t level = {{0, 0, 0.1}, {1, 0, 0}};
    const plane_ray_t just_in = {{0, 0, 0.1}, {cos(lim + 1e-6), 0, -sin(lim + 1e-6)}};
    const plane_ray_t just_out = {{0, 0, 0.1}, {cos(lim - 1e-6), 0, -sin(lim - 1e-6)}};
    double hit[3];
    CHECK_EQ_INT(plane_intersect_z(&level, Z_DESK, hit, NULL), PLANE_E_PARALLEL);
    CHECK_EQ_INT(plane_intersect_z(&just_in, Z_DESK, hit, NULL), PLANE_OK);
    CHECK_NEAR(hit[0], 0.1 / tan(lim + 1e-6), 1e-6);
    CHECK_EQ_INT(plane_intersect_z(&just_out, Z_DESK, hit, NULL), PLANE_E_PARALLEL);
    /* A direction that is not unit length means the same as the unit one. */
    const plane_ray_t big = {{0, 0, 1}, {0, 3, -4}};
    CHECK_EQ_INT(plane_intersect_z(&big, Z_DESK, hit, NULL), PLANE_OK);
    CHECK_NEAR(hit[1], 0.75, 1e-12);
}

/* Down the middle column of the image the classification follows the elevation of the ray. */
static void test_classification(void) {
    static const double fwd[3] = {1, 0, -0.25};          /* 14 deg down: the horizon is in view */
    const cam_t c = make_cam(0.0, 0.0, 0.30, fwd, 0.0);
    const double s_min = sin(WFS_PLANE_MIN_RAY_ANGLE_RAD);
    int n_ok = 0, n_par = 0, n_behind = 0;
    for (int v = 0; v < 480; v++) {
        plane_ray_t ray;
        double hit[3];
        CHECK_EQ_INT(plane_pixel_ray(&K, &c.pose, K.cx, v, &ray), PLANE_OK);
        /* The same direction from the matrix: camera ray (0, y, 1) rotated by R. */
        const double y = (v - K.cy) / K.fy;
        const double dz = (c.R[2][1] * y + c.R[2][2]) / sqrt(y * y + 1.0);
        const int rc = plane_intersect_z(&ray, Z_DESK, hit, NULL);
        if (fabs(dz) < s_min - SIN_MIN_EPS) {
            CHECK_EQ_INT(rc, PLANE_E_PARALLEL);
            n_par++;
        } else if (fabs(dz) > s_min + SIN_MIN_EPS) {
            CHECK_EQ_INT(rc, dz < 0 ? PLANE_OK : PLANE_E_BEHIND);   /* up from above: behind */
            n_ok += dz < 0;
            n_behind += dz > 0;
        }
    }
    CHECK(n_ok > 100 && n_par > 10 && n_behind > 10);
}

/* ---- A camera under the plane ---------------------------------------------------------------- */

static void test_below(void) {
    static const double down[3] = {1, 0, -1}, up[3] = {1, 0, 0.6};
    const cam_t looking_down = make_cam(0.0, 0.0, -0.10, down, 0.0);
    int behind = 0;
    for (int v = 20; v < 480; v += 40) {
        for (int u = 20; u < 640; u += 40) {
            plane_ray_t ray;
            double hit[3];
            CHECK_EQ_INT(plane_pixel_ray(&K, &looking_down.pose, u, v, &ray), PLANE_OK);
            const int rc = plane_intersect_z(&ray, Z_DESK, hit, NULL);
            CHECK(rc == PLANE_E_BEHIND || rc == PLANE_E_PARALLEL);   /* never a hit */
            behind += rc == PLANE_E_BEHIND;
        }
    }
    CHECK(behind > 100);
    /* Looking up at a plane above the camera does meet it, and the point is recovered. */
    const cam_t looking_up = make_cam(0.0, 0.0, -0.10, up, 0.0);
    const double z_ceiling = 0.30;
    int hits = 0;
    for (int ix = 0; ix < 12; ix++) {
        for (int iy = 0; iy < 9; iy++) {
            const double P[3] = {0.4 + 0.05 * ix, -0.2 + 0.05 * iy, z_ceiling};
            double u, v, zc;
            if (!project(&looking_up, P, &u, &v, &zc) || u < 0 || u > 639 || v < 0 || v > 479) {
                continue;
            }
            plane_ray_t ray;
            double hit[3];
            CHECK_EQ_INT(plane_pixel_ray(&K, &looking_up.pose, u, v, &ray), PLANE_OK);
            CHECK_EQ_INT(plane_intersect_z(&ray, z_ceiling, hit, NULL), PLANE_OK);
            CHECK(math3d_dist_v3(hit, P) < TOL_M);
            hits++;
        }
    }
    CHECK(hits > 20);
    /* The origin on the plane itself: the meeting point is at distance 0, which is not ahead. */
    const plane_ray_t on = {{0, 0, 0.5}, {0.6, 0, -0.8}};
    double hit[3];
    CHECK_EQ_INT(plane_intersect_z(&on, 0.5, hit, NULL), PLANE_E_BEHIND);
}

/* ---- Bad arguments --------------------------------------------------------------------------- */

static void test_args(void) {
    const cam_t c = make_cam(0, 0, 0.5, (const double[3]){1, 0, -1}, 0);
    plane_ray_t ray;
    double hit[3];
    wfs_intrinsics_t k = K;
    wfs_pose_t bad = c.pose;
    CHECK_EQ_INT(plane_pixel_ray(NULL, &c.pose, 1, 1, &ray), PLANE_E_ARG);
    CHECK_EQ_INT(plane_pixel_ray(&K, NULL, 1, 1, &ray), PLANE_E_ARG);
    CHECK_EQ_INT(plane_pixel_ray(&K, &c.pose, 1, 1, NULL), PLANE_E_ARG);
    CHECK_EQ_INT(plane_pixel_ray(&K, &c.pose, NAN, 1, &ray), PLANE_E_ARG);
    CHECK_EQ_INT(plane_pixel_ray(&K, &c.pose, 1, INFINITY, &ray), PLANE_E_ARG);
    k.fx = 0;
    CHECK_EQ_INT(plane_pixel_ray(&k, &c.pose, 1, 1, &ray), PLANE_E_ARG);
    k = K; k.fy = -1;
    CHECK_EQ_INT(plane_pixel_ray(&k, &c.pose, 1, 1, &ray), PLANE_E_ARG);
    k = K; k.cx = NAN;
    CHECK_EQ_INT(plane_pixel_ray(&k, &c.pose, 1, 1, &ray), PLANE_E_ARG);
    k = K; k.fx = INFINITY;
    CHECK_EQ_INT(plane_pixel_ray(&k, &c.pose, 1, 1, &ray), PLANE_E_ARG);
    memset(bad.q, 0, sizeof bad.q);
    CHECK_EQ_INT(plane_pixel_ray(&K, &bad, 1, 1, &ray), PLANE_E_ARG);
    bad = c.pose; bad.q[2] = NAN;
    CHECK_EQ_INT(plane_pixel_ray(&K, &bad, 1, 1, &ray), PLANE_E_ARG);
    bad = c.pose; bad.p[1] = INFINITY;
    CHECK_EQ_INT(plane_pixel_ray(&K, &bad, 1, 1, &ray), PLANE_E_ARG);
    /* A quaternion that is not unit is normalised: the same ray as the unit one. */
    bad = c.pose;
    for (int i = 0; i < 4; i++) {
        bad.q[i] *= 3.0;
    }
    plane_ray_t r1, r2;
    CHECK_EQ_INT(plane_pixel_ray(&K, &c.pose, 100, 300, &r1), PLANE_OK);
    CHECK_EQ_INT(plane_pixel_ray(&K, &bad, 100, 300, &r2), PLANE_OK);
    for (int i = 0; i < 3; i++) {
        CHECK_NEAR(r1.d[i], r2.d[i], 1e-12);
    }
    /* A pixel so far out that (u - cx) / fx squared would overflow still gives a unit ray. */
    CHECK_EQ_INT(plane_pixel_ray(&K, &c.pose, 1e200, 100, &r1), PLANE_OK);
    CHECK_NEAR(math3d_norm_v3(r1.d), 1.0, 1e-12);
    k = K; k.fx = 1e-300;
    CHECK_EQ_INT(plane_pixel_ray(&k, &c.pose, 1e300, 100, &r1), PLANE_E_ARG);   /* inf, refused */

    const plane_ray_t zero = {{0, 0, 1}, {0, 0, 0}}, nanray = {{0, NAN, 1}, {0, 0, -1}};
    const plane_ray_t ok = {{0, 0, 1}, {0.6, 0, -0.8}};
    CHECK_EQ_INT(plane_intersect_z(NULL, 0, hit, NULL), PLANE_E_ARG);
    CHECK_EQ_INT(plane_intersect_z(&ok, 0, NULL, NULL), PLANE_E_ARG);
    CHECK_EQ_INT(plane_intersect_z(&zero, 0, hit, NULL), PLANE_E_ARG);
    CHECK_EQ_INT(plane_intersect_z(&nanray, 0, hit, NULL), PLANE_E_ARG);
    CHECK_EQ_INT(plane_intersect_z(&ok, NAN, hit, NULL), PLANE_E_ARG);
    CHECK_EQ_INT(plane_intersect_z(&ok, 0, hit, NULL), PLANE_OK);
    CHECK_NEAR(hit[0], 0.75, 1e-12);
}

/* ---- Box footprint --------------------------------------------------------------------------- */

/* A box whose bottom-centre pixel is exactly that of the desk point P, 60 px wide, 90 tall. */
static plane_box_t box_under(const cam_t *c, const double P[3], int *ok) {
    double u, v, zc;
    *ok = project(c, P, &u, &v, &zc) && u > 40 && u < 600 && v > 100 && v < 470;
    return (plane_box_t){u - 30, v - 90, u + 30, v};
}

static void test_footprint(void) {
    named_cam_t nc[5];
    cams(nc);
    int checked = 0;
    for (int ci = 0; ci < 5; ci++) {
        const cam_t *c = &nc[ci].cam;
        for (int ix = 0; ix < 12; ix++) {
            for (int iy = 0; iy < 9; iy++) {
                const double P[3] = {0.1 + 0.05 * ix, -0.2 + 0.05 * iy, Z_DESK};
                int ok;
                const plane_box_t box = box_under(c, P, &ok);
                plane_footprint_t f;
                const int rc = plane_box_footprint(&K, &c->pose, &box, Z_DESK, &f);
                if (!ok || rc != PLANE_OK) {
                    CHECK(rc == PLANE_OK || rc == PLANE_E_PARALLEL);   /* nothing else */
                    continue;
                }
                checked++;
                CHECK(math3d_dist_v3(f.pos, P) < TOL_M);
                CHECK_EQ_INT(f.pos[2] == Z_DESK, 1);
                CHECK_EQ_INT(f.height_unknown, 1);
                CHECK_EQ_INT(f.clipped, 0);
                CHECK_NEAR(f.range_m, math3d_dist_v3(P, c->pose.p), TOL_M);
                if (ci != 3) {            /* no roll: a row of pixels is a line across the view */
                    double u, v, zc;
                    project(c, P, &u, &v, &zc);
                    CHECK_NEAR(f.width_m, 60.0 * zc / K.fx, TOL_M);
                } else {
                    CHECK(f.width_m > 0.0);
                }
            }
        }
    }
    CHECK(checked > 100);
}

/* The estimate is computed from the pixel it is given, and the flags say what is cut off. */
static void test_border(void) {
    static const double fwd[3] = {1, 0, -0.8};
    const cam_t c = make_cam(-0.30, 0.0, 0.45, fwd, 0.0);
    struct { plane_box_t b; unsigned flags; } cases[] = {
        {{0, 100, 200, 479}, PLANE_CLIP_LEFT | PLANE_CLIP_BOTTOM},
        {{300, 100, 639, 400}, PLANE_CLIP_RIGHT},
        {{300, 0, 400, 400}, PLANE_CLIP_TOP},
        {{0, 0, 639, 479}, PLANE_CLIP_LEFT | PLANE_CLIP_TOP | PLANE_CLIP_RIGHT | PLANE_CLIP_BOTTOM},
        {{1, 1, 638, 478}, 0},                                /* one pixel in: not touching */
        {{100, 100, 200, 478.9}, 0},
        {{-10, -10, 700, 500}, PLANE_CLIP_LEFT | PLANE_CLIP_TOP | PLANE_CLIP_RIGHT |
                               PLANE_CLIP_BOTTOM},            /* a detector may run off the edge */
        {{320, 200, 320, 300}, 0},                            /* zero width is a point */
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        plane_footprint_t f;
        CHECK_EQ_INT(plane_box_footprint(&K, &c.pose, &cases[i].b, Z_DESK, &f), PLANE_OK);
        CHECK_EQ_INT(f.clipped, cases[i].flags);
        CHECK_EQ_INT(f.height_unknown, 1);
        /* The point is the one under the bottom-centre pixel: it projects back onto it. */
        double u, v, zc;
        CHECK_EQ_INT(project(&c, f.pos, &u, &v, &zc), 1);
        CHECK_NEAR(u, 0.5 * (cases[i].b.x0 + cases[i].b.x1), 1e-6);
        CHECK_NEAR(v, cases[i].b.y1, 1e-6);
        CHECK(isfinite(f.width_m) && f.width_m >= 0.0);
    }
    plane_footprint_t f;
    const plane_box_t zero_w = {320, 200, 320, 300};
    CHECK_EQ_INT(plane_box_footprint(&K, &c.pose, &zero_w, Z_DESK, &f), PLANE_OK);
    CHECK_NEAR(f.width_m, 0.0, 1e-12);
}

/* Some rows of a wide box are fine at the centre and under the limit at the corners: the whole
 * footprint is then refused with that error, and a narrow box on the same row is accepted. */
static void test_wide_box_corner_fails(void) {
    static const double fwd[3] = {1, 0, -0.25};
    const cam_t c = make_cam(0.0, 0.0, 0.30, fwd, 0.0);
    int found = 0;
    for (int v = 0; v < 480; v++) {
        plane_ray_t rc_, rl;
        double hit[3];
        plane_pixel_ray(&K, &c.pose, 319.5, v, &rc_);
        plane_pixel_ray(&K, &c.pose, 0, v, &rl);
        if (plane_intersect_z(&rc_, Z_DESK, hit, NULL) != PLANE_OK ||
            plane_intersect_z(&rl, Z_DESK, hit, NULL) == PLANE_OK) {
            continue;
        }
        found++;
        plane_footprint_t f;
        const plane_box_t wide = {0, v - 50.0, 639, v}, narrow = {310, v - 50.0, 330, v};
        CHECK_EQ_INT(plane_box_footprint(&K, &c.pose, &wide, Z_DESK, &f), PLANE_E_PARALLEL);
        CHECK(f.pos[0] == 0 && f.width_m == 0 && f.clipped == 0 && f.height_unknown == 0);
        CHECK_EQ_INT(plane_box_footprint(&K, &c.pose, &narrow, Z_DESK, &f), PLANE_OK);
    }
    CHECK(found > 0);
}

static void test_footprint_errors(void) {
    static const double fwd[3] = {1, 0, -0.25};
    const cam_t c = make_cam(0.0, 0.0, 0.30, fwd, 0.0);
    const plane_box_t good = {300, 300, 340, 400};
    plane_footprint_t f;
    CHECK_EQ_INT(plane_box_footprint(&K, &c.pose, &good, Z_DESK, &f), PLANE_OK);
    memset(&f, 0xAA, sizeof f);
    CHECK_EQ_INT(plane_box_footprint(&K, &c.pose, &good, NAN, &f), PLANE_E_ARG);
    plane_footprint_t zero;
    memset(&zero, 0, sizeof zero);
    CHECK(memcmp(&f, &zero, sizeof f) == 0);                  /* zeroed, never half-filled */
    CHECK_EQ_INT(plane_box_footprint(NULL, &c.pose, &good, Z_DESK, &f), PLANE_E_ARG);
    CHECK_EQ_INT(plane_box_footprint(&K, NULL, &good, Z_DESK, &f), PLANE_E_ARG);
    CHECK_EQ_INT(plane_box_footprint(&K, &c.pose, NULL, Z_DESK, &f), PLANE_E_ARG);
    CHECK_EQ_INT(plane_box_footprint(&K, &c.pose, &good, Z_DESK, NULL), PLANE_E_ARG);
    const plane_box_t bad[] = {{340, 300, 300, 400}, {300, 400, 340, 300}, {NAN, 300, 340, 400},
                               {300, INFINITY, 340, 400}, {300, 300, NAN, 400},
                               {300, 300, 340, -INFINITY}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ_INT(plane_box_footprint(&K, &c.pose, &bad[i], Z_DESK, &f), PLANE_E_ARG);
    }
    wfs_pose_t pose = c.pose;
    pose.q[0] = NAN;
    CHECK_EQ_INT(plane_box_footprint(&K, &pose, &good, Z_DESK, &f), PLANE_E_ARG);
    pose = c.pose;
    pose.p[2] = NAN;                      /* not "below": a NaN height is an argument error */
    CHECK_EQ_INT(plane_box_footprint(&K, &pose, &good, Z_DESK, &f), PLANE_E_ARG);
    wfs_intrinsics_t k = K;
    k.fy = 0;
    CHECK_EQ_INT(plane_box_footprint(&k, &c.pose, &good, Z_DESK, &f), PLANE_E_ARG);
    /* Above the horizon the bottom edge points up, away from the desk. */
    const plane_box_t sky = {300, 0, 340, 10};
    CHECK_EQ_INT(plane_box_footprint(&K, &c.pose, &sky, Z_DESK, &f), PLANE_E_BEHIND);
    /* The camera is not above the desk: a below-plane or on-plane camera is refused. */
    static const double up[3] = {1, 0, 0.6};
    const cam_t below = make_cam(0, 0, -0.10, up, 0);
    CHECK_EQ_INT(plane_box_footprint(&K, &below.pose, &good, Z_DESK, &f), PLANE_E_BELOW);
    const cam_t on = make_cam(0, 0, Z_DESK, (const double[3]){1, 0, -1}, 0);
    CHECK_EQ_INT(plane_box_footprint(&K, &on.pose, &good, Z_DESK, &f), PLANE_E_BELOW);
    const cam_t below_down = make_cam(0, 0, -0.1, (const double[3]){1, 0, -1}, 0);
    CHECK_EQ_INT(plane_box_footprint(&K, &below_down.pose, &good, Z_DESK, &f), PLANE_E_BELOW);
    /* The desk may be anywhere: a plane at 0.75 m, a camera above it. */
    const cam_t high = make_cam(0, 0, 1.20, (const double[3]){1, 0, -1}, 0);
    CHECK_EQ_INT(plane_box_footprint(&K, &high.pose, &good, 0.75, &f), PLANE_OK);
    CHECK_NEAR(f.pos[2], 0.75, 0.0);
    CHECK_EQ_INT(plane_box_footprint(&K, &high.pose, &good, 1.30, &f), PLANE_E_BELOW);
}

int main(int argc, char **argv) {
    test_round_trip();
    test_grazing();
    test_classification();
    test_below();
    test_args();
    test_footprint();
    test_border();
    test_wide_box_corner_fails();
    test_footprint_errors();
    if (argc > 1 && strcmp(argv[1], "-v") == 0) {
        printf("worst desk-point recovery error: %.3g m\n", g_worst);
    }
    return UT_DONE();
}
