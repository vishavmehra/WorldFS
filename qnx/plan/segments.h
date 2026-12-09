/* qnx/plan/segments.h -- the whole arm motion for one move: pick, carry, place, retreat (pure;
 * technical-doc 5.13 and 5.14). It strings together grasp.c, kin.c/ik.c, collide.c, rrt.c and
 * traj.c, and allocates nothing: every work area is in the caller's wfs_seg_scratch_t.
 *
 * Stages, each a joint-space waypoint (the IK of the tool pose, seeded from the stage before):
 *   start -> approach   RRT around everything, arm only; approach is WFS_APPROACH_M above the
 *                       grasp, gripper open
 *   approach -> grasp   straight descent; the gripper closes there (a dwell, no motion)
 *   grasp -> lift       straight rise of WFS_TRANSIT_CLEAR_M, with the object in the hand
 *   lift -> place_app   RRT around everything, with the object in the hand; place_app is
 *                       WFS_TRANSIT_CLEAR_M above the placement
 *   place_app -> place  straight descent; the gripper opens there (a dwell, no motion)
 *   place -> retreat    straight rise of WFS_RETREAT_M, gripper open
 *   retreat -> PARK     RRT around everything, the object just placed included; arm only
 * The heights of config.h named above are measured from the fingertip: the tool point is the pad
 * centre, WFS_ARM_FINGERTIP_BELOW_TOOL_M above it, and that is added to each (segments.c, TIP_M).
 * The straight stages end where the gripper is deliberately next to a surface (pick_support,
 * place_support). On them the arm's links still keep clear of that surface; the hand, fingers
 * and the object in the hand are let past it, and the fingertips must stay at least
 * WFS_GRASP_FINGER_CLEAR_M above its top at every sample. Everything else is checked as ever.
 * The object itself is not an obstacle: the caller leaves it out of obstacles[].
 * The result is sampled at 1 kHz by traj_build_blended: the straight stages and the gripper
 * dwells are rest to rest, but the vertices inside the three RRT paths are passed at speed where
 * the path is straight enough and the curve between them is free (traj.h).
 * Every move ends at PARK, where the arm rests between moves and the camera sees the whole
 * bench. The way home runs at normal speed whatever the object: what the referee slowed the
 * arm for (a fragile or heavy object) is down by then.
 *
 * The grasps are tried jointly with the place yaws: for each grasp, best first, the pick half
 * is checked once, then the place yaws in turn (for a cylinder or sphere WFS_SEG_PLACE_YAWS of
 * them, for a box the one the pick implies). The straight stages of both halves are checked
 * before any RRT runs, so a grasp or yaw that cannot work costs only IK and a few checks.
 */
#ifndef WFS_SEGMENTS_H
#define WFS_SEGMENTS_H

#include <stdint.h>

#include "shm.h"
#include "collide.h"
#include "config.h"
#include "grasp.h"
#include "rrt.h"
#include "traj.h"

/* WFS_SEG_MAX_OBSTACLES, WFS_SEG_GRIP_SQUEEZE_M and WFS_SEG_LOCAL_MAX_RAD are in config.h
 * section 7. */

/* Waypoints of a whole move: the RRT transit path, plus the fixed stages. */
#define WFS_SEG_MAX_WP         (WFS_RRT_MAX_PATH * 2 + 16)

/* Place yaws tried for an object that looks the same from every side (cylinder, sphere): the
 * place pose may turn about the object's vertical axis, independent of the pick's yaw. They
 * are spread over a half turn (the gripper is symmetric under one), in the order 0, +, -, ...
 * so the wrist turns as little as possible first. A box keeps its yaw tied: one place yaw.
 * Pick yaws (WFS_GRASP_CANDIDATES) x place yaws is the bound on the grasps tried. */
#define WFS_SEG_PLACE_YAWS     6      /* CONFIG-REQUEST: move to config.h */

/* IK seeds tried for the stage of a pick or a place that may end anywhere (the approach, the
 * place approach): the natural seed, then fixed pseudo-random configurations. The IK stays near
 * its seed and a 7-joint arm reaches a pose in many ways, some of which fold the arm into
 * itself or into a tote wall; the straight stages after it are checked for each seed. Bounds
 * the grasps tried at WFS_GRASP_CANDIDATES x this on the pick side, and at this x
 * WFS_SEG_PLACE_YAWS on the place side, per grasp that passed. */
#define WFS_SEG_IK_SEEDS       24     /* CONFIG-REQUEST: move to config.h */

/* RRT runs (the way to the approach, the carry) one request may spend, over all its grasps and
 * place yaws. Each can use the whole WFS_RRT_BUDGET_MS, so this bounds the planning time of a
 * request the straight stages let through but the RRT cannot solve. CONFIG-REQUEST. */
#define WFS_SEG_RRT_RUNS       6      /* CONFIG-REQUEST: move to config.h */

