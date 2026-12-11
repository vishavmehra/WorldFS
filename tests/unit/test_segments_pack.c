// SOURCES: qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/kin.c qnx/plan/ik.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c qnx/referee/placement.c qnx/referee/stability.c qnx/common/matn.c qnx/common/math3d.c
/* Packing one tote: the warehouse's order 1043 gets gear.2, the bracket and the sensor-box, each put
 * where the referee's own placement search says it goes (a 10 mm gap to the neighbours, 5 mm
 * from the walls), and every move must plan. The planner used to refuse the second and third
 * object: it kept the held object a capsule and 18 mm away from everything, the referee only
 * promises 10 mm (segments.h, WFS_SEG_PLACE_MARGIN_M).
 *
 * The scene is the walkthrough's (tests/bench/bench_scene.gen.h): the shelves with their objects, the
 * bench and the three order totes, the inbox and the bin. Every move starts at the park pose and
 * ends at it, with the objects already packed standing in the tote as obstacles. */
#include <stdint.h>
#include <string.h>

#include "ut.h"
/* bench_world.h has helpers this test does not call */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../bench/bench_world.h"
#include "../../qnx/plan/seg_world.h"
#include "../../qnx/referee/placement.h"
#include "../../qnx/referee/stability.h"
#include "math3d.h"

static int      g_dest = 4;                     /* the tote: 4 is orders/1043, the walkthrough's */
static uint32_t g_req = 7;                      /* the request id, which seeds the RRT */

static wfs_seg_scratch_t g_scratch;
static wfs_traj_sample_t g_out[WFS_TRAJ_MAX_SAMPLES];
static placement_grid_t  g_grid;

static double stub_ms(void *ctx) {              /* 0.05 ms per read: the budget is 6000 reads */
    double *t = ctx;
    *t += 0.05;
    return *t;
}

typedef struct {
    wfs_obb_t      obs[WFS_SEG_MAX_OBSTACLES];
    int            n;
    wfs_object_t   obj;
    wfs_move_req_t rq;
    double         clock;
} req_t;

#define MAX_PACKED 4
static int          g_packed_n;
static int          g_packed_obj[MAX_PACKED];
static wfs_pose_t   g_packed_pose[MAX_PACKED];

static int is_packed(int i) {
    for (int k = 0; k < g_packed_n; k++) {
        if (g_packed_obj[k] == i) {
            return 1;
        }
    }
    return 0;
}

/* Object `src` of the scene moves to `dest` in the tote; the ones packed so far stand there. */
static void build_req(req_t *r, int src, const wfs_pose_t *dest) {
    const bs_object_t *b = &BS_OBJECTS[src];
    memset(r, 0, sizeof *r);
    make_object(&r->obj, (uint32_t)(100 + src), b, b->x, b->y, 0.0);
    add_places(r->obs, &r->n);
    for (int i = 0; i < BS_N_OBJECTS; i++) {
        if (i != src && !is_packed(i)) {
            wfs_object_t o;
            make_object(&o, (uint32_t)(100 + i), &BS_OBJECTS[i], BS_OBJECTS[i].x, BS_OBJECTS[i].y,
                        BS_OBJECTS[i].yaw);
            add_object_box(r->obs, &r->n, &o);
        }
    }
    for (int k = 0; k < g_packed_n; k++) {
        wfs_object_t o;
        bs_object_t at = BS_OBJECTS[g_packed_obj[k]];
        at.place = g_dest;
        make_object(&o, (uint32_t)(300 + k), &at, 0, 0, 0);
        o.pose = g_packed_pose[k];
        add_object_box(r->obs, &r->n, &o);
    }
    wfs_move_req_t *rq = &r->rq;
    rq->req_id = g_req;
    rq->dest_id = (uint32_t)(3 + g_dest);
    rq->obj = &r->obj;
    rq->dest = *dest;
    rq->obstacles = r->obs;
    rq->n_obstacles = r->n;
    rq->pick_support = g_support[b->place];
    rq->place_support = g_support[g_dest];
    rq->speed_frac = 1.0;
    rq->now_ms = stub_ms;
    rq->clock_ctx = &r->clock;
    memcpy(rq->q_start, WFS_ARM_PARK_Q, sizeof WFS_ARM_PARK_Q);
}

/* Where the referee puts object `src` in the tote: placement.c on the tote floor with the packed
 * objects as obstacles, the same inputs as wfs-referee. */
