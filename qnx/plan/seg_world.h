/* qnx/plan/seg_world.h -- what segments.c asks the collision checks (internal, pure).
 *
 * Header-only on purpose: segments.c is the one user, and the dry-run diagnostics
 * (tests/dry) include segments.c itself, so a second .c file would need adding to their build.
 */
#ifndef WFS_SEG_WORLD_H
#define WFS_SEG_WORLD_H

#include <math.h>
#include <string.h>

#include "arm_capsules.gen.h"
#include "collide.h"
#include "kin.h"
#include "math3d.h"
#include "path.h"
#include "segments.h"

/* What the collision callback checks: boxes, and the object in the hand if any (a capsule round
 * it, or on the last stages of a move its bounding box). On a contact stage `support` is the
 * surface the gripper is next to on purpose: the arm's links keep clear of it, the hand, fingers
 * and held object are let past, and instead the fingertips must stay above floor_z. margin_m is
 * how close anything may come to an obstacle: WFS_COLLISION_MARGIN_M, or WFS_SEG_PLACE_MARGIN_M
 * on the stages that put an object down beside others. */
typedef struct {
    const wfs_obb_t        *obs;
    int                     n;
    const wfs_capsule_t    *held;
    const wfs_held_box_t   *held_box;
    const wfs_obb_t        *support;
    double                  floor_z;
    double                  margin_m;
} seg_world_t;

static inline int seg_is_free(const double q[WFS_ARM_NJOINTS], void *ctx) {
    const seg_world_t *w = ctx;
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(q, f);
    if (collide_check_arm_with(f, w->held, w->held_box, w->obs, w->n, w->support, w->margin_m,
                               NULL) != 0) {
        return 0;
    }
    return !w->support || collide_lowest_finger_z(f) >= w->floor_z;
}

/* How far any point of the arm, and of the object in its hand (w->held, w->held_box), moves
 * between the arm poses f0 and f1: the largest of the displacements of the ends of every
 * capsule's axis, of the held capsule's, and of the corners of the held box. A capsule is its
 * axis swept by a ball, a box is the hull of its corners, and the poses are rigid, so a point of
 * either moves along the straight line between two such displaced points (a convex combination
 * of them): none moves further than the largest. */
static inline double seg_motion_bound(const wfs_pose_t f0[WFS_KIN_NFRAMES],
                                      const wfs_pose_t f1[WFS_KIN_NFRAMES],
                                      const seg_world_t *w) {
    double best = 0.0, p0[3], p1[3];
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        const wfs_arm_capsule_def_t *d = &WFS_ARM_CAPSULES[i];
        for (int e = 0; e < 2; e++) {
            math3d_apply_pose(&f0[d->frame], e ? d->b : d->a, p0);
            math3d_apply_pose(&f1[d->frame], e ? d->b : d->a, p1);
            best = fmax(best, math3d_dist_v3(p0, p1));
        }
    }
    const wfs_pose_t *t0 = &f0[WFS_KIN_NFRAMES - 1], *t1 = &f1[WFS_KIN_NFRAMES - 1];
    for (int e = 0; w->held && e < 2; e++) {
        math3d_apply_pose(t0, e ? w->held->b : w->held->a, p0);
        math3d_apply_pose(t1, e ? w->held->b : w->held->a, p1);
        best = fmax(best, math3d_dist_v3(p0, p1));
    }
    if (w->held_box) {
        wfs_obb_t b0, b1;
        collide_place_held_box(t0, w->held_box, &b0);
        collide_place_held_box(t1, w->held_box, &b1);
        for (int c = 0; c < 8; c++) {
            const double v[3] = {(c & 1 ? 1 : -1) * b0.half[0], (c & 2 ? 1 : -1) * b0.half[1],
                                 (c & 4 ? 1 : -1) * b0.half[2]};
            math3d_rotate_v3(b0.pose.q, v, p0);
            math3d_rotate_v3(b1.pose.q, v, p1);
            for (int k = 0; k < 3; k++) {
                p0[k] += b0.pose.p[k];
                p1[k] += b1.pose.p[k];
            }
            best = fmax(best, math3d_dist_v3(p0, p1));
        }
    }
    return best;
}