/* Every obstacle is checked this much bigger than it is on the stages that are not straight
 * lines in joint space cut finely: the RRT paths, the carry, the way home, a single pose. Those
 * are checked at joint-space samples WFS_PATH_CHECK_RAD apart, and a trajectory is sampled at
 * 1 kHz, so between two checked samples the arm can come a hair inside WFS_COLLISION_MARGIN_M
 * (the bench audits planned moves every 20 ms: 0.1 mm inside with 1 mm of slack, 0.8 mm on a
 * long fragile carry with 2 mm, none with 3 mm in the first 40 requests; before the tool point
 * moved, one of the 529 moves of the 600-request bench still dipped 0.3 mm with 3 mm). This
 * keeps that dip inside the margin: it adds to the margin for the obstacles, it takes none
 * away. It is a fixed number because those paths have no spacing to derive it from. The straight
 * stages do not use it (WFS_SEG_STRAIGHT_STEP_M). CONFIG-REQUEST. */
#define WFS_SEG_CHECK_SLACK_M  0.003  /* CONFIG-REQUEST: move to config.h */

/* The four straight stages of a move (the descent to the grasp, the rise with the object, the
 * lowering onto the place, the retreat) are checked with a slack worked out from the check
 * itself, seg_check_straight (seg_world.h): the line is cut so finely that no point of the arm
 * or of the object in the hand moves more than this between two neighbouring samples, and half
 * of the biggest move found is what the margin is raised by. So the slack is at most half of
 * this (unless a limit below is reached), and the 3 mm above, which cost a plan where a tote is
 * tight, is not paid there. At most WFS_SEG_STRAIGHT_MAX_STEPS samples a line;
 * WFS_SEG_STRAIGHT_REFINES times the sampling is made finer while the step is above the limit.
 * CONFIG-REQUEST. */
#define WFS_SEG_STRAIGHT_STEP_M    0.002  /* CONFIG-REQUEST: move to config.h */
#define WFS_SEG_STRAIGHT_MAX_STEPS 2000   /* CONFIG-REQUEST: move to config.h */
#define WFS_SEG_STRAIGHT_REFINES   8      /* CONFIG-REQUEST: move to config.h */

/* How close the arm and the object in its hand may come to the objects already in a tote (and to
 * its walls) on the last two straight stages of a move: lowering the object to its place, and the
 * retreat. Everywhere else the margin is WFS_COLLISION_MARGIN_M, 15 mm, and on the carry every
 * obstacle is checked WFS_SEG_CHECK_SLACK_M bigger on top of that, 18 mm in all. That is more than
 * the referee leaves: it keeps footprints WFS_CLEARANCE_M, 10 mm, apart, so with 18 mm no second
 * or third object could ever be put down beside the first: the held object is within 10 mm of its
 * neighbour at the place whatever the planner does. Here the margin is 5 mm plus the slack of
 * the straight check (half of WFS_SEG_STRAIGHT_STEP_M at most), under the 10 mm the referee
 * guarantees. The held object is checked as its bounding box, the shape the
 * referee measures, not as a capsule (collide_make_held_box). Not measured on any gripper.
 * CONFIG-REQUEST. */
#define WFS_SEG_PLACE_MARGIN_M 0.005  /* CONFIG-REQUEST: move to config.h */

/* The hover above the place, where the carry ends and the lowering starts, is
 * WFS_TRANSIT_CLEAR_M above it. Beside a neighbour that is nearly that tall the object in the
 * hand, a capsule with the full margin, is too close to it up there; the planner then tries a
 * hover WFS_SEG_HOVER_STEP_M higher, up to WFS_SEG_PLACE_HOVERS tries in all (the first is the
 * usual one, so a move that worked before is planned as before). CONFIG-REQUEST. */
#define WFS_SEG_PLACE_HOVERS   3      /* CONFIG-REQUEST: move to config.h */
#define WFS_SEG_HOVER_STEP_M   0.03   /* CONFIG-REQUEST: move to config.h */

/* Result codes (all negative). */
#define WFS_SEG_ERR_ARGS     (-1)   /* a null pointer, a bad count, a bad speed fraction     */
#define WFS_SEG_ERR_GRASP    (-2)   /* the object has no grasp the gripper can make          */
#define WFS_SEG_ERR_IK       (-3)   /* a stage pose cannot be reached                        */
#define WFS_SEG_ERR_BLOCKED  (-4)   /* a stage pose or a straight stage is in collision      */
#define WFS_SEG_ERR_NO_PATH  (-5)   /* the RRT found no way within its budget                */
#define WFS_SEG_ERR_TRAJ     (-6)   /* the motion does not fit the sample buffer             */
#define WFS_SEG_ERR_SUPPORT  (-7)   /* the destination stands on an object of unknown height  */

/* The steps of an attempt at a move, in the order they are tried. When a move fails, the plan's
 * fail_step is the furthest step any grasp reached: the one that failed. The pick half comes
 * first (its IK, the descent to the grasp, the rise), then the place half (its IK, the lowering
 * to the place, the retreat), and last the three RRTs (to the approach, the carry, the way
 * home), which run only for what the straight stages let through. */
