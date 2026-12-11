// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_referee_payload.c -- check 7 through referee_judge(): the flat limit and the
 * sentence, then what a reachable move needs from the joints (technical-doc 5.9, 5.10).
 *
 * The treated mass is the mass times WFS_MASS_MARGIN_MEASURED (1.2) if weighed, else times
 * WFS_MASS_MARGIN_ESTIMATED (1.5), summed over a container and what it carries. It may not
 * exceed WFS_ARM_PAYLOAD_KG (3.0). The torque test at the object and at the surface it goes to
 * follows; with this arm's torque limits it never allows less than 3.0 kg at a point the arm
 * can reach top-down (test_referee_torque.c shows the bound itself), so what these cases pin is
 * the flat limit, the sentence, and that unreachable points are left to the planner. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "../../qnx/referee/payload.h"
#include "config.h"
#include "ut.h"

#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)

enum { SHELF = 1, TOTE };
enum { GEAR = 10, CRATE = 11, BOLT = 12 };

static wfs_scene_t g_sc;
static placement_grid_t g_grid;
static wfs_rules_t g_rules;
static referee_request_t g_rq;
static referee_verdict_t g_v;
static wfs_place_t *P_tote;
static wfs_object_t *O_gear;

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

/* The gear (6 x 6 x 4 cm) stands at distance gx from the base; the tote's opening centre is
 * at distance tx. Both lie on the +X axis, so the horizontal distance is the coordinate. */
static void world(double gx, double tx, double mass, uint32_t src) {
    memset(&g_sc, 0, sizeof g_sc);
    memset(&g_rules, 0, sizeof g_rules);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.t_frame_ns = NOW_NS - SEC / 10;
    wfs_place_t *s = &g_sc.places[g_sc.n_places++];
    memset(s, 0, sizeof *s);
    s->id = SHELF;
    snprintf(s->name, sizeof s->name, "shelf");
    s->pose = pose_at(gx, 0.0, 0.40);
    s->extent[0] = 0.40;
    s->extent[1] = 0.30;
    P_tote = &g_sc.places[g_sc.n_places++];
    memset(P_tote, 0, sizeof *P_tote);
    P_tote->id = TOTE;
    snprintf(P_tote->name, sizeof P_tote->name, "1042");
    P_tote->pose = pose_at(tx, 0.0, 0.30);
    P_tote->extent[0] = P_tote->opening[0] = 0.30;
    P_tote->extent[1] = P_tote->opening[1] = 0.20;
    P_tote->opening[2] = 0.10;
    P_tote->is_container = 1;
    O_gear = add_box(GEAR, SHELF, "gear", 0.06, 0.06, 0.04, gx, 0.0, 0.42, mass);
    O_gear->mass_src = src;
}

static int go(uint32_t obj, uint32_t dst) {
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = obj;
    g_rq.msg.dst_id = dst;
    g_rq.world.act = 1;
    return referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v);
}

#define TOO_HEAVY(text) do { CHECK_EQ_INT(g_v.err, EFBIG); \
    CHECK_STR_EQ(wfs_errno_name(g_v.err), "EFBIG"); \
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_PAYLOAD); CHECK_STR_EQ(g_v.check, "payload"); \
    CHECK_STR_EQ(g_v.why, (text)); } while (0)

static void test_walkthrough_sentence(void) {
    /* The walkthrough: a motor estimated at 3.1 kg is treated as 3.1 * 1.5 = 4.65, shown 4.7 kg. */
    world(0.40, 0.40, 3.1, MASS_PRIOR);
    snprintf(O_gear->name, sizeof O_gear->name, "motor");
    go(GEAR, TOTE);
    TOO_HEAVY("motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg.\n");
}

