// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c qnx/referee/quota.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_referee_quota_check.c -- check 16, the quota, through referee_judge().
 *
 * It is the last check in the chain, so a move the physics refuses says so first. It only looks
 * at the ledger: charging is the referee process's job after a real move is approved (the quota
 * ledger itself is test_referee_quota.c). The mass it counts is the raw mass of the object and
 * what is in it. The errno is wfs_check_errno(WFS_CHECK_QUOTA), whatever WFS_ERR_QUOTA is: the
 * tests name it, they never compare the number, so switching the define keeps them green. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "../../qnx/referee/quota.h"
#include "ut.h"

#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)
#define VISH   1000u

enum { SHELF = 1, TOTE };
enum { GEAR = 10, CRATE = 11, BOLT = 12 };

static wfs_scene_t g_sc;
static placement_grid_t g_grid;
static wfs_rules_t g_rules;
static referee_request_t g_rq;
static referee_verdict_t g_v;
static quota_ledger_t g_ledger;

static wfs_pose_t pose_at(double x, double y, double z) {
    wfs_pose_t p;
    memset(&p, 0, sizeof p);
    p.p[0] = x;
    p.p[1] = y;
    p.p[2] = z;
    p.q[0] = 1.0;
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
    return o;
}

/* A gear on the shelf and an open tote, both within reach. */
static void world(double mass) {
    memset(&g_sc, 0, sizeof g_sc);
    memset(&g_rules, 0, sizeof g_rules);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.t_frame_ns = NOW_NS - SEC / 10;
    wfs_place_t *s = &g_sc.places[g_sc.n_places++];
    memset(s, 0, sizeof *s);
    s->id = SHELF;
    snprintf(s->name, sizeof s->name, "shelf");
    s->pose = pose_at(0.40, 0.0, 0.40);
    s->extent[0] = 0.40;
    s->extent[1] = 0.30;
    wfs_place_t *t = &g_sc.places[g_sc.n_places++];
    memset(t, 0, sizeof *t);
    t->id = TOTE;
    snprintf(t->name, sizeof t->name, "1042");
    t->pose = pose_at(0.40, 0.0, 0.30);
    t->extent[0] = t->opening[0] = 0.30;
    t->extent[1] = t->opening[1] = 0.20;
    t->opening[2] = 0.10;
    t->is_container = 1;
    add_box(GEAR, SHELF, "gear", 0.06, 0.06, 0.04, 0.40, 0.0, 0.42, mass);
    quota_init(&g_ledger, 0.0);
}

static int go_with(int look) {
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = GEAR;
    g_rq.msg.dst_id = TOTE;
    g_rq.msg.uid = VISH;
    g_rq.world.act = 1;
    if (look) {
        g_rq.quota = &g_ledger;
        g_rq.quota_look = quota_check;
    }
    return referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v);
}

static void test_the_check_is_number_16_and_last(void) {
    CHECK_EQ_INT(WFS_CHECK_QUOTA, 16);
    CHECK_EQ_INT(WFS_CHECK_COUNT, 17);
    CHECK_STR_EQ(wfs_check_name(WFS_CHECK_QUOTA), "quota");
    CHECK_STR_EQ(wfs_check_name(WFS_CHECK_QUOTA), WFS_QUOTA_CHECK_NAME);
    CHECK_EQ_INT(wfs_check_errno(WFS_CHECK_QUOTA), WFS_ERR_QUOTA);
}

static void test_no_ledger_means_no_quota(void) {
    world(1.0);
    CHECK_EQ_INT(go_with(0), 0);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_NONE);
    CHECK_NEAR(g_v.carried_kg, 1.0, 1e-9);        /* the mass is reported either way */
    /* A ledger with no look function, or the look function with no ledger, is no quota too. */
    CHECK_EQ_INT(quota_set_limit(&g_ledger, VISH, 0.5), 0);
    go_with(1);
    CHECK_EQ_INT(g_v.err, WFS_ERR_QUOTA);
    g_rq.quota_look = NULL;
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v), 0);
    g_rq.quota_look = quota_check;
    g_rq.quota = NULL;
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v), 0);
}

