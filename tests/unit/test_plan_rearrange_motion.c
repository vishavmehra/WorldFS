// SOURCES: qnx/plan/rearrange_motion.c qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/kin.c
// SOURCES: qnx/plan/ik.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c
// SOURCES: qnx/referee/rearrange.c qnx/referee/checks.c qnx/referee/placement.c
// SOURCES: qnx/referee/stability.c qnx/referee/rules.c qnx/referee/rules_match.c
// SOURCES: qnx/referee/why.c qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/referee/payload.c qnx/common/matn.c qnx/common/math3d.c
/* tests/unit/test_plan_rearrange_motion.c -- P1-20: the arm-motion check of a rearrangement step
 * is the real planner (segments_plan_move), on a scene block.
 *
 * The world is the one of test_segments_move.c, written as a scene block: a shelf with its top
 * at z 0.12 and a tote whose floor top is at 0.02 and whose rim plane is at 0.10, 0.32 x 0.32
 * inside. The arm hovers over the shelf. The clock is a counter, so a run is the same on every
 * machine. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/plan/rearrange_motion.h"
#include "../../qnx/referee/rearrange.h"
#include "../../qnx/plan/ik.h"
#include "math3d.h"
#include "ut.h"

#define PI 3.14159265358979323846
#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)

enum { SHELF = 1, TOTE = 2, BENCH = 3 };

static wfs_scene_t g_sc;
static wfs_seg_scratch_t g_scratch;
static wfs_traj_sample_t g_out[WFS_TRAJ_MAX_SAMPLES];
static rearrange_motion_t g_mot;
static placement_grid_t g_grid;
static wfs_rules_t g_rules;
static rearrange_work_t g_work;
static rearrange_plan_t g_plan;
static referee_request_t g_rq;
static double g_clock;

static double tick_ms(void *ctx) {
    double *t = ctx;
    *t += 0.05;
    return *t;
}

static wfs_pose_t pose_at(double x, double y, double z) {
    wfs_pose_t p;
    memset(&p, 0, sizeof p);
    p.p[0] = x;
    p.p[1] = y;
    p.p[2] = z;
    p.q[0] = 1.0;
    return p;
}

static wfs_place_t *add_place(uint32_t id, const char *name, double x, double y, double z,
                              double w, double d) {
    wfs_place_t *p = &g_sc.places[g_sc.n_places++];
    memset(p, 0, sizeof *p);
    p->id = id;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pose = pose_at(x, y, z);
    p->extent[0] = w;
    p->extent[1] = d;
    p->mode = 0777;
    return p;
}

static wfs_object_t *add_cyl(uint32_t id, uint32_t parent, const char *name, double r, double h,
                             double x, double y, double z, double mass) {
    wfs_object_t *o = &g_sc.objects[g_sc.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->parent_id = parent;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", name);
    o->shape = SHAPE_CYLINDER;
    o->size[0] = r;
    o->size[1] = r;
    o->size[2] = h;
    o->pose = pose_at(x, y, z);
    o->pos_var = 1e-6;
    o->mass_kg = mass;
    o->mass_src = MASS_MEASURED;
    o->confidence = 0.9f;
    o->state = ST_RESTING;
    o->t_first_ns = o->t_seen_ns = NOW_NS - SEC / 5;
    o->mode = 0644;
    return o;
}

static void world(void) {
    memset(&g_sc, 0, sizeof g_sc);
    memset(&g_rules, 0, sizeof g_rules);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.t_frame_ns = NOW_NS - SEC / 10;
    add_place(SHELF, "shelf", 0.42, -0.28, 0.12, 0.24, 0.28);
    wfs_place_t *t = add_place(TOTE, "tote", 0.42, 0.28, 0.10, 0.32, 0.32);
    t->is_container = 1;
    t->opening[0] = 0.32;
    t->opening[1] = 0.32;
    t->opening[2] = 0.08;
    t->load_limit_kg = 0.6;
    add_place(BENCH, "bench", 0.75, 0.0, 0.12, 0.30, 0.50);
    add_cyl(7, SHELF, "gear", 0.03, 0.06, 0.42, -0.28, 0.15, 0.2);
    memset(&g_mot, 0, sizeof g_mot);
    g_mot.scratch = &g_scratch;
    g_mot.out = g_out;
    g_mot.capacity = WFS_TRAJ_MAX_SAMPLES;
    g_mot.speed_frac = 1.0;
    g_mot.now_ms = tick_ms;
    g_mot.clock_ctx = &g_clock;
    g_clock = 0.0;
    static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};
    const double ex[3] = {1, 0, 0};
    wfs_pose_t hover = {{0.42, -0.28, 0.40}, {1, 0, 0, 0}};
    math3d_make_quat(ex, PI, hover.q);                          /* tool z down */
    ik_solve_pose(&hover, HOME, g_mot.q_start, NULL);
}

