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
 * The straight stages end where the gripper is deliberately next to a surface, so the surface
 * the object stands on (pick_support, place_support) is not checked on them; everything else
 * still is. The object itself is not an obstacle: the caller leaves it out of obstacles[].
 * The result is sampled at 1 kHz by traj_build, every waypoint a rest point.
 */
#ifndef WFS_SEGMENTS_H
#define WFS_SEGMENTS_H

#include <stdint.h>

#include "shm.h"
#include "collide.h"
#include "grasp.h"
#include "rrt.h"
#include "traj.h"

/* Obstacle boxes per request. Not in config.h: 64 objects + 32 places, with room for a tote
 * that is five boxes. */
#define WFS_SEG_MAX_OBSTACLES  128    /* CONFIG-REQUEST: move to config.h */

/* Waypoints of a whole move: the RRT transit path, plus the fixed stages. */
#define WFS_SEG_MAX_WP         (WFS_RRT_MAX_PATH * 2 + 16)

/* How much narrower than the object the gripper is told to close. The fingers stop on the
 * object, the controller holds the grip force. PLACEHOLDER: not measured on any gripper. */
#define WFS_SEG_GRIP_SQUEEZE_M 0.002  /* CONFIG-REQUEST: move to config.h */

/* Largest change of one joint in a straight stage (descent, rise, retreat). More means the
 * IK jumped to another arm configuration, and the joint-space line would swing the arm. */
#define WFS_SEG_LOCAL_MAX_RAD  0.6    /* CONFIG-REQUEST: move to config.h */

/* Result codes (all negative). */
#define WFS_SEG_ERR_ARGS     (-1)   /* a null pointer, a bad count, a bad speed fraction     */
#define WFS_SEG_ERR_GRASP    (-2)   /* the object has no grasp the gripper can make          */
#define WFS_SEG_ERR_IK       (-3)   /* a stage pose cannot be reached                        */
#define WFS_SEG_ERR_BLOCKED  (-4)   /* a stage pose or a straight stage is in collision      */
#define WFS_SEG_ERR_NO_PATH  (-5)   /* the RRT found no way within its budget                */
#define WFS_SEG_ERR_TRAJ     (-6)   /* the motion does not fit the sample buffer             */

typedef struct {
    wfs_rrt_node_t pool_a[WFS_RRT_MAX_NODES];
    wfs_rrt_node_t pool_b[WFS_RRT_MAX_NODES];
    double         path[WFS_RRT_MAX_PATH][WFS_ARM_NJOINTS];
    wfs_traj_wp_t  wp[WFS_SEG_MAX_WP];
    wfs_obb_t      obs[WFS_SEG_MAX_OBSTACLES];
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
} wfs_move_req_t;

typedef struct {
    int        n_samples;     /* samples written; duration (n - 1) ms                        */
    int        n_wp;          /* waypoints, start to retreat                                  */
    int        n_transit_wp;  /* waypoints of the carry (1 means the straight line was free)  */
    int        grasp_index;   /* which of grasp_list_candidates' grasps was used              */
    int        idx_grasped;   /* sample index at which the gripper has closed                 */
    int        idx_released;  /* sample index at which the gripper has opened                 */
    wfs_pose_t tool_pick;     /* tool pose at the grasp                                       */
    wfs_pose_t tool_place;    /* tool pose at the release                                     */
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
