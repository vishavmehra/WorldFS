// SOURCES: qnx/eyes/plane.c
/* tests/unit/test_geom_plane.c -- RANSAC support planes (technical-doc 5.2): a synthetic
 * table plus noise recovers its height to 1 mm. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/eyes/geom.h"
#include "ut.h"

#define CAP 120000
static wfs_pt_t g_pts[CAP];
static wfs_pt_t g_copy[CAP];

static uint64_t g_rng = 12345;
static double rnd(void) {                       /* uniform in [0, 1) */
    g_rng = g_rng * 6364136223846793005ULL + 1442695040888963407ULL;
    return (double)(g_rng >> 11) / 9007199254740992.0;
}

/* Points of the plane z = z0 + sx x + sy y over [x0,x1] x [y0,y1] on a grid, with uniform
 * noise of standard deviation sigma in z. Appends at pts[*n]. */
static void add_patch(size_t *n, double x0, double x1, double y0, double y1, double step,
                      double z0, double sx, double sy, double sigma) {
    for (double x = x0; x < x1; x += step) {
        for (double y = y0; y < y1; y += step) {
            wfs_pt_t p = { (float)x, (float)y,
                (float)(z0 + sx * x + sy * y + sigma * 1.7320508 * (2.0 * rnd() - 1.0)) };
            g_pts[(*n)++] = p;
        }
    }
}

static void add_box_surface(size_t *n, double cx, double cy, double w, double h, double step) {
    /* Top and the four sides of an upright box standing on z = 0.12 (the table below). */
    double z0 = 0.12;
    add_patch(n, cx - w / 2, cx + w / 2, cy - w / 2, cy + w / 2, step, z0 + h, 0, 0, 0);
    for (double a = -w / 2; a < w / 2; a += step) {
        for (double z = z0 + step; z < z0 + h; z += step) {
            wfs_pt_t s[4] = { { (float)(cx + a), (float)(cy - w / 2), (float)z },
                              { (float)(cx + a), (float)(cy + w / 2), (float)z },
                              { (float)(cx - w / 2), (float)(cy + a), (float)z },
                              { (float)(cx + w / 2), (float)(cy + a), (float)z } };
            memcpy(&g_pts[*n], s, sizeof s);
            *n += 4;
        }
    }
}

static void test_table_with_noise(void) {
    size_t n = 0;
    add_patch(&n, 0.0, 0.8, -0.3, 0.3, 0.004, 0.12, 0.0, 0.0, 0.001);   /* 30000 points */
    size_t table = n;
    add_box_surface(&n, 0.4, 0.0, 0.10, 0.08, 0.004);
    size_t box = n - table;
    wfs_plane_t pl[WFS_PLANE_MAX];
    int found = plane_find_supports(g_pts, &n, 99, pl, WFS_PLANE_MAX);
    CHECK_EQ_INT(found, 1);
    CHECK_NEAR(pl[0].d, 0.12, 0.001);                  /* height of the table, normal is +Z */
    CHECK(pl[0].n[2] > 0.9999);
    CHECK(pl[0].inliers > 29000);
    /* Every table point is gone; the box (top and sides) stays except its foot. */
    CHECK(n <= box && n > box - 200);
    for (size_t i = 0; i < n; i++) {
        CHECK(fabs(plane_get_height(&pl[0], &g_pts[i])) > WFS_PLANE_TOL_M);
    }
}

static void test_tilt_limit(void) {
    const double deg = WFS_GEOM_PI / 180.0;
    size_t n = 0;
    double slope = tan(8.0 * deg);                     /* inside the 10 degree limit */
    add_patch(&n, 0.0, 0.8, -0.3, 0.3, 0.004, 0.1, slope, 0.0, 0.0005);
    wfs_plane_t pl[WFS_PLANE_MAX];
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 5, pl, WFS_PLANE_MAX), 1);
    CHECK_NEAR(acos(pl[0].n[2]) / deg, 8.0, 0.1);
    CHECK_NEAR(pl[0].n[0], -sin(8.0 * deg), 0.002);    /* leans the way the slope does */

    n = 0;
    slope = tan(12.0 * deg);                           /* outside it: not a support */
    add_patch(&n, 0.0, 0.8, -0.3, 0.3, 0.004, 0.1, slope, 0.0, 0.0);
    size_t before = n;
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 5, pl, WFS_PLANE_MAX), 0);
    CHECK_EQ_INT(n, before);                           /* nothing removed */

    n = 0;                                             /* a wall facing the camera */
    for (double y = -0.3; y < 0.3; y += 0.004) {
        for (double z = 0.0; z < 0.6; z += 0.004) {
            wfs_pt_t p = { 0.8f, (float)y, (float)z };
            g_pts[n++] = p;
        }
    }
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 5, pl, WFS_PLANE_MAX), 0);
}

