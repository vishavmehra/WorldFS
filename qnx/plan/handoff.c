/* qnx/plan/handoff.c -- an arm planned in a frame of its own, and a move through a relay place
 * (pure; see handoff.h). */
#include "handoff.h"

#include <math.h>
#include <string.h>

#include "math3d.h"

/* ---- Frames ------------------------------------------------------------------------------ */

void handoff_pose_to_local(const wfs_pose_t *base, const wfs_pose_t *world, wfs_pose_t *local) {
    wfs_pose_t inv;
    math3d_invert_pose(base, &inv);
    math3d_compose_pose(&inv, world, local);
}

void handoff_pose_to_world(const wfs_pose_t *base, const wfs_pose_t *local, wfs_pose_t *world) {
    math3d_compose_pose(base, local, world);
}

/* A base frame must be a rigid motion: finite, and a unit quaternion. Anything else would skew
 * every pose and obstacle the same way and still look like a plan. */
static int frame_ok(const wfs_pose_t *b) {
    double n2 = 0.0;
    for (int i = 0; i < 3; i++) {
        if (!isfinite(b->p[i])) {
            return 0;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (!isfinite(b->q[i])) {
            return 0;
        }
        n2 += b->q[i] * b->q[i];
    }
    return fabs(n2 - 1.0) < 1e-6;
}

/* ---- One leg ----------------------------------------------------------------------------- */

static int leg_ok(const handoff_leg_t *leg, const handoff_work_t *work) {
    return leg != NULL && work != NULL && leg->obj != NULL && leg->n_obstacles >= 0 &&
           leg->n_obstacles <= WFS_SEG_MAX_OBSTACLES &&
           (leg->n_obstacles == 0 || leg->obstacles != NULL) && frame_ok(&leg->base);
}

int handoff_plan_leg(const handoff_leg_t *leg, handoff_work_t *work, wfs_seg_scratch_t *scratch,
                     wfs_traj_sample_t *out, int capacity, wfs_move_plan_t *plan) {
    if (!leg_ok(leg, work)) {
        return HANDOFF_ERR_ARGS;
    }
    work->obj = *leg->obj;
    handoff_pose_to_local(&leg->base, &leg->obj->pose, &work->obj.pose);
    for (int i = 0; i < leg->n_obstacles; i++) {
        handoff_pose_to_local(&leg->base, &leg->obstacles[i].pose, &work->local[i].pose);
        memcpy(work->local[i].half, leg->obstacles[i].half, sizeof work->local[i].half);
    }
    wfs_move_req_t rq;
    memset(&rq, 0, sizeof rq);
    rq.req_id = leg->req_id;
    rq.dest_id = leg->dest_id;
    rq.obj = &work->obj;
    handoff_pose_to_local(&leg->base, &leg->dest, &rq.dest);
    rq.obstacles = work->local;
    rq.n_obstacles = leg->n_obstacles;
    rq.pick_support = leg->pick_support;
    rq.place_support = leg->place_support;
    memcpy(rq.q_start, leg->q_start, sizeof rq.q_start);
    rq.speed_frac = leg->speed_frac;
    rq.now_ms = leg->now_ms;
    rq.clock_ctx = leg->clock_ctx;
    return segments_plan_move(&rq, scratch, out, capacity, plan);
}

/* ---- Arm A goes home -------------------------------------------------------------------- */

typedef struct {
    const wfs_obb_t *obs;
    int              n;
} park_world_t;

static int park_is_free(const double q[WFS_ARM_NJOINTS], void *ctx) {
    const park_world_t *w = ctx;
    wfs_pose_t frames[WFS_KIN_NFRAMES];
    kin_compute_frames(q, frames);
    return collide_check_arm(frames, w->obs, w->n, NULL) == 0;
}

/* The box that holds a resting object, in the frame of the obstacles. Sizes follow shm.h: a box
 * is w, d, h; a cylinder r, r, h; a sphere r, r, r. */
wfs_obb_t handoff_object_box(const wfs_object_t *o, const wfs_pose_t *pose) {
    wfs_obb_t b;
    b.pose = *pose;
    if (o->shape == SHAPE_BOX) {
        b.half[0] = 0.5 * o->size[0];
        b.half[1] = 0.5 * o->size[1];
        b.half[2] = 0.5 * o->size[2];
    } else {
        b.half[0] = o->size[0];
        b.half[1] = o->size[1];
        b.half[2] = o->shape == SHAPE_SPHERE ? o->size[2] : 0.5 * o->size[2];
    }
    return b;
}

/* From q_from to q_to: a path round everything in obstacles[0..n-1], then the 1 kHz samples. Uses
 * the scratch pools. Returns the sample count or HANDOFF_ERR_PARK. */
static int plan_park(const handoff_leg_t *leg, wfs_seg_scratch_t *s, const wfs_obb_t *obs, int n,
                     const double q_from[WFS_ARM_NJOINTS], const double q_to[WFS_ARM_NJOINTS],
                     wfs_traj_sample_t *out, int capacity) {
    park_world_t w = { obs, n };
    wfs_rrt_ctx_t ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.is_free = park_is_free;
    ctx.free_ctx = &w;
    ctx.now_ms = leg->now_ms;
    ctx.clock_ctx = leg->clock_ctx;
    ctx.seed = segments_seed(leg->req_id, leg->obj->id, leg->dest_id ^ 0x5041524Bu);  /* "PARK" */
    ctx.pool_start = s->pool_a;
    ctx.pool_goal = s->pool_b;
    int np = rrt_plan(&ctx, q_from, q_to, s->path, WFS_RRT_MAX_PATH);
    if (np < 2 || np > WFS_SEG_MAX_WP) {
        return HANDOFF_ERR_PARK;
    }
    for (int i = 0; i < np; i++) {
        memcpy(s->wp[i].q, s->path[i], sizeof s->wp[i].q);
        s->wp[i].grip_m = WFS_ARM_GRIP_MAX_M;               /* the gripper stays open */
    }
    int n_s = traj_build(s->wp, np, leg->speed_frac, out, capacity);
    return n_s < 1 ? HANDOFF_ERR_PARK : n_s;
}

int handoff_plan_home(const handoff_leg_t *leg, handoff_work_t *work, wfs_seg_scratch_t *scratch,
                      const double q_from[WFS_ARM_NJOINTS], const double q_to[WFS_ARM_NJOINTS],
                      wfs_traj_sample_t *out, int capacity) {
    if (!leg_ok(leg, work) || leg->n_obstacles >= WFS_SEG_MAX_OBSTACLES || scratch == NULL ||
        q_from == NULL || q_to == NULL || out == NULL) {
        return HANDOFF_ERR_ARGS;
    }
    for (int i = 0; i < leg->n_obstacles; i++) {
        handoff_pose_to_local(&leg->base, &leg->obstacles[i].pose, &work->local[i].pose);
        memcpy(work->local[i].half, leg->obstacles[i].half, sizeof work->local[i].half);
    }
    wfs_pose_t rest;
    handoff_pose_to_local(&leg->base, &leg->dest, &rest);
    work->local[leg->n_obstacles] = handoff_object_box(leg->obj, &rest);
    return plan_park(leg, scratch, work->local, leg->n_obstacles + 1, q_from, q_to, out, capacity);
}

/* ---- Two arms ---------------------------------------------------------------------------- */

static int req_ok(const handoff_req_t *rq, const handoff_work_t *work, const wfs_seg_scratch_t *s,
                  const handoff_out_t *out, const handoff_plan_t *plan) {
    return rq != NULL && work != NULL && s != NULL && out != NULL && plan != NULL &&
           rq->obj != NULL && out->a != NULL && out->park != NULL && out->b != NULL &&
           rq->n_obstacles >= 0 && rq->n_obstacles < WFS_SEG_MAX_OBSTACLES &&   /* room for 1 */
           frame_ok(&rq->arm_a.base) && frame_ok(&rq->arm_b.base);
}

static handoff_leg_t leg_of(const handoff_req_t *rq, const handoff_arm_t *arm,
                            const wfs_object_t *obj) {
    handoff_leg_t leg;
    memset(&leg, 0, sizeof leg);
    leg.req_id = rq->req_id;
    leg.obj = obj;
    leg.obstacles = rq->obstacles;
    leg.n_obstacles = rq->n_obstacles;
    leg.base = arm->base;
    memcpy(leg.q_start, arm->q_start, sizeof leg.q_start);
    leg.speed_frac = rq->speed_frac;
    leg.now_ms = rq->now_ms;
    leg.clock_ctx = rq->clock_ctx;
    return leg;
}

int handoff_plan_move(const handoff_req_t *rq, handoff_work_t *work, wfs_seg_scratch_t *scratch,
                      const handoff_out_t *out, handoff_plan_t *plan) {
    if (!req_ok(rq, work, scratch, out, plan)) {
        return HANDOFF_ERR_ARGS;
    }
    memset(plan, 0, sizeof *plan);

    /* 1. arm A: the source to the hand-off place */
    handoff_leg_t a = leg_of(rq, &rq->arm_a, rq->obj);
    a.dest_id = rq->relay_id;
    a.dest = rq->relay;
    a.pick_support = rq->pick_support;
    a.place_support = rq->relay_support;
    plan->fail_leg = 1;
    int n = handoff_plan_leg(&a, work, scratch, out->a, out->cap_a, &plan->plan_a);
    if (n < 0) {
        return n;
    }
    plan->n_a = n;

    /* 2. arm A home; the object now rests at the hand-off place and is one more box */
    plan->fail_leg = 2;
    n = handoff_plan_home(&a, work, scratch, out->a[plan->n_a - 1].q, rq->arm_a.q_start, out->park,
                          out->cap_park);
    if (n < 0) {
        return n;
    }
    plan->n_park = n;

    /* 3. arm B: the hand-off place to the destination */
    wfs_object_t at_relay = *rq->obj;
    at_relay.pose = rq->relay;
    handoff_leg_t b = leg_of(rq, &rq->arm_b, &at_relay);
    b.dest_id = rq->dest_id;
    b.dest = rq->dest;
    b.pick_support = rq->relay_support;
    b.place_support = rq->place_support;
    plan->fail_leg = 3;
    n = handoff_plan_leg(&b, work, scratch, out->b, out->cap_b, &plan->plan_b);
    if (n < 0) {
        return n;
    }
    plan->n_b = n;
    plan->fail_leg = 0;
    return 0;
}
