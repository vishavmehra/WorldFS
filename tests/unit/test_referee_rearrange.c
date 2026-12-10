// SOURCES: qnx/referee/rearrange.c qnx/referee/checks.c qnx/referee/placement.c
// SOURCES: qnx/referee/stability.c qnx/referee/rules.c qnx/referee/rules_match.c
// SOURCES: qnx/referee/why.c qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c qnx/common/math3d.c
// SOURCES: qnx/common/matn.c qnx/tree/rearrange_perm.c qnx/tree/acl.c qnx/tree/perm_logic.c
/* tests/unit/test_referee_rearrange.c -- P1-20, shift blockers then place.
 *
 * Every plan found is checked by replaying it on a copy of the scene with referee_judge() alone:
 * each shift must be approved when its turn comes, the shifted object takes the pose the referee
 * gave it, and the requested move must then be approved with the pose the plan states. So the
 * planner is held to the referee's word, not to its own bookkeeping.
 *
 * The world (metres, base frame), all places mode 0777:
 *   bench  1  (0.40, 0.00, 0.30)  0.50 x 0.40
 *   shelf  2  (0.30, 0.20, 0.40)  0.40 x 0.30     gear 10 on it, 6 x 6 x 4 cm, 0.2 kg
 *   tray   3  (0.55,-0.20, 0.30)  0.30 x 0.10     plates 20 and 21, 12 x 8 x 2 cm, 0.1 kg each,
 *                                                  at x 0.47 and 0.63: nothing else fits
 *   far    4  (0.20,-0.35, 0.30)  0.30 x 0.20
 * Parks for plate 20 (0.47,-0.20), nearest first: bench 0.21 m, far 0.29 m, shelf 0.43 m. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/rearrange.h"
#include "../../qnx/tree/rearrange_perm.h"
#include "config.h"
#include "ut.h"

#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)

enum { BENCH = 1, SHELF, TRAY, FAR };
enum { GEAR = 10, BIG = 11, PLATE_A = 20, PLATE_B = 21 };

static wfs_scene_t g_sc;
static placement_grid_t g_grid;
static wfs_rules_t g_rules;
static referee_request_t g_rq;
static rearrange_work_t g_work;
static rearrange_plan_t g_plan;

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

static wfs_object_t *add_box(uint32_t id, uint32_t parent, const char *name, double w, double d,
                             double h, double x, double y, double z, double mass) {
    wfs_object_t *o = &g_sc.objects[g_sc.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->parent_id = parent;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", name);
    o->shape = SHAPE_BOX;
    o->size[0] = w;
    o->size[1] = d;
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

static wfs_object_t *obj(uint32_t id) {
    for (uint32_t i = 0; i < g_sc.n_objects; i++) {
        if (g_sc.objects[i].id == id) return &g_sc.objects[i];
    }
    return NULL;
}

static void world(void) {
    memset(&g_sc, 0, sizeof g_sc);
    memset(&g_rules, 0, sizeof g_rules);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.t_frame_ns = NOW_NS - SEC / 10;
    add_place(BENCH, "bench", 0.40, 0.00, 0.30, 0.50, 0.40);
    add_place(SHELF, "shelf", 0.30, 0.20, 0.40, 0.40, 0.30);
    add_place(TRAY, "tray", 0.55, -0.20, 0.30, 0.30, 0.10);
    add_place(FAR, "far", 0.20, -0.35, 0.30, 0.30, 0.20);
    add_box(GEAR, SHELF, "gear", 0.06, 0.06, 0.04, 0.30, 0.20, 0.42, 0.2);
    add_box(PLATE_A, TRAY, "plate-a", 0.12, 0.08, 0.02, 0.47, -0.20, 0.31, 0.1);
    add_box(PLATE_B, TRAY, "plate-b", 0.12, 0.08, 0.02, 0.63, -0.20, 0.31, 0.1);
}

static void req(uint32_t o, uint32_t dst) {
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = o;
    g_rq.msg.dst_id = dst;
    g_rq.msg.uid = 1000;
    g_rq.msg.gid = 1000;
    g_rq.world.act = 1;
}

static int plan(uint32_t o, uint32_t dst, const rearrange_hooks_t *h) {
    req(o, dst);
    return rearrange_plan(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_work, h, &g_plan);
}

/* Replays the plan on a copy with referee_judge() only. */
static void replay_ok(const rearrange_plan_t *pl, uint32_t o, uint32_t dst) {
    static wfs_scene_t copy;
    copy = g_sc;
    for (int i = 0; i < pl->n_shifts; i++) {
        referee_request_t r = g_rq;
        referee_verdict_t v;
        r.msg.object_id = pl->shift[i].object_id;
        r.msg.dst_id = pl->shift[i].dst_id;
        CHECK_EQ_INT(referee_judge(&copy, &r, NOW_NS, &g_rules, &g_grid, &v), 0);
        CHECK_NEAR(v.placement.p[0], pl->shift[i].placement.p[0], 1e-12);
        CHECK_NEAR(v.placement.p[1], pl->shift[i].placement.p[1], 1e-12);
        CHECK_NEAR(v.placement.p[2], pl->shift[i].placement.p[2], 1e-12);
        for (uint32_t k = 0; k < copy.n_objects; k++) {
            if (copy.objects[k].id == r.msg.object_id) {
                copy.objects[k].parent_id = r.msg.dst_id;
                copy.objects[k].pose = v.placement;
            }
        }
    }
    referee_request_t r = g_rq;
    referee_verdict_t v;
    r.msg.object_id = o;
    r.msg.dst_id = dst;
    CHECK_EQ_INT(referee_judge(&copy, &r, NOW_NS, &g_rules, &g_grid, &v), 0);
    CHECK_NEAR(v.placement.p[0], pl->final.placement.p[0], 1e-12);
    CHECK_NEAR(v.placement.p[1], pl->final.placement.p[1], 1e-12);
    CHECK_EQ_INT(pl->final.err, 0);
}

