/* tests/scoring/scene_shim.c -- wfs-eyes' geometry chain as a function a script can call.
 *
 * tests/scoring/score_scenes.py builds this with the repository's own qnx/eyes sources and calls
 * ev_frame() once per rendered depth image. It is the same frame_find_objects() that wfs-eyes calls
 * (qnx/eyes/pipeline.c), with the same input a camera frame gives it; nothing is changed or tuned.
 * Host only. The scratch and output blocks are about 10 MB and 20 KB, so they are static. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/eyes/frame.h"

#define EV_COLS 8   /* shape, size w, d, h, centre x, y, z, point count */

static wfs_frame_scratch_t g_scratch;
static wfs_frame_out_t g_out;

/* k4: fx, fy, cx, cy. pose7: camera-to-bench p (3) then q (w, x, y, z). arm_q: 7 joint angles in
 * radians, or NULL. rows: max_rows x EV_COLS doubles. Returns the detection count (at most
 * max_rows), or a negative WFS_FRAME_ERR_* code. */
int ev_frame(const uint16_t *depth_mm, const double *k4, const double *pose7, const double *arm_q,
             uint64_t seed, double *rows, int max_rows) {
    wfs_frame_in_t in;
    memset(&in, 0, sizeof in);
    in.depth_mm = depth_mm;
    in.w = WFS_CAM_W;
    in.h = WFS_CAM_H;
    in.k.fx = k4[0];
    in.k.fy = k4[1];
    in.k.cx = k4[2];
    in.k.cy = k4[3];
    memcpy(in.cam_to_bench.p, pose7, 3 * sizeof(double));
    memcpy(in.cam_to_bench.q, pose7 + 3, 4 * sizeof(double));
    in.arm_q = arm_q;
    in.seed = seed;
    int rc = frame_find_objects(&in, &g_scratch, &g_out);
    if (rc != WFS_FRAME_OK) return rc;
    int n = g_out.ndets < max_rows ? g_out.ndets : max_rows;
    for (int i = 0; i < n; i++) {
        const wfs_fit_t *f = &g_out.info[i].fit;
        double *r = rows + (size_t)i * EV_COLS;
        r[0] = (double)f->shape;
        r[1] = f->size[0];
        r[2] = f->size[1];
        r[3] = f->size[2];
        r[4] = f->pose.p[0];
        r[5] = f->pose.p[1];
        r[6] = f->pose.p[2];
        r[7] = (double)f->npts;
    }
    return n;
}
