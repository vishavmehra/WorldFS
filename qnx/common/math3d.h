/* qnx/common/math3d.h -- vectors, quaternions, 3x3 matrices and poses (pure).
 *
 * Frozen interface from Phase 0 (2026-12-08). Lane L1 owns this file and math3d.c: it may ADD
 * functions; it never changes or removes one below, because every lane codes against them.
 * Conventions: vectors are double[3]; quaternions are double[4] (w, x, y, z), unit length;
 * matrices are R[row][col]; poses are wfs_pose_t (shm.h). Outputs may alias inputs.
 * Basics are static inline so the 1 kHz loop pays no call cost and nothing needs linking.
 */
#ifndef WFS_MATH3D_H
#define WFS_MATH3D_H

#include <math.h>

#include "shm.h"

/* ---- Vectors ------------------------------------------------------------------------------ */

static inline void math3d_set_v3(double o[3], double x, double y, double z) {
    o[0] = x; o[1] = y; o[2] = z;
}

static inline void math3d_copy_v3(const double a[3], double o[3]) {
    o[0] = a[0]; o[1] = a[1]; o[2] = a[2];
}

static inline void math3d_add_v3(const double a[3], const double b[3], double o[3]) {
    o[0] = a[0] + b[0]; o[1] = a[1] + b[1]; o[2] = a[2] + b[2];
}

static inline void math3d_sub_v3(const double a[3], const double b[3], double o[3]) {
    o[0] = a[0] - b[0]; o[1] = a[1] - b[1]; o[2] = a[2] - b[2];
}

static inline void math3d_scale_v3(const double a[3], double s, double o[3]) {
    o[0] = a[0] * s; o[1] = a[1] * s; o[2] = a[2] * s;
}

/* o = a + s * b */
static inline void math3d_axpy_v3(const double a[3], double s, const double b[3], double o[3]) {
    o[0] = a[0] + s * b[0]; o[1] = a[1] + s * b[1]; o[2] = a[2] + s * b[2];
}

static inline double math3d_dot_v3(const double a[3], const double b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static inline void math3d_cross_v3(const double a[3], const double b[3], double o[3]) {
    double x = a[1] * b[2] - a[2] * b[1];
    double y = a[2] * b[0] - a[0] * b[2];
    double z = a[0] * b[1] - a[1] * b[0];
    o[0] = x; o[1] = y; o[2] = z;
}

static inline double math3d_norm_v3(const double a[3]) {
    return sqrt(math3d_dot_v3(a, a));
}

static inline double math3d_dist_v3(const double a[3], const double b[3]) {
    double d[3];
    math3d_sub_v3(a, b, d);
    return math3d_norm_v3(d);
}

/* Scales a to unit length. Returns -1 and leaves a unchanged if its length is zero or NaN. */
static inline int math3d_normalize_v3(double a[3]) {
    double n = math3d_norm_v3(a);
    if (!(n > 0.0)) {
        return -1;
    }
    math3d_scale_v3(a, 1.0 / n, a);
    return 0;
}

/* ---- Quaternions -------------------------------------------------------------------------- */

static inline void math3d_identity_quat(double o[4]) {
    o[0] = 1.0; o[1] = 0.0; o[2] = 0.0; o[3] = 0.0;
}

static inline void math3d_copy_quat(const double a[4], double o[4]) {
    o[0] = a[0]; o[1] = a[1]; o[2] = a[2]; o[3] = a[3];
}

/* o = a * b: rotate by b first, then by a. */
static inline void math3d_mul_quat(const double a[4], const double b[4], double o[4]) {
    double w = a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3];
    double x = a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2];
    double y = a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1];
    double z = a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0];
    o[0] = w; o[1] = x; o[2] = y; o[3] = z;
}

/* Conjugate; the inverse of a unit quaternion. */
static inline void math3d_conj_quat(const double a[4], double o[4]) {
    o[0] = a[0]; o[1] = -a[1]; o[2] = -a[2]; o[3] = -a[3];
}

/* Scales q to unit length. Returns -1 and leaves q unchanged if its length is zero or NaN. */
static inline int math3d_normalize_quat(double q[4]) {
    double n = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(n > 0.0)) {
        return -1;
    }
    q[0] /= n; q[1] /= n; q[2] /= n; q[3] /= n;
    return 0;
}

/* Rotation by ang radians about the unit vector axis. */
static inline void math3d_make_quat(const double axis[3], double ang, double o[4]) {
    double s = sin(0.5 * ang);
    o[0] = cos(0.5 * ang); o[1] = axis[0] * s; o[2] = axis[1] * s; o[3] = axis[2] * s;
}

/* o = q rotating v. Uses v' = v + w t + u x t with t = 2 u x v, u the vector part of q. */
static inline void math3d_rotate_v3(const double q[4], const double v[3], double o[3]) {
    double t[3], c[3];
    math3d_cross_v3(&q[1], v, t);
    math3d_scale_v3(t, 2.0, t);
    math3d_cross_v3(&q[1], t, c);
    double x = v[0] + q[0] * t[0] + c[0];
    double y = v[1] + q[0] * t[1] + c[1];
    double z = v[2] + q[0] * t[2] + c[2];
    o[0] = x; o[1] = y; o[2] = z;
}

