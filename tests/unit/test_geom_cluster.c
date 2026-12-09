// SOURCES: qnx/eyes/cluster.c
/* tests/unit/test_geom_cluster.c -- voxel grid and clustering (technical-doc 5.3):
 * two boxes 2 cm apart give two clusters; touching boxes give one (a known limit). */
#include <stdint.h>

#include "../../qnx/eyes/geom.h"
#include "ut.h"

#define PTS_CAP 100000
#define VOX_CAP (1u << 17)
static wfs_pt_t g_in[PTS_CAP];
static wfs_pt_t g_out[PTS_CAP];
static wfs_voxel_t g_vox[VOX_CAP];
static uint32_t g_queue[VOX_CAP];

static wfs_cluster_ws_t ws(void) {
    wfs_cluster_ws_t w = { g_vox, g_queue, VOX_CAP, 0 };
    return w;
}

static wfs_plane_t floor_plane(double z) {
    wfs_plane_t p = { { 0.0, 0.0, 1.0 }, z, 0, 0, { 0, 0 }, { 0, 0 } };
    return p;
}

/* Surface of an upright box standing on z = z0: the top and the four sides, sampled every
 * step metres at half-step offsets so no point sits on a voxel boundary. Appends to g_in. */
static void add_box(size_t *n, double x0, double y0, double w, double d, double h, double z0,
                    double step) {
    for (double x = x0 + step / 2; x < x0 + w; x += step) {
        for (double y = y0 + step / 2; y < y0 + d; y += step) {
            wfs_pt_t t = { (float)x, (float)y, (float)(z0 + h) };
            g_in[(*n)++] = t;
        }
    }
    for (double z = z0 + step / 2; z < z0 + h; z += step) {
        for (double x = x0 + step / 2; x < x0 + w; x += step) {
            wfs_pt_t a = { (float)x, (float)y0, (float)z }, b = { (float)x, (float)(y0 + d), (float)z };
            g_in[(*n)++] = a;
            g_in[(*n)++] = b;
        }
        for (double y = y0 + step / 2; y < y0 + d; y += step) {
            wfs_pt_t a = { (float)x0, (float)y, (float)z }, b = { (float)(x0 + w), (float)y, (float)z };
            g_in[(*n)++] = a;
            g_in[(*n)++] = b;
        }
    }
}

static size_t count_above(size_t first, size_t n, double z) {
    size_t c = 0;
    for (size_t i = first; i < n; i++) {
        c += g_in[i].z > z + WFS_PLANE_TOL_M;
    }
    return c;
}

static void test_one_box(void) {
    size_t n = 0;
    add_box(&n, 0.30, 0.10, 0.06, 0.05, 0.04, 0.0, 0.002);
    wfs_plane_t pl = floor_plane(0.0);
    wfs_cluster_ws_t w = ws();
    wfs_cluster_t cl[8];
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &w, g_out, cl, 8), 1);
    CHECK_EQ_INT(cl[0].first, 0);
    CHECK_EQ_INT(cl[0].count, count_above(0, n, 0.0));
    CHECK_NEAR(cl[0].lo[0], 0.300, 1e-5);             /* the sides lie on the faces */
    CHECK_NEAR(cl[0].hi[0], 0.360, 1e-5);
    CHECK_NEAR(cl[0].hi[2], 0.04, 1e-5);
    CHECK(cl[0].lo[2] > WFS_PLANE_TOL_M);              /* points in the plane's band are out */
    CHECK(w.nvox > 0 && w.nvox < cl[0].count);         /* downsampled */
}

