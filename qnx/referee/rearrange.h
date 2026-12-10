/* qnx/referee/rearrange.h -- rearrangement planning: shift blockers, then place (P1-20, pure).
 *
 * docs/features.md P1-20 says only "Shift blockers, then place: fewer 'no space' refusals".
 * The smallest design that keeps the P0 contract (referee_judge() is not changed and is the only
 * judge):
 *
 *   1. Judge the request as asked. Approved: nothing to do. Refused for any reason except that
 *      the destination is crowded (check 10 capacity, check 11 load): nothing to do, the refusal
 *      stands. Crowded: go on.
 *   2. The blockers are the objects now resting on the destination. Try them in a fixed order
 *      (largest footprint first, then lowest id; at most WFS_REARRANGE_BLOCKERS_MAX). For each,
 *      try the other places in a fixed order (nearest first, then lowest id; at most
 *      WFS_REARRANGE_PARKS_MAX). A shift is "move blocker B to place P" and it has to be
 *      approved by referee_judge() itself, with the same caller, rules and mode as the request,
 *      and by the caller's hooks (permission, and optionally the arm's motion).
 *   3. Apply the shift to a private copy of the scene and judge the request again on the copy.
 *      Approved: that is the plan. Still crowded: shift one more blocker, down to
 *      WFS_REARRANGE_DEPTH_MAX shifts in all.
 *   4. The whole search stops after WFS_REARRANGE_JUDGES_MAX judge calls, so its cost is bounded
 *      whatever the scene.
 *
 * The plan is a list: the shifts in order, then the requested move. It is a PLAN, not an
 * approval: whoever carries it out judges each step again when its turn comes, because the world
 * may have changed. Nothing in the real scene is touched. The same scene and request always give
 * the same plan (no clock, no random numbers).
 *
 * No allocation, no OS call. The caller provides the work space (one scene copy).
 */
#ifndef WFS_REARRANGE_H
#define WFS_REARRANGE_H

#include <stdint.h>

#include "checks.h"
#include "placement.h"
#include "rules.h"
#include "shm.h"

/* CONFIG-REQUEST: move to config.h. Blockers shifted before the requested move, at most. Two
 * covers "move the tote's top part, then the one under it"; a third would be a person's job. */
#define WFS_REARRANGE_DEPTH_MAX     2
/* CONFIG-REQUEST: move to config.h. Blockers tried on each level. */
#define WFS_REARRANGE_BLOCKERS_MAX  4
/* CONFIG-REQUEST: move to config.h. Places tried for each blocker. */
#define WFS_REARRANGE_PARKS_MAX     4
/* CONFIG-REQUEST: move to config.h. referee_judge() calls in one search. The worst case without
 * the limit is 1 + 16 * (1 + 16) = 273; a call costs a placement grid fill, so this also bounds
 * the time. */
#define WFS_REARRANGE_JUDGES_MAX    300

typedef enum {
    REARRANGE_OK = 0,        /* a plan was found; out->n_shifts says how many shifts come first   */
    REARRANGE_NOT_NEEDED = 1,/* the request is approved as it stands; out->final is its verdict   */
    REARRANGE_REFUSED = 2,   /* refused, and not for want of room: moving things cannot help      */
    REARRANGE_NONE = 3,      /* crowded, and no plan within the limits                            */
    REARRANGE_ARGS = 4       /* a NULL argument                                                   */
} rearrange_status_e;

typedef struct {
    uint32_t   object_id;    /* the blocker to move                                               */
    uint32_t   dst_id;       /* the place it goes to                                              */
    wfs_pose_t placement;    /* where the referee says it will rest                               */
} rearrange_step_t;

typedef struct {
    int              n_shifts;
    rearrange_step_t shift[WFS_REARRANGE_DEPTH_MAX];
    referee_verdict_t final; /* the requested move, judged after the shifts (approved when OK);
                              * for NOT_NEEDED, REFUSED and NONE the verdict of the request as is */
    int              judged; /* referee_judge() calls used                                        */
} rearrange_plan_t;

/* Caller-provided work space: the scene is copied here and the shifts are applied to the copy. */
typedef struct {
    wfs_scene_t scene;
} rearrange_work_t;

typedef struct {
    /* May the caller move this blocker to the place park_id? Return nonzero for yes. NULL means
     * yes for every blocker: only safe where the caller has no permissions to enforce. The tree
     * passes rearrange_perm_may_move() (qnx/tree/rearrange_perm.h). */
    int (*may_move)(void *ctx, const wfs_object_t *blocker, uint32_t park_id);
    void *may_ctx;
    /* Can the arm do this step? Called after referee_judge() approved it, on the scene as it
     * stands at that point of the plan, with the step's request and verdict. Return nonzero for
     * yes. NULL means the referee alone decides. qnx/plan/rearrange_motion.h has the one that
     * calls segments_plan_move(). */
    int (*motion_ok)(void *ctx, const wfs_scene_t *scene, const referee_request_t *step,
                     const referee_verdict_t *verdict);
    void *motion_ctx;
} rearrange_hooks_t;

/* Plans how to carry out rq (the request that was refused). scene is not modified. hooks may be
 * NULL. Fills *out (always, unless it is NULL) and returns rearrange_status_e. */
int rearrange_plan(const wfs_scene_t *scene, const referee_request_t *rq, uint64_t now_ns,
                   const wfs_rules_t *rules, placement_grid_t *grid, rearrange_work_t *work,
                   const rearrange_hooks_t *hooks, rearrange_plan_t *out);

#endif /* WFS_REARRANGE_H */
