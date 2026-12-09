/* qnx/plan/segments.c -- see segments.h. Pure C11, no allocation, no OS calls. */
#include <math.h>
#include <stddef.h>

#include "segments.h"
#include "arm_model.gen.h"
#include "ik.h"
#include "kin.h"
#include "math3d.h"
#include "path.h"
#include "seg_wp.h"
#include "seg_world.h"

static uint32_t mix32(uint32_t h) {
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h;
}

uint32_t segments_seed(uint32_t req_id, uint32_t object_id, uint32_t dest_id) {
    uint32_t h = mix32(req_id + 0x9E3779B9u);
    h = mix32(h ^ (object_id + 0x7F4A7C15u));
    return mix32(h ^ (dest_id + 0x1B873593u));
}

/* The heights of config.h (WFS_APPROACH_M, WFS_TRANSIT_CLEAR_M, WFS_RETREAT_M) say how far the
 * lowest part of the gripper is to be above what it passes. They were chosen while the tool point
 * was the fingertip; it is now the pad centre, so the fingertip is WFS_ARM_FINGERTIP_BELOW_TOOL_M
 * below it and every height is that much more. */
#define TIP_M  WFS_ARM_FINGERTIP_BELOW_TOOL_M

static void pose_up(const wfs_pose_t *t, double dz, wfs_pose_t *o) {
    *o = *t;
    o->p[2] += dz;
}

/* The rest pose every move ends at (segments.h). */
static const double PARK_Q[WFS_ARM_NJOINTS] = WFS_SEG_PARK_Q;

/* Internal: the IK solver itself failed, after its own restarts. Another seed will not help. */
#define SEG_UNREACHABLE  (-100)

/* IK of a stage pose. A `local` stage must stay near its seed: see WFS_SEG_LOCAL_MAX_RAD (a
 * WFS_SEG_ERR_IK another seed may cure). */
static int ik_stage(const wfs_pose_t *target, const double seed[WFS_ARM_NJOINTS],
                    double q[WFS_ARM_NJOINTS], int local) {
    if (ik_solve_pose(target, seed, q, NULL) != 0) {
        return SEG_UNREACHABLE;
    }
    for (int j = 0; local && j < WFS_ARM_NJOINTS; j++) {
        if (fabs(q[j] - seed[j]) > WFS_SEG_LOCAL_MAX_RAD) {
            return WFS_SEG_ERR_IK;
        }
    }
    return 0;
}

/* A rotationally symmetric object (cylinder, sphere) looks the same turned about its own
 * vertical axis, so the wrist may turn it in the hand between the pick and the place: the tool's
 * yaw at the place is then free. A box keeps its yaw tied to the pick's. Offset k of the
 * WFS_SEG_PLACE_YAWS, in the order tried: 0, +step, -step, +2 step, -2 step, ... with
 * step = pi / WFS_SEG_PLACE_YAWS (the gripper is symmetric under a half turn). */
#define SEG_PI 3.14159265358979323846

static int place_yaw_count(const wfs_object_t *obj) {
    return obj->shape == SHAPE_BOX ? 1 : WFS_SEG_PLACE_YAWS;
}

static double place_yaw_offset(int k) {
    return ((k & 1) ? 1.0 : -1.0) * (double)((k + 1) / 2) * SEG_PI / WFS_SEG_PLACE_YAWS;
}

/* IK seed k for the stage that may end anywhere (the approach, the place approach): the natural
 * one first, then fixed pseudo-random configurations inside the joint limits, the same ones for
 * the same request. The IK keeps to the seed's neighbourhood, and with 7 joints a pose has a
 * whole circle of elbow positions and several shoulder and wrist branches: a pose that gets a
 * self-colliding or wall-hitting arm from one seed often has a clear one from another. */
static void alt_seed(const wfs_move_req_t *rq, int k, const double nominal[WFS_ARM_NJOINTS],
                     double out[WFS_ARM_NJOINTS]) {
    uint32_t h = segments_seed(rq->req_id, rq->obj->id, rq->dest_id) + (uint32_t)k * 0x9E3779B9u;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        h = mix32(h + (uint32_t)j);
        out[j] = k == 0 ? nominal[j]
                        : WFS_ARM_Q_MIN[j] + (WFS_ARM_Q_MAX[j] - WFS_ARM_Q_MIN[j]) *
                                                 ((double)(h >> 8) / 16777216.0);
    }
}