static int judge_plain(uint32_t o, uint32_t dst) {
    referee_verdict_t v;
    req(o, dst);
    return referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &v);
}

/* ---- the cases ------------------------------------------------------------------------- */

static void test_not_needed(void) {
    world();
    CHECK_EQ_INT(plan(GEAR, BENCH, NULL), REARRANGE_NOT_NEEDED);
    CHECK_EQ_INT(g_plan.n_shifts, 0);
    CHECK_EQ_INT(g_plan.final.err, 0);
    CHECK_EQ_INT(g_plan.judged, 1);
}

static void test_refused_for_another_reason(void) {
    world();
    CHECK_EQ_INT(plan(GEAR, 999, NULL), REARRANGE_REFUSED);          /* no such place */
    CHECK_EQ_INT(g_plan.final.err, ENOENT);
    CHECK_EQ_INT(g_plan.n_shifts, 0);
    CHECK_EQ_INT(g_plan.judged, 1);
    /* A site rule refuses it: moving blockers cannot change a rule. */
    const char *text = "deny move name=gear\n";
    wfs_rules_error_t e;
    CHECK_EQ_INT(rules_parse(text, strlen(text), &g_rules, &e), 0);
    CHECK_EQ_INT(plan(GEAR, BENCH, NULL), REARRANGE_REFUSED);
    CHECK_EQ_INT(g_plan.final.check_id, WFS_CHECK_RULES);
    CHECK_EQ_INT(g_plan.judged, 1);
}

static void test_one_shift(void) {
    world();
    CHECK(judge_plain(GEAR, TRAY) != 0);                            /* crowded: ENOSPC, capacity */
    CHECK_EQ_INT(g_plan.n_shifts, 0);
    CHECK_EQ_INT(plan(GEAR, TRAY, NULL), REARRANGE_OK);
    CHECK_EQ_INT(g_plan.n_shifts, 1);
    CHECK_EQ_INT(g_plan.shift[0].object_id, PLATE_A);               /* equal areas: lowest id */
    CHECK_EQ_INT(g_plan.shift[0].dst_id, BENCH);                    /* the nearest place */
    CHECK_EQ_INT(g_plan.final.err, 0);
    /* The bench pose is on the bench, 5 cm of margin in at least. */
    CHECK(g_plan.shift[0].placement.p[0] > 0.15 && g_plan.shift[0].placement.p[0] < 0.65);
    CHECK(g_plan.shift[0].placement.p[1] > -0.20 && g_plan.shift[0].placement.p[1] < 0.20);
    replay_ok(&g_plan, GEAR, TRAY);
    /* The caller's scene is untouched. */
    CHECK_EQ_INT(obj(PLATE_A)->parent_id, TRAY);
    CHECK_NEAR(obj(PLATE_A)->pose.p[0], 0.47, 0.0);
}

