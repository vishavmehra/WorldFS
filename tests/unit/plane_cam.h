/* tests/unit/plane_cam.h -- a synthetic pinhole camera for the desk-plane tests (host only).
 *
 * Shared by test_plane_ray.c and test_frame_rgb.c. The projection is written here, with the
 * rotation matrix transposed and a divide by depth, independently of plane_ray.c, so a test that
 * projects a known desk point to a pixel and recovers it checks the code and not itself. Camera
 * frame: x right, y down, z forward. Bench frame: X forward, Y left, Z up. */
#ifndef WFS_TEST_PLANE_CAM_H
#define WFS_TEST_PLANE_CAM_H

#include <math.h>

#include "math3d.h"
#include "../../qnx/eyes/geom.h"

static const wfs_intrinsics_t K = {540.0, 538.0, 322.25, 238.75};   /* fx != fy, off-centre */
typedef struct { wfs_pose_t pose; double R[3][3]; } cam_t;

/* Camera at (px, py, pz) looking along fwd, rolled by roll radians about its axis. Columns of R
 * are the camera's x (right), y (down) and z (forward) axes in the bench frame. */
static inline cam_t make_cam(double px, double py, double pz, const double fwd_in[3], double roll) {
    cam_t c;
    double f[3], hint[3] = {0, 0, 1}, right[3], down[3];
    math3d_copy_v3(fwd_in, f);
    math3d_normalize_v3(f);
    if (fabs(f[2]) > 0.999) {
        math3d_set_v3(hint, 1, 0, 0);
    }
    math3d_cross_v3(f, hint, right);
    math3d_normalize_v3(right);
    math3d_cross_v3(f, right, down);
    double r2[3], d2[3];
    for (int i = 0; i < 3; i++) {
        r2[i] = cos(roll) * right[i] + sin(roll) * down[i];
        d2[i] = -sin(roll) * right[i] + cos(roll) * down[i];
    }
    for (int i = 0; i < 3; i++) {
        c.R[i][0] = r2[i];
        c.R[i][1] = d2[i];
        c.R[i][2] = f[i];
    }
    math3d_quat_from_mat3(c.R, c.pose.q);
    math3d_set_v3(c.pose.p, px, py, pz);
    return c;
}

/* The pinhole, on its own: camera coordinates are R^T (P - o). Returns 0 if P is behind. */
static inline int project(const cam_t *c, const double P[3], double *u, double *v, double *zc) {
    double pc[3];
    for (int j = 0; j < 3; j++) {
        pc[j] = 0;
        for (int i = 0; i < 3; i++) {
            pc[j] += c->R[i][j] * (P[i] - c->pose.p[i]);
        }
    }
    *u = *v = *zc = 0.0; /* defined outputs on the behind-camera path too */
    if (!(pc[2] > 1e-9)) {
        return 0;
    }
    *u = K.fx * pc[0] / pc[2] + K.cx;
    *v = K.fy * pc[1] / pc[2] + K.cy;
    *zc = pc[2];
    return 1;
}

/* sin of the elevation of the ray from the camera to P (positive: looking up at it). */
static inline double elev_sin(const cam_t *c, const double P[3]) {
    double d[3];
    math3d_sub_v3(P, c->pose.p, d);
    return d[2] / math3d_norm_v3(d);
}

typedef struct { const char *name; cam_t cam; } named_cam_t;

static inline void cams(named_cam_t out[5]) {
    static const double f_a[3] = {1, 0, -0.8}, f_b[3] = {0.3, 0, -1}, f_c[3] = {0, 0, -1};
    static const double f_d[3] = {1, -0.7, -0.6}, f_e[3] = {1, 0, -0.12};
    out[0] = (named_cam_t){"39 deg down", make_cam(-0.30, 0.00, 0.45, f_a, 0.0)};
    out[1] = (named_cam_t){"73 deg down", make_cam(0.20, 0.10, 0.60, f_b, 0.0)};
    out[2] = (named_cam_t){"top down", make_cam(0.35, -0.05, 0.70, f_c, 0.0)};
    out[3] = (named_cam_t){"rolled and yawed", make_cam(-0.20, 0.30, 0.40, f_d, 0.26)};
    out[4] = (named_cam_t){"low", make_cam(-0.30, 0.00, 0.12, f_e, 0.0)};
}

#endif /* WFS_TEST_PLANE_CAM_H */