/* All poses of one grasp attempt. The pick half depends on the grasp alone, the place half on
 * the grasp and the place yaw. */
typedef struct {
    wfs_pose_t app, lift, place_app, place, retreat;
    wfs_pose_t inv_in;     /* inverse of the object's pose in the tool frame at the grasp */
    double q_app[WFS_ARM_NJOINTS], q_gr[WFS_ARM_NJOINTS], q_lift[WFS_ARM_NJOINTS];
    double q_papp[WFS_ARM_NJOINTS], q_pl[WFS_ARM_NJOINTS], q_ret[WFS_ARM_NJOINTS];
} seg_stages_t;

/* The tool poses of the pick and their IK. The object is carried rigidly: inv_in turns an
 * object pose into the tool pose that holds the object there. */
static int pick_solve(const wfs_move_req_t *rq, const wfs_grasp_t *g,
                      const double seed[WFS_ARM_NJOINTS], seg_stages_t *st) {
    wfs_pose_t inv_g, in_tool;
    math3d_invert_pose(&g->tool, &inv_g);
    math3d_compose_pose(&inv_g, &rq->obj->pose, &in_tool);
    math3d_invert_pose(&in_tool, &st->inv_in);
    pose_up(&g->tool, WFS_APPROACH_M + TIP_M, &st->app);
    pose_up(&g->tool, WFS_TRANSIT_CLEAR_M + TIP_M, &st->lift);
    int e;
    if ((e = ik_stage(&st->app, seed, st->q_app, 0)) != 0 ||
        (e = ik_stage(&g->tool, st->q_app, st->q_gr, 1)) != 0 ||
        (e = ik_stage(&st->lift, st->q_gr, st->q_lift, 1)) != 0) {
        return e;
    }
    return 0;
}

/* The tool poses of the place and their IK, with the destination turned by spin_rad about the
 * object's own vertical axis (only for objects that look the same from every side). The tool
 * pose that puts the object at dest is dest * inverse(object pose in the tool frame). */
static int place_solve(const wfs_move_req_t *rq, double spin_rad, double hover_m,
                       const double seed[WFS_ARM_NJOINTS], seg_stages_t *st) {
    wfs_pose_t dest = rq->dest;
    if (spin_rad != 0.0) {
        const double ez[3] = {0.0, 0.0, 1.0};
        wfs_pose_t spin = {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0, 0.0}};
        math3d_make_quat(ez, spin_rad, spin.q);
        math3d_compose_pose(&rq->dest, &spin, &dest);
    }
    math3d_compose_pose(&dest, &st->inv_in, &st->place);
    pose_up(&st->place, hover_m, &st->place_app);
    pose_up(&st->place, WFS_RETREAT_M + TIP_M, &st->retreat);
    int e;
    if ((e = ik_stage(&st->place_app, seed, st->q_papp, 0)) != 0 ||
        (e = ik_stage(&st->place, st->q_papp, st->q_pl, 1)) != 0 ||
        (e = ik_stage(&st->retreat, st->q_pl, st->q_ret, 1)) != 0) {
        return e;
    }
    return 0;
}

/* The steps of an attempt (WFS_SEG_STEP_*, segments.h) are in the order they are tried. A failure
 * at a later one means the attempt got further, which decides the error reported when every
 * attempt fails. */

/* The stage number of each step in the order of the stages of segments.h: 0 an IK, 1 the RRT to
 * the approach, 2 descent, 3 rise, 4 carry, 5 lowering, 6 retreat, 7 the way to PARK. It is what
 * the dry-run diagnostics report (tests/dry), so it does not follow the order of the steps. */
static const int STAGE_OF_RANK[] = {0, 2, 3, 0, 5, 6, 1, 4, 7};

