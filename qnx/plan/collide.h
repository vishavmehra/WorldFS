/* qnx/plan/collide.h -- distances between capsules, spheres and oriented boxes (pure).
 *
 * The arm is a set of capsules (arm_capsules.gen.h); objects and places are oriented boxes
 * (technical-doc 5.12). Everything here is closed-form except the capsule-to-box distance,
 * which is a one-dimensional convex search (see collide.c). No allocation, no OS calls.
 *
 * Two kinds of distance:
 *   collide_dist_*_*   "core" distances between the bare shapes (a segment has no radius;
 *                      a point inside a box is 0 away from it).
 *   collide_clear_*    clearance between the solid shapes: core distance minus the radii.
 *                      Negative means the solids overlap; the magnitude is NOT a penetration
 *                      depth (a segment through a box reads -r whatever its depth).
 * All lengths are metres, in one common frame (the bench frame).
 */
#ifndef WFS_COLLIDE_H
#define WFS_COLLIDE_H

#include "shm.h"
#include "kin.h"

typedef struct {
    double a[3];          /* axis end                              */
    double b[3];          /* axis end                              */
    double r;             /* radius                                */
} wfs_capsule_t;

typedef struct {
    double c[3];          /* centre                                */
    double r;             /* radius                                */
} wfs_sphere_t;

typedef struct {
    wfs_pose_t pose;      /* centre and orientation of the box     */
    double     half[3];  /* half extents along the box's x, y, z  */
} wfs_obb_t;

/* Distance from point p to segment ab. *t_out (may be NULL) gets the closest parameter in
 * 0..1. A zero-length segment is a point. */
double collide_dist_point_seg(const double p[3], const double a[3], const double b[3],
                              double *t_out);

/* Distance between segments a0a1 and b0b1. Handles parallel and zero-length segments. */
double collide_dist_seg_seg(const double a0[3], const double a1[3],
                            const double b0[3], const double b1[3]);

/* Exact distance from point p to the solid box; 0 when p is inside or on it. */
double collide_dist_point_box(const double p[3], const wfs_obb_t *box);

/* Distance from segment ab to the solid box; 0 when the segment touches it. Minimises the
 * convex point-box distance over the segment parameter by golden-section search; the error
 * is at most 1e-9 times the segment length. */
double collide_dist_seg_box(const double a[3], const double b[3], const wfs_obb_t *box);

double collide_clear_capsule_capsule(const wfs_capsule_t *c1, const wfs_capsule_t *c2);
double collide_clear_capsule_sphere(const wfs_capsule_t *c, const wfs_sphere_t *s);
double collide_clear_sphere_box(const wfs_sphere_t *s, const wfs_obb_t *box);
double collide_clear_capsule_box(const wfs_capsule_t *c, const wfs_obb_t *box);

/* Checks every arm capsule against the n obstacle boxes. frames comes from
 * kin_compute_frames (this function does not call kin). Returns 0 when the smallest
 * clearance exceeds WFS_COLLISION_MARGIN_M, else -1. *min_dist_m (may be NULL) gets the
 * smallest clearance over all pairs; it is exact. The base capsule (frame 0) never moves,
 * so it is skipped: a base that touches an obstacle is a scene fault, not a path fault.
 * With n == 0 the result is 0 and *min_dist_m is set to a large value (1e9). */
int collide_check_arm(const wfs_pose_t frames[WFS_KIN_NFRAMES], const wfs_obb_t *obstacles,
                      int n, double *min_dist_m);

#endif /* WFS_COLLIDE_H */
