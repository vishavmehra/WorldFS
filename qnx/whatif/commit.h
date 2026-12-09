/* qnx/whatif/commit.h -- make /world match a target scene: `wfs commit` (P1-2) and `wfs restore`
 * (P1-4). Pure logic; links the referee and, when asked to, the planner.
 *
 * One engine serves both: the TARGET is whatif_view() of the caller's /whatif for a commit and
 * the stored scene of a snapshot (past.h) for a restore. commit_plan() compares the target with
 * the LIVE scene and returns the ordered list of `mv` steps that closes the gap, each one already
 * judged:
 *
 *   - The difference is, per object (matched by its permanent id): a different parent (a move),
 *     a different name (a relabel, FS-56), or both (move and relabel in one call, FS-52). Where
 *     the object rests inside its parent is not part of "match": mv cannot choose it, the
 *     referee does.
 *   - Order. The steps run on a scratch copy of the live scene, so each step is judged in the
 *     world it will find when it runs. A step the referee (or planner) refuses is tried again
 *     after the others, because an earlier move may free the space it needs or take away what
 *     sits on top of it. When a whole pass makes no progress the plan stops at the first step that
 *     is still refused. A swap of two objects that fill each other's places is such a stop:
 *     shifting a blocker aside is P1-20, not this.
 *   - Each MOVE step goes through referee_judge() (qnx/referee/checks.c) and, when the context
 *     carries planner memory, through segments_plan_move() (qnx/plan/segments.c): a step the arm
 *     cannot reach, grasp or path to is refused here, before anything moves.
 *   - A plan with a refused step is a refusal of the whole: out->err is non-zero and the glue
 *     tells the user; `wfs commit` then moves nothing. A plan that is approved is not a promise:
 *     `wfs commit` still runs every step as a real `mv`, which is judged again.
 *   - Objects the target has and the world no longer has cannot be put back (n_missing), and
 *     neither can an object whose target parent is gone (n_no_place). They are counted and left
 *     alone. Objects the target does not know are never touched: a restore does not discard what
 *     arrived after the snapshot.
 *
 * The scene the steps start from is `live`; nothing here writes it.
 */
#ifndef WFS_COMMIT_H
#define WFS_COMMIT_H

#include <stddef.h>
#include <stdint.h>

#include "shm.h"
#include "../referee/checks.h"
#include "../plan/segments.h"

#define WFS_COMMIT_MAX_STEPS  WFS_MAX_OBJECTS   /* each object is moved at most once */
#define WFS_COMMIT_PATH_MAX   192               /* CONFIG-REQUEST: move to config.h. One path, NUL
                                                 * included; two places of 48 and an object name
                                                 * fit with room over */
#define WFS_COMMIT_TEXT_MAX   8192              /* CONFIG-REQUEST: move to config.h. Bytes of the
                                                 * plan text a read of .wfs/commit may return */
#define WFS_COMMIT_FLOOR_M    0.01              /* CONFIG-REQUEST: move to config.h. Thickness of
                                                 * the planner's box for a tote floor; the same as
                                                 * the plant's (host/plant/scene.py FLOOR_T) */
#define WFS_COMMIT_WALL_M     0.01              /* CONFIG-REQUEST: move to config.h. Wall of the
                                                 * tote boxes the planner is given (scene.py) */
#define WFS_COMMIT_REACH_M    0.85              /* CONFIG-REQUEST: move to config.h. PLACEHOLDER:
                                                 * the arm's reach, in the sentence for a step the
                                                 * planner could not reach; the example of
                                                 * content.md 4.3 says 0.85, nothing measured */

typedef enum { COMMIT_MOVE = 1, COMMIT_RENAME = 2 } wfs_commit_kind_e;

typedef struct {
    uint32_t   kind;                       /* wfs_commit_kind_e */
    uint32_t   object_id;
    uint32_t   dst_id;                     /* MOVE: the place or container it goes into */
    uint32_t   n_samples;                  /* planner samples for the move; 0 = not planned */
    char       name[WFS_NAME_LEN];         /* the new name; "" when it keeps its own */
    char       src[WFS_COMMIT_PATH_MAX];   /* the object's path before this step, no /world/ */
    char       dst[WFS_COMMIT_PATH_MAX];   /* the second argument of mv: the destination place,
                                            * or place/newname when it changes name */
    wfs_pose_t placement;                  /* MOVE: where the referee has it rest */
    double     speed_frac;                 /* MOVE: the referee's speed factor */
} wfs_commit_step_t;

typedef struct {
    uint32_t kind;
    uint32_t object_id;
    uint32_t dst_id;
    uint32_t _pad0;
    char     name[WFS_NAME_LEN];
} wfs_commit_want_t;                       /* one difference, before it is ordered and judged */