typedef struct {
    int n_wp, n_transit, i_close, i_open;
    int free_end, carry_from, carry_to;   /* the RRT paths, as segment indices (seg_blend_ctx_t) */
    wfs_pose_t tool_place;
    wfs_capsule_t held;       /* the object in the hand, for the carry */
    wfs_held_box_t held_box;  /* the same as its bounding box, for lowering it to the place */
    double close_m;           /* the gripper's commanded opening while it holds the object */
    int rank;                 /* the furthest step a failure reached (WFS_SEG_STEP_*) */
    int stage;                /* the same as a stage number (STAGE_OF_RANK)           */
    int rrt_runs;             /* RRTs run so far in this request (WFS_SEG_RRT_RUNS)           */
    int home_from, home_to;   /* the way home, as segment indices (seg_blend_ctx_t)           */
    wfs_obb_t placed;         /* the object where it was put down, an obstacle for the way home */
    int place_index;          /* which place yaw worked */
    double place_yaw_rad;
} seg_attempt_t;

/* Waypoints of the pick half: start, the RRT to the approach, the descent, the close, the rise.
 * Returns their count or a WFS_SEG_ERR_*. */
static int pick_waypoints(const wfs_move_req_t *rq, wfs_seg_scratch_t *s, const seg_stages_t *st,
                          seg_attempt_t *at) {
    seg_world_t w;
    int n = wp_add(s->wp, 0, rq->q_start, WFS_ARM_GRIP_MAX_M);
    world_set(&w, rq, s, -1, NULL);                      /* start to approach: arm only */
    if ((n = wp_add_rrt(rq, s, &w, rq->q_start, st->q_app, WFS_ARM_GRIP_MAX_M, n,
                         &at->rrt_runs)) < 0) {
        return n;
    }
    via_mark(s, 1, n - 1);                               /* the path's inside vertices */
    at->free_end = n - 1;
    n = wp_add(s->wp, n, st->q_gr, WFS_ARM_GRIP_MAX_M);
    at->i_close = n;
    n = wp_add(s->wp, n, st->q_gr, at->close_m);         /* the gripper closes */
    return wp_add(s->wp, n, st->q_lift, at->close_m);
}

/* One place yaw k of the grasp whose pick half is in st: its IK, its two straight stages, then
 * the carry. The pick half's waypoints are planned the first time a yaw gets this far
 * (*n_pick < 0 until then). Returns 0, or a WFS_SEG_ERR_* with *rank set to the step it
 * failed at. */
