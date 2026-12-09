// SOURCES: qnx/eyes/cluster.c
/* tests/unit/test_geom_cluster_paths.c -- cluster_find_objects keeps each point's voxel slot in
 * the queue when there are no more points than vox_cap, and recomputes it otherwise. Both paths
 * must give the very same clusters and the very same grouped points. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/eyes/geom.h"
#include "ut.h"

#define PTS_CAP  6000
#define BIG_CAP  (1u << 14)
#define SMALL_CAP 2048u            /* fewer than the points below, room for the voxels */

static wfs_pt_t    g_in[PTS_CAP], g_out_a[PTS_CAP], g_out_b[PTS_CAP];
static wfs_voxel_t g_vox_a[BIG_CAP], g_vox_b[SMALL_CAP];
static uint32_t    g_q_a[BIG_CAP], g_q_b[SMALL_CAP];

/* Top and sides of an upright box on z = 0, every step metres at half-step offsets. */
static void add_box(size_t *n, double x0, double y0, double w, double d, double h, double step) {
    for (double x = x0 + step / 2; x < x0 + w; x += step) {
        for (double y = y0 + step / 2; y < y0 + d; y += step) {
            g_in[(*n)++] = (wfs_pt_t){ (float)x, (float)y, (float)h };
        }
    }
    for (double z = step / 2; z < h; z += step) {
        for (double x = x0 + step / 2; x < x0 + w; x += step) {
            g_in[(*n)++] = (wfs_pt_t){ (float)x, (float)y0, (float)z };
            g_in[(*n)++] = (wfs_pt_t){ (float)x, (float)(y0 + d), (float)z };
        }
        for (double y = y0 + step / 2; y < y0 + d; y += step) {
            g_in[(*n)++] = (wfs_pt_t){ (float)x0, (float)y, (float)z };
            g_in[(*n)++] = (wfs_pt_t){ (float)(x0 + w), (float)y, (float)z };
        }
    }
}

int main(void) {
    size_t n = 0;
    add_box(&n, 0.30, 0.10, 0.06, 0.05, 0.04, 0.0025);      /* two objects 2 cm apart ...    */
    add_box(&n, 0.38, 0.10, 0.05, 0.05, 0.05, 0.0025);
    add_box(&n, 0.60, 0.30, 0.01, 0.01, 0.01, 0.002);       /* ... and a speck that is dropped */
    for (size_t i = 0; i < 50; i++) {                       /* points in the plane's band */
        g_in[n++] = (wfs_pt_t){ 0.1f + 0.001f * (float)i, 0.1f, 0.001f };
    }
    CHECK(n > SMALL_CAP && n < PTS_CAP);
    const wfs_plane_t pl = { { 0.0, 0.0, 1.0 }, 0.0, 0, 0, { 0, 0 }, { 0, 0 } };
    wfs_cluster_ws_t wa = { g_vox_a, g_q_a, BIG_CAP, 0 };
    wfs_cluster_ws_t wb = { g_vox_b, g_q_b, SMALL_CAP, 0 };
    wfs_cluster_t ca[8], cb[8];
    CHECK(n <= wa.vox_cap);                                 /* a: slots kept */
    CHECK(n > wb.vox_cap);                                  /* b: recomputed */
    const int na = cluster_find_objects(g_in, n, &pl, 1, &wa, g_out_a, ca, 8);
    const int nb = cluster_find_objects(g_in, n, &pl, 1, &wb, g_out_b, cb, 8);
    CHECK_EQ_INT(na, 2);
    CHECK_EQ_INT(nb, na);
    CHECK_EQ_INT((int)wa.nvox, (int)wb.nvox);
    /* The numbering follows the slot order, which depends on the table size, so match each
     * cluster of a to the one of b with the same box, then compare their points. */
    uint32_t total = 0;
    for (int i = 0; i < na && i < nb; i++) {
        int j = 0;
        while (j < nb && memcmp(ca[i].lo, cb[j].lo, sizeof ca[i].lo) != 0) {
            j++;
        }
        CHECK(j < nb);
        if (j == nb) {
            continue;
        }
        CHECK_EQ_INT(ca[i].count, cb[j].count);
        CHECK(memcmp(ca[i].hi, cb[j].hi, sizeof ca[i].hi) == 0);
        CHECK(ca[i].count > WFS_CLUSTER_MIN_PTS);
        CHECK(memcmp(&g_out_a[ca[i].first], &g_out_b[cb[j].first],
                     sizeof(wfs_pt_t) * ca[i].count) == 0);
        total += ca[i].count;
    }
    CHECK(total > 0 && total < n);
    return UT_DONE();
}
