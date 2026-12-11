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

/* Lower bound of the distance between two solid oriented boxes: the largest gap along any of the
 * 15 axes of the separating-axis test (the 3 face normals of each, and the 9 edge-edge cross
 * products). Positive means separated by at least that much; for face-aligned boxes (the usual
 * case: upright objects, yawed about the vertical) it is the distance between the faces, and the
 * rule the referee's footprint search uses (rectangles, clear by WFS_CLEARANCE_M, on an axis).
 * Never above the true distance, so "gap > m" is a safe test. Negative means they overlap. */
double collide_gap_obb_obb(const wfs_obb_t *a, const wfs_obb_t *b);

/* Results of collide_check_arm and collide_check_arm_held (0 means clear). */
#define COLLIDE_BLOCKED  (-1)   /* an arm capsule or the held object is within the margin of an
                                 * obstacle                                                    */
#define COLLIDE_SELF     (-2)   /* two parts of the arm are within the margin of each other   */

/* Checks the arm against itself. A pair of capsules is compared when WFS_ARM_SELF_CHECK says
 * so (arm_capsules.gen.h): never neighbours in the chain, never pairs the model excludes, never
 * pairs already inside the margin in the home pose. Returns 0 when every compared pair is more
 * than WFS_COLLISION_MARGIN_M apart, else -1. *min_dist_m (may be NULL) gets the smallest
 * clearance of the compared pairs. The base capsule takes part: the arm can fold into it. */
int collide_check_self(const wfs_pose_t frames[WFS_KIN_NFRAMES], double *min_dist_m);

/* Checks every arm capsule against the n obstacle boxes, then the arm against itself. frames
 * comes from kin_compute_frames (this function does not call kin). Returns 0 when everything
 * is more than WFS_COLLISION_MARGIN_M clear, COLLIDE_BLOCKED when an obstacle is within the
 * margin, COLLIDE_SELF when only the arm itself is. *min_dist_m (may be NULL) gets the smallest
 * clearance to an obstacle, exactly; it does not include the self pairs. The base capsule
 * (frame 0) never moves, so against obstacles it is skipped: a base that touches an obstacle is
 * a scene fault, not a path fault. With n == 0, *min_dist_m is a large value (1e9). */
int collide_check_arm(const wfs_pose_t frames[WFS_KIN_NFRAMES], const wfs_obb_t *obstacles,
                      int n, double *min_dist_m);

/* As collide_check_arm, plus one capsule for the object the gripper holds. held_tool is given
 * in the tool frame (frames[WFS_KIN_NFRAMES - 1]) so it rides along with the hand; see
 * collide_make_held_capsule. The held object is checked against the obstacles only: it is
 * never compared with the fingers that hold it, nor with any other part of the arm, because
 * it sits in the hand's own space. Its clearance counts in *min_dist_m. */
int collide_check_arm_held(const wfs_pose_t frames[WFS_KIN_NFRAMES],
                           const wfs_capsule_t *held_tool, const wfs_obb_t *obstacles, int n,
                           double *min_dist_m);

/* As collide_check_arm_held, for the stages where the gripper is deliberately next to the
 * surface the object stands on. `support` (may be NULL) is a box that is checked against the
 * arm's links (capsules before WFS_ARM_FIRST_HAND_CAPSULE) but not against the hand, the
 * fingers or the held object; it is not in obstacles[]. The fingertips are then the caller's
 * to check, with collide_lowest_finger_z. */
int collide_check_arm_contact(const wfs_pose_t frames[WFS_KIN_NFRAMES],
                              const wfs_capsule_t *held_tool, const wfs_obb_t *obstacles, int n,
                              const wfs_obb_t *support, double *min_dist_m);

/* Lowest point of the two fingers in the bench frame: the smaller end height of each finger
 * capsule minus its radius, less what the round end reaches past the real fingertip (the tool
 * point is WFS_ARM_FINGERTIP_BELOW_TOOL_M above it with the tool pointing down). */
double collide_lowest_finger_z(const wfs_pose_t frames[WFS_KIN_NFRAMES]);

/* Height of the highest point of a box, bench frame. */
double collide_box_top_z(const wfs_obb_t *box);

/* Builds the held-object capsule, in the tool frame, from the object (its size, and its pose in
 * the bench frame) and the tool pose at the moment of the grasp, from which it is carried
 * rigidly. The capsule encloses the object's whole bounding shape: a box along its longest
 * axis, a cylinder along its own axis, a sphere as a point with a radius. Of the capsules that
 * enclose it, the one of least volume out of 17 equal steps of cylinder length is taken.
 * Returns 0, or -1 for a null pointer, an unknown shape or a non-positive size. */
int collide_make_held_capsule(const wfs_object_t *obj, const wfs_pose_t *tool_at_grasp,
                              wfs_capsule_t *out);

/* The held object as its bounding box, for the last stages of a move, where it comes down beside
 * the objects already in a tote and a capsule (which is fatter than a box by 7 to 12 mm on the
 * warehouse scene's parts) would turn a spot the referee approved into a collision. `box` is in the tool
 * frame. A cylinder or sphere looks the same from every side, and the referee's footprint of it
 * is the rectangle along the bench axes; `upright` = 1 then keeps the box along the bench axes
 * whatever way the wrist is turned, instead of turning it with the tool. */
typedef struct {
    wfs_obb_t box;
    int       upright;
} wfs_held_box_t;

/* The held box in the bench frame for the tool pose `tool`: its centre carried with the tool,
 * its orientation the tool's turned by the box's own, or the bench axes when h->upright. */
void collide_place_held_box(const wfs_pose_t *tool, const wfs_held_box_t *h, wfs_obb_t *out);

/* Builds it from the object and the tool pose at the moment of the grasp, as
 * collide_make_held_capsule does. Returns 0, or -1 for a null pointer, an unknown shape or a
 * non-positive size. */
int collide_make_held_box(const wfs_object_t *obj, const wfs_pose_t *tool_at_grasp,
                          wfs_held_box_t *out);

/* The general arm check the others are made of. As collide_check_arm_contact, with
 *   margin_m   what counts as touching, in place of WFS_COLLISION_MARGIN_M for everything but
 *              the arm against itself, which keeps that margin;
 *   held_box   (may be NULL) the held object as a box instead of held_tool, a capsule (may be
 *              NULL): the box is compared with each obstacle by collide_gap_obb_obb.
 * Returns 0 when everything is more than margin_m clear, COLLIDE_BLOCKED, or COLLIDE_SELF. */
int collide_check_arm_with(const wfs_pose_t frames[WFS_KIN_NFRAMES], const wfs_capsule_t *held_tool,
                           const wfs_held_box_t *held_box, const wfs_obb_t *obstacles, int n,
                           const wfs_obb_t *support, double margin_m, double *min_dist_m);

#endif /* WFS_COLLIDE_H */
