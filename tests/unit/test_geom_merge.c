// SOURCES: qnx/eyes/backproject.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c tests/synth/synth.c tests/synth/pipeline.c
/* tests/unit/test_geom_merge.c -- the documented limit of the voxel clustering.
 *
 * Two boxes closer together than WFS_VOXEL_M (5 mm) come out as one cluster, and one fitted
 * "box" as wide as both: the grid cannot tell them apart. Boxes a few centimetres apart are
 * two. This test pins both sides of that limit so a change to the voxel size shows up here
 * (technical-doc 5.3; docs/config-thresholds.md, "Two parts show as one"). */
#include <stdint.h>

#include "../../qnx/eyes/geom.h"
#include "../synth/pipeline.h"
#include "../synth/synth.h"
#include "math3d.h"
#include "ut.h"

#define W WFS_CAM_W
#define H WFS_CAM_H
#define DEG (WFS_GEOM_PI / 180.0)

static uint16_t g_depth[W * H];
static synth_result_t g_res;
static const wfs_intrinsics_t K = { 525.0, 525.0, 319.5, 239.5 };

/* Two 6 x 6 x 5 cm boxes side by side across the line of sight, gap_m between facing sides. */
static void run(double gap_m, double az, double elev_deg) {
    const double side = 0.06, tall = 0.05, dist = 1.0;
    double e = elev_deg * DEG;
    double fwd[3] = { cos(az), sin(az), 0.0 }, lat[3] = { -sin(az), cos(az), 0.0 };
    const double tgt[3] = { 0.5, 0.0, 0.0 };
    double eye[3] = { tgt[0] - dist * cos(e) * fwd[0], tgt[1] - dist * cos(e) * fwd[1],
                      dist * sin(e) };
    wfs_pose_t cam;
    synth_look_at(eye, tgt, &cam);
    double off = 0.5 * (side + gap_m);                    /* centre of each box from the middle */
    synth_prim_t prims[3] = {
        { SHAPE_BOX, { 10.0, 10.0, 0.1 }, { 0.5, 0.0, -0.05 }, 0.0 },
        { SHAPE_BOX, { side, side, tall }, { tgt[0] - off * lat[0], tgt[1] - off * lat[1], 0.5 * tall }, az },
        { SHAPE_BOX, { side, side, tall }, { tgt[0] + off * lat[0], tgt[1] + off * lat[1], 0.5 * tall }, az },
    };
    synth_render_depth(g_depth, NULL, W, H, &K, &cam, prims, 3, 0.0, 1);
    synth_run_pipeline(g_depth, &K, &cam, 7, &g_res);
}

int main(void) {
    const double azs[] = { 0.0, 0.25, -0.25, 0.5 };
    const double elevs[] = { 45.0, 55.0 };
    for (size_t a = 0; a < sizeof azs / sizeof azs[0]; a++) {
        for (size_t v = 0; v < sizeof elevs / sizeof elevs[0]; v++) {
            /* Closer than one voxel: touching, 1 mm and 3 mm. One cluster, one wide box. */
            const double merged[] = { 0.0, 0.001, 0.003 };
            for (size_t g = 0; g < sizeof merged / sizeof merged[0]; g++) {
                run(merged[g], azs[a], elevs[v]);
                CHECK(merged[g] < WFS_VOXEL_M);
                CHECK_EQ_INT(g_res.nplanes, 1);
                CHECK_EQ_INT(g_res.nclusters, 1);
                CHECK_EQ_INT(g_res.nfits, 1);
                if (g_res.nfits == 1) {
                    CHECK_EQ_INT(g_res.fits[0].shape, SHAPE_BOX);
                    CHECK_NEAR(g_res.fits[0].size[0], 0.12 + merged[g], 0.006);   /* both */
                    CHECK_NEAR(g_res.fits[0].size[1], 0.06, 0.006);
                }
            }
            /* More than two voxels apart (12 mm) and 2 cm apart: two clusters, two boxes. */
            const double apart[] = { 0.012, 0.020, 0.040 };
            for (size_t g = 0; g < sizeof apart / sizeof apart[0]; g++) {
                run(apart[g], azs[a], elevs[v]);
                CHECK(apart[g] > 2.0 * WFS_VOXEL_M);
                CHECK_EQ_INT(g_res.nclusters, 2);
                CHECK_EQ_INT(g_res.nfits, 2);
                for (int k = 0; k < g_res.nfits; k++) {
                    CHECK_EQ_INT(g_res.fits[k].shape, SHAPE_BOX);
                    CHECK_NEAR(g_res.fits[k].size[0], 0.06, 0.005);
                    CHECK_NEAR(g_res.fits[k].size[1], 0.06, 0.005);
                    CHECK_NEAR(g_res.fits[k].size[2], 0.05, 0.003);
                }
            }
        }
    }
    return UT_DONE();
}
