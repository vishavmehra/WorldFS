// SOURCES: qnx/eyes/plane_ray.c qnx/eyes/backproject.c qnx/common/math3d.c
/* tests/unit/test_plane_ray_range.c -- plane_ray.c at the ends of the double range (SEC-59/60).
 *
 * Two findings from fuzzing, each reproduced on the host build before the fix:
 *   SEC-59  a camera 1e155 m above the desk gave PLANE_OK with width_m = inf, because the width
 *           was math3d_dist_v3 and that squares the differences. A width that fits in a double is
 *           now computed without overflow; one that does not fit is PLANE_E_ARG, never inf.
 *   SEC-60  a quaternion with components near 3e-162 squared to a denormal, so normalising left a
 *           rotation that was not unit and the ray came out 0.915 long. The quaternion is scaled
 *           by its largest component first, so every magnitude gives the ray of the unit one. */
#include <float.h>
#include <math.h>
#include <string.h>

#include "../../qnx/eyes/plane_ray.h"
#include "math3d.h"
#include "plane_cam.h"
#include "ut.h"

static const plane_box_t BOX = {0, 100, 639, 479};

/* The pose of the SEC-59 reproducer: straight down, h metres up. */
static wfs_pose_t down_at(double h) {
    wfs_pose_t p;
    memset(&p, 0, sizeof p);
    p.p[2] = h;
    p.q[1] = 0.7071067811865476;
    p.q[2] = -0.7071067811865476;
    return p;
}

static void test_huge_height(void) {
    const wfs_intrinsics_t k = {570, 570, 320, 240};
    plane_footprint_t f;
    /* 1e155 m up: the squares of the corner differences overflow, the width itself does not. */
    wfs_pose_t pose = down_at(1e155);
    CHECK_EQ_INT(plane_box_footprint(&k, &pose, &BOX, 0.0, &f), PLANE_OK);
    CHECK(isfinite(f.width_m) && isfinite(f.range_m) && isfinite(f.pos[0]) && isfinite(f.pos[1]));
    const double want = (BOX.x1 - BOX.x0) / k.fx * 1e155;   /* straight down: width = du h / f */
    CHECK_NEAR(f.width_m / want, 1.0, 1e-9);
    /* Moderate heights keep their exact answer (the fix changed no ordinary result). */
    pose = down_at(0.7);
    CHECK_EQ_INT(plane_box_footprint(&k, &pose, &BOX, 0.0, &f), PLANE_OK);
    CHECK_NEAR(f.width_m, (BOX.x1 - BOX.x0) / k.fx * 0.7, 1e-12);
    /* So high that the corners are more than DBL_MAX apart: refused, and out is zeroed. */
    pose = down_at(1.7e308);
    memset(&f, 0xAA, sizeof f);
    CHECK_EQ_INT(plane_box_footprint(&k, &pose, &BOX, 0.0, &f), PLANE_E_ARG);
    plane_footprint_t zero;
    memset(&zero, 0, sizeof zero);
    CHECK(memcmp(&f, &zero, sizeof f) == 0);
    pose = down_at(DBL_MAX);
    CHECK_EQ_INT(plane_box_footprint(&k, &pose, &BOX, 0.0, &f), PLANE_E_ARG);
    /* The width alone overflowing, every hit finite: a 17 px focal length makes the two bottom
     * corners 37.6 camera heights apart, 2.6e308 at 7e306 m, while each hit is 1.3e308 away.
     * (Higher up, the hits overflow first and the answer is the same.) */
    const wfs_intrinsics_t wide = {17, 17, 320, 240};
    const plane_box_t level = {0, 100, 639, 240};
    pose = down_at(7e306);
    memset(&f, 0xAA, sizeof f);
    CHECK_EQ_INT(plane_box_footprint(&wide, &pose, &level, 0.0, &f), PLANE_E_ARG);
    CHECK(memcmp(&f, &zero, sizeof f) == 0);
    pose = down_at(4e306);                         /* 1.5e308 apart: still a width */
    CHECK_EQ_INT(plane_box_footprint(&wide, &pose, &level, 0.0, &f), PLANE_OK);
    CHECK(isfinite(f.width_m) && f.width_m > 1e308);
    /* Whatever the height, an OK answer has a finite width: a sweep across the exponent range.
     * 1e308 is still fine (the corners are 1.12e308 apart); the cases above are past it. */
    int n_ok = 0;
    for (int e = 0; e <= 308; e += 4) {
        pose = down_at(pow(10.0, e));
        const int rc = plane_box_footprint(&k, &pose, &BOX, 0.0, &f);
        CHECK(rc == PLANE_OK || rc == PLANE_E_ARG);
        if (rc == PLANE_OK) {
            CHECK(isfinite(f.width_m) && f.width_m > 0.0);
            n_ok++;
        }
    }
    CHECK_EQ_INT(n_ok, 78);
}