/* The largest seg_motion_bound between neighbouring samples of the line q0 to q1 cut into n
 * equal steps (path_sample). */
static inline double seg_chord_bound(const seg_world_t *w, const double q0[WFS_ARM_NJOINTS],
                                     const double q1[WFS_ARM_NJOINTS], int n) {
    wfs_pose_t prev[WFS_KIN_NFRAMES], next[WFS_KIN_NFRAMES];
    double q[WFS_ARM_NJOINTS], best = 0.0;
    kin_compute_frames(q0, prev);
    for (int k = 1; k <= n; k++) {
        path_sample(q0, q1, k, n, q);
        kin_compute_frames(q, next);
        best = fmax(best, seg_motion_bound(prev, next, w));
        memcpy(prev, next, sizeof prev);
    }
    return best;
}

/* path_check_segment for a straight stage (descent, rise, lowering, retreat) with the slack
 * worked out instead of assumed. The line q0 to q1 is cut so finely that no point of the arm or
 * the object in the hand moves more than WFS_SEG_STRAIGHT_STEP_M between two neighbouring
 * samples (never coarser than path_check_segment would); the biggest move found, b, is the
 * measure of what the samples leave unseen: a point of the line is within b/2 of the nearer
 * sample (the chord stands for the arc, which is longer by an amount of second order in the
 * step), so a sample that is more than margin + b/2 clear keeps the margin along the whole line.
 * That b/2 is added to the margin and to the fingertip floor; the obstacles are the world's
 * own (world_exact). *slack_m (may be NULL) gets b/2. q0 is not checked, q1 is last and exact.
 * Returns 1 when every sample is free, else 0; a joint difference that is not finite is 0. */
static inline int seg_check_straight(const seg_world_t *w, const double q0[WFS_ARM_NJOINTS],
                                     const double q1[WFS_ARM_NJOINTS], double *slack_m) {
    int n = path_steps(q0, q1);
    if (slack_m) {
        *slack_m = 0.0;
    }
    if (n <= 0) {
        return n == 0;                      /* nothing to check; -1: not finite, never free */
    }
    double b = seg_chord_bound(w, q0, q1, n);
    for (int it = 0; it < WFS_SEG_STRAIGHT_REFINES && b > WFS_SEG_STRAIGHT_STEP_M &&
                     n < WFS_SEG_STRAIGHT_MAX_STEPS; it++) {
        int finer = (int)ceil(n * b / WFS_SEG_STRAIGHT_STEP_M);
        n = finer > n ? finer : n + 1;
        n = n < WFS_SEG_STRAIGHT_MAX_STEPS ? n : WFS_SEG_STRAIGHT_MAX_STEPS;
        b = seg_chord_bound(w, q0, q1, n);
    }
    seg_world_t cw = *w;
    cw.margin_m += 0.5 * b;                 /* a point is within b/2 of the nearer sample */
    if (slack_m) {
        *slack_m = 0.5 * b;
    }
    return path_check_steps(q0, q1, n, seg_is_free, &cw);
}

/* The request's obstacles, copied to the scratch without box `support` (-1: all of them, no
 * contact stage), each `inflate_m` bigger in every half extent; that box becomes the world's
 * contact support. */
static inline void world_build(seg_world_t *w, const wfs_move_req_t *rq, wfs_seg_scratch_t *s,
                               int support, const wfs_capsule_t *held, double inflate_m) {
    int n = 0;
    for (int i = 0; i < rq->n_obstacles; i++) {
        if (i != support) {
            s->obs[n] = rq->obstacles[i];
            for (int k = 0; k < 3; k++) {
                s->obs[n].half[k] += inflate_m;
            }
            n++;
        }
    }
    w->obs = s->obs;
    w->n = n;
    w->held = held;
    w->held_box = NULL;
    w->margin_m = WFS_COLLISION_MARGIN_M;
    w->support = support >= 0 ? &rq->obstacles[support] : NULL;
    w->floor_z = support >= 0 ? collide_box_top_z(w->support) + WFS_GRASP_FINGER_CLEAR_M : 0.0;
}

