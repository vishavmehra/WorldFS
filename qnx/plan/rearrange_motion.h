/* qnx/plan/rearrange_motion.h -- can the arm carry out one step of a rearrangement plan?
 * (P1-20, pure). The hook behind rearrange_hooks_t.motion_ok: it plans the step's whole motion
 * with the real planner, segments_plan_move() (pick, carry, place, retreat; grasp, IK, collision,
 * RRT), and says yes if a trajectory exists.
 *
 * The scene block has no shapes for places, so the obstacles are a stated model, and the same
 * one for every step: every object that is not the mover is a box (a cylinder as its bounding
 * box, a sphere as its cube); every place is a slab 2 cm thick under its surface; a container
 * is a floor slab at the bottom of its opening and four 1 cm walls round the opening, up to the
 * surface plane. Zones carry no geometry. The slab of the place the mover stands on and of the
 * place it goes to are the supports the planner does not treat as obstacles on the straight
 * stages. If the scene needs more than WFS_SEG_MAX_OBSTACLES boxes the answer is no (fail
 * closed). This is the planner's own model of the world until the real process builds its list
 * from the same scene; the glue that does that should replace rearrange_motion_obstacles().
 *
 * The arm starts every step from q_start, a rest pose: the question answered is "can the arm
 * plan this move from there", not the timing of a whole queue. No allocation, no OS call; the
 * work areas are the caller's.
 */
#ifndef WFS_REARRANGE_MOTION_H
#define WFS_REARRANGE_MOTION_H

#include "../referee/checks.h"
#include "segments.h"

typedef struct {
    wfs_seg_scratch_t *scratch;     /* the planner's work area, caller's, one per process        */
    wfs_traj_sample_t *out;         /* where the trajectory is sampled (only its length is used) */
    int                capacity;    /* samples out[] holds, WFS_TRAJ_MAX_SAMPLES                 */
    double             q_start[WFS_ARM_NJOINTS];
    double             speed_frac;  /* in (0, 1]                                                 */
    wfs_now_ms_fn_t    now_ms;      /* clock for the RRT budget                                  */
    void              *clock_ctx;
    int                last_result; /* of the last call: samples (> 0) or a WFS_SEG_ERR_* code   */
    /* The scene as boxes. Separate from scratch->obs: the planner filters its input into that. */
    wfs_obb_t          obstacles[WFS_SEG_MAX_OBSTACLES];
} rearrange_motion_t;

/* Builds the obstacle boxes of the scene without the mover (an object id) into out[0..max-1].
 * *pick_support and *place_support get the index of the slab under the mover's parent and of the
 * destination (-1 if the parent or destination is an object or unknown). Returns the number of
 * boxes, or -1 if they do not fit. */
int rearrange_motion_obstacles(const wfs_scene_t *sc, uint32_t mover_id, uint32_t dst_id,
                               wfs_obb_t *out, int max, int *pick_support, int *place_support);

/* The hook: ctx is a rearrange_motion_t *. Returns 1 if segments_plan_move() found a trajectory
 * for moving step->msg.object_id to verdict->placement in the scene, else 0. */
int rearrange_motion_ok(void *ctx, const wfs_scene_t *scene, const referee_request_t *step,
                        const referee_verdict_t *verdict);

#endif /* WFS_REARRANGE_MOTION_H */