static int referee_spot(int src, wfs_pose_t *dest) {
    const bs_place_t *c = &BS_PLACES[g_dest];
    const bs_object_t *b = &BS_OBJECTS[src];
    wfs_pose_t surf = {{c->x, c->y, place_top(c)}, {1, 0, 0, 0}};
    wfs_object_t probe;
    make_object(&probe, 1, b, 0, 0, 0);
    placement_foot_t foot;
    placement_foot_of(&probe, &foot);
    placement_region_t reg = {{c->dx - 2 * BS_FLOOR_T, c->dy - 2 * BS_FLOOR_T},
                              WFS_CONTAINER_RIM_M, WFS_CLEARANCE_M};
    if (!c->container) {                        /* a shelf: the whole top, the support margin */
        reg.extent[0] = c->dx;
        reg.extent[1] = c->dy;
        reg.edge_margin_m = stability_margin_m(foot.height);
    }
    placement_rect_t obst[MAX_PACKED];
    for (int k = 0; k < g_packed_n; k++) {
        wfs_object_t o;
        bs_object_t at = BS_OBJECTS[g_packed_obj[k]];
        at.place = g_dest;
        make_object(&o, 9, &at, 0, 0, 0);
        o.pose = g_packed_pose[k];
        placement_rect_of(&o, &surf, &obst[k]);
    }
    placement_pose_t pp;
    if (placement_find(&g_grid, &reg, obst, (uint32_t)g_packed_n, &foot, &pp) != 0) {
        return -1;
    }
    double half_h = b->shape == SHAPE_SPHERE ? b->size[0] : 0.5 * b->size[2];
    placement_to_world(&surf, pp.cx, pp.cy, half_h + 0.0005, pp.yaw_rad, dest);
    return 0;
}

/* The arm's distance to the tote's other boxes over the lowering and the retreat (the held
 * object as its bounding box until it is released), with the planner's place margin and without
 * its slack: every sample has to pass. The floor is the contact support, as for the planner. */
static int place_stages_blocked(const req_t *r, const wfs_move_plan_t *pl, int n) {
    wfs_obb_t others[WFS_SEG_MAX_OBSTACLES];
    int m = 0, bad = 0;
    for (int i = 0; i < r->n; i++) {
        if (i != r->rq.place_support) {
            others[m++] = r->obs[i];
        }
    }
    wfs_held_box_t hb;
    CHECK_EQ_INT(collide_make_held_box(&r->obj, &pl->tool_pick, &hb), 0);
    for (int k = pl->idx_place_app; k <= pl->idx_home && k < n; k += 5) {
        wfs_pose_t f[WFS_KIN_NFRAMES];
        kin_compute_frames(g_out[k].q, f);
        int carrying = k < pl->idx_released;
        bad += collide_check_arm_with(f, NULL, carrying ? &hb : NULL, others, m,
                                      &r->obs[r->rq.place_support], WFS_SEG_PLACE_MARGIN_M,
                                      NULL) != 0;
    }
    return bad;
}

