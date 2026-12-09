// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c
// SOURCES: qnx/referee/payload.c qnx/referee/upright.c qnx/referee/inputs.c qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_referee_upright.c -- `keep <subject> upright` (design-doc 11.3). It used to set
 * a flag that nothing read. Now the rules check refuses to move a matching object that is tilted
 * more than WFS_LOADED_TILT_MAX_RAD (EACCES, the rule's line, the catalogued rule sentence), and
 * every approved placement rests upright. Whether the carry stays level is the planner's and is
 * not tested here. An attitude that cannot be read (zero, NaN) is not shown to be upright. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "../../qnx/referee/upright.h"
#include "config.h"
#include "ut.h"

#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)

enum { SHELF = 1, TOTE };
enum { VIAL = 10 };

static wfs_scene_t g_sc;
static placement_grid_t g_grid;
static wfs_rules_t g_rules;
static referee_request_t g_rq;
static referee_verdict_t g_v;

static wfs_pose_t pose_at(double x, double y, double z) {
    wfs_pose_t p;
    memset(&p, 0, sizeof p);
    p.p[0] = x;
    p.p[1] = y;
    p.p[2] = z;
    p.q[0] = 1.0;
    return p;
}

/* A shelf, a tote and a 4 cm square, 8 cm tall vial of class cls on the shelf. */
static wfs_object_t *world(const char *cls, double conf) {
    memset(&g_sc, 0, sizeof g_sc);
    memset(&g_rules, 0, sizeof g_rules);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.t_frame_ns = NOW_NS - SEC / 10;
    wfs_place_t *s = &g_sc.places[g_sc.n_places++];
    s->id = SHELF;
    snprintf(s->name, sizeof s->name, "shelf");
    s->pose = pose_at(0.40, 0.0, 0.40);
    s->extent[0] = 0.40;
    s->extent[1] = 0.30;
    wfs_place_t *t = &g_sc.places[g_sc.n_places++];
    t->id = TOTE;
    snprintf(t->name, sizeof t->name, "1042");
    t->pose = pose_at(0.40, 0.30, 0.30);
    t->extent[0] = t->opening[0] = 0.30;
    t->extent[1] = t->opening[1] = 0.20;
    t->opening[2] = 0.10;
    t->is_container = 1;
    wfs_object_t *o = &g_sc.objects[g_sc.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = VIAL;
    o->parent_id = SHELF;
    snprintf(o->name, sizeof o->name, "vial");
    snprintf(o->cls, sizeof o->cls, "%s", cls);
    o->shape = SHAPE_BOX;
    o->size[0] = o->size[1] = 0.04;
    o->size[2] = 0.08;
    o->pose = pose_at(0.40, 0.0, 0.44);
    o->pos_var = 1e-6;
    o->mass_kg = 0.05;
    o->mass_src = MASS_MEASURED;
    o->confidence = (float)conf;
    o->state = ST_RESTING;
    o->t_first_ns = o->t_seen_ns = NOW_NS - SEC / 5;
    return o;
}

static void rules(const char *text) {
    wfs_rules_error_t e;
    CHECK_EQ_INT(rules_parse(text, strlen(text), &g_rules, &e), 0);
}

static int go(void) {
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = VIAL;
    g_rq.msg.dst_id = TOTE;
    g_rq.world.act = 1;
    return referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v);
}

/* Tilted by angle a about x (the up axis leans by a). */
static void tilt(wfs_object_t *o, double a) {
    o->pose.q[0] = cos(0.5 * a);
    o->pose.q[1] = sin(0.5 * a);
    o->pose.q[2] = o->pose.q[3] = 0.0;
}

static void refused(int line, const char *text) {
    char why[160];
    snprintf(why, sizeof why, "Rule %d in /world/.wfs/rules: %s.\n", line, text);
    CHECK_EQ_INT(g_v.err, EACCES);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_RULES);
    CHECK_STR_EQ(g_v.check, "rules");
    CHECK_EQ_INT(g_v.rule_line, line);
    CHECK_STR_EQ(g_v.why, why);
}

/* ---- the check ------------------------------------------------------------------------ */

static void test_a_tilted_object_is_not_moved(void) {
    wfs_object_t *o = world("vial", 0.9);
    rules("# vials\nkeep class=vial upright\n");
    CHECK_EQ_INT(go(), 0);                                    /* upright: goes */
    tilt(o, 0.05);
    CHECK_EQ_INT(go(), 0);                                    /* a little off: goes */
    tilt(o, 0.08);
    CHECK_EQ_INT(go(), 0);                                    /* just inside 0.087 */
    tilt(o, 0.09);
    go();
    refused(2, "keep class=vial upright");                    /* just outside */
    tilt(o, 0.5);
    go();
    refused(2, "keep class=vial upright");
    tilt(o, 3.14159);
    go();
    refused(2, "keep class=vial upright");                    /* upside down is not upright */
    o->pose.q[0] = 0.0;                                       /* leaning about y */
    o->pose.q[1] = 0.0;
    o->pose.q[2] = sin(0.25);
    o->pose.q[3] = 0.0;
    o->pose.q[0] = cos(0.25);
    go();
    refused(2, "keep class=vial upright");
}