static void test_flat_limit(void) {
    /* Weighed: 2.5 kg * 1.2 = 3.0 kg is exactly the limit and goes; 2.6 kg -> 3.12 does not. */
    world(0.40, 0.40, 2.5, MASS_MEASURED);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    world(0.40, 0.40, 2.6, MASS_MEASURED);
    go(GEAR, TOTE);
    TOO_HEAVY("gear is 2.6 kg (measured, treated as 3.1 kg). The arm's limit is 3.0 kg.\n");
    /* Estimated: 2.0 kg * 1.5 = 3.0 goes; 2.2 kg -> 3.3 does not, whoever guessed the mass. */
    world(0.40, 0.40, 2.0, MASS_PRIOR);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    world(0.40, 0.40, 2.2, MASS_PRIOR);
    go(GEAR, TOTE);
    TOO_HEAVY("gear is about 2.2 kg (estimated, treated as 3.3 kg). The arm's limit is 3.0 kg.\n");
    world(0.40, 0.40, 2.2, MASS_VLM);
    go(GEAR, TOTE);
    TOO_HEAVY("gear is about 2.2 kg (estimated, treated as 3.3 kg). The arm's limit is 3.0 kg.\n");
    world(0.40, 0.40, 0.0, MASS_MEASURED);          /* a part with no weight is no issue */
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
}

static void test_a_reachable_two_kilogram_part_goes(void) {
    /* 2.0 kg weighed is 2.4 kg treated, 2.0 kg estimated is 3.0: both fit under 3.0 kg, and
     * both ends of the move are within reach, so the joint test really ran (two points). */
    world(0.40, 0.40, 2.0, MASS_MEASURED);
    payload_result_t r;
    CHECK_EQ_INT(payload_judge(2.4, O_gear->pose.p, P_tote->pose.p, &r), 0);
    CHECK_EQ_INT(r.points, 2);
    CHECK_NEAR(r.limit_kg, 3.0, 0.0);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_NONE);
    world(0.30, 0.20, 2.0, MASS_PRIOR);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
}

static void test_unreachable_points_are_the_planners(void) {
    /* 0.85 m out and 2 m out are beyond the top-down reach: no pose, so no torque test, and
     * check 7 lets it through for the planner (check 14) to refuse. The flat limit still holds. */
    world(0.85, 2.0, 2.0, MASS_MEASURED);
    payload_result_t r;
    CHECK_EQ_INT(payload_judge(2.4, O_gear->pose.p, P_tote->pose.p, &r), 0);
    CHECK_EQ_INT(r.points, 0);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    world(0.85, 2.0, 2.6, MASS_MEASURED);
    CHECK_EQ_INT(go(GEAR, TOTE), EFBIG);
}

static void test_contents_count(void) {
    /* A 1.5 kg crate carrying a 1.0 kg bolt, both weighed: 2.5 kg, treated 3.0: goes. A 1.1 kg
     * bolt makes it 2.6 kg, treated 3.12. An estimated 1.0 kg bolt counts 1.5 on its own:
     * 1.8 + 1.5 = 3.3. The sentence names the crate with the total. */
    world(0.40, 0.40, 0.2, MASS_MEASURED);
    wfs_object_t *c = add_box(CRATE, SHELF, "crate", 0.20, 0.15, 0.07, 0.40, 0.0, 0.435, 1.5);
    c->container = 1;
    wfs_object_t *b = add_box(BOLT, CRATE, "bolt", 0.04, 0.04, 0.03, 0.40, 0.0, 0.415, 1.0);
    CHECK_EQ_INT(go(CRATE, TOTE), 0);
    b->mass_kg = 1.1;
    go(CRATE, TOTE);
    TOO_HEAVY("crate is 2.6 kg (measured, treated as 3.1 kg). The arm's limit is 3.0 kg.\n");
    b->mass_kg = 1.0;
    b->mass_src = MASS_PRIOR;
    go(CRATE, TOTE);
    TOO_HEAVY("crate is 2.5 kg (measured, treated as 3.3 kg). The arm's limit is 3.0 kg.\n");
    b->state = ST_LOST;                             /* a lost object inside no longer counts */
    CHECK_EQ_INT(go(CRATE, TOTE), 0);
}

int main(void) {
    test_walkthrough_sentence();
    test_flat_limit();
    test_a_reachable_two_kilogram_part_goes();
    test_unreachable_points_are_the_planners();
    test_contents_count();
    return UT_DONE();
}