static void test_two_shifts(void) {
    world();
    add_box(BIG, SHELF, "bigbox", 0.20, 0.06, 0.04, 0.30, 0.20, 0.42, 0.3);
    obj(GEAR)->parent_id = FAR;                                      /* keep the shelf clear */
    obj(GEAR)->pose = pose_at(0.20, -0.35, 0.32);
    CHECK_EQ_INT(plan(BIG, TRAY, NULL), REARRANGE_OK);
    CHECK_EQ_INT(g_plan.n_shifts, 2);
    CHECK_EQ_INT(g_plan.shift[0].object_id, PLATE_A);
    CHECK_EQ_INT(g_plan.shift[1].object_id, PLATE_B);
    replay_ok(&g_plan, BIG, TRAY);
    CHECK(g_plan.judged <= WFS_REARRANGE_JUDGES_MAX);
}

static void test_the_same_plan_every_time(void) {
    world();
    rearrange_plan_t a, b;
    CHECK_EQ_INT(plan(GEAR, TRAY, NULL), REARRANGE_OK);
    a = g_plan;
    CHECK_EQ_INT(plan(GEAR, TRAY, NULL), REARRANGE_OK);
    b = g_plan;
    CHECK_EQ_INT(a.n_shifts, b.n_shifts);
    CHECK_EQ_INT(a.judged, b.judged);
    CHECK(memcmp(&a.shift[0], &b.shift[0], sizeof a.shift[0]) == 0);
    CHECK(memcmp(&a.final.placement, &b.final.placement, sizeof a.final.placement) == 0);
}

static int deny_a(void *ctx, const wfs_object_t *b, uint32_t park) {
    (void)park;
    ++*(int *)ctx;
    return b->id != PLATE_A;
}

static int refuse_bench(void *ctx, const wfs_scene_t *sc, const referee_request_t *step,
                        const referee_verdict_t *v) {
    (void)sc;
    (void)v;
    ++*(int *)ctx;
    return step->msg.dst_id != BENCH;
}

static void test_hooks(void) {
    int calls = 0;
    rearrange_hooks_t h;
    world();
    /* The caller may not move plate A: plate B goes instead, to the bench. */
    memset(&h, 0, sizeof h);
    h.may_move = deny_a;
    h.may_ctx = &calls;
    CHECK_EQ_INT(plan(GEAR, TRAY, &h), REARRANGE_OK);
    CHECK_EQ_INT(g_plan.n_shifts, 1);
    CHECK_EQ_INT(g_plan.shift[0].object_id, PLATE_B);
    CHECK(calls >= 2);
    replay_ok(&g_plan, GEAR, TRAY);
    /* The arm cannot reach the bench: the same plate goes to the next place, far. */
    calls = 0;
    memset(&h, 0, sizeof h);
    h.motion_ok = refuse_bench;
    h.motion_ctx = &calls;
    CHECK_EQ_INT(plan(GEAR, TRAY, &h), REARRANGE_OK);
    CHECK_EQ_INT(g_plan.shift[0].object_id, PLATE_A);
    CHECK_EQ_INT(g_plan.shift[0].dst_id, FAR);
    CHECK_EQ_INT(calls, 2);                                          /* bench refused, far taken */
    replay_ok(&g_plan, GEAR, TRAY);
}

static void test_nothing_to_shift(void) {
    world();
    /* Both plates are being moved by somebody else, or held: they are not shifted. */
    obj(PLATE_A)->locked_by_pid = 77;
    obj(PLATE_B)->state = ST_HELD;
    CHECK_EQ_INT(plan(GEAR, TRAY, NULL), REARRANGE_NONE);
    CHECK_EQ_INT(g_plan.n_shifts, 0);
    CHECK_EQ_INT(g_plan.final.err, ENOSPC);
    /* A plate with something on it is not shifted: it would leave the thing behind. */
    world();
    add_box(30, PLATE_B, "washer", 0.02, 0.02, 0.01, 0.63, -0.20, 0.33, 0.01);
    add_box(31, PLATE_A, "nut", 0.02, 0.02, 0.01, 0.47, -0.20, 0.33, 0.01);
    CHECK_EQ_INT(plan(GEAR, TRAY, NULL), REARRANGE_NONE);
    /* No other place at all. */
    world();
    g_sc.n_places = 3;                                               /* bench, shelf, tray */
    g_sc.places[0] = g_sc.places[2];                                 /* tray first; two of them */
    g_sc.n_places = 1;
    CHECK_EQ_INT(plan(GEAR, TRAY, NULL), REARRANGE_NONE);
    CHECK_EQ_INT(g_plan.judged, 1);                                  /* nothing to try */
}