static int try_place(const wfs_move_req_t *rq, wfs_seg_scratch_t *s, seg_stages_t *st,
                     seg_attempt_t *at, int k, int *n_pick, int *rank) {
    seg_world_t w;
    const double yaw = place_yaw_offset(k);
    int n, e = WFS_SEG_ERR_IK, best = -1, stop = 0;

    /* The hover above the place is the carry's goal, checked with the object as a capsule and
     * the full margin: beside a neighbour taller than the hover is high that fails whatever the
     * arm does, so the hover goes up in steps (WFS_SEG_PLACE_HOVERS) while it is what failed. */
    int raise = 1;
    for (int h = 0; h < WFS_SEG_PLACE_HOVERS && raise && !stop && best <= WFS_SEG_STEP_RETREAT;
         h++) {
        const double hover = WFS_TRANSIT_CLEAR_M + TIP_M + h * WFS_SEG_HOVER_STEP_M;
        raise = 0;
        for (int a = 0; a < WFS_SEG_IK_SEEDS && !stop; a++) {
            double seed[WFS_ARM_NJOINTS];
            int r = WFS_SEG_STEP_PLACE_IK, ea;
            alt_seed(rq, a, st->q_lift, seed);
            if ((ea = place_solve(rq, yaw, hover, seed, st)) == 0) {
                ea = WFS_SEG_ERR_BLOCKED;
                r = WFS_SEG_STEP_LOWER;
                world_set(&w, rq, s, -1, &at->held);
                if (seg_is_free(st->q_papp, &w)) {   /* the carry's goal: not tested below */
                    world_place(&w, rq, s, &at->held_box);   /* lowering onto the place */
                    if (path_check_segment(st->q_papp, st->q_pl, seg_is_free, &w)) {
                        r = WFS_SEG_STEP_RETREAT;
                        world_place(&w, rq, s, NULL);                /* retreat: object is down */
                        if (path_check_segment(st->q_pl, st->q_ret, seg_is_free, &w)) {
                            best = WFS_SEG_STEP_RETREAT + 1;           /* a seed that works */
                            break;
                        }
                    }
                } else {
                    raise = 1;
                }
            } else if (ea == SEG_UNREACHABLE) {
                ea = WFS_SEG_ERR_IK;
                stop = 1;
            }
            if (r > best) {
                best = r;
                e = ea;
                *rank = r;
            }
        }
    }
    if (best <= WFS_SEG_STEP_RETREAT) {
        return e;
    }
    if (*n_pick < 0) {
        *rank = WFS_SEG_STEP_START_RRT;
        if ((e = pick_waypoints(rq, s, st, at)) < 0) {
            return e;
        }
        *n_pick = e;
    }
    *rank = WFS_SEG_STEP_CARRY_RRT;
    world_set(&w, rq, s, -1, &at->held);                 /* carry: everything is an obstacle */
    n = *n_pick;
    if ((n = wp_add_rrt(rq, s, &w, st->q_lift, st->q_papp, at->close_m, n,
                         &at->rrt_runs)) < 0) {
        return n;
    }
    via_mark(s, *n_pick, n - 1);
    at->carry_from = *n_pick - 1;
    at->carry_to = n - 1;
    at->n_transit = n - *n_pick;
    n = wp_add(s->wp, n, st->q_pl, at->close_m);
    at->i_open = n;
    n = wp_add(s->wp, n, st->q_pl, WFS_ARM_GRIP_MAX_M);  /* the gripper opens */
    n = wp_add(s->wp, n, st->q_ret, WFS_ARM_GRIP_MAX_M);
    *rank = WFS_SEG_STEP_HOME_RRT;                       /* home: the object is down, in the way */
    wfs_pose_t in_tool, at_place;
    math3d_invert_pose(&st->inv_in, &in_tool);
    math3d_compose_pose(&st->place, &in_tool, &at_place);
    seg_object_box(rq->obj, &at_place, &at->placed);
    world_home(&w, rq, s, &at->placed);
    int from = n;
    if ((n = wp_add_rrt(rq, s, &w, st->q_ret, PARK_Q, WFS_ARM_GRIP_MAX_M, n,
                         &at->rrt_runs)) < 0) {
        return n;
    }
    via_mark(s, from, n - 1);
    at->home_from = from - 1;
    at->home_to = n - 1;
    at->n_wp = n;
    at->tool_place = st->place;
    at->place_index = k;
    at->place_yaw_rad = yaw;
    return 0;
}

/* The pick half of a grasp: the IK of approach, grasp and lift, then the descent and the rise
 * checked. When a seed fails another is tried (alt_seed); at->rank and at->stage are left at the
 * furthest step any seed reached. Returns 0 or the error of that seed. */
static int pick_stages(const wfs_move_req_t *rq, wfs_seg_scratch_t *s, const wfs_grasp_t *g,
                       seg_attempt_t *at, seg_stages_t *st) {
    seg_world_t w;
    int worst = WFS_SEG_ERR_IK, stop = 0;

    at->rank = -1;
    for (int a = 0; a < WFS_SEG_IK_SEEDS && !stop; a++) {
        double seed[WFS_ARM_NJOINTS];
        int r = WFS_SEG_STEP_PICK_IK, e;
        alt_seed(rq, a, rq->q_start, seed);
        if ((e = pick_solve(rq, g, seed, st)) == 0) {
            e = WFS_SEG_ERR_BLOCKED;
            r = WFS_SEG_STEP_DESCENT;
            world_set(&w, rq, s, -1, NULL);
            if (seg_is_free(st->q_app, &w)) {     /* the straight stage does not test its start */
                world_set(&w, rq, s, rq->pick_support, NULL);    /* descent: support aside */
                if (path_check_segment(st->q_app, st->q_gr, seg_is_free, &w)) {
                    r = WFS_SEG_STEP_RISE;
                    world_set(&w, rq, s, rq->pick_support, &at->held);  /* object comes along */
                    if (path_check_segment(st->q_gr, st->q_lift, seg_is_free, &w)) {
                        return 0;
                    }
                }
            }
        } else if (e == SEG_UNREACHABLE) {
            e = WFS_SEG_ERR_IK;
            stop = 1;
        }
        if (r > at->rank) {
            at->rank = r;
            at->stage = STAGE_OF_RANK[r];
            worst = e;
        }
    }
    return worst;
}

