/* qnx/eyes/backproject.c -- depth image to bench-frame points, and back (pure). */
#include "geom.h"
#include "math3d.h"

size_t backproject_depth_image(const uint16_t *depth_mm, int w, int h,
                               const wfs_intrinsics_t *k, const wfs_pose_t *cam_to_bench,
                               int stride, wfs_pt_t *out, size_t cap) {
    if (depth_mm == NULL || k == NULL || cam_to_bench == NULL || out == NULL ||
        w <= 0 || h <= 0 || !(k->fx > 0.0) || !(k->fy > 0.0)) {
        return 0;
    }
    if (stride < 1) {
        stride = 1;
    }
    double R[3][3];
    math3d_mat3_from_quat(cam_to_bench->q, R);
    const double *t = cam_to_bench->p;
    size_t count = 0;
    for (int v = 0; v < h; v += stride) {
        const double ky = (v - k->cy) / k->fy;
        for (int u = 0; u < w; u += stride) {
            uint16_t mm = depth_mm[(size_t)v * (size_t)w + (size_t)u];
            double z = mm / 1000.0;
            /* Division, not multiplication: 300 / 1000.0 is exactly the literal 0.3. */
            if (mm == 0 || z < WFS_DEPTH_MIN_M || z > WFS_DEPTH_MAX_M) {
                continue;
            }
            if (count == cap) {
                return count;
            }
            double x = (u - k->cx) / k->fx * z;
            double y = ky * z;
            out[count].x = (float)(R[0][0] * x + R[0][1] * y + R[0][2] * z + t[0]);
            out[count].y = (float)(R[1][0] * x + R[1][1] * y + R[1][2] * z + t[1]);
            out[count].z = (float)(R[2][0] * x + R[2][1] * y + R[2][2] * z + t[2]);
            count++;
        }
    }
    return count;
}

int backproject_project_point(const wfs_intrinsics_t *k, const wfs_pose_t *cam_to_bench,
                              const double p_bench[3], double *u, double *v, double *z_m) {
    wfs_pose_t inv;
    double pc[3];
    math3d_invert_pose(cam_to_bench, &inv);
    math3d_apply_pose(&inv, p_bench, pc);
    if (!(pc[2] > 0.0)) {
        return -1;
    }
    *u = k->fx * pc[0] / pc[2] + k->cx;
    *v = k->fy * pc[1] / pc[2] + k->cy;
    *z_m = pc[2];
    return 0;
}