static referee_request_t request(uint32_t obj, uint32_t dst) {
    referee_request_t r;
    memset(&r, 0, sizeof r);
    r.msg.object_id = obj;
    r.msg.dst_id = dst;
    r.world.act = 1;
    return r;
}

static referee_verdict_t approved_at(double x, double y, double z) {
    referee_verdict_t v;
    memset(&v, 0, sizeof v);
    v.placement = pose_at(x, y, z);
    v.speed_frac = 1.0;
    return v;
}

static void test_obstacle_model(void) {
    wfs_obb_t obs[WFS_SEG_MAX_OBSTACLES];
    int ps, ds;
    world();
    int n = rearrange_motion_obstacles(&g_sc, 7, TOTE, obs, WFS_SEG_MAX_OBSTACLES, &ps, &ds);
    CHECK_EQ_INT(n, 1 + 5 + 1);                  /* shelf slab; tote floor + 4 walls; bench slab */
    CHECK_EQ_INT(ps, 0);                         /* the gear stands on the shelf slab */
    CHECK_EQ_INT(ds, 1);                         /* the tote floor is the first tote box */
    CHECK_NEAR(obs[0].pose.p[2] + obs[0].half[2], 0.12, 1e-12);        /* shelf top */
    CHECK_NEAR(obs[1].pose.p[2] + obs[1].half[2], 0.02, 1e-12);        /* tote floor top */
    CHECK_NEAR(obs[2].pose.p[2] + obs[2].half[2], 0.10, 1e-12);        /* walls up to the rim */
    /* Another object is a box: a cylinder as its bounding box. */
    add_cyl(8, BENCH, "can", 0.04, 0.10, 0.75, 0.0, 0.17, 0.3);
    n = rearrange_motion_obstacles(&g_sc, 7, TOTE, obs, WFS_SEG_MAX_OBSTACLES, &ps, &ds);
    CHECK_EQ_INT(n, 8);
    CHECK_NEAR(obs[7].half[0], 0.04, 0.0);
    CHECK_NEAR(obs[7].half[2], 0.05, 0.0);
    /* Too many boxes for the planner: refused, not truncated. */
    CHECK_EQ_INT(rearrange_motion_obstacles(&g_sc, 7, TOTE, obs, 7, &ps, &ds), -1);
    /* A zone has no geometry. */
    g_sc.places[2].is_zone = 1;
    n = rearrange_motion_obstacles(&g_sc, 7, TOTE, obs, WFS_SEG_MAX_OBSTACLES, &ps, &ds);
    CHECK_EQ_INT(n, 1 + 5 + 1);                  /* shelf, tote, can; no bench slab */
}

static void test_a_reachable_step(void) {
    world();
    referee_request_t rq = request(7, TOTE);
    referee_verdict_t v = approved_at(0.42, 0.28, 0.05);
    CHECK_EQ_INT(rearrange_motion_ok(&g_mot, &g_sc, &rq, &v), 1);
    CHECK(g_mot.last_result > 1000);
}