static void test_what_the_rule_does_not_name_is_not_held(void) {
    wfs_object_t *o = world("gear", 0.9);
    rules("keep class=vial upright\n");
    tilt(o, 0.5);
    CHECK_EQ_INT(go(), 0);                                    /* a gear is not a vial */
    world("vial", 0.9);
    g_sc.objects[0].pose.q[1] = 0.0;
    tilt(&g_sc.objects[0], 0.5);
    CHECK_EQ_INT(go(), 0);                                    /* and with no rule at all: */
    memset(&g_rules, 0, sizeof g_rules);
    CHECK_EQ_INT(go(), 0);
}

static void test_any_and_unsure_labels(void) {
    wfs_object_t *o = world("gear", 0.9);
    rules("keep any upright\n");
    tilt(o, 0.5);
    go();
    refused(1, "keep any upright");
    /* A label below WFS_LABEL_CONF_MIN could be anything, so `class=vial` fires (SEC-01). */
    o = world("gear", 0.1);
    rules("keep class=vial upright\n");
    tilt(o, 0.5);
    go();
    refused(1, "keep class=vial upright");
    tilt(o, 0.0);
    CHECK_EQ_INT(go(), 0);                                    /* and an upright one goes */
}

static void test_an_attitude_that_cannot_be_read_is_not_upright(void) {
    wfs_object_t *o = world("vial", 0.9);
    rules("keep class=vial upright\n");
    memset(o->pose.q, 0, sizeof o->pose.q);                   /* zero: not a rotation */
    go();
    refused(1, "keep class=vial upright");
    o->pose.q[0] = 2.0;                                       /* not unit, still upright */
    CHECK_EQ_INT(go(), 0);
    /* NaN or infinity is stopped before any rule is read, as an unsettled position
     * (inputs.h, test_nan_closed.c); upright_ok refuses them too, tested below. */
    o->pose.q[0] = NAN;
    CHECK_EQ_INT(go(), ESTALE);
    o->pose.q[0] = 1.0;
    o->pose.q[1] = INFINITY;
    CHECK_EQ_INT(go(), ESTALE);
    o->pose.q[1] = 0.0;
    memset(&g_rules, 0, sizeof g_rules);                      /* no rule: not asked */
    memset(o->pose.q, 0, sizeof o->pose.q);
    (void)go();                                               /* (judged by the other checks) */
}

/* The first line decides, and a deny comes first. */
static void test_which_rule_answers(void) {
    wfs_object_t *o = world("vial", 0.9);
    rules("keep any upright\nkeep class=vial upright\n");
    tilt(o, 0.5);
    go();
    refused(1, "keep any upright");                           /* the first keep that matched */
    rules("keep class=gear upright\nkeep class=vial upright\n");
    go();
    refused(2, "keep class=vial upright");
    rules("keep class=vial upright\ndeny move class=vial\n");
    go();
    refused(2, "deny move class=vial");                       /* a deny is said first */
}

/* An approved move rests the object upright, whatever it stood like. */
static void test_the_placement_is_upright(void) {
    wfs_object_t *o = world("vial", 0.9);
    rules("keep class=vial upright\n");
    tilt(o, 0.05);
    CHECK_EQ_INT(go(), 0);
    CHECK_NEAR(g_v.placement.q[1], 0.0, 1e-12);
    CHECK_NEAR(g_v.placement.q[2], 0.0, 1e-12);
    CHECK(upright_ok(g_v.placement.q, 1e-6));
}

/* ---- upright_ok itself ---------------------------------------------------------------- */

static void test_upright_ok(void) {
    const double lim = WFS_LOADED_TILT_MAX_RAD;
    double q[4] = {1, 0, 0, 0};
    CHECK(upright_ok(q, lim));
    double yaw[4] = {cos(1.0), 0, 0, sin(1.0)};               /* turned about z only */
    CHECK(upright_ok(yaw, 1e-9));
    double in[4] = {cos(0.5 * (lim - 1e-6)), sin(0.5 * (lim - 1e-6)), 0, 0};
    double out[4] = {cos(0.5 * (lim + 1e-6)), sin(0.5 * (lim + 1e-6)), 0, 0};
    CHECK(upright_ok(in, lim));
    CHECK(!upright_ok(out, lim));
    double flip[4] = {0, 1, 0, 0};
    CHECK(!upright_ok(flip, lim));
    CHECK(!upright_ok(flip, 3.0));
    double big[4] = {1e200, 1e200, 0, 0};                     /* the square overflows */
    CHECK(!upright_ok(big, lim));
    double tiny[4] = {1e-8, 0, 0, 0};                         /* too small to read */
    CHECK(!upright_ok(tiny, lim));
    CHECK(!upright_ok(q, NAN));
    double nan_q[4] = {NAN, 0, 0, 0}, inf_q[4] = {1, INFINITY, 0, 0};
    CHECK(!upright_ok(nan_q, lim));
    CHECK(!upright_ok(inf_q, lim));
}

int main(void) {
    test_a_tilted_object_is_not_moved();
    test_what_the_rule_does_not_name_is_not_held();
    test_any_and_unsure_labels();
    test_an_attitude_that_cannot_be_read_is_not_upright();
    test_which_rule_answers();
    test_the_placement_is_upright();
    test_upright_ok();
    return UT_DONE();
}
