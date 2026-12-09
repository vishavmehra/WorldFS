/* qnx/plan/seg_wp.h -- the waypoint list of a move (internal, pure; header-only for the same
 * reason as seg_world.h: the dry-run diagnostics include segments.c itself). */
#ifndef WFS_SEG_WP_H
#define WFS_SEG_WP_H

#include "path.h"
#include "rrt.h"
#include "seg_world.h"
#include "segments.h"
#include "traj.h"

/* Appends waypoint q with gripper opening grip_m; returns the new count. */
static inline int wp_add(wfs_traj_wp_t *wp, int n, const double q[WFS_ARM_NJOINTS], double grip_m) {
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        wp[n].q[j] = q[j];
    }
    wp[n].grip_m = grip_m;
    return n + 1;
}

/* RRT from a to b in world w; on success appends the path (without its first vertex, which is
 * a) to the waypoints and returns the new count, else a WFS_SEG_ERR_*. *runs counts the RRTs of
 * the request; with WFS_SEG_RRT_RUNS done there is no time for another (NO_PATH). */
static inline int wp_add_rrt(const wfs_move_req_t *rq, wfs_seg_scratch_t *s, const seg_world_t *w,
                      const double a[WFS_ARM_NJOINTS], const double b[WFS_ARM_NJOINTS],
                      double grip_m, int n_wp, int *runs) {
    if ((*runs)++ >= WFS_SEG_RRT_RUNS) {
        return WFS_SEG_ERR_NO_PATH;
    }
    wfs_rrt_ctx_t rc = {
        .is_free = seg_is_free, .free_ctx = (void *)w,
        .now_ms = rq->now_ms, .clock_ctx = rq->clock_ctx,
        .seed = segments_seed(rq->req_id, rq->obj->id, rq->dest_id),
        .pool_start = s->pool_a, .pool_goal = s->pool_b,
    };
    int n = rrt_plan(&rc, a, b, s->path, WFS_RRT_MAX_PATH);
    if (n < 2) {
        if (n == WFS_RRT_ERR_ENDPOINT) {
            return WFS_SEG_ERR_BLOCKED;
        }
        return n == WFS_RRT_ERR_ARGS ? WFS_SEG_ERR_ARGS : WFS_SEG_ERR_NO_PATH;
    }
    for (int i = 1; i < n; i++) {
        n_wp = wp_add(s->wp, n_wp, s->path[i], grip_m);
    }
    return n_wp;
}

/* Ticks from waypoint 0 to waypoint k, of the segment lengths traj_build_blended left. */
static inline int ticks_to(const int *ticks, int k) {
    int total = 0;
    for (int i = 0; i < k; i++) {
        total += ticks[i];
    }
    return total;
}

/* Marks waypoints from..to-1 as blended: the inside vertices of an RRT path. */
static inline void via_mark(wfs_seg_scratch_t *s, int from, int to) {
    for (int i = from; i < to; i++) {
        s->via[i] = 1;
    }
}

#endif /* WFS_SEG_WP_H */