static void test_separation(void) {
    wfs_plane_t pl = floor_plane(0.0);
    wfs_cluster_t cl[8];
    /* The gap is measured between facing faces; side points lie on the faces. */
    struct { double gap; int want; } cases[] = {
        { 0.020, 2 },      /* technical-doc: two boxes 2 cm apart yield two clusters */
        { 0.012, 2 },      /* more than two voxels apart: always apart */
        { 0.003, 1 },      /* closer than WFS_VOXEL_M: one cluster, the known limit */
        { 0.000, 1 },      /* touching */
    };
    for (size_t k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        size_t n = 0;
        add_box(&n, 0.30, 0.10, 0.06, 0.06, 0.04, 0.0, 0.002);
        add_box(&n, 0.36 + cases[k].gap, 0.10, 0.06, 0.06, 0.04, 0.0, 0.002);
        wfs_cluster_ws_t w = ws();
        int got = cluster_find_objects(g_in, n, &pl, 1, &w, g_out, cl, 8);
        CHECK_EQ_INT(got, cases[k].want);
        size_t total = 0;
        for (int i = 0; i < got; i++) {
            total += cl[i].count;
        }
        CHECK_EQ_INT(total, count_above(0, n, 0.0));       /* every point lands somewhere */
    }
}

static void test_grouping(void) {
    size_t n = 0;
    add_box(&n, 0.30, 0.10, 0.06, 0.06, 0.04, 0.0, 0.002);
    add_box(&n, 0.50, -0.10, 0.05, 0.05, 0.05, 0.0, 0.002);
    wfs_plane_t pl = floor_plane(0.0);
    wfs_cluster_ws_t w = ws();
    wfs_cluster_t cl[8];
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &w, g_out, cl, 8), 2);
    /* Points of each cluster are contiguous in out and lie inside that cluster's box. */
    CHECK_EQ_INT(cl[0].count + cl[1].count, count_above(0, n, 0.0));
    CHECK(cl[0].first + cl[0].count == cl[1].first || cl[1].first + cl[1].count == cl[0].first);
    for (int c = 0; c < 2; c++) {
        for (uint32_t i = cl[c].first; i < cl[c].first + cl[c].count; i++) {
            CHECK(g_out[i].x >= cl[c].lo[0] && g_out[i].x <= cl[c].hi[0]);
            CHECK(g_out[i].y >= cl[c].lo[1] && g_out[i].y <= cl[c].hi[1]);
            CHECK(g_out[i].z >= cl[c].lo[2] && g_out[i].z <= cl[c].hi[2]);
        }
    }
    /* At most max_clusters are returned. */
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &w, g_out, cl, 1), 1);
}

static void test_size_filters(void) {
    wfs_plane_t pl = floor_plane(0.0);
    wfs_cluster_ws_t w = ws();
    wfs_cluster_t cl[8];
    size_t n = 0;
    /* A 2.4 cm sheet of 79 points, 3.4 mm apart so the voxels join: one point short of
     * WFS_CLUSTER_MIN_PTS. The same sheet with 80 points is kept. */
    for (int i = 0; i < 8; i++) {
        for (int j = 0; j < 10; j++) {
            wfs_pt_t p = { (float)(0.30 + 0.0034 * i), (float)(0.10 + 0.0034 * j), 0.0525f };
            g_in[n++] = p;
        }
    }
    CHECK_EQ_INT(n, WFS_CLUSTER_MIN_PTS);
    CHECK_EQ_INT(cluster_find_objects(g_in, n - 1, &pl, 1, &w, g_out, cl, 8), 0);
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &w, g_out, cl, 8), 1);

    /* Many points but a 1.5 cm cube: dense sampling, still under WFS_OBJ_MIN_M. */
    n = 0;
    add_box(&n, 0.30, 0.10, 0.015, 0.015, 0.015, 0.0, 0.0004);
    CHECK(n > WFS_CLUSTER_MIN_PTS);
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &w, g_out, cl, 8), 0);

    /* A 2 cm cube with enough points is kept: the smallest object. */
    n = 0;
    add_box(&n, 0.30, 0.10, 0.021, 0.021, 0.021, 0.0, 0.002);
    CHECK(n >= WFS_CLUSTER_MIN_PTS);
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &w, g_out, cl, 8), 1);

    /* A 30 cm long bar is wider than WFS_OBJ_MAX_M. */
    n = 0;
    add_box(&n, 0.10, 0.10, 0.30, 0.05, 0.05, 0.0, 0.004);
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &w, g_out, cl, 8), 0);
}

