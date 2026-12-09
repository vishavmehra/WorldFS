/* qnx/plan/grasp.h -- top-down grasp candidates for boxes, cylinders and spheres (pure).
 *
 * Conventions (they must match the tool frame that kin.h defines; checked when segments.c is
 * wired to kin): the tool point is midway between the fingertips, tool z points DOWN, and the
 * fingers open and close along tool y. The "yaw" of a grasp is the bench-frame heading of tool
 * y, the finger closing axis: 0 closes along bench x. The gripper is symmetric under a
 * half turn, so a yaw is only defined modulo pi; the representative nearest the current wrist
 * yaw is returned, so the wrist never turns more than a quarter turn.
 */
#ifndef WFS_GRASP_H
#define WFS_GRASP_H

#include "config.h"
#include "shm.h"

/* Objects tilted more than WFS_GRASP_TILT_MAX_RAD (config.h section 7) from upright are not
 * grasped top-down. */

/* How far above the surface the fingertips must stay while the gripper works next to it. Not in
 * config.h. PLACEHOLDER: not measured on any gripper. */
#define WFS_GRASP_FINGER_CLEAR_M  0.003   /* CONFIG-REQUEST: move to config.h */

/* How much higher a second pinch of a box or a cylinder is (grasp_raise). The hand is wide: lower
 * than a shelf neighbour's top its far end hits the neighbour (the bracket behind the oil bottle),
 * and a few millimetres more of height clear it. Not in config.h. */
#define WFS_GRASP_RAISE_M         0.012   /* CONFIG-REQUEST: move to config.h */

/* Least depth of the object that must be between the finger pads, measured from the object's
 * top to the tool point. Less than this and the grasp is refused. PLACEHOLDER: not measured. */
#define WFS_GRASP_MIN_DEPTH_M     0.004   /* CONFIG-REQUEST: move to config.h */

/* An object whose height is unknown (wfs_object_t.height_unknown, scene version 2: a camera
 * without depth sees where it stands and how wide it is, not how tall). Then size[2] is
 * WFS_OBJ_MAX_M, a bound and not a measurement, and pose.p[2] is the bottom plus half of it.
 * No grasp height may be chosen from size[2]: the one pinch height is WFS_OBJ_MIN_M / 2 above
 * the bottom, which is inside any object the system recognises. If the fingertips cannot be
 * there (the surface the object stands on is too close, the arm cannot reach it, something is in
 * the way) there is NO grasp: the height is not raised to what would fit. 0 before scene
 * version 2, when the field does not exist. */
static inline int grasp_height_unknown(const wfs_object_t *o) {
#if WFS_SCENE_VERSION >= 2
    return o != NULL && o->height_unknown != 0;
#else
    (void)o;
    return 0;
#endif
}

typedef struct {
    wfs_pose_t tool;        /* tool-point pose in the bench frame, tool z down            */
    double     yaw_rad;     /* heading of the finger closing axis                         */
    double     width_m;     /* distance between the finger faces across the object        */
    double     margin_m;    /* min(width - GRIP_MIN, GRIP_MAX - width): room either side  */
    double     depth_m;     /* how far below the object's top the tool point sits (height
                             * unknown: at least WFS_OBJ_MIN_M / 2, all that is known)    */
} wfs_grasp_t;

/* Lists the grasps that fit the gripper (WFS_ARM_GRIP_MIN_M <= width <= WFS_ARM_GRIP_MAX_M),
 * best first, into out[0..WFS_GRASP_CANDIDATES-1].
 *   box:       two closing axes, along the box's own x and y.
 *   cylinder:  WFS_GRASP_CANDIDATES yaws spread over a half turn, starting at the wrist yaw.
 *   sphere:    the same fan.
 * The tool point is over the object's centre, WFS_GRASP_DEPTH_FRAC of the object's height
 * below its top. Ranking: largest width margin first, then the yaw closest to
 * wrist_yaw_rad. Returns the number of grasps (0 when the object is too wide or too narrow
 * for the gripper) or -1 for a null pointer, an unknown shape, a non-positive size or an
 * object tilted more than WFS_GRASP_TILT_MAX_RAD. */
int grasp_list_candidates(const wfs_object_t *obj, double wrist_yaw_rad,
                          wfs_grasp_t out[WFS_GRASP_CANDIDATES]);

/* As grasp_list_candidates, for an object that stands on a surface whose top is at
 * support_top_z (bench frame; pass -HUGE_VAL or NAN when there is none). The tool point sits at
 * the higher of
 *   the usual height (WFS_GRASP_DEPTH_FRAC of the object's height below its top), and
 *   support_top_z + (how far the lowest fingertip hangs below the tool point, from the arm's
 *   capsules) + WFS_GRASP_FINGER_CLEAR_M + the IK tolerance's worth of position,
 * so a flat object is held higher and the fingertips never meet the surface. With less than
 * WFS_GRASP_MIN_DEPTH_M of the object left between the fingers there is no grasp: returns 0.
 */
int grasp_list_candidates_on(const wfs_object_t *obj, double wrist_yaw_rad, double support_top_z,
                             wfs_grasp_t out[WFS_GRASP_CANDIDATES]);

/* The grasp g of object o with the tool point higher, by up to WFS_GRASP_RAISE_M and never so
 * high that less than twice WFS_GRASP_MIN_DEPTH_M of the object is left between the fingers.
 * Returns 1 and fills *out, or 0 when there is no such grasp: a sphere (above its middle the
 * fingers slip up), an object of unknown height (its one pinch is the lowest), or a raise under
 * 3 mm (not another grasp). */
int grasp_raise(const wfs_object_t *o, const wfs_grasp_t *g, wfs_grasp_t *out);

#endif /* WFS_GRASP_H */
