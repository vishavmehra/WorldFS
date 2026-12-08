/* qnx/plan/rrt.h -- RRT-Connect in joint space, then shortcut smoothing (pure; technical-doc
 * 5.13). Collision checking and the clock are caller callbacks, so the search is the same on
 * the host and on the target, deterministic for a given seed, and allocates nothing: the
 * node pools and the output path are caller arrays.
 */
#ifndef WFS_RRT_H
#define WFS_RRT_H

#include <stdint.h>

#include "path.h"

/* Nodes per tree. Not in config.h yet. 4000 nodes of 64 bytes is 250 KB per tree. */
#define WFS_RRT_MAX_NODES  4000   /* CONFIG-REQUEST: move to config.h */

/* Waypoints the caller's output path array should hold. A raw RRT-Connect path is far
 * shorter (joint travel / step, times a detour factor); more than this is refused. */
#define WFS_RRT_MAX_PATH   512    /* CONFIG-REQUEST: move to config.h */

/* Failure codes returned by rrt_plan (all negative). */
#define WFS_RRT_ERR_ARGS      (-1)  /* bad pointer or capacity                           */
#define WFS_RRT_ERR_ENDPOINT  (-2)  /* start or goal is blocked or outside the limits   */
#define WFS_RRT_ERR_BUDGET    (-3)  /* WFS_RRT_BUDGET_MS passed without a path          */
#define WFS_RRT_ERR_NODES     (-4)  /* a tree filled up (WFS_RRT_MAX_NODES)             */
#define WFS_RRT_ERR_PATH_CAP  (-5)  /* the path does not fit the caller's array         */

/* Milliseconds from a monotonic clock. Only differences are used. */
typedef double (*wfs_now_ms_fn_t)(void *ctx);

typedef struct {
    double q[WFS_ARM_NJOINTS];
    int    parent;                  /* index in the same pool; -1 for the root */
} wfs_rrt_node_t;

typedef struct {
    wfs_is_free_fn_t is_free;       /* collision check for one configuration     */
    void            *free_ctx;
    wfs_now_ms_fn_t  now_ms;        /* clock for the WFS_RRT_BUDGET_MS limit     */
    void            *clock_ctx;
    uint32_t         seed;          /* same seed and inputs give the same path   */
    wfs_rrt_node_t  *pool_start;    /* WFS_RRT_MAX_NODES nodes, caller's         */
    wfs_rrt_node_t  *pool_goal;     /* WFS_RRT_MAX_NODES nodes, caller's         */
} wfs_rrt_ctx_t;

/* Plans a collision-free joint-space path from q_start to q_goal.
 *  1. If the straight line is free, the path is just {start, goal}.
 *  2. Otherwise RRT-Connect: two trees, uniform samples inside the joint limits, extension by
 *     WFS_RRT_STEP_RAD, every edge checked with path_check_segment. The clock is read once
 *     per iteration; after WFS_RRT_BUDGET_MS the search stops with WFS_RRT_ERR_BUDGET.
 *  3. WFS_RRT_SMOOTH_ITERS random shortcuts, each kept only if its new segment is free.
 * path[0] is exactly q_start and path[n-1] exactly q_goal; every vertex is inside the joint
 * limits and free; every edge passes path_check_segment.
 * Returns the number of waypoints (at least 2), or a WFS_RRT_ERR_* code. */
int rrt_plan(const wfs_rrt_ctx_t *ctx, const double q_start[WFS_ARM_NJOINTS],
             const double q_goal[WFS_ARM_NJOINTS], double path[][WFS_ARM_NJOINTS],
             int path_cap);

#endif /* WFS_RRT_H */