typedef struct {
    uint32_t n_wanted;       /* differences found: the length of the whole plan */
    uint32_t n_steps;        /* steps listed: all of them when err == 0, else up to and including
                              * the step that stopped the plan */
    uint32_t n_missing;      /* in the target, gone from the world: cannot be put back */
    uint32_t n_no_place;     /* in the target, but the place it belongs in is gone */
    int32_t  err;            /* 0: every step approved; else the errno of the stopping step */
    int32_t  err_step;       /* index in step[] of the stopping step, -1 when err == 0 */
    char     check[WFS_CHECK_LEN];   /* the check that refused it */
    char     why[WFS_WHY_LEN];       /* its sentence (content.md 4.2), "" when err == 0 */
    double   duration_s;     /* the planner's trajectories added up; 0 when it did not run */
    wfs_commit_want_t  want[WFS_COMMIT_MAX_STEPS];     /* work area of commit_plan */
    uint8_t            done[WFS_COMMIT_MAX_STEPS];     /* work area of commit_plan */
    wfs_commit_step_t  step[WFS_COMMIT_MAX_STEPS];
} wfs_commit_plan_t;

typedef struct {
    referee_request_t  rq;           /* the caller's ids and groups, and the world flags; the
                                      * object and destination are set per step */
    const wfs_rules_t *rules;        /* may be NULL */
    placement_grid_t  *grid;         /* the referee's work space */
    wfs_scene_t       *work;         /* scratch: one scene block */
    /* The planner is optional: with seg == NULL a step is judged by the referee alone. */
    wfs_seg_scratch_t *seg;
    wfs_traj_sample_t *samples;      /* sample_cap entries, only counted, never kept */
    int                sample_cap;
    const double      *q_start;      /* WFS_ARM_NJOINTS joints; NULL = WFS_ARM_PARK_Q */
    wfs_now_ms_fn_t    now_ms;       /* the RRT's clock; required when seg is not NULL */
    void              *clock_ctx;
} wfs_commit_ctx_t;

/* Plans the steps that make live match target. Returns out->err: 0 when every step is approved
 * (n_steps may be 0: nothing to do), the errno of the step that stopped the plan, or EINVAL for a
 * NULL argument (out->err is set too when out is not NULL). now_ns is the clock the referee's
 * freshness check uses. out is fully written, so it may be reused without clearing. */
int commit_plan(const wfs_scene_t *live, const wfs_scene_t *target, uint64_t now_ns,
                const wfs_commit_ctx_t *ctx, wfs_commit_plan_t *out);

/* The plan as text for a read of /whatif/.wfs/commit or /past/<time>/.wfs/restore (content.md
 * 6.5 style):
 *     <title>: 3 moves
 *     1. mv shelf/gear orders/1042
 *     2. mv bench/bolt shelf/stud
 *     ...
 *     would succeed
 *     duration  about 21.4 s                   (only when the planner ran)
 * or, with a stopping step as the last numbered line:
 *     would be refused: <the errno's standard text>
 *     <the why sentence>
 * Objects that could not be put back add one "skipped" line each kind before the verdict. A
 * plan with n_steps == 0 and nothing skipped reads "<title>: nothing to do" and "would succeed".
 * `wfs commit` and `wfs restore` read the numbered "mv" lines. Returns the length, or -1 if the
 * text does not fit n (then buf holds nothing useful) or an argument is NULL. */
int commit_format(const wfs_commit_plan_t *p, const char *title, char *buf, size_t n);

/* ---- Used by commit.c and commit_plan.c; the glue does not need them ---------------------- */

/* What the planner is asked for one MOVE step: obstacles from the scene, the request, the
 * errno mapping. obj is the object in `work`, where it is now. Returns 0 (n_samples set),
 * or an errno with *check and why set. */
int commit_plan_step(const wfs_commit_ctx_t *ctx, const wfs_scene_t *work,
                     const wfs_object_t *obj, uint32_t dst_id, const wfs_pose_t *placement,
                     double speed_frac, uint32_t req_id, uint32_t *n_samples, wfs_check_e *check,
                     char *why, size_t why_n);

/* The obstacle boxes of a scene for the planner: every place with substance (a zone has none),
 * a tote as a floor and four walls, and every object but skip_object_id as its bounding box.
 * pick_parent and place_parent are the ids of what the object stands on now and what it will
 * stand on; *pick_idx and *place_idx get the index of the box it rests on in each, or -1.
 * Returns the number of boxes, or -1 if more than cap would be needed. */
int commit_obstacles(const wfs_scene_t *sc, uint32_t skip_object_id, uint32_t pick_parent,
                     uint32_t place_parent, wfs_obb_t *out, int cap, int *pick_idx,
                     int *place_idx);

#endif /* WFS_COMMIT_H */