enum {
    WFS_SEG_STEP_PICK_IK, WFS_SEG_STEP_DESCENT, WFS_SEG_STEP_RISE, WFS_SEG_STEP_PLACE_IK,
    WFS_SEG_STEP_LOWER, WFS_SEG_STEP_RETREAT, WFS_SEG_STEP_START_RRT, WFS_SEG_STEP_CARRY_RRT,
    WFS_SEG_STEP_HOME_RRT, WFS_SEG_N_STEPS
};

typedef struct {
    wfs_rrt_node_t pool_a[WFS_RRT_MAX_NODES];
    wfs_rrt_node_t pool_b[WFS_RRT_MAX_NODES];
    double         path[WFS_RRT_MAX_PATH][WFS_ARM_NJOINTS];
    wfs_traj_wp_t  wp[WFS_SEG_MAX_WP];
    wfs_obb_t      obs[WFS_SEG_MAX_OBSTACLES + 1];   /* +1: the placed object, on the way home */
    unsigned char  via[WFS_SEG_MAX_WP];                   /* blended waypoints (traj.h)  */
    double         vel[WFS_SEG_MAX_WP][WFS_ARM_NJOINTS];  /* their velocities            */
    int            ticks[WFS_SEG_MAX_WP];                 /* length of each segment      */
} wfs_seg_scratch_t;

typedef struct {
    uint32_t            req_id;       /* the request, for the RRT seed (checklist B14)       */
    uint32_t            dest_id;      /* the destination place, likewise                     */
    const wfs_object_t *obj;          /* the object to move, where it is now                 */
    wfs_pose_t          dest;         /* where the object's centre and attitude must end     */
    const wfs_obb_t    *obstacles;    /* everything else, bench frame; NOT the object        */
    int                 n_obstacles;  /* at most WFS_SEG_MAX_OBSTACLES                       */
    int                 pick_support; /* index in obstacles[] of what the object stands on,
                                       * or -1                                               */
    int                 place_support;/* the same for the destination, or -1                 */
    double              q_start[WFS_ARM_NJOINTS];  /* where the arm is                       */
    double              speed_frac;   /* the referee's factor, in (0, 1]                     */
    wfs_now_ms_fn_t     now_ms;       /* clock for the RRT budget                            */
    void               *clock_ctx;
    /* appended after the first release of this struct, so the older fields keep their place */
    int                 place_top_unknown;  /* 1: the destination is on top of an object whose
                                             * height is unknown (height_unknown): its top is not
                                             * a surface to place on, so the move is refused
                                             * with WFS_SEG_ERR_SUPPORT                         */
} wfs_move_req_t;

typedef struct {
    int        n_samples;     /* samples written; duration (n - 1) ms                        */
    int        n_wp;          /* waypoints, start to retreat                                  */
    int        n_transit_wp;  /* waypoints of the carry (1 means the straight line was free)  */
    int        grasp_index;   /* which grasp: grasp_list_candidates', then raised             */
    int        idx_grasped;   /* sample index at which the gripper has closed                 */
    int        idx_released;  /* sample index at which the gripper has opened                 */
    wfs_pose_t tool_pick;     /* tool pose at the grasp                                       */
    wfs_pose_t tool_place;    /* tool pose at the release                                     */
    /* appended after the first release of this struct, so the older fields keep their place */
    int        place_index;   /* which of WFS_SEG_PLACE_YAWS place yaws (0: the tied one)     */
    double     place_yaw_rad; /* how far the object was turned about its vertical axis in the
                               * hand between the pick and the place (0 for a box)            */
    double     grip_hold_m;   /* the opening the fingers settle at on the object (its width)  */
    double     grip_close_m;  /* the opening commanded while holding: hold - the squeeze      */
    int        fail_step;     /* a failed move: the WFS_SEG_STEP_* it got furthest to; else -1 */
    int        idx_home;      /* sample at which the way home starts (the retreat); from there
                               * the motion is at normal speed whatever speed_frac was       */
    int        idx_place_app; /* sample at which the lowering to the place starts: from here to
                               * idx_home the margin is WFS_SEG_PLACE_MARGIN_M                */
} wfs_move_plan_t;

/* A seed for the RRT from the request: the same request gives the same path, another request
 * gives another seed. Never a constant. */
uint32_t segments_seed(uint32_t req_id, uint32_t object_id, uint32_t dest_id);

/* Plans the move and samples it into out[0..capacity-1]. The grasps are tried best first and
 * the first whole plan wins. Returns the number of samples, or a WFS_SEG_ERR_* code (the one of
 * the grasp that got furthest); plan may be NULL. Deterministic for the same request, apart
 * from the clock, which only decides when the RRT gives up. */
int segments_plan_move(const wfs_move_req_t *req, wfs_seg_scratch_t *scratch,
                       wfs_traj_sample_t *out, int capacity, wfs_move_plan_t *plan);

#endif /* WFS_SEGMENTS_H */
