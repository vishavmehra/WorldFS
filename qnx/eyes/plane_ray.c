/* qnx/eyes/plane_ray.c -- pixel rays and the desk plane for one camera without depth (pure). */
#include <math.h>
#include <string.h>

#include "math3d.h"
#include "plane_ray.h"

static int all_finite(const double *v, int n) {
    for (int i = 0; i < n; i++) {
        if (!isfinite(v[i])) {
            return 0;
        }
    }
    return 1;
}

int plane_pixel_ray(const wfs_intrinsics_t *k, const wfs_pose_t *cam_to_bench, double u, double v,
                    plane_ray_t *ray) {
    if (k == NULL || cam_to_bench == NULL || ray == NULL) {
        return PLANE_E_ARG;
    }
    if (!(k->fx > 0.0) || !(k->fy > 0.0) || !isfinite(k->fx) || !isfinite(k->fy) ||
        !isfinite(k->cx) || !isfinite(k->cy) || !isfinite(u) || !isfinite(v) ||
        !all_finite(cam_to_bench->p, 3) || !all_finite(cam_to_bench->q, 4)) {
        return PLANE_E_ARG;
    }
    /* Divide by the largest component before normalising: squaring a component near 1e-162
     * underflows (the norm comes out wrong and the rotation is not unit), and one above 1e154
     * overflows. After this every component is within 1 and the largest is exactly 1. */
    double q[4];
    const double qm = fmax(fmax(fabs(cam_to_bench->q[0]), fabs(cam_to_bench->q[1])),
                           fmax(fabs(cam_to_bench->q[2]), fabs(cam_to_bench->q[3])));
    if (!(qm > 0.0)) {
        return PLANE_E_ARG;                           /* the zero quaternion is no rotation */
    }
    for (int i = 0; i < 4; i++) {
        q[i] = cam_to_bench->q[i] / qm;
    }
    if (math3d_normalize_quat(q) != 0) {
        return PLANE_E_ARG;
    }
    /* Divide by the largest component before normalising, so a huge (u - cx) / fx cannot
     * overflow the squared length and collapse the direction to zero. */
    double dc[3] = { (u - k->cx) / k->fx, (v - k->cy) / k->fy, 1.0 };
    const double m = fmax(fmax(fabs(dc[0]), fabs(dc[1])), 1.0);
    math3d_scale_v3(dc, 1.0 / m, dc);
    double d[3];
    if (!all_finite(dc, 3) || math3d_normalize_v3(dc) != 0) {
        return PLANE_E_ARG;
    }
    math3d_rotate_v3(q, dc, d);
    if (!all_finite(d, 3)) {
        return PLANE_E_ARG;
    }
    math3d_copy_v3(cam_to_bench->p, ray->o);
    math3d_copy_v3(d, ray->d);
    return PLANE_OK;
}

int plane_intersect_z(const plane_ray_t *ray, double z0, double hit[3], double *range_m) {
    if (ray == NULL || hit == NULL || !isfinite(z0) || !all_finite(ray->o, 3) ||
        !all_finite(ray->d, 3)) {
        return PLANE_E_ARG;
    }
    double d[3];
    math3d_copy_v3(ray->d, d);
    if (math3d_normalize_v3(d) != 0) {                /* a zero direction is no ray */
        return PLANE_E_ARG;
    }
    if (fabs(d[2]) < sin(WFS_PLANE_MIN_RAY_ANGLE_RAD)) {
        return PLANE_E_PARALLEL;
    }
    const double t = (z0 - ray->o[2]) / d[2];         /* distance along the unit direction */
    if (!(t > 0.0)) {
        return PLANE_E_BEHIND;
    }
    double p[3];
    math3d_axpy_v3(ray->o, t, d, p);
    p[2] = z0;                                        /* exact, not o_z + t d_z */
    if (!all_finite(p, 3) || !isfinite(t)) {
        return PLANE_E_ARG;                           /* inputs so large the sum overflowed */
    }
    math3d_copy_v3(p, hit);
    if (range_m != NULL) {
        *range_m = t;
    }
    return PLANE_OK;
}

/* The desk point under pixel (u, v). */
static int cast_to_desk(const wfs_intrinsics_t *k, const wfs_pose_t *pose, double u, double v,
                        double z0, double hit[3], double *range_m) {
    plane_ray_t ray;
    const int rc = plane_pixel_ray(k, pose, u, v, &ray);
    return rc != PLANE_OK ? rc : plane_intersect_z(&ray, z0, hit, range_m);
}

int plane_box_footprint(const wfs_intrinsics_t *k, const wfs_pose_t *cam_to_bench,
                        const plane_box_t *box, double z0, plane_footprint_t *out) {
    if (out == NULL) {
        return PLANE_E_ARG;
    }
    memset(out, 0, sizeof *out);
    if (k == NULL || cam_to_bench == NULL || box == NULL || !isfinite(z0) ||
        !isfinite(box->x0) || !isfinite(box->y0) || !isfinite(box->x1) || !isfinite(box->y1) ||
        box->x1 < box->x0 || box->y1 < box->y0) {
        return PLANE_E_ARG;
    }
    plane_footprint_t f;
    memset(&f, 0, sizeof f);
    const double ub = 0.5 * (box->x0 + box->x1);
    plane_ray_t probe;
    int rc = plane_pixel_ray(k, cam_to_bench, ub, box->y1, &probe);   /* validates k and pose */
    if (rc != PLANE_OK) {
        return rc;
    }
    if (!(probe.o[2] > z0)) {
        return PLANE_E_BELOW;
    }
    double left[3], right[3];
    rc = plane_intersect_z(&probe, z0, f.pos, &f.range_m);
    if (rc == PLANE_OK) {
        rc = cast_to_desk(k, cam_to_bench, box->x0, box->y1, z0, left, NULL);
    }
    if (rc == PLANE_OK) {
        rc = cast_to_desk(k, cam_to_bench, box->x1, box->y1, z0, right, NULL);
    }
    if (rc != PLANE_OK) {
        return rc;
    }
    /* Both corners are on the plane z = z0 exactly, so only x and y differ. hypot does not
     * overflow on the squares the way math3d_dist_v3 does (a camera 1e155 m up gave inf). */
    f.width_m = hypot(left[0] - right[0], left[1] - right[1]);
    if (!isfinite(f.width_m)) {
        return PLANE_E_ARG;                           /* the corners are too far apart to say */
    }
    f.height_unknown = 1;
    f.clipped = (box->x0 <= 0.0 ? PLANE_CLIP_LEFT : 0u) | (box->y0 <= 0.0 ? PLANE_CLIP_TOP : 0u) |
                (box->x1 >= WFS_CAM_W - 1 ? PLANE_CLIP_RIGHT : 0u) |
                (box->y1 >= WFS_CAM_H - 1 ? PLANE_CLIP_BOTTOM : 0u);
    *out = f;
    return PLANE_OK;
}
