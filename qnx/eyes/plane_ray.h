/* qnx/eyes/plane_ray.h -- where a pixel meets the desk, for one camera without depth (pure).
 *
 * A real webcam sends JPEG only (framerec.h, has_depth = 0), so the depth path of geom.h has no
 * points to work on. What is known instead: the camera's intrinsics and pose (both in the frame
 * header, calibrated), and that objects stand on a horizontal desk plane z = z0 of the bench
 * frame. A pixel then fixes a point: cast the ray through it and cut it with the plane.
 *
 *   plane_pixel_ray      pixel (u, v) + intrinsics + pose  ->  a ray in the bench frame
 *   plane_intersect_z    ray + z0                          ->  the point where it meets z = z0
 *   plane_box_footprint  image box                         ->  where the object stands on the desk
 *
 * Conventions are geom.h's. Camera frame: x right, y down, z forward (OpenCV). Pixel (u, v) is a
 * centre sample: u = 0 is the middle of the first column. The pose maps camera-frame points to
 * the bench frame (X forward, Y left, Z up, SI metres). Nothing here allocates, keeps state or
 * calls the OS; every output is deterministic. All inputs may be hostile: a NaN, a zero
 * quaternion or a zero focal length gives PLANE_E_ARG and never a guess.
 *
 * What one camera cannot give. A box in the image says where the object touches the desk, not
 * how tall it is: the top edge could be a small object close by or a tall one further away.
 * plane_box_footprint therefore always sets height_unknown, and its position is only the point
 * where the box's bottom-centre pixel meets the desk. If the box is cut by the image border the
 * contact line may lie outside the picture, and the position is not that point: see clipped. */
#ifndef WFS_PLANE_RAY_H
#define WFS_PLANE_RAY_H

#include <stdint.h>

#include "geom.h"      /* wfs_intrinsics_t; includes config.h and shm.h (wfs_pose_t) */

/* Rays whose elevation above or below the desk plane is under this are "parallel": the point
 * where they meet the plane moves 1 / sin(angle) times as fast as the pixel, so a one-pixel
 * error at 0.05 rad (2.9 degrees) is already 20 pixels' worth of desk.
 * CONFIG-REQUEST: move to config.h as WFS_PLANE_MIN_RAY_ANGLE_RAD (radians, 0.05). */
#define WFS_PLANE_MIN_RAY_ANGLE_RAD  0.05

#define PLANE_OK           0
#define PLANE_E_ARG       (-1)   /* NULL, not finite, focal length <= 0, zero quaternion, bad box,
                                  * or a width that does not fit in a double (footprint)        */
#define PLANE_E_PARALLEL  (-2)   /* ray within WFS_PLANE_MIN_RAY_ANGLE_RAD of the plane          */
#define PLANE_E_BEHIND    (-3)   /* the plane lies behind the ray (it points away from it)       */
#define PLANE_E_BELOW     (-4)   /* footprint only: the camera is not above the desk plane       */

/* A ray: origin o and unit direction d, bench frame, metres. */
typedef struct { double o[3]; double d[3]; } plane_ray_t;

/* An image box in pixel coordinates: x0, y0 the top-left, x1, y1 the bottom-right. These are
 * centre samples like (u, v), so a box that spans the whole 640 x 480 image is 0, 0, 639, 479.
 * Values outside the image are allowed (a detector may extrapolate); the box must not be
 * inverted (x1 < x0 or y1 < y0) or contain a NaN. */
typedef struct { double x0, y0, x1, y1; } plane_box_t;

/* Bits of plane_footprint_t.clipped: the box reaches the image border on that side. */
#define PLANE_CLIP_LEFT    1u    /* x0 <= 0               */
#define PLANE_CLIP_TOP     2u    /* y0 <= 0               */
#define PLANE_CLIP_RIGHT   4u    /* x1 >= WFS_CAM_W - 1   */
#define PLANE_CLIP_BOTTOM  8u    /* y1 >= WFS_CAM_H - 1   */

typedef struct {
    double pos[3];       /* bench frame: the bottom-centre pixel's hit on the desk; pos[2] == z0 */
    double width_m;      /* distance between the hits of the two bottom corners, along the desk */
    double range_m;      /* camera to pos, metres */
    int height_unknown;  /* always 1: one camera and a desk plane say nothing about height */
    unsigned clipped;    /* PLANE_CLIP_* bits. BOTTOM means pos is not the contact point;
                          * LEFT or RIGHT means width_m is a lower bound; TOP is harmless here */
} plane_footprint_t;

/* The ray through pixel (u, v). The pose quaternion need not be exactly unit (it is
 * normalised); a zero or non-finite one is PLANE_E_ARG. ray->d has unit length. */
int plane_pixel_ray(const wfs_intrinsics_t *k, const wfs_pose_t *cam_to_bench, double u, double v,
                    plane_ray_t *ray);

/* Meets the ray with the horizontal plane z = z0. On PLANE_OK, hit[2] is exactly z0 and
 * range_m (may be NULL) is the distance along the ray. Order of the tests: arguments, then
 * PLANE_E_PARALLEL (|d_z| < sin(WFS_PLANE_MIN_RAY_ANGLE_RAD)), then PLANE_E_BEHIND (the meeting
 * point is at or before the origin). A camera below the plane looking up does meet it.
 * hit and range_m are untouched on an error. */
int plane_intersect_z(const plane_ray_t *ray, double z0, double hit[3], double *range_m);

/* Where the object in box stands on the desk z = z0: the bottom-centre pixel
 * ((x0 + x1) / 2, y1) is cast onto the plane, and the two bottom corners give a width. Fails
 * with the first error any of the three casts gives, and with PLANE_E_BELOW when the camera
 * is not above the plane (a desk seen from underneath is a wrong pose, not a view). out is
 * zeroed first. */
int plane_box_footprint(const wfs_intrinsics_t *k, const wfs_pose_t *cam_to_bench,
                        const plane_box_t *box, double z0, plane_footprint_t *out);

#endif /* WFS_PLANE_RAY_H */
