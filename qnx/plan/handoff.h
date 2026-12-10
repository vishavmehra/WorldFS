/* qnx/plan/handoff.h -- an arm planned in a frame of its own, and a move through a relay place
 * (pure; P1-14 two arms, and the leg planner that P1-8 rooms reuses).
 *
 * segments_plan_move() plans one arm in its own base frame (technical-doc 5.13). Here an arm
 * stands somewhere in the world, so every pose and every obstacle is turned into that arm's frame
 * first: local = inverse(base) * world. The planner is untouched; this file only moves the
 * request into the frame the planner works in, and the joint angles that come back belong to that
 * arm, whichever frame it stands in.
 *
 * A hand-off (a "workcell with a hand-off place") is three plans in a row:
 *   1. arm A picks the object where it is and puts it down on the hand-off place;
 *   2. arm A goes back to the pose it started in (a straight line in joint space, checked
 *      against everything), because its hand sits above the hand-off place and arm B must reach
 *      the same spot;
 *   3. arm B picks it up from the hand-off place and puts it at the destination.
 * Only one arm moves at a time. The arm that is not moving is NOT an obstacle for the other's
 * plan: it rests at its start pose, which the caller chooses outside the shared zone (the park
 * pose of config.h does this when the arms stand a metre apart). The caller may add boxes for it.
 *
 * Nothing is allocated: the caller owns the work areas and the sample buffers.
 */
#ifndef WFS_HANDOFF_H
#define WFS_HANDOFF_H

#include <stdint.h>

#include "segments.h"

/* Result codes, all negative, in the family of WFS_SEG_ERR_*: the leg's own code is returned
 * as it is, and handoff_plan_t.fail_leg says which leg it was. */
#define HANDOFF_ERR_ARGS   WFS_SEG_ERR_ARGS    /* a null pointer, a bad count, a bad frame   */
#define HANDOFF_ERR_PARK   (-20)               /* arm A cannot return to its start pose       */

/* An arm: where its base frame stands in the world, and the joints it starts from. */
typedef struct {
    wfs_pose_t base;
    double     q_start[WFS_ARM_NJOINTS];
} handoff_arm_t;

/* Work space for the frame change; one per thread, static in the process. */
typedef struct {
    wfs_obb_t    local[WFS_SEG_MAX_OBSTACLES];   /* the obstacles in the leg's arm frame */
    wfs_object_t obj;                            /* the object in the leg's arm frame     */
} handoff_work_t;

/* ---- Frames ------------------------------------------------------------------------------ */

/* local = inverse(base) * world; the same call with the frames swapped gives the way back.
 * A pose and its result may not be the same variable. */
void handoff_pose_to_local(const wfs_pose_t *base, const wfs_pose_t *world, wfs_pose_t *local);
void handoff_pose_to_world(const wfs_pose_t *base, const wfs_pose_t *local, wfs_pose_t *world);

/* ---- One leg ----------------------------------------------------------------------------- */

/* segments_plan_move()'s request, with every pose in the WORLD frame and the arm's base given. */
typedef struct {
    uint32_t            req_id;
    uint32_t            dest_id;       /* the destination place, for the RRT seed            */
    const wfs_object_t *obj;           /* where it is now, world frame                        */
    wfs_pose_t          dest;          /* where its centre must end, world frame              */
    const wfs_obb_t    *obstacles;     /* everything else, world frame; NOT the object        */
    int                 n_obstacles;   /* at most WFS_SEG_MAX_OBSTACLES                       */
    int                 pick_support;  /* index in obstacles[], or -1                         */
    int                 place_support; /* index in obstacles[], or -1                         */
    wfs_pose_t          base;          /* the arm's base frame in the world                   */
    double              q_start[WFS_ARM_NJOINTS];
    double              speed_frac;
    wfs_now_ms_fn_t     now_ms;
    void               *clock_ctx;
} handoff_leg_t;

/* Plans one leg: the samples are the arm's own joint trajectory. Returns the number of samples
 * or a negative code; plan may be NULL. The tool poses in *plan are in the ARM's frame. */
int handoff_plan_leg(const handoff_leg_t *leg, handoff_work_t *work, wfs_seg_scratch_t *scratch,
                     wfs_traj_sample_t *out, int capacity, wfs_move_plan_t *plan);

/* The box of a resting object, in whatever frame `pose` is in. Sizes follow shm.h: a box is
 * w, d, h; a cylinder r, r, h; a sphere r, r, r. */
wfs_obb_t handoff_object_box(const wfs_object_t *o, const wfs_pose_t *pose);

/* The way home after a leg: the arm goes from q_from to q_to (joints, the arm's own) round every
 * obstacle of the leg and the object resting at leg->dest, with the gripper open. The leg is the
 * one just planned (the seed is made from its ids); n_obstacles must leave one free slot in
 * work->local. Returns the sample count or a negative code (HANDOFF_ERR_PARK when no path). */
int handoff_plan_home(const handoff_leg_t *leg, handoff_work_t *work, wfs_seg_scratch_t *scratch,
                      const double q_from[WFS_ARM_NJOINTS], const double q_to[WFS_ARM_NJOINTS],
                      wfs_traj_sample_t *out, int capacity);

/* ---- Two arms ---------------------------------------------------------------------------- */

typedef struct {
    uint32_t            req_id;
    uint32_t            relay_id;     /* the hand-off place, for the seed of arm A's leg    */
    uint32_t            dest_id;       /* the destination place, for the seed of arm B's leg  */
    const wfs_object_t *obj;           /* where it is now, world frame                        */
    wfs_pose_t          relay;         /* where its centre rests on the hand-off place, world */
    wfs_pose_t          dest;          /* where its centre must end, world frame              */
    const wfs_obb_t    *obstacles;     /* everything else, world frame; NOT the object        */
    int                 n_obstacles;
    int                 pick_support;  /* what the object stands on now                       */
    int                 relay_support; /* the hand-off place's surface                        */
    int                 place_support; /* what it will stand on at the destination            */
    handoff_arm_t       arm_a;         /* picks from the source, puts down on the hand-off    */
    handoff_arm_t       arm_b;         /* picks from the hand-off, puts down at the destination */
    double              speed_frac;
    wfs_now_ms_fn_t     now_ms;
    void               *clock_ctx;
} handoff_req_t;

/* Sample buffers for the three plans; each holds up to cap_* samples. */
typedef struct {
    wfs_traj_sample_t *a;      int cap_a;      /* arm A: source -> hand-off place            */
    wfs_traj_sample_t *park;   int cap_park;   /* arm A: back to its start pose              */
    wfs_traj_sample_t *b;      int cap_b;      /* arm B: hand-off place -> destination       */
} handoff_out_t;

typedef struct {
    int             n_a, n_park, n_b;   /* samples of each plan                               */
    int             fail_leg;           /* 0 on success; 1, 2 or 3 for the plan that failed   */
    wfs_move_plan_t plan_a, plan_b;     /* tool poses and grip indices, each in its arm frame */
} handoff_plan_t;

/* Plans the three motions. Returns 0, or the negative code of the first plan that failed (then
 * plan->fail_leg names it and the later plans are not made). plan must not be NULL. */
int handoff_plan_move(const handoff_req_t *rq, handoff_work_t *work, wfs_seg_scratch_t *scratch,
                      const handoff_out_t *out, handoff_plan_t *plan);

#endif /* WFS_HANDOFF_H */