static void test_under_the_limit_goes_and_nothing_is_charged(void) {
    world(1.0);
    CHECK_EQ_INT(quota_set_limit(&g_ledger, VISH, 2.5), 0);
    CHECK_EQ_INT(quota_charge(&g_ledger, VISH, 1.0, 90, NULL), 0);
    CHECK_EQ_INT(go_with(1), 0);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_NONE);
    CHECK_NEAR(g_v.carried_kg, 1.0, 1e-9);
    CHECK_NEAR(quota_used(&g_ledger, VISH, 100), 1.0, 1e-9);    /* looked, did not charge */
    CHECK_EQ_INT(go_with(1), 0);
    CHECK_NEAR(quota_used(&g_ledger, VISH, 100), 1.0, 1e-9);
}

static void test_over_the_limit_is_refused_with_the_sentence(void) {
    world(1.0);
    CHECK_EQ_INT(quota_set_limit(&g_ledger, VISH, 2.5), 0);
    CHECK_EQ_INT(quota_charge(&g_ledger, VISH, 2.0, 90, NULL), 0);
    CHECK_EQ_INT(go_with(1), WFS_ERR_QUOTA);
    CHECK_EQ_INT(g_v.err, wfs_check_errno(WFS_CHECK_QUOTA));
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_QUOTA);
    CHECK_STR_EQ(g_v.check, "quota");
    CHECK_STR_EQ(g_v.why, "uid 1000 has moved 2.0 kg in the last hour. The limit is 2.5 kg an hour "
                          "and gear adds 1.0 kg.\n");
    /* The same move for a user with no limit is fine, and the ledger did not change. */
    g_rq.msg.uid = 2000;
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v), 0);
    CHECK_NEAR(quota_used(&g_ledger, VISH, 100), 2.0, 1e-9);
}

static void test_the_physics_speak_first(void) {
    /* 2.6 kg weighed is over the arm's limit: payload (check 7) refuses before the quota is read,
     * even though the quota would refuse too. */
    world(2.6);
    CHECK_EQ_INT(quota_set_limit(&g_ledger, VISH, 0.5), 0);
    CHECK_EQ_INT(go_with(1), EFBIG);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_PAYLOAD);
}

static void test_a_container_counts_what_it_carries(void) {
    world(0.2);
    memset(&g_sc.objects[0], 0, sizeof g_sc.objects[0]);
    g_sc.n_objects = 0;
    wfs_object_t *c = add_box(CRATE, SHELF, "crate", 0.20, 0.15, 0.07, 0.40, 0.0, 0.435, 1.0);
    c->container = 1;
    add_box(BOLT, CRATE, "bolt", 0.04, 0.04, 0.03, 0.40, 0.0, 0.415, 0.5);
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = CRATE;
    g_rq.msg.dst_id = TOTE;
    g_rq.msg.uid = VISH;
    g_rq.world.act = 1;
    g_rq.quota = &g_ledger;
    g_rq.quota_look = quota_check;
    CHECK_EQ_INT(quota_set_limit(&g_ledger, VISH, 1.4), 0);
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v), WFS_ERR_QUOTA);
    CHECK_NEAR(g_v.carried_kg, 1.5, 1e-9);        /* the crate and the bolt */
    CHECK_EQ_INT(quota_set_limit(&g_ledger, VISH, 1.5), 0);    /* exactly the limit goes */
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v), 0);
}

static int look_bad_mass(const quota_ledger_t *l, uint32_t uid, double kg, uint64_t now_s,
                         quota_verdict_t *v) {
    (void)l; (void)uid; (void)kg; (void)now_s; (void)v;
    return EINVAL;
}

static void test_a_look_that_cannot_judge_fails_closed(void) {
    world(1.0);
    go_with(1);
    g_rq.quota_look = look_bad_mass;
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v),
                 wfs_check_errno(WFS_CHECK_QUOTA));
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_QUOTA);
    CHECK_STR_EQ(g_v.why, "The quota check cannot read the mass of gear.\n");
}

int main(void) {
    test_the_check_is_number_16_and_last();
    test_no_ledger_means_no_quota();
    test_under_the_limit_goes_and_nothing_is_charged();
    test_over_the_limit_is_refused_with_the_sentence();
    test_the_physics_speak_first();
    test_a_container_counts_what_it_carries();
    test_a_look_that_cannot_judge_fails_closed();
    return UT_DONE();
}