static void test_planes(void) {
    wfs_cluster_ws_t w = ws();
    wfs_cluster_t cl[8];
    size_t n = 0;
    /* A box standing on a shelf at z = 0.3 sits above the floor too: one cluster. */
    wfs_plane_t both[2] = { floor_plane(0.0), floor_plane(0.30) };
    add_box(&n, 0.30, 0.10, 0.06, 0.06, 0.04, 0.30, 0.002);
    CHECK_EQ_INT(cluster_find_objects(g_in, n, both, 2, &w, g_out, cl, 8), 1);
    /* Points under every plane do not exist for the clusterer. */
    n = 0;
    add_box(&n, 0.30, 0.10, 0.06, 0.06, 0.04, -0.10, 0.002);
    wfs_plane_t one = floor_plane(0.0);
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &one, 1, &w, g_out, cl, 8), 0);
    /* A box at z 0..0.04 with the support plane at 0.02: only the part above it is used. */
    n = 0;
    add_box(&n, 0.30, 0.10, 0.06, 0.06, 0.04, 0.0, 0.002);
    wfs_plane_t mid = floor_plane(0.02);
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &mid, 1, &w, g_out, cl, 8), 1);
    CHECK_EQ_INT(cl[0].count, count_above(0, n, 0.02));
    /* No plane: nothing stands on anything. */
    CHECK_EQ_INT(cluster_find_objects(g_in, n, NULL, 0, &w, g_out, cl, 8), 0);
}

static void test_voxel_downsample(void) {
    /* A 5 cm x 5 cm sheet 2 mm above the 4 mm band, one point per millimetre of x and y,
     * lying exactly on a 10 x 10 block of voxels: 100 occupied voxels, 25 points each. */
    size_t n = 0;
    for (int i = 0; i < 50; i++) {
        for (int j = 0; j < 50; j++) {
            wfs_pt_t p = { (float)(0.1005 + 0.001 * i), (float)(0.2005 + 0.001 * j), 0.0525f };
            g_in[n++] = p;
        }
    }
    wfs_plane_t pl = floor_plane(0.0);
    wfs_cluster_ws_t w = ws();
    wfs_cluster_t cl[2];
    /* The sheet has 2500 points over a 7 cm diagonal: it is one kept cluster. */
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &w, g_out, cl, 2), 1);
    CHECK_EQ_INT(w.nvox, 100);
    CHECK_EQ_INT(cl[0].count, 2500);
}

static void test_errors(void) {
    wfs_plane_t pl = floor_plane(0.0);
    wfs_cluster_t cl[2];
    size_t n = 0;
    add_box(&n, 0.30, 0.10, 0.06, 0.06, 0.04, 0.0, 0.002);
    /* A table too small for the voxels: -1, not a crash or a wrong answer. */
    wfs_cluster_ws_t tiny = { g_vox, g_queue, 16, 0 };
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &tiny, g_out, cl, 2), -1);
    wfs_cluster_ws_t odd = { g_vox, g_queue, 100, 0 };           /* not a power of two */
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &odd, g_out, cl, 2), -2);
    wfs_cluster_ws_t w = ws();
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &w, NULL, cl, 2), -2);
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &w, g_out, cl, 0), -2);
    CHECK_EQ_INT(cluster_find_objects(g_in, 0, &pl, 1, &w, g_out, cl, 2), 0);
}

int main(void) {
    test_one_box();
    test_separation();
    test_grouping();
    test_size_filters();
    test_planes();
    test_voxel_downsample();
    test_errors();
    return UT_DONE();
}