/* Smallest angle (rad, 0..pi) that turns orientation a into orientation b. */
static inline double math3d_angle_quat(const double a[4], const double b[4]) {
    double ac[4], d[4];
    math3d_conj_quat(a, ac);
    math3d_mul_quat(ac, b, d);
    double v = sqrt(d[1] * d[1] + d[2] * d[2] + d[3] * d[3]);
    return 2.0 * atan2(v, fabs(d[0]));
}

/* ---- 3x3 matrices ------------------------------------------------------------------------- */

static inline void math3d_mat3_from_quat(const double q[4], double R[3][3]) {
    double w = q[0], x = q[1], y = q[2], z = q[3];
    R[0][0] = 1.0 - 2.0 * (y * y + z * z);
    R[0][1] = 2.0 * (x * y - w * z);
    R[0][2] = 2.0 * (x * z + w * y);
    R[1][0] = 2.0 * (x * y + w * z);
    R[1][1] = 1.0 - 2.0 * (x * x + z * z);
    R[1][2] = 2.0 * (y * z - w * x);
    R[2][0] = 2.0 * (x * z - w * y);
    R[2][1] = 2.0 * (y * z + w * x);
    R[2][2] = 1.0 - 2.0 * (x * x + y * y);
}

/* o = A v */
static inline void math3d_mulv_mat3(double A[3][3], const double v[3], double o[3]) {
    double x = A[0][0] * v[0] + A[0][1] * v[1] + A[0][2] * v[2];
    double y = A[1][0] * v[0] + A[1][1] * v[1] + A[1][2] * v[2];
    double z = A[2][0] * v[0] + A[2][1] * v[1] + A[2][2] * v[2];
    o[0] = x; o[1] = y; o[2] = z;
}

/* O = A B */
static inline void math3d_mul_mat3(double A[3][3], double B[3][3], double O[3][3]) {
    double T[3][3];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            T[i][j] = A[i][0] * B[0][j] + A[i][1] * B[1][j] + A[i][2] * B[2][j];
        }
    }
    for (int i = 0; i < 3; i++) {
        math3d_copy_v3(T[i], O[i]);
    }
}

/* O = A transposed */
static inline void math3d_transpose_mat3(double A[3][3], double O[3][3]) {
    double T[3][3];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            T[i][j] = A[j][i];
        }
    }
    for (int i = 0; i < 3; i++) {
        math3d_copy_v3(T[i], O[i]);
    }
}

/* ---- Poses -------------------------------------------------------------------------------- */

static inline void math3d_identity_pose(wfs_pose_t *T) {
    math3d_set_v3(T->p, 0.0, 0.0, 0.0);
    math3d_identity_quat(T->q);
}

/* o = T applied to the point p (rotate, then translate). */
static inline void math3d_apply_pose(const wfs_pose_t *T, const double p[3], double o[3]) {
    double r[3];
    math3d_rotate_v3(T->q, p, r);
    math3d_add_v3(r, T->p, o);
}

/* O = A B: B is expressed in A's frame; the result is in A's parent frame. */
static inline void math3d_compose_pose(const wfs_pose_t *A, const wfs_pose_t *B, wfs_pose_t *O) {
    double p[3], q[4];
    math3d_apply_pose(A, B->p, p);
    math3d_mul_quat(A->q, B->q, q);
    math3d_copy_v3(p, O->p);
    math3d_copy_quat(q, O->q);
}

/* O = T inverse */
static inline void math3d_invert_pose(const wfs_pose_t *T, wfs_pose_t *O) {
    double qc[4], p[3];
    math3d_conj_quat(T->q, qc);
    math3d_rotate_v3(qc, T->p, p);
    math3d_scale_v3(p, -1.0, O->p);
    math3d_copy_quat(qc, O->q);
}

/* ---- Added by lane L1 ---------------------------------------------------------------------- */

/* Rotation vector (axis times angle, rad) of the unit quaternion q, taking the shorter way
 * round: the angle is in 0..pi whatever the sign of q. Small angles are exact to first order. */
static inline void math3d_rotvec_quat(const double q[4], double o[3]) {
    double s = sqrt(q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    double w = q[0];
    double k;
    if (s < 1e-8) {
        k = (w < 0.0) ? -2.0 : 2.0;               /* sin(a/2) ~ a/2 and w ~ +-1 */
    } else {
        k = 2.0 * atan2(s, fabs(w)) / s * ((w < 0.0) ? -1.0 : 1.0);
    }
    o[0] = k * q[1]; o[1] = k * q[2]; o[2] = k * q[3];
}

/* ---- Defined in math3d.c ------------------------------------------------------------------- */

/* Eigen-decomposition of the real symmetric 3x3 matrix A by cyclic Jacobi rotations. A is read
 * only (its upper and lower triangles are averaged, so tiny asymmetry is tolerated).
 * evals is ascending. evecs holds the matching unit eigenvectors as COLUMNS (evecs[row][col]):
 * orthonormal and right-handed (det = +1). Returns 0, or -1 (outputs unspecified) if A has a
 * NaN or infinity or the rotations did not converge. No allocation; deterministic. */
int math3d_eig_sym3(double A[3][3], double evals[3], double evecs[3][3]);

/* Unit quaternion (w, x, y, z) of the rotation matrix R, with w >= 0. Shepperd's method: it
 * divides by the largest of 4w, 4x, 4y, 4z, so it is accurate for every rotation. If R is only
 * nearly orthonormal the result is the nearest unit quaternion to first order. */
void math3d_quat_from_mat3(double R[3][3], double q[4]);

#endif /* WFS_MATH3D_H */
