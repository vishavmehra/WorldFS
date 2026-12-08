// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/why.c
/* tests/unit/test_referee_payload.c -- check 7, the arm's payload at the reach of the move.
 *
 * PLACEHOLDER model (checks.h): limit(r) = WFS_ARM_PAYLOAD_KG * (1 - WFS_REFEREE_PAYLOAD_DERATE
 * * min(r / WFS_REFEREE_REACH_M, 1)) = 3.0 * (1 - 0.5 * min(r / 0.85, 1)) kg, falling linearly
 * from 3.0 kg at the base to 1.5 kg at 0.85 m. r is the larger of the object's horizontal
 * distance from the base and the destination's. A mass is multiplied by 1.2 when measured and
 * 1.5 when estimated (config.h), and the contents of a container count with it.
 * Hand-worked values: r = 0 -> 3.0;  r = 0.425 -> 3.0 * 0.75 = 2.25;  r >= 0.85 -> 1.5. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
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
    g_rq.world.mode = REFEREE_MODE_ACT;
    return referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v);
}

#define TOO_HEAVY(text) do { CHECK_EQ_INT(g_v.err, EFBIG); \
    CHECK_STR_EQ(wfs_errno_name(g_v.err), "EFBIG"); \
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_PAYLOAD); CHECK_STR_EQ(g_v.check, "payload"); \
    CHECK_STR_EQ(g_v.why, (text)); } while (0)

static void test_limit_curve(void) {
    CHECK_NEAR(referee_payload_limit_kg(0.0), 3.0, 1e-12);
    CHECK_NEAR(referee_payload_limit_kg(0.425), 2.25, 1e-12);
    CHECK_NEAR(referee_payload_limit_kg(0.85), 1.5, 1e-12);
    CHECK_NEAR(referee_payload_limit_kg(5.0), 1.5, 1e-12);        /* beyond reach: no lower */
    CHECK_NEAR(referee_payload_limit_kg(-1.0), 3.0, 1e-12);       /* a negative distance clamps */
    CHECK(referee_payload_limit_kg(0.1) > referee_payload_limit_kg(0.2));
    CHECK(referee_payload_limit_kg(0.6) > referee_payload_limit_kg(0.7));
    CHECK_NEAR(WFS_REFEREE_REACH_M, 0.85, 0.0);
}

static void test_near_the_base(void) {
    /* r = 0: limit 3.0 kg. A 2.5 kg measured part is treated as 3.0 kg: at the limit, allowed. */
    world(0.0, 0.0, 2.5, MASS_MEASURED);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    world(0.0, 0.0, 2.6, MASS_MEASURED);          /* 2.6 * 1.2 = 3.12 kg */
    go(GEAR, TOTE);
    TOO_HEAVY("gear is 2.6 kg (measured, treated as 3.1 kg). The arm's limit is 3.0 kg.\n");
    world(0.0, 0.0, 0.0, MASS_MEASURED);          /* a part with no weight is not an issue */
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
}

static void test_at_full_reach(void) {
    /* r = 0.85: limit 1.5 kg. Measured 1.25 * 1.2 = 1.5: allowed; 1.3 * 1.2 = 1.56: refused. */
    world(0.85, 0.85, 1.25, MASS_MEASURED);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    world(0.85, 0.85, 1.3, MASS_MEASURED);
    go(GEAR, TOTE);
    TOO_HEAVY("gear is 1.3 kg (measured, treated as 1.6 kg). The arm's limit is 1.5 kg.\n");
    /* Estimated masses carry the larger margin 1.5: 1.0 kg -> 1.5 allowed, 1.2 kg -> 1.8. */
    world(0.85, 0.85, 1.0, MASS_PRIOR);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    world(0.85, 0.85, 1.2, MASS_PRIOR);
    go(GEAR, TOTE);
    TOO_HEAVY("gear is about 1.2 kg (estimated, treated as 1.8 kg). The arm's limit is 1.5 kg.\n");
    world(0.85, 0.85, 1.2, MASS_VLM);             /* a vision-model estimate is an estimate */
    go(GEAR, TOTE);
    TOO_HEAVY("gear is about 1.2 kg (estimated, treated as 1.8 kg). The arm's limit is 1.5 kg.\n");
    world(0.85, 0.85, 1.2, MASS_MEASURED);        /* the same 1.2 kg, weighed: 1.44, allowed */
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    /* Further out than the arm reaches the limit stays at 1.5 kg. */
    world(2.0, 2.0, 1.2, MASS_MEASURED);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    world(2.0, 2.0, 1.3, MASS_MEASURED);
    CHECK_EQ_INT(go(GEAR, TOTE), EFBIG);
}

static void test_mid_reach(void) {
    /* r = 0.425: limit 2.25 kg. Measured 1.8 * 1.2 = 2.16 passes, 1.9 * 1.2 = 2.28 does not.
     * (The sentence is not pinned here: 2.25 sits on a rounding tie.) */
    world(0.425, 0.425, 1.8, MASS_MEASURED);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    world(0.425, 0.425, 1.9, MASS_MEASURED);
    CHECK_EQ_INT(go(GEAR, TOTE), EFBIG);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_PAYLOAD);
}

static void test_farther_end_decides(void) {
    /* 1.3 kg measured is 1.56 kg treated: over 1.5 at 0.85 m, under 3.0 at the base. The
     * move is judged at the farther of its two ends. */
    world(0.85, 0.0, 1.3, MASS_MEASURED);                 /* picked up far, put down near */
    CHECK_EQ_INT(go(GEAR, TOTE), EFBIG);
    world(0.0, 0.85, 1.3, MASS_MEASURED);                 /* picked up near, put down far */
    CHECK_EQ_INT(go(GEAR, TOTE), EFBIG);
    world(0.0, 0.0, 1.3, MASS_MEASURED);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
}

static void test_contents_count(void) {
    /* A 0.5 kg measured crate carrying a 0.5 kg bolt weighs 1.0 kg; at the full reach that is
     * treated as 1.2 kg (limit 1.5): allowed. With a 0.8 kg bolt it is 1.3 kg raw, 1.56
     * treated, and the sentence names the crate with the total. */
    world(0.85, 0.85, 0.2, MASS_MEASURED);
    wfs_object_t *c = add_box(CRATE, SHELF, "crate", 0.20, 0.15, 0.08, 0.85, 0.0, 0.44, 0.5);
    c->container = 1;
    add_box(BOLT, CRATE, "bolt", 0.04, 0.04, 0.03, 0.85, 0.0, 0.415, 0.5);
    CHECK_EQ_INT(go(CRATE, TOTE), 0);
    g_sc.objects[2].mass_kg = 0.8;
    go(CRATE, TOTE);
    TOO_HEAVY("crate is 1.3 kg (measured, treated as 1.6 kg). The arm's limit is 1.5 kg.\n");
    /* A lost object inside no longer counts. */
    g_sc.objects[2].state = ST_LOST;
    CHECK_EQ_INT(go(CRATE, TOTE), 0);
}

int main(void) {
    test_limit_curve();
    test_near_the_base();
    test_at_full_reach();
    test_mid_reach();
    test_farther_end_decides();
    test_contents_count();
    return UT_DONE();
}
