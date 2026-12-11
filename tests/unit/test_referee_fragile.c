// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_referee_fragile.c -- D-119, D-122 (OP-12), FS-110, FS-126: a fragile object
 * heavier than WFS_FRAGILE_MASS_MAX_KG is refused EFBIG, with the sentence of content.md 4.2
 * "Fragile, over the fragile mass cap". The gentle grip holds fragile parts only up to the cap.
 * The check sits right after the payload limit and before the graspable check (FS-110): payload,
 * fragile mass, graspable, clear to lift. The raw mass is compared, not the margin-treated one. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "config.h"
#include "ut.h"

#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)

enum { SHELF = 1, TOTE };
enum { VIAL = 10, TOP = 11 };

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

static wfs_object_t *add_box(uint32_t id, uint32_t parent, const char *name, double w, double h,
                             double x, double z, double mass, uint32_t src, int fragile) {
    wfs_object_t *o = &g_sc.objects[g_sc.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->parent_id = parent;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", name);
    o->shape = SHAPE_BOX;
    o->size[0] = o->size[1] = w;
    o->size[2] = h;
    o->pose = pose_at(x, 0.0, z);
    o->pos_var = 1e-6;
    o->mass_kg = mass;
    o->mass_src = src;
    o->fragile = (uint8_t)fragile;
    o->confidence = 0.9f;
    o->state = ST_RESTING;
    o->t_first_ns = o->t_seen_ns = NOW_NS - SEC / 5;
    return o;
}

/* A shelf, a tote, and a vial (4 cm square, 8 cm tall) of the given mass on the shelf. */
static wfs_object_t *world(double mass, uint32_t src, int fragile, double width) {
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
    return add_box(VIAL, SHELF, "vial", width, 0.08, 0.40, 0.44, mass, src, fragile);
}

static int go(void) {
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = VIAL;
    g_rq.msg.dst_id = TOTE;
    g_rq.world.act = 1;
    return referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v);
}

#define FRAGILE_HEAVY(grams) do { CHECK_EQ_INT(g_v.err, EFBIG); \
    CHECK_STR_EQ(wfs_errno_name(g_v.err), "EFBIG"); \
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_PAYLOAD); CHECK_STR_EQ(g_v.check, "payload"); \
    CHECK_STR_EQ(g_v.why, "vial is fragile and weighs about " grams " g; the gentle grip carries " \
                          "fragile parts only up to 500 g.\n"); } while (0)

/* The three cases of the ruling. */
static void test_the_three_cases(void) {
    CHECK_NEAR(WFS_FRAGILE_MASS_MAX_KG, 0.5, 1e-12);          /* the tests below name 500 g */
    world(0.49, MASS_MEASURED, 1, 0.04);
    CHECK_EQ_INT(go(), 0);                                    /* fragile, under the cap: goes */
    CHECK(g_v.speed_frac <= WFS_FRAGILE_SPEED_FRAC + 1e-12);
    world(0.51, MASS_MEASURED, 1, 0.04);
    go();
    FRAGILE_HEAVY("510");                                     /* fragile, over it: EFBIG */
    world(0.51, MASS_MEASURED, 0, 0.04);
    CHECK_EQ_INT(go(), 0);                                    /* not fragile: the cap is not its */
}

static void test_the_edge_and_the_margin(void) {
    world(WFS_FRAGILE_MASS_MAX_KG, MASS_MEASURED, 1, 0.04);
    CHECK_EQ_INT(go(), 0);                                    /* exactly the cap goes */
    /* The raw mass is compared. A guessed 0.49 kg is treated as 0.735 kg by the payload check
     * (margin 1.5), and still goes: the cap already holds its margin (config-thresholds). */
    world(0.49, MASS_PRIOR, 1, 0.04);
    CHECK_EQ_INT(go(), 0);
    world(0.51, MASS_PRIOR, 1, 0.04);
    go();
    FRAGILE_HEAVY("510");                                     /* a guess is refused the same */
    world(0.05, MASS_MEASURED, 1, 0.04);
    CHECK_EQ_INT(go(), 0);                                    /* the 18 g vial of the walkthrough */
}

/* NaN and infinity are stopped before the payload check now: the referee reads its inputs first
 * and refuses a mass it cannot read as an unsettled position (ESTALE, check 4; inputs.h,
 * test_nan_closed.c). Until then they reached this check and were refused here (EFBIG): the
 * refusal stays, the check that makes it is earlier. */
static void test_a_mass_that_is_not_a_number_is_refused(void) {
    world(NAN, MASS_MEASURED, 1, 0.04);
    CHECK_EQ_INT(go(), ESTALE);
    CHECK_STR_EQ(g_v.check, "freshness");
    world(INFINITY, MASS_MEASURED, 1, 0.04);
    CHECK_EQ_INT(go(), ESTALE);
    world(-0.5, MASS_MEASURED, 1, 0.04);                      /* and a negative one */
    CHECK_EQ_INT(go(), ESTALE);
}

/* FS-110: payload limit, then fragile mass, then graspable, then clear to lift. */
static void test_the_order_of_the_checks(void) {
    /* Over the arm's limit AND fragile: the payload sentence, the first of the two. */
    world(4.0, MASS_MEASURED, 1, 0.04);
    go();
    CHECK_EQ_INT(g_v.err, EFBIG);
    CHECK(strstr(g_v.why, "treated as") != NULL);
    CHECK(strstr(g_v.why, "gentle grip") == NULL);
    /* Too wide for the gripper AND too heavy for the gentle grip: EFBIG, before ERANGE. */
    world(0.6, MASS_MEASURED, 1, 0.20);
    g_sc.objects[0].size[2] = 0.12;                           /* 12 cm: no narrower way across */
    go();
    FRAGILE_HEAVY("600");
    world(0.4, MASS_MEASURED, 1, 0.20);
    g_sc.objects[0].size[2] = 0.12;
    CHECK_EQ_INT(go(), ERANGE);                               /* light enough: graspable speaks */
    CHECK_STR_EQ(g_v.check, "graspable");
    /* Something on top AND too heavy for the gentle grip: EFBIG, before ENOTEMPTY. The mass is
     * the object's and what it carries, as the payload check counts it: 0.3 + 0.3 kg. */
    world(0.3, MASS_MEASURED, 1, 0.04);
    add_box(TOP, VIAL, "cap", 0.03, 0.02, 0.40, 0.49, 0.3, MASS_MEASURED, 0);
    go();
    FRAGILE_HEAVY("600");
    world(0.1, MASS_MEASURED, 1, 0.04);
    add_box(TOP, VIAL, "cap", 0.03, 0.02, 0.40, 0.49, 0.1, MASS_MEASURED, 0);
    CHECK_EQ_INT(go(), ENOTEMPTY);                            /* light enough: clear speaks */
    CHECK_STR_EQ(g_v.check, "clear");
}

/* Earlier checks keep their own refusals: the fragile check never speaks first. */
static void test_earlier_checks_still_speak_first(void) {
    world(0.6, MASS_MEASURED, 1, 0.04);
    g_sc.objects[0].t_seen_ns = 0;                            /* not seen for 100 s: stale */
    CHECK_EQ_INT(go(), ESTALE);
    CHECK_STR_EQ(g_v.check, "freshness");
}

int main(void) {
    test_the_three_cases();
    test_the_edge_and_the_margin();
    test_a_mass_that_is_not_a_number_is_refused();
    test_the_order_of_the_checks();
    test_earlier_checks_still_speak_first();
    return UT_DONE();
}
