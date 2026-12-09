// SOURCES: qnx/eyes/plane_ray.c qnx/eyes/backproject.c qnx/common/math3d.c
/* tests/unit/test_plane_ray_range.c -- plane_ray.c at the ends of the double range (SEC-59).
 *
 * A finding from fuzzing, reproduced on the host build before the fix: a camera 1e155 m above the
 * desk gave PLANE_OK with width_m = inf, because the width was math3d_dist_v3 and that squares
 * the differences. A width that fits in a double is now computed without overflow; one that does
 * not fit is PLANE_E_ARG, never inf. */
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

int main(void) {
    test_huge_height();
    return UT_DONE();
}