/* The world of a check at joint-space samples WFS_PATH_CHECK_RAD apart (the RRT paths, the
 * carry, the way home, a single pose): every obstacle WFS_SEG_CHECK_SLACK_M bigger. */
static inline void world_set(seg_world_t *w, const wfs_move_req_t *rq, wfs_seg_scratch_t *s,
                             int support, const wfs_capsule_t *held) {
    world_build(w, rq, s, support, held, WFS_SEG_CHECK_SLACK_M);
}

/* The world of a straight stage (descent, rise): the obstacles as they are. seg_check_straight
 * adds the slack it derives to the margin instead. */
static inline void world_exact(seg_world_t *w, const wfs_move_req_t *rq, wfs_seg_scratch_t *s,
                               int support, const wfs_capsule_t *held) {
    world_build(w, rq, s, support, held, 0.0);
}

/* The world of the last two straight stages of a move, lowering an object to its place and
 * retreating from it (segments.h, WFS_SEG_PLACE_MARGIN_M): the support is the tote's floor, the
 * object in the hand (NULL after the release) is its bounding box, and the margin is the
 * smaller one. Straight stages, so the obstacles are exact (world_exact). */
static inline void world_place(seg_world_t *w, const wfs_move_req_t *rq, wfs_seg_scratch_t *s,
                               const wfs_held_box_t *held_box) {
    world_exact(w, rq, s, rq->place_support, NULL);
    w->held_box = held_box;
    w->margin_m = WFS_SEG_PLACE_MARGIN_M;
}

/* The box a placed object stands for in the world of the way home: its bounding box at pose p,
 * as the referee passes the other objects (a cylinder's is the box around it, a sphere's the cube
 * around it). Not smaller than the object under any yaw it was turned to. */
static inline void seg_object_box(const wfs_object_t *o, const wfs_pose_t *p, wfs_obb_t *b) {
    b->pose = *p;
    for (int i = 0; i < 3; i++) {
        b->half[i] = o->shape == SHAPE_BOX ? 0.5 * o->size[i] : o->size[i < 2 ? 0 : 2];
    }
    if (o->shape == SHAPE_CYLINDER) {
        b->half[2] = 0.5 * o->size[2];
    }
}

/* Every obstacle, and the box of the object just put down (it is in the way once released; it
 * is not in the request's obstacles). The scratch has the room (WFS_SEG_MAX_OBSTACLES + 1). */
static inline void world_home(seg_world_t *w, const wfs_move_req_t *rq, wfs_seg_scratch_t *s,
                              const wfs_obb_t *placed) {
    world_set(w, rq, s, -1, NULL);
    s->obs[w->n] = *placed;
    for (int k = 0; k < 3; k++) {
        s->obs[w->n].half[k] += WFS_SEG_CHECK_SLACK_M;
    }
    w->n++;
}

/* What traj_build_blended asks about a curve: the first RRT path is checked in the arm-only
 * world, the carry in the one with the object in the hand, the way home in the one with the
 * object put down. All have every obstacle. The builder is called twice (the move up to the
 * retreat, the way home), each numbering its segments from 0: base is the first one's index. */
typedef struct {
    seg_world_t free_w, carry_w, home_w;
    int         free_end;                  /* segments below this belong to the first path    */
    int         carry_from, carry_to;      /* segments carry_from..carry_to-1: the carry path  */
    int         home_from, home_to;        /* likewise the way home                            */
    int         base;
} seg_blend_ctx_t;

static inline int seg_curve_free(int seg, const double q[WFS_ARM_NJOINTS], void *ctx) {
    const seg_blend_ctx_t *c = ctx;
    seg += c->base;
    if (seg < c->free_end) {
        return seg_is_free(q, (void *)&c->free_w);
    }
    if (seg >= c->carry_from && seg < c->carry_to) {
        return seg_is_free(q, (void *)&c->carry_w);
    }
    if (seg >= c->home_from && seg < c->home_to) {
        return seg_is_free(q, (void *)&c->home_w);
    }
    return 0;                                   /* only the RRT paths are ever blended */
}

#endif /* WFS_SEG_WORLD_H */