static void test_quaternion_magnitude(void) {
    named_cam_t nc[5];
    cams(nc);
    static const double scales[] = {1e-300, 1e-200, 1e-162, 3e-162, 1e-100, 1e-20, 1.0, 1e20,
                                    1e150, 1e154, 1e155, 1e200, 1e300};
    int n_checked = 0;
    for (int ci = 0; ci < 5; ci++) {
        const wfs_pose_t unit = nc[ci].cam.pose;
        plane_ray_t want;
        CHECK_EQ_INT(plane_pixel_ray(&K, &unit, 100.5, 400.0, &want), PLANE_OK);
        for (size_t si = 0; si < sizeof scales / sizeof scales[0]; si++) {
            wfs_pose_t pose = unit;
            for (int i = 0; i < 4; i++) {
                pose.q[i] *= scales[si];
            }
            plane_ray_t got;
            CHECK_EQ_INT(plane_pixel_ray(&K, &pose, 100.5, 400.0, &got), PLANE_OK);
            CHECK_NEAR(math3d_norm_v3(got.d), 1.0, 1e-12);       /* the SEC-60 symptom: 0.915 */
            for (int i = 0; i < 3; i++) {
                CHECK_NEAR(got.d[i], want.d[i], 1e-12);
                CHECK_NEAR(got.o[i], want.o[i], 0.0);
            }
            n_checked++;
        }
    }
    CHECK_EQ_INT(n_checked, 5 * (int)(sizeof scales / sizeof scales[0]));

    /* The reproducer itself: all four components 3e-162 is the unit quaternion (.5, .5, .5, .5). */
    const wfs_intrinsics_t k = {570, 570, 320, 240};
    wfs_pose_t tiny;
    memset(&tiny, 0, sizeof tiny);
    tiny.p[2] = 1.0;
    tiny.q[0] = tiny.q[1] = tiny.q[2] = tiny.q[3] = 3e-162;
    wfs_pose_t half = tiny;
    half.q[0] = half.q[1] = half.q[2] = half.q[3] = 0.5;
    plane_ray_t a, b;
    CHECK_EQ_INT(plane_pixel_ray(&k, &tiny, 320, 240, &a), PLANE_OK);
    CHECK_EQ_INT(plane_pixel_ray(&k, &half, 320, 240, &b), PLANE_OK);
    CHECK_NEAR(math3d_norm_v3(a.d), 1.0, 1e-15);
    for (int i = 0; i < 3; i++) {
        CHECK_NEAR(a.d[i], b.d[i], 1e-15);
    }
    /* The smallest denormal is still a direction. Zero, and any non-finite component, are not. */
    wfs_pose_t den = half;
    den.q[0] = den.q[1] = den.q[2] = 0.0;
    den.q[3] = 5e-324;
    CHECK_EQ_INT(plane_pixel_ray(&k, &den, 320, 240, &a), PLANE_OK);
    CHECK_NEAR(math3d_norm_v3(a.d), 1.0, 1e-15);
    memset(den.q, 0, sizeof den.q);
    CHECK_EQ_INT(plane_pixel_ray(&k, &den, 320, 240, &a), PLANE_E_ARG);
    den.q[1] = -0.0;
    CHECK_EQ_INT(plane_pixel_ray(&k, &den, 320, 240, &a), PLANE_E_ARG);
    den.q[2] = INFINITY;
    CHECK_EQ_INT(plane_pixel_ray(&k, &den, 320, 240, &a), PLANE_E_ARG);
}

int main(void) {
    test_huge_height();
    test_quaternion_magnitude();
    return UT_DONE();
}