static void test_the_search_is_bounded(void) {
    /* A tote that cannot take the gear however empty it is (limit 0.1 kg, gear 0.2 kg), with six
     * parts in it and four free places: every shift is approved, the request never is, and an
     * unbounded search would run well over 500 judge calls. */
    world();
    wfs_place_t *t = add_place(5, "tote", 0.60, 0.25, 0.30, 0.40, 0.30);
    t->load_limit_kg = 0.1;
    for (uint32_t i = 0; i < 6; i++) {
        char nm[16];
        snprintf(nm, sizeof nm, "part-%u", (unsigned)i);
        add_box(40 + i, 5, nm, 0.03, 0.03, 0.02, 0.50 + 0.05 * i, 0.25, 0.31, 0.001);
    }
    wfs_scene_t before = g_sc;
    CHECK(judge_plain(GEAR, 5) != 0);
    CHECK_EQ_INT(g_plan.n_shifts, 0);
    CHECK_EQ_INT(plan(GEAR, 5, NULL), REARRANGE_NONE);
    CHECK(g_plan.judged > 100);                                      /* it did search */
    CHECK(g_plan.judged <= WFS_REARRANGE_JUDGES_MAX + 2);            /* and stopped */
    CHECK_EQ_INT(g_plan.n_shifts, 0);
    CHECK_EQ_INT(g_plan.final.err, ENOSPC);
    CHECK_EQ_INT(g_plan.final.check_id, WFS_CHECK_LOAD);
    CHECK(memcmp(&before, &g_sc, sizeof g_sc) == 0);                 /* nothing touched */
}

static void test_load_limit_is_cured_by_a_shift(void) {
    world();
    wfs_place_t *t = add_place(5, "tote", 0.60, 0.25, 0.30, 0.40, 0.30);
    t->load_limit_kg = 0.8;
    wfs_object_t *p = add_box(50, 5, "bar", 0.10, 0.05, 0.03, 0.55, 0.25, 0.32, 0.6);
    (void)p;
    add_box(51, 5, "tin", 0.05, 0.05, 0.03, 0.70, 0.25, 0.32, 0.5);  /* 1.1 kg in a 0.8 kg tote */
    /* The gear (0.2 kg treated x1.2) goes in a tote that holds 1.1 kg of 0.8: the sum already
     * exceeds the limit. Moving the heaviest blocker... the planner moves the largest footprint
     * first (the bar); with the bar out, tin + gear = 0.7 kg fits. */
    CHECK(judge_plain(GEAR, 5) != 0);
    CHECK_EQ_INT(plan(GEAR, 5, NULL), REARRANGE_OK);
    CHECK_EQ_INT(g_plan.n_shifts, 1);
    CHECK_EQ_INT(g_plan.shift[0].object_id, 50);
    replay_ok(&g_plan, GEAR, 5);
}

static void test_args(void) {
    world();
    req(GEAR, TRAY);
    CHECK_EQ_INT(rearrange_plan(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_work, NULL, NULL),
                 REARRANGE_ARGS);
    CHECK_EQ_INT(rearrange_plan(NULL, &g_rq, NOW_NS, &g_rules, &g_grid, &g_work, NULL, &g_plan),
                 REARRANGE_ARGS);
    CHECK_EQ_INT(rearrange_plan(&g_sc, NULL, NOW_NS, &g_rules, &g_grid, &g_work, NULL, &g_plan),
                 REARRANGE_ARGS);
    CHECK_EQ_INT(rearrange_plan(&g_sc, &g_rq, NOW_NS, &g_rules, NULL, &g_work, NULL, &g_plan),
                 REARRANGE_ARGS);
    CHECK_EQ_INT(rearrange_plan(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, NULL, NULL, &g_plan),
                 REARRANGE_ARGS);
}