static void test_refusals(void) {
    referee_request_t rq;
    referee_verdict_t v;
    world();
    rq = request(7, TOTE);
    v = approved_at(3.0, 0.0, 0.05);                         /* 3 m from the arm: no IK */
    CHECK_EQ_INT(rearrange_motion_ok(&g_mot, &g_sc, &rq, &v), 0);
    CHECK(g_mot.last_result < 0);
    v = approved_at(0.42, 0.28, 0.05);
    v.err = EACCES;                                          /* not an approved verdict */
    CHECK_EQ_INT(rearrange_motion_ok(&g_mot, &g_sc, &rq, &v), 0);
    v = approved_at(0.42, 0.28, 0.05);
    rq = request(99, TOTE);                                  /* no such object */
    CHECK_EQ_INT(rearrange_motion_ok(&g_mot, &g_sc, &rq, &v), 0);
    rq = request(7, TOTE);
    CHECK_EQ_INT(rearrange_motion_ok(NULL, &g_sc, &rq, &v), 0);
    CHECK_EQ_INT(rearrange_motion_ok(&g_mot, NULL, &rq, &v), 0);
    CHECK_EQ_INT(rearrange_motion_ok(&g_mot, &g_sc, NULL, &v), 0);
    CHECK_EQ_INT(rearrange_motion_ok(&g_mot, &g_sc, &rq, NULL), 0);
    /* The target inside a wall of the tote: the planner refuses (blocked or no path). */
    v = approved_at(0.42 + 0.165, 0.28, 0.05);
    CHECK_EQ_INT(rearrange_motion_ok(&g_mot, &g_sc, &rq, &v), 0);
}

/* The whole thing: the tote is over its load limit for the gear, the weights in it are moved by
 * the planner with the real motion check, and the plan is the weight that frees the most room. */
static void test_plan_with_the_real_motion_check(void) {
    world();
    add_cyl(20, TOTE, "weight-a", 0.03, 0.04, 0.34, 0.28, 0.04, 0.30);
    add_cyl(21, TOTE, "weight-b", 0.025, 0.04, 0.50, 0.28, 0.04, 0.25);
    memset(&g_rq, 0, sizeof g_rq);
    g_rq = request(7, TOTE);
    rearrange_hooks_t h = {NULL, NULL, rearrange_motion_ok, &g_mot};
    int st = rearrange_plan(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_work, &h, &g_plan);
    CHECK_EQ_INT(st, REARRANGE_OK);
    CHECK_EQ_INT(g_plan.n_shifts, 1);
    CHECK_EQ_INT(g_plan.shift[0].object_id, 20);             /* the larger footprint first */
    CHECK(g_mot.last_result > 1000);                         /* a trajectory exists for it */
    CHECK_EQ_INT(g_plan.final.err, 0);
}

static void test_plan_when_the_arm_cannot(void) {
    /* Put the only free place out of reach: the planner finds no way to carry the weight there
     * and the plan fails, though the referee alone would have approved the shift. */
    world();
    add_cyl(20, TOTE, "weight-a", 0.03, 0.04, 0.34, 0.28, 0.04, 0.30);
    add_cyl(21, TOTE, "weight-b", 0.025, 0.04, 0.50, 0.28, 0.04, 0.25);
    g_sc.places[0].pose.p[0] = 3.0;                          /* the shelf, now 3 m away */
    g_sc.places[2].pose.p[0] = 3.0;                          /* and the bench */
    g_rq = request(7, TOTE);
    g_sc.objects[0].pose.p[0] = 3.0;
    rearrange_hooks_t h = {NULL, NULL, rearrange_motion_ok, &g_mot};
    int without = rearrange_plan(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_work, NULL, &g_plan);
    CHECK_EQ_INT(without, REARRANGE_OK);                     /* the referee alone says yes */
    int with = rearrange_plan(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_work, &h, &g_plan);
    CHECK_EQ_INT(with, REARRANGE_NONE);
    CHECK_EQ_INT(g_plan.n_shifts, 0);
}

int main(void) {
    test_obstacle_model();
    test_a_reachable_step();
    test_refusals();
    test_plan_with_the_real_motion_check();
    test_plan_when_the_arm_cannot();
    return UT_DONE();
}