static void test_size_limits(void) {
    wfs_plane_t pl[WFS_PLANE_MAX];
    size_t n = 0;
    /* 2500 points: under WFS_PLANE_MIN_PTS. */
    add_patch(&n, 0.0, 0.5, 0.0, 0.5, 0.01, 0.1, 0, 0, 0);
    CHECK(n < WFS_PLANE_MIN_PTS);
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 5, pl, WFS_PLANE_MAX), 0);

    /* Plenty of points but only 15 cm wide: the top of an object, not a support. */
    n = 0;
    add_patch(&n, 0.0, 0.15, 0.0, 0.15, 0.002, 0.2, 0, 0, 0);
    CHECK(n > WFS_PLANE_MIN_PTS);
    size_t before = n;
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 5, pl, WFS_PLANE_MAX), 0);
    CHECK_EQ_INT(n, before);

    /* 30 cm is wider than any object but still under the 35 cm window a support must fill. */
    n = 0;
    add_patch(&n, 0.0, 0.30, 0.0, 0.30, 0.004, 0.2, 0, 0, 0);
    CHECK(n > WFS_PLANE_MIN_PTS);
    before = n;
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 5, pl, WFS_PLANE_MAX), 0);
    CHECK_EQ_INT(n, before);

    /* 40 cm of the same density is a support: everything in it is removed. */
    n = 0;
    add_patch(&n, 0.0, 0.40, 0.0, 0.40, 0.004, 0.2, 0, 0, 0);
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 5, pl, WFS_PLANE_MAX), 1);
    CHECK_EQ_INT(n, 0);

    n = 0;
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 5, pl, WFS_PLANE_MAX), 0);   /* empty cloud */
    CHECK_EQ_INT(plane_find_supports(NULL, &n, 5, pl, WFS_PLANE_MAX), 0);
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 5, pl, 0), 0);
}

/* Three 15 cm box tops at one height, a metre apart, are one plane to RANSAC and have more
 * than WFS_PLANE_MIN_PTS points between them. They are not a support: only the bench goes. */
static void test_tops_at_one_height(void) {
    size_t n = 0;
    add_patch(&n, 0.0, 0.9, -0.3, 0.3, 0.004, 0.0, 0, 0, 0.0005);             /* the bench */
    size_t bench = n;
    for (int k = 0; k < 3; k++) {
        double x = 0.05 + 0.30 * k;
        add_patch(&n, x, x + 0.15, -0.075, 0.075, 0.003, 0.15, 0, 0, 0.0005);
    }
    size_t tops = n - bench;
    CHECK(tops > WFS_PLANE_MIN_PTS);
    wfs_plane_t pl[WFS_PLANE_MAX];
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 11, pl, WFS_PLANE_MAX), 1);
    CHECK_NEAR(pl[0].d, 0.0, 0.001);
    CHECK_EQ_INT(n, tops);                             /* every top is still in the cloud */
}

static void test_two_planes_and_limit(void) {
    size_t n = 0;
    add_patch(&n, 0.0, 0.8, -0.3, 0.3, 0.004, 0.0, 0, 0, 0.0005);       /* 30000: the bench */
    add_patch(&n, 0.1, 0.5, -0.2, 0.2, 0.004, 0.30, 0, 0, 0.0005);      /* 10000: a shelf  */
    for (int i = 0; i < 2000; i++) {                                    /* stray points   */
        wfs_pt_t p = { (float)(0.8 * rnd()), (float)(-0.3 + 0.6 * rnd()),
                       (float)(0.02 + 0.6 * rnd()) };
        g_pts[n++] = p;
    }
    memcpy(g_copy, g_pts, n * sizeof g_pts[0]);
    size_t n0 = n;
    wfs_plane_t pl[WFS_PLANE_MAX];
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 7, pl, WFS_PLANE_MAX), 2);
    CHECK_NEAR(pl[0].d, 0.0, 0.001);                   /* the bench has more points: first */
    CHECK_NEAR(pl[1].d, 0.30, 0.001);
    CHECK(n < 2100 && n > 1800);                       /* only the strays are left */

    n = n0;                                            /* the limit on planes returned */
    memcpy(g_pts, g_copy, n * sizeof g_pts[0]);
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 7, pl, 1), 1);
    CHECK(n > 10000);                                  /* the shelf stays in the cloud */
}

static void test_repeatable(void) {
    size_t n = 0;
    add_patch(&n, 0.0, 0.8, -0.3, 0.3, 0.004, 0.05, 0.0, 0.0, 0.001);
    memcpy(g_copy, g_pts, n * sizeof g_pts[0]);
    size_t n0 = n;
    wfs_plane_t a[1], b[1], c[1];
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 42, a, 1), 1);
    n = n0;
    memcpy(g_pts, g_copy, n * sizeof g_pts[0]);
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 42, b, 1), 1);
    CHECK(a[0].d == b[0].d && a[0].inliers == b[0].inliers);      /* same seed, same bits */
    CHECK(a[0].n[0] == b[0].n[0] && a[0].n[1] == b[0].n[1] && a[0].n[2] == b[0].n[2]);
    n = n0;
    memcpy(g_pts, g_copy, n * sizeof g_pts[0]);
    CHECK_EQ_INT(plane_find_supports(g_pts, &n, 43, c, 1), 1);
    CHECK_NEAR(c[0].d, a[0].d, 0.0005);                /* another seed, the same table */
}

int main(void) {
    test_table_with_noise();
    test_tilt_limit();
    test_size_limits();
    test_tops_at_one_height();
    test_two_planes_and_limit();
    test_repeatable();
    return UT_DONE();
}
