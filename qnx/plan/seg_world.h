/* qnx/plan/seg_world.h -- what segments.c asks the collision checks (internal, pure).
 *
 * Header-only on purpose: segments.c is the one user, and the dry-run diagnostics
 * (tests/dry) include segments.c itself, so a second .c file would need adding to their build.
 */
#ifndef WFS_SEG_WORLD_H
#define WFS_SEG_WORLD_H

#include "collide.h"
#include "kin.h"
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

/* The request's obstacles, copied to the scratch without box `support` (-1: all of them, no
 * contact stage); that box becomes the world's contact support. */
static inline void world_set(seg_world_t *w, const wfs_move_req_t *rq, wfs_seg_scratch_t *s,
                      int support, const wfs_capsule_t *held) {
    int n = 0;
    for (int i = 0; i < rq->n_obstacles; i++) {
        if (i != support) {
            s->obs[n] = rq->obstacles[i];
            for (int k = 0; k < 3; k++) {
                s->obs[n].half[k] += WFS_SEG_CHECK_SLACK_M;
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

/* The world of the last two straight stages of a move, lowering an object to its place and
 * retreating from it (segments.h, WFS_SEG_PLACE_MARGIN_M): the support is the tote's floor, the
 * object in the hand (NULL after the release) is its bounding box, and the margin is the
 * smaller one. */
static inline void world_place(seg_world_t *w, const wfs_move_req_t *rq, wfs_seg_scratch_t *s,
                               const wfs_held_box_t *held_box) {
    world_set(w, rq, s, rq->place_support, NULL);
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