/* All six stage poses, the place yaw tied to the pick's. The dry-run diagnostics (tests/dry) ask
 * for them; nothing here does, hence inline. */
static inline int stages_solve(const wfs_move_req_t *rq, const wfs_grasp_t *g,
                               seg_stages_t *st) {
    int e = pick_solve(rq, g, rq->q_start, st);
    return e != 0 ? e : place_solve(rq, 0.0, WFS_TRANSIT_CLEAR_M + TIP_M, st->q_lift, st);
}

/* One grasp, start to retreat: the waypoints are left in s->wp. The pick half is checked
 * first, then the place yaws in turn; the expensive RRTs run only for what the straight stages
 * let through. Returns 0 or a WFS_SEG_ERR_*. */
static int attempt_grasp(const wfs_move_req_t *rq, wfs_seg_scratch_t *s, const wfs_grasp_t *g,
                         seg_attempt_t *at) {
    seg_stages_t st;
    int e, n_pick = -1;

    for (int i = 0; i < WFS_SEG_MAX_WP; i++) {
        s->via[i] = 0;
    }
    at->close_m = fmax(g->width_m - WFS_SEG_GRIP_SQUEEZE_M, WFS_ARM_GRIP_MIN_M);
    if (collide_make_held_capsule(rq->obj, &g->tool, &at->held) != 0 ||
        collide_make_held_box(rq->obj, &g->tool, &at->held_box) != 0) {
        return WFS_SEG_ERR_GRASP;
    }
    if ((e = pick_stages(rq, s, g, at, &st)) != 0) {
        return e;
    }
    int worst = WFS_SEG_ERR_BLOCKED;
    for (int k = 0; k < place_yaw_count(rq->obj); k++) {
        int rank;
        if ((e = try_place(rq, s, &st, at, k, &n_pick, &rank)) == 0) {
            return 0;
        }
        if (rank > at->rank) {
            at->rank = rank;
            at->stage = STAGE_OF_RANK[rank];
            worst = e;
        }
        if (rank == WFS_SEG_STEP_START_RRT) {
            break;                       /* the same RRT again would fail the same way */
        }
    }
    return worst;
}

/* Samples the waypoints. The move up to the retreat runs at the referee's speed, the way home
 * (retreat to PARK) at normal speed: what the speed was cut for is down by then. The retreat is
 * a rest point, so the two builds join without a step. Returns the samples or a negative. */
static int build_traj(const wfs_move_req_t *rq, wfs_seg_scratch_t *s, const seg_attempt_t *at,
                      wfs_traj_sample_t *out, int capacity) {
    seg_blend_ctx_t bc = {.free_end = at->free_end, .carry_from = at->carry_from,
                          .carry_to = at->carry_to, .home_from = at->home_from,
                          .home_to = at->home_to};
    world_set(&bc.free_w, rq, s, -1, NULL);              /* s->obs: every obstacle */
    bc.carry_w = bc.free_w;
    bc.carry_w.held = &at->held;
    world_home(&bc.home_w, rq, s, &at->placed);
    wfs_traj_blend_t bl = {.via = s->via, .is_free = seg_curve_free, .free_ctx = &bc,
                           .vel = s->vel, .ticks = s->ticks};
    int n_ret = at->home_from + 1;                       /* waypoints up to the retreat */
    int n1 = traj_build_blended(s->wp, n_ret, rq->speed_frac, &bl, out, capacity);
    if (n1 < 0) {
        return n1;
    }
    bc.base = at->home_from;
    wfs_traj_blend_t home = {.via = s->via + at->home_from, .is_free = seg_curve_free,
                             .free_ctx = &bc, .vel = s->vel + at->home_from,
                             .ticks = s->ticks + at->home_from};
    int n2 = traj_build_blended(s->wp + at->home_from, at->n_wp - at->home_from, 1.0, &home,
                                out + n1 - 1, capacity - (n1 - 1));
    return n2 < 0 ? n2 : n1 + n2 - 1;
}

