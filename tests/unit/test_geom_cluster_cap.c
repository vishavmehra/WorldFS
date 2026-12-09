// SOURCES: qnx/eyes/cluster.c
/* tests/unit/test_geom_cluster_cap.c -- cluster_find_objects applies the size filter first and
 * the max_clusters cap after it. Specks (80 or more points, under WFS_OBJ_MIN_M across) must not
 * use up the slots that real objects need, whichever order the hash table lists them in. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/eyes/geom.h"
#include "ut.h"

#define PTS_CAP 60000
#define VOX_CAP (1u << 15)

static wfs_pt_t    g_in[PTS_CAP], g_out[PTS_CAP];
static wfs_voxel_t g_vox[VOX_CAP];
static uint32_t    g_q[VOX_CAP];

/* Top and sides of an upright box on z = 0, every step metres at half-step offsets. */
static void add_box(size_t *n, double x0, double y0, double s, double h, double step) {
    for (double x = x0 + step / 2; x < x0 + s; x += step) {
        for (double y = y0 + step / 2; y < y0 + s; y += step) {
            g_in[(*n)++] = (wfs_pt_t){ (float)x, (float)y, (float)h };
        }
    }
    for (double z = step / 2; z < h; z += step) {
        for (double t = step / 2; t < s; t += step) {
            g_in[(*n)++] = (wfs_pt_t){ (float)(x0 + t), (float)y0, (float)z };
            g_in[(*n)++] = (wfs_pt_t){ (float)(x0 + t), (float)(y0 + s), (float)z };
            g_in[(*n)++] = (wfs_pt_t){ (float)x0, (float)(y0 + t), (float)z };
            g_in[(*n)++] = (wfs_pt_t){ (float)(x0 + s), (float)(y0 + t), (float)z };
        }
    }
}

/* nspeck specks (1.5 cm cubes, over 80 points each) and nreal 5 cm cubes, all 4 cm or more
 * apart. Runs cluster_find_objects with the cap and checks that the first min(cap, nreal) real
 * objects are what comes back. */
static void run(int nspeck, int nreal, int cap) {
    size_t n = 0;
    for (int i = 0; i < nspeck; i++) {
        add_box(&n, 0.04 * (i % 6), 0.50 + 0.04 * (i / 6), 0.015, 0.015, 0.0015);
    }
    for (int i = 0; i < nreal; i++) {
        add_box(&n, 0.10 * (i % 8), 0.10 * (i / 8), 0.05, 0.05, 0.0025);
    }
    CHECK(n < PTS_CAP);
    const wfs_plane_t pl = { { 0.0, 0.0, 1.0 }, 0.0, 0, 0, { 0, 0 }, { 0, 0 } };
    wfs_cluster_ws_t ws = { g_vox, g_q, VOX_CAP, 0 };
    wfs_cluster_t cl[16];
    const int want = nreal < cap ? nreal : cap;
    const int got = cluster_find_objects(g_in, n, &pl, 1, &ws, g_out, cl, cap);
    if (got != want) {
        fprintf(stderr, "cap test: %d specks, %d real, cap %d: got %d\n", nspeck, nreal, cap, got);
    }
    CHECK_EQ_INT(got, want);
    for (int i = 0; i < got && i < want; i++) {
        CHECK(cl[i].hi[0] - cl[i].lo[0] > 0.045f && cl[i].hi[0] - cl[i].lo[0] < 0.055f);
        CHECK(cl[i].hi[1] - cl[i].lo[1] > 0.045f && cl[i].hi[1] - cl[i].lo[1] < 0.055f);
        CHECK(cl[i].lo[1] < 0.2f);                  /* a real object, not a speck's row */
        CHECK(cl[i].count > 400);
    }
}

int main(void) {
    run(20, 3, 3);       /* the real ones are the only candidates the filter lets through */
    run(20, 3, 8);       /* room for all: the plain path */
    run(20, 5, 3);       /* more real objects than slots: exactly the cap */
    run(20, 7, 2);       /* batches of 2 over 27 candidates */
    run(20, 1, 1);
    run(0, 4, 4);        /* nothing to filter */
    return UT_DONE();
}
