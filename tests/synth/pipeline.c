/* tests/synth/pipeline.c -- see pipeline.h. */
#include "pipeline.h"

#define NPIX ((size_t)WFS_CAM_W * (size_t)WFS_CAM_H)
#define VOX_CAP (1u << 17)

static wfs_pt_t g_pts[NPIX];
static wfs_pt_t g_out[NPIX];
static wfs_voxel_t g_vox[VOX_CAP];
static uint32_t g_queue[VOX_CAP];

int synth_run_pipeline(const uint16_t *depth_mm, const wfs_intrinsics_t *k,
                       const wfs_pose_t *cam_to_bench, uint64_t seed, synth_result_t *r) {
    r->npts = backproject_depth_image(depth_mm, WFS_CAM_W, WFS_CAM_H, k, cam_to_bench, 1,
                                      g_pts, NPIX);
    size_t n = r->npts;
    r->nplanes = plane_find_supports(g_pts, &n, seed, r->planes, WFS_PLANE_MAX);
    wfs_cluster_ws_t ws = { g_vox, g_queue, VOX_CAP, 0 };
    r->nclusters = cluster_find_objects(g_pts, n, r->planes, r->nplanes, &ws, g_out,
                                        r->clusters, SYNTH_MAX_CLUSTERS);
    r->nfits = 0;
    for (int i = 0; i < r->nclusters; i++) {
        if (fit_cluster_shape(&g_out[r->clusters[i].first], r->clusters[i].count, r->planes,
                              r->nplanes, &r->fits[r->nfits]) == 0) {
            r->nfits++;
        }
    }
    return r->nclusters;
}
