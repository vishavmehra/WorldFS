/* tests/synth/pipeline.h -- the whole perception geometry chain, for the scene tests.
 * depth image -> points -> support planes -> clusters -> fits, on static buffers (host only,
 * so a big array here is fine; on the target the eyes process owns the equivalent). */
#ifndef WFS_SYNTH_PIPELINE_H
#define WFS_SYNTH_PIPELINE_H

#include "../../qnx/eyes/geom.h"

#define SYNTH_MAX_CLUSTERS 16

typedef struct {
    size_t        npts;                      /* points after back-projection */
    int           nplanes;
    wfs_plane_t   planes[WFS_PLANE_MAX];
    int           nclusters;                 /* returned by cluster_find_objects */
    wfs_cluster_t clusters[SYNTH_MAX_CLUSTERS];
    int           nfits;                     /* clusters that fit_cluster_shape accepted */
    wfs_fit_t     fits[SYNTH_MAX_CLUSTERS];
} synth_result_t;

/* Runs the chain with every pixel (stride 1). Returns nclusters, or its negative error. */
int synth_run_pipeline(const uint16_t *depth_mm, const wfs_intrinsics_t *k,
                       const wfs_pose_t *cam_to_bench, uint64_t seed, synth_result_t *r);

#endif /* WFS_SYNTH_PIPELINE_H */