static int request_ok(const wfs_move_req_t *rq, const wfs_seg_scratch_t *s,
                      const wfs_traj_sample_t *out) {
    if (!rq || !s || !out || !rq->obj || !rq->now_ms || rq->n_obstacles < 0 ||
        rq->n_obstacles > WFS_SEG_MAX_OBSTACLES || (rq->n_obstacles > 0 && !rq->obstacles) ||
        rq->pick_support < -1 || rq->pick_support >= rq->n_obstacles ||
        rq->place_support < -1 || rq->place_support >= rq->n_obstacles) {
        return 0;
    }
    return rq->speed_frac > 0.0 && rq->speed_frac <= 1.0;
}

int segments_plan_move(const wfs_move_req_t *rq, wfs_seg_scratch_t *s,
                       wfs_traj_sample_t *out, int capacity, wfs_move_plan_t *plan) {
    wfs_grasp_t g[2 * WFS_GRASP_CANDIDATES];     /* the grasps, then each one held higher */
    if (plan) {
        plan->fail_step = -1;
    }
    if (!request_ok(rq, s, out) || capacity < 1) {
        return WFS_SEG_ERR_ARGS;
    }
    if (rq->place_top_unknown) {
        return WFS_SEG_ERR_SUPPORT;
    }
    wfs_pose_t tool0;
    kin_compute_tool(rq->q_start, &tool0);
    double ey[3] = {0, 1, 0}, y[3];
    math3d_rotate_v3(tool0.q, ey, y);
    double support_top = rq->pick_support >= 0 ? collide_box_top_z(&rq->obstacles[rq->pick_support])
                                               : -HUGE_VAL;
    int n_g = grasp_list_candidates_on(rq->obj, atan2(y[1], y[0]), support_top, g);
    if (n_g <= 0) {
        return WFS_SEG_ERR_GRASP;
    }
    for (int i = 0, n0 = n_g; i < n0; i++) {     /* after all of them: the usual pinch first */
        if (grasp_raise(rq->obj, &g[i], &g[n_g])) {
            n_g++;
        }
    }
    int worst = WFS_SEG_ERR_GRASP, worst_rank = -1, rrt_runs = 0, too_long = 0;
    for (int i = 0; i < n_g; i++) {
        seg_attempt_t at = {0};
        at.rrt_runs = rrt_runs;
        int e = attempt_grasp(rq, s, &g[i], &at);
        rrt_runs = at.rrt_runs;
        if (e != 0) {
            if (at.rank > worst_rank) {
                worst_rank = at.rank;
                worst = e;
            }
            continue;
        }
        int n = build_traj(rq, s, &at, out, capacity);
        if (n < 0) {                             /* too long for the buffer: try the next grasp */
            too_long = 1;
            continue;
        }
        if (plan) {
            plan->n_samples = n;
            plan->n_wp = at.n_wp;
            plan->n_transit_wp = at.n_transit;
            plan->grasp_index = i;
            plan->place_index = at.place_index;
            plan->place_yaw_rad = at.place_yaw_rad;
            plan->grip_hold_m = g[i].width_m;
            plan->grip_close_m = at.close_m;
            plan->idx_grasped = ticks_to(s->ticks, at.i_close);
            plan->idx_released = ticks_to(s->ticks, at.i_open);
            plan->tool_pick = g[i].tool;
            plan->tool_place = at.tool_place;
            plan->idx_home = ticks_to(s->ticks, at.home_from);
            plan->idx_place_app = ticks_to(s->ticks, at.carry_to);
        }
        return n;
    }
    if (too_long) {
        return WFS_SEG_ERR_TRAJ;     /* a plan exists, none fits; fail_step stays -1 */
    }
    if (plan) {
        plan->fail_step = worst_rank;
    }
    if (grasp_height_unknown(rq->obj) && worst_rank <= WFS_SEG_STEP_RISE) {
        return WFS_SEG_ERR_GRASP;   /* the one pinch height there is cannot be used: no grasp */
    }
    return worst;
}