/* ---- the permission hook ----------------------------------------------------------------- */

static void test_permission_hook(void) {
    world();
    acl_table_t acl;
    acl_table_init(&acl);
    rearrange_perm_t pc;
    memset(&pc, 0, sizeof pc);
    pc.scene = &g_sc;
    pc.cred.uid = 1000;
    pc.cred.gid = 1000;
    pc.operator_gid = WFS_GID_OPERATOR;
    obj(PLATE_A)->uid = 1000;                                        /* mode 0644: owner writes */
    obj(PLATE_B)->uid = 2000;                                        /* 1000 is "other": r only */
    CHECK_EQ_INT(rearrange_perm_may_move(&pc, obj(PLATE_A), BENCH), 1);
    CHECK_EQ_INT(rearrange_perm_may_move(&pc, obj(PLATE_B), BENCH), 0);
    CHECK_EQ_INT(rearrange_perm_may_move(&pc, obj(PLATE_A), 999), 0);       /* unknown place */
    CHECK_EQ_INT(rearrange_perm_may_move(&pc, NULL, BENCH), 0);
    CHECK_EQ_INT(rearrange_perm_may_move(NULL, obj(PLATE_A), BENCH), 0);
    g_sc.places[0].mode = 0755;                                      /* bench: owner root only */
    CHECK_EQ_INT(rearrange_perm_may_move(&pc, obj(PLATE_A), BENCH), 0);
    CHECK_EQ_INT(rearrange_perm_may_move(&pc, obj(PLATE_A), FAR), 1);
    /* An ACL grant on the bench opens it for this user, and one on plate B lets it go. */
    pc.acl = &acl;
    CHECK_EQ_INT(acl_grant(&acl, BENCH, ACL_USER, 1000, PERM_W), 0);
    CHECK_EQ_INT(rearrange_perm_may_move(&pc, obj(PLATE_A), BENCH), 1);
    CHECK_EQ_INT(acl_grant(&acl, PLATE_B, ACL_USER, 1000, PERM_W), 0);
    CHECK_EQ_INT(rearrange_perm_may_move(&pc, obj(PLATE_B), BENCH), 1);

    /* In the planner: only A may go, so the gear is placed by shifting A, and the big box,
     * which needs both plates out, cannot be placed. */
    g_sc.places[0].mode = 0777;
    acl_table_init(&acl);
    rearrange_hooks_t h = {rearrange_perm_may_move, &pc, NULL, NULL};
    CHECK_EQ_INT(plan(GEAR, TRAY, &h), REARRANGE_OK);
    CHECK_EQ_INT(g_plan.shift[0].object_id, PLATE_A);
    add_box(BIG, SHELF, "bigbox", 0.20, 0.06, 0.04, 0.30, 0.20, 0.42, 0.3);
    obj(GEAR)->parent_id = FAR;
    obj(GEAR)->pose = pose_at(0.20, -0.35, 0.32);
    CHECK_EQ_INT(plan(BIG, TRAY, &h), REARRANGE_NONE);
    CHECK_EQ_INT(acl_grant(&acl, PLATE_B, ACL_USER, 1000, PERM_W), 0);
    pc.acl = &acl;
    CHECK_EQ_INT(plan(BIG, TRAY, &h), REARRANGE_OK);
    CHECK_EQ_INT(g_plan.n_shifts, 2);
    /* The sticky rule: a sticky place keeps another user's object in it, ACL or not. */
    g_sc.places[2].mode = 0777 | PERM_STICKY;
    CHECK_EQ_INT(rearrange_perm_may_move(&pc, obj(PLATE_B), BENCH), 0);
    CHECK_EQ_INT(rearrange_perm_may_move(&pc, obj(PLATE_A), BENCH), 1);      /* its owner may */
}

int main(void) {
    test_not_needed();
    test_refused_for_another_reason();
    test_one_shift();
    test_two_shifts();
    test_the_same_plan_every_time();
    test_hooks();
    test_nothing_to_shift();
    test_the_search_is_bounded();
    test_load_limit_is_cured_by_a_shift();
    test_args();
    test_permission_hook();
    return UT_DONE();
}