/* The objects of order[0..n-1] go into the tote one after the other. */
static void pack(const int *order, int n) {
    g_packed_n = 0;
    for (int step = 0; step < n; step++) {
        const char *name = BS_OBJECTS[order[step]].name;
        wfs_pose_t dest;
        CHECK_EQ_INT(referee_spot(order[step], &dest), 0);
        static req_t r;
        build_req(&r, order[step], &dest);
        wfs_move_plan_t pl;
        int ns = segments_plan_move(&r.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
        if (ns <= 0) {
            printf("pack step %d: %s -> error %d\n", step, name, ns);
        }
        CHECK(ns > 1000);
        if (ns <= 0) {
            return;
        }
        CHECK(ns <= WFS_TRAJ_MAX_SAMPLES);
        CHECK(pl.idx_place_app > pl.idx_grasped);
        CHECK(pl.idx_place_app < pl.idx_released);
        CHECK(pl.idx_released <= pl.idx_home);
        CHECK_EQ_INT(place_stages_blocked(&r, &pl, ns), 0);
        printf("pack step %d: %s at (%.3f, %.3f), %d samples, grasp %d, place yaw %d\n", step,
               name, dest.p[0] - BS_PLACES[g_dest].x, dest.p[1] - BS_PLACES[g_dest].y, ns,
               pl.grasp_index, pl.place_index);
        g_packed_obj[g_packed_n] = order[step];
        g_packed_pose[g_packed_n] = dest;
        g_packed_n++;
    }
}

/* gear.2 (a round part), the bracket and the sensor-box (boxes with 60 and 70 mm sides): the
 * warehouse order, tote 1043. */
static void test_warehouse_order_packs_three_objects(void) {
    const int order[3] = {1, 3, 4};
    pack(order, 3);
}

/* Two gears side by side, the narrowest gap the referee leaves between round parts. */
static void test_two_gears_side_by_side(void) {
    const int order[2] = {1, 2};
    pack(order, 2);
}

/* The sensor-box first, then the bracket, then a gear: the gear goes to the right of the
 * sensor-box, which is as tall as the hover above the place is high, so the hover has to go up
 * (segments.h, WFS_SEG_PLACE_HOVERS).
 *
 * Not covered, and still refused: a third gear at the tote's near side (-0.07, 0) beside two
 * gears. The planner finds no arm configuration that reaches over the near wall there with the
 * full carry margin at the hover. */
static void test_box_first_then_the_others(void) {
    const int order[3] = {4, 3, 1};
    pack(order, 3);
}

/* A grasp whose plan is too long for the sample buffer is not the end: the next grasp candidate
 * may be shorter. Each of the warehouse's objects goes into the empty tote with room to spare, to see
 * which grasp comes first and how long it is, and then in room for one sample less: the plan has
 * to answer either with another grasp that fits (at least one object must) or, when no grasp is
 * shorter, with TRAJ. With room for far less than any grasp needs the answer is TRAJ, and
 * fail_step stays -1 (no stage failed, the plan was only too long). */
static void test_overflow_tries_the_next_grasp(void) {
    static req_t r;
    int recovered = 0;
    for (int src = 0; src < 8; src++) {
        wfs_pose_t dest;
        g_packed_n = 0;
        CHECK_EQ_INT(referee_spot(src, &dest), 0);
        build_req(&r, src, &dest);
        wfs_move_plan_t full;
        int n0 = segments_plan_move(&r.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &full);
        CHECK(n0 > 1000);
        if (n0 <= 1000) {
            continue;
        }
        build_req(&r, src, &dest);
        wfs_move_plan_t less;
        int n1 = segments_plan_move(&r.rq, &g_scratch, g_out, n0 - 1, &less);
        if (n1 > 0) {
            CHECK(n1 <= n0 - 1);
            CHECK(less.grasp_index != full.grasp_index);
            CHECK_EQ_INT(less.n_samples, n1);
            CHECK(less.idx_home < n1);
            recovered++;
            printf("overflow: %s %d samples with grasp %d, %d with grasp %d in room for %d\n",
                   BS_OBJECTS[src].name, n0, full.grasp_index, n1, less.grasp_index, n0 - 1);
        } else {
            CHECK_EQ_INT(n1, WFS_SEG_ERR_TRAJ);
        }
        build_req(&r, src, &dest);
        wfs_move_plan_t none;
        CHECK_EQ_INT(segments_plan_move(&r.rq, &g_scratch, g_out, 1000, &none), WFS_SEG_ERR_TRAJ);
        CHECK_EQ_INT(none.fail_step, -1);
    }
    CHECK(recovered >= 1);
}

/* The warehouse's first move, `mv /world/shelf/upper/gear /world/orders/1042/` (docs/walkthrough.md), from
 * the park pose, in the warehouse scene, for several request ids (each seeds the RRT differently, so a
 * move that plans for one id only is luck). BUG-026: the dry run saw this move refused (BLOCKED,
 * mostly at the descent to the grasp, the rest in the carry past the tote's walls, 0.3 to 5.5 mm
 * from the neighbours and the walls against a margin of 15 mm). The planner was not the cause,
 * the scene was: tote 1042 was 0.20 x 0.30 m and the gears 100 mm apart. The planner's code is
 * the same before and after ed72c76, which made the totes 0.34 m square and every object on a
 * place at least 150 mm from the next. With the old tote size in bench_scene.gen.h this test
 * refuses the move at all 8 ids, so it fails if the tote or the row is shrunk again, or if the
 * planner stops finding a grasp in the scene. */
static void test_walkthrough_first_move_plans(void) {
    g_dest = 3;                                 /* orders/1042 */
    for (uint32_t id = 1; id <= 8; id++) {
        g_req = id;
        const int order[1] = {0};               /* gear */
        pack(order, 1);
    }
    g_dest = 4;
    g_req = 7;
}

/* ---- The walkthrough script, move by move, audited at every sample ----------------------------------
 * The moves of docs/walkthrough.md that the referee lets through, in script order, each with the
 * objects the earlier ones put where the referee's placement search says (placement.c, the same
 * inputs as wfs-referee). Every planned trajectory is then checked again at EVERY 1 kHz sample,
 * not every 20th as the bench does, with the bench audit's own distance function
 * (collide_check_arm_with) and its rules: the two supports are contact surfaces and left out, the
 * object in the hand is a capsule (a bounding box from the hover above the place to the
 * retreat, with WFS_SEG_PLACE_MARGIN_M), the object once down is a box for the way home. The
 * margins are the planner's own; the straight stages keep them by a slack worked out from their
 * sample spacing (seg_check_straight), the RRT stages by WFS_SEG_CHECK_SLACK_M.
 *
 * The order is the walkthrough's, as rehearsed on the plant (tests/dry/dry_script.py): the vial goes
 * into tote 1044 before the oil-bottle. The other way round it does not plan: the hand over a
 * 60 mm vial meets the 100 mm bottle and the tote wall (BLOCKED at the lowering, with the
 * planner before the derived slack too). Scene 8 moves the apple from the bin to the upper
 * shelf, not gear.2: a part the referee packed 10 mm (WFS_CLEARANCE_M) from its neighbours cannot
 * be picked out again (BLOCKED at the descent to the grasp for all 8 grasps; on the plant a
 * finger is 18.5 mm inside the bracket at the grasp pose), because the gap is smaller than a
 * finger. */
#define N_SCRIPT 10
typedef struct { const char *id; int src; int dest; } script_step_t;
static const script_step_t SCRIPT[N_SCRIPT] = {
    {"3", 0, 3},   {"5.1", 1, 4}, {"5.2", 3, 4}, {"5.3", 4, 4}, {"5.4", 2, 5},
    {"5.5", 6, 5}, {"5.6", 5, 5}, {"6", 10, 7},  {"7f", 7, 4},  {"8b", 10, 2},
};

static wfs_object_t g_cur[BS_N_OBJECTS];        /* where every object stands now */
static int          g_cur_place[BS_N_OBJECTS];

static void script_reset(void) {
    for (int i = 0; i < BS_N_OBJECTS; i++) {
        const bs_object_t *b = &BS_OBJECTS[i];
        make_object(&g_cur[i], (uint32_t)(100 + i), b, b->x, b->y, b->yaw);
        g_cur_place[i] = b->place;
    }
}

/* Where the referee puts object src in tote dest, given everything now standing in it. */
static int script_spot(int src, int dest, wfs_pose_t *pose) {
    const bs_place_t *c = &BS_PLACES[dest];
    const bs_object_t *b = &BS_OBJECTS[src];
    wfs_pose_t surf = {{c->x, c->y, place_top(c)}, {1, 0, 0, 0}};
    placement_region_t reg = {{c->dx - 2 * BS_FLOOR_T, c->dy - 2 * BS_FLOOR_T},
                              WFS_CONTAINER_RIM_M, WFS_CLEARANCE_M};
    wfs_object_t probe;
    make_object(&probe, 1, b, 0, 0, 0);
    placement_foot_t foot;
    placement_foot_of(&probe, &foot);
    placement_rect_t obst[BS_N_OBJECTS];
    uint32_t n = 0;
    for (int i = 0; i < BS_N_OBJECTS; i++) {
        if (i != src && g_cur_place[i] == dest) {
            placement_rect_of(&g_cur[i], &surf, &obst[n++]);
        }
    }
    placement_pose_t pp;
    if (placement_find(&g_grid, &reg, obst, n, &foot, &pp) != 0) {
        return -1;
    }
    double half_h = b->shape == SHAPE_SPHERE ? b->size[0] : 0.5 * b->size[2];
    placement_to_world(&surf, pp.cx, pp.cy, half_h + 0.0005, pp.yaw_rad, pose);
    return 0;
}

static void script_req(req_t *r, int src, int dest, const wfs_pose_t *at) {
    memset(r, 0, sizeof *r);
    r->obj = g_cur[src];
    add_places(r->obs, &r->n);
    for (int i = 0; i < BS_N_OBJECTS; i++) {
        if (i != src) {
            add_object_box(r->obs, &r->n, &g_cur[i]);
        }
    }
    wfs_move_req_t *rq = &r->rq;
    rq->req_id = g_req;
    rq->dest_id = (uint32_t)(3 + dest);
    rq->obj = &r->obj;
    rq->dest = *at;
    rq->obstacles = r->obs;
    rq->n_obstacles = r->n;
    rq->pick_support = g_support[g_cur_place[src]];
    rq->place_support = g_support[dest];
    rq->speed_frac = 1.0;
    rq->now_ms = stub_ms;
    rq->clock_ctx = &r->clock;
    memcpy(rq->q_start, WFS_ARM_PARK_Q, sizeof WFS_ARM_PARK_Q);
}

/* The smallest clearance over every sample, outside and inside the place window, and how many
 * samples are not clear by their margin. */
typedef struct { double free_m, place_m; int bad; } audit_t;

static void audit_every_sample(const req_t *r, const wfs_move_plan_t *pl, int n, audit_t *a) {
    wfs_obb_t others[WFS_SEG_MAX_OBSTACLES + 1];
    int m = 0;
    for (int i = 0; i < r->n; i++) {
        if (i != r->rq.pick_support && i != r->rq.place_support) {
            others[m++] = r->obs[i];
        }
    }
    wfs_capsule_t held;
    wfs_held_box_t held_box;
    wfs_pose_t inv_pick, in_hand, at_place;
    wfs_obb_t placed;
    CHECK_EQ_INT(collide_make_held_capsule(&r->obj, &pl->tool_pick, &held), 0);
    CHECK_EQ_INT(collide_make_held_box(&r->obj, &pl->tool_pick, &held_box), 0);
    math3d_invert_pose(&pl->tool_pick, &inv_pick);
    math3d_compose_pose(&inv_pick, &r->obj.pose, &in_hand);
    math3d_compose_pose(&pl->tool_place, &in_hand, &at_place);
    seg_object_box(&r->obj, &at_place, &placed);
    a->free_m = a->place_m = 1e9;
    a->bad = 0;
    for (int k = 0; k < n; k++) {
        wfs_pose_t f[WFS_KIN_NFRAMES];
        kin_compute_frames(g_out[k].q, f);
        int carrying = k >= pl->idx_grasped && k < pl->idx_released;
        int place = k >= pl->idx_place_app && k <= pl->idx_home;
        int cnt = m;
        if (k > pl->idx_home) {
            others[cnt++] = placed;
        }
        double clear = 1e9;
        int e = collide_check_arm_with(f, carrying && !place ? &held : NULL,
                                       carrying && place ? &held_box : NULL, others, cnt, NULL,
                                       place ? WFS_SEG_PLACE_MARGIN_M : WFS_COLLISION_MARGIN_M,
                                       &clear);
        if (place) {
            a->place_m = fmin(a->place_m, clear);
        } else {
            a->free_m = fmin(a->free_m, clear);
        }
        a->bad += e != 0;
    }
}

static void test_walkthrough_script_keeps_the_margin_at_every_sample(void) {
    static req_t r;
    script_reset();
    for (int i = 0; i < N_SCRIPT; i++) {
        const script_step_t *st = &SCRIPT[i];
        wfs_pose_t dest;
        CHECK_EQ_INT(script_spot(st->src, st->dest, &dest), 0);
        script_req(&r, st->src, st->dest, &dest);
        wfs_move_plan_t pl;
        int ns = segments_plan_move(&r.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
        if (ns <= 0) {
            printf("script %-4s %-10s -> %-11s not planned: error %d at step %d\n", st->id,
                   BS_OBJECTS[st->src].name, BS_PLACES[st->dest].name, ns, pl.fail_step);
        }
        CHECK(ns > 1000);
        if (ns <= 0) {
            continue;                           /* the objects stay where they were */
        }
        audit_t a;
        audit_every_sample(&r, &pl, ns, &a);
        printf("script %-4s %-10s -> %-11s %5d samples, clear %.1f mm (free) %.1f mm (place), "
               "%d samples inside the margin\n", st->id, BS_OBJECTS[st->src].name,
               BS_PLACES[st->dest].name, ns, 1000.0 * a.free_m, 1000.0 * a.place_m, a.bad);
        CHECK_EQ_INT(a.bad, 0);
        g_cur[st->src].pose = dest;
        g_cur_place[st->src] = st->dest;
    }
}

int main(void) {
    test_walkthrough_first_move_plans();
    test_walkthrough_script_keeps_the_margin_at_every_sample();
    test_warehouse_order_packs_three_objects();
    test_two_gears_side_by_side();
    test_box_first_then_the_others();
    test_overflow_tries_the_next_grasp();
    return UT_DONE();
}
