// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_referee_refusals.c -- one constructed scene per refusal row of content.md 4.2
 * that referee_judge() can give (checks 1, 2, 4 to 13): the errno symbol, the check name, the
 * rule line and the exact sentence. Every number in a sentence was worked out by hand; the
 * working is in the comment above each case. Permission (3) is wfs-tree's; reach (14) and
 * path (15) are wfs-plan's, so they are not here.
 *
 * The standard world (metres, base frame):
 *   shelf   place  (0.30, 0.20, 0.40)  0.40 x 0.30
 *   1042    tote   (0.20,-0.30, 0.30)  opening 0.30 x 0.20, depth 0.10, limit 2.0 kg (orders/1042)
 *   bench   place  (0.40, 0.00, 0.30)  0.50 x 0.40;  bench/slot 0.05 x 0.05
 *   gear    box 6 x 6 x 4 cm, 0.2 kg measured, on the shelf; the arm is at the origin. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "config.h"
#include "ut.h"

#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)

enum { SHELF = 1, ORDERS, TOTE, BENCH, SLOT };               /* places  */
enum { GEAR = 10, CAP = 11, NUT1 = 20, BOLT = 30, EXTRA = 40 };   /* objects */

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

static wfs_place_t *add_place(uint32_t id, uint32_t parent, const char *name, double x, double y,
                              double z, double w, double d) {
    wfs_place_t *p = &g_sc.places[g_sc.n_places++];
    memset(p, 0, sizeof *p);
    p->id = id;
    p->parent_id = parent;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pose = pose_at(x, y, z);
    p->extent[0] = w;
    p->extent[1] = d;
    return p;
}

static wfs_object_t *add_obj(uint32_t id, uint32_t parent, const char *name, uint32_t shape,
                             double s0, double s1, double s2, double x, double y, double z,
                             double mass) {
    wfs_object_t *o = &g_sc.objects[g_sc.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->parent_id = parent;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", name);
    o->shape = shape;
    o->size[0] = s0;
    o->size[1] = s1;
    o->size[2] = s2;
    o->pose = pose_at(x, y, z);
    o->pos_var = 1e-6;
    o->mass_kg = mass;
    o->mass_src = MASS_MEASURED;
    o->confidence = 0.9f;
    o->state = ST_RESTING;
    o->t_first_ns = o->t_seen_ns = NOW_NS - SEC / 5;
    return o;
}

static wfs_object_t *add_box(uint32_t id, uint32_t parent, const char *name, double w, double d,
                             double h, double x, double y, double z, double mass) {
    return add_obj(id, parent, name, SHAPE_BOX, w, d, h, x, y, z, mass);
}

static void world(void) {
    memset(&g_sc, 0, sizeof g_sc);
    memset(&g_rules, 0, sizeof g_rules);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.t_frame_ns = NOW_NS - SEC / 10;
    add_place(SHELF, 0, "shelf", 0.30, 0.20, 0.40, 0.40, 0.30);
    add_place(ORDERS, 0, "orders", 0.20, -0.30, 0.30, 0.60, 0.40);
    P_tote = add_place(TOTE, ORDERS, "1042", 0.20, -0.30, 0.30, 0.30, 0.20);
    P_tote->is_container = 1;
    P_tote->opening[0] = 0.30;
    P_tote->opening[1] = 0.20;
    P_tote->opening[2] = 0.10;
    P_tote->load_limit_kg = 2.0;
    add_place(BENCH, 0, "bench", 0.40, 0.00, 0.30, 0.50, 0.40);
    add_place(SLOT, BENCH, "slot", 0.55, 0.15, 0.30, 0.05, 0.05);
    O_gear = add_box(GEAR, SHELF, "gear", 0.06, 0.06, 0.04, 0.30, 0.20, 0.42, 0.2);
}

static void rules(const char *text) {
    wfs_rules_error_t e;
    CHECK_EQ_INT(rules_parse(text, strlen(text), &g_rules, &e), 0);
}

static void req(uint32_t obj, uint32_t dst) {
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = obj;
    g_rq.msg.dst_id = dst;
    g_rq.world.act = 1;
}

static int run(void) {
    return referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v);
}

static int go(uint32_t obj, uint32_t dst) {
    req(obj, dst);
    return run();
}

#define REFUSED(errv, chk, rl, text) do { \
    CHECK_EQ_INT(g_v.err, (errv)); \
    CHECK_STR_EQ(wfs_errno_name(g_v.err), wfs_errno_name(errv)); \
    CHECK_EQ_INT(g_v.check_id, (chk)); \
    CHECK_STR_EQ(g_v.check, wfs_check_name(chk)); \
    CHECK_EQ_INT(g_v.rule_line, (rl)); \
    CHECK_STR_EQ(g_v.why, (text)); } while (0)

/* ---- 1 mode, 2 existence ---------------------------------------------------------------- */

static void test_mode(void) {
    world();
    req(GEAR, TOTE);
    g_rq.world.stopped = 1;
    snprintf(g_rq.world.estop_time, sizeof g_rq.world.estop_time, "14:03:22");
    CHECK_EQ_INT(run(), ECANCELED);
    REFUSED(ECANCELED, WFS_CHECK_MODE, 0,
            "The emergency stop was set at 14:03:22. Clear it to continue.\n");
    req(GEAR, TOTE);
    g_rq.world.act = 0;
    CHECK_EQ_INT(run(), EROFS);
    REFUSED(EROFS, WFS_CHECK_MODE, 0, "The mode is observe. Nothing moves in observe mode.\n");
    req(GEAR, TOTE);                   /* a stop outranks observe */
    g_rq.world.act = 0;
    g_rq.world.stopped = 1;
    snprintf(g_rq.world.estop_time, sizeof g_rq.world.estop_time, "09:00:01");
    run();
    REFUSED(ECANCELED, WFS_CHECK_MODE, 0,
            "The emergency stop was set at 09:00:01. Clear it to continue.\n");
    req(GEAR, TOTE);                   /* any mode but observe sets act */
    g_rq.world.act = 1;
    CHECK_EQ_INT(run(), 0);
    /* An unterminated stop time cannot run the sentence off the end. */
    req(GEAR, TOTE);
    g_rq.world.stopped = 1;
    memset(g_rq.world.estop_time, 'x', sizeof g_rq.world.estop_time);
    run();
    CHECK_EQ_INT(g_v.err, ECANCELED);
    CHECK(strlen(g_v.why) < sizeof g_v.why);
}

static void test_existence(void) {
    world();
    go(99, TOTE);
    REFUSED(ENOENT, WFS_CHECK_EXISTENCE, 0, "No object with id 99 is in the scene.\n");
    go(GEAR, 98);
    REFUSED(ENOENT, WFS_CHECK_EXISTENCE, 0, "No place with id 98 is in the scene.\n");
    go(99, 98);                        /* the object is looked up first */
    REFUSED(ENOENT, WFS_CHECK_EXISTENCE, 0, "No object with id 99 is in the scene.\n");
}

/* ---- 4 freshness ------------------------------------------------------------------------ */

static void test_freshness(void) {
    world();
    g_sc.t_frame_ns = NOW_NS - 3500000000ULL;          /* 3.5 s old; the limit is 2 s */
    go(GEAR, TOTE);
    REFUSED(ESTALE, WFS_CHECK_FRESHNESS, 0,
            "The scene is 3.5 s old. Requests are refused after 2.0 s.\n");
    g_sc.t_frame_ns = NOW_NS - 2 * SEC;                /* exactly at the limit is fresh */
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    g_sc.t_frame_ns = NOW_NS - 2 * SEC - 1;            /* one nanosecond over */
    go(GEAR, TOTE);
    REFUSED(ESTALE, WFS_CHECK_FRESHNESS, 0,
            "The scene is 2.0 s old. Requests are refused after 2.0 s.\n");
    world();
    O_gear->t_seen_ns = NOW_NS - 4200000000ULL;
    go(GEAR, TOTE);
    REFUSED(ESTALE, WFS_CHECK_FRESHNESS, 0,
            "gear was last seen 4.2 s ago. It must be visible to be moved.\n");
    world();                           /* the destination object has to be visible too */
    add_box(EXTRA, BENCH, "plate", 0.10, 0.10, 0.02, 0.40, 0.0, 0.31, 0.1)->t_seen_ns =
        NOW_NS - 9 * SEC;
    go(GEAR, EXTRA);
    REFUSED(ESTALE, WFS_CHECK_FRESHNESS, 0, "plate was last seen 9.0 s ago. "
            "It must be visible to be moved.\n");
    world();
    O_gear->pos_var = 4e-4;
    go(GEAR, TOTE);
    REFUSED(ESTALE, WFS_CHECK_FRESHNESS, 0,
            "The position of gear is not settled yet. Try again in a moment.\n");
    O_gear->pos_var = WFS_POSVAR_MAX_M2;               /* exactly at the limit is settled */
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    O_gear->pos_var = 4e-4;            /* not visible is reported before not settled */
    O_gear->t_seen_ns = NOW_NS - 5 * SEC;
    go(GEAR, TOTE);
    REFUSED(ESTALE, WFS_CHECK_FRESHNESS, 0,
            "gear was last seen 5.0 s ago. It must be visible to be moved.\n");
}

/* ---- 5 availability --------------------------------------------------------------------- */

static void test_availability(void) {
    world();
    O_gear->state = ST_HELD;
    req(GEAR, TOTE);
    g_rq.world.busy = 1;
    g_rq.world.active_job_id = 7;
    run();
    REFUSED(EBUSY, WFS_CHECK_AVAILABILITY, 0, "gear is already being moved (job 7).\n");
    O_gear->state = ST_MOVING;
    run();
    REFUSED(EBUSY, WFS_CHECK_AVAILABILITY, 0, "gear is already being moved (job 7).\n");
    world();
    add_box(EXTRA, BENCH, "plate", 0.10, 0.10, 0.02, 0.40, 0.0, 0.31, 0.1)->state = ST_MOVING;
    req(GEAR, EXTRA);
    g_rq.world.busy = 1;
    g_rq.world.active_job_id = 3;
    run();
    REFUSED(EBUSY, WFS_CHECK_AVAILABILITY, 0, "plate is already being moved (job 3).\n");
    /* PLACEHOLDER sentence: content.md 4.2 has no row for a flock() reservation. */
    world();
    O_gear->locked_by_pid = 555;
    go(GEAR, TOTE);
    REFUSED(EBUSY, WFS_CHECK_AVAILABILITY, 0, "gear is reserved by process 555.\n");
    req(GEAR, TOTE);
    g_rq.caller_pid = 556;
    run();
    CHECK_EQ_INT(g_v.err, EBUSY);
    g_rq.caller_pid = 555;             /* the holder of the reservation may move it */
    CHECK_EQ_INT(run(), 0);
}

/* ---- 6 site rules ----------------------------------------------------------------------- */

static int is_packers(void *ctx, uint32_t gid, const char *name) {
    (*(int *)ctx)++;
    return gid == 100 && strcmp(name, "packers") == 0;
}

static void test_rules(void) {
    world();                           /* line 1 is a comment, line 2 a slow, line 3 the deny */
    rules("# site rules\nslow fragile=1 speed<=0.5\ndeny move name=gear on name=1042\n");
    go(GEAR, TOTE);
    REFUSED(EACCES, WFS_CHECK_RULES, 3,
            "Rule 3 in /world/.wfs/rules: deny move name=gear on name=1042.\n");
    CHECK_EQ_INT(go(GEAR, BENCH), 0);                  /* the deny names the tote only */
    world();                           /* a label that is not sure of itself still fires deny */
    rules("deny move class=gear\n");
    go(GEAR, TOTE);
    REFUSED(EACCES, WFS_CHECK_RULES, 1, "Rule 1 in /world/.wfs/rules: deny move class=gear.\n");
    /* SEC-01: an uncertain label used to skip class= and so slip past a deny. It now fails
     * closed and the sentence says why (PLACEHOLDER wording, see why.h). */
    O_gear->confidence = 0.4f;
    go(GEAR, TOTE);
    REFUSED(EACCES, WFS_CHECK_RULES, 1,
            "Rule 1 in /world/.wfs/rules: deny move class=gear. The label of gear is uncertain, "
            "so the rule applies to be safe.\n");
    O_gear->confidence = 0.5f;                         /* exactly at the limit counts as sure */
    go(GEAR, TOTE);
    REFUSED(EACCES, WFS_CHECK_RULES, 1, "Rule 1 in /world/.wfs/rules: deny move class=gear.\n");
    world();
    rules("deny move name=gear unless group=packers\n");
    go(GEAR, TOTE);                    /* no lookup supplied: group names never match */
    REFUSED(EACCES, WFS_CHECK_RULES, 1,
            "Rule 1 in /world/.wfs/rules: deny move name=gear unless group=packers.\n");
    int calls = 0;
    req(GEAR, TOTE);
    g_rq.msg.gid = 50;
    g_rq.msg.ngroups = 1;
    g_rq.msg.groups[0] = 100;
    g_rq.gid_is_named = is_packers;
    g_rq.ctx = &calls;
    CHECK_EQ_INT(run(), 0);            /* a supplementary group is enough */
    CHECK(calls >= 1);
    g_rq.msg.groups[0] = 101;
    CHECK_EQ_INT(run(), EACCES);
    world();                           /* a closed zone, only while a hand is present */
    rules("zone orders/1042 closed when hand_present\n");
    req(GEAR, TOTE);
    CHECK_EQ_INT(run(), 0);
    g_rq.world.hand_present = 1;
    run();
    REFUSED(EACCES, WFS_CHECK_RULES, 1,
            "Rule 1 in /world/.wfs/rules: zone orders/1042 closed when hand_present.\n");
}

/* ---- 7 payload, 8 graspable, 9 clear ---------------------------------------------------- */

static void test_object_checks(void) {
    /* A 2.5 kg estimate is treated as 2.5 * 1.5 = 3.75 kg (shown 3.8), over the flat 3.0 kg
     * (technical-doc 5.9; the torque test of 5.10 is in test_referee_payload.c). */
    world();
    O_gear->mass_kg = 2.5;
    O_gear->mass_src = MASS_PRIOR;
    go(GEAR, TOTE);
    REFUSED(EFBIG, WFS_CHECK_PAYLOAD, 0,
            "gear is about 2.5 kg (estimated, treated as 3.8 kg). The arm's limit is 3.0 kg.\n");
    /* A box 10 x 10 x 12 cm: narrowest way across is min(100, 120) = 100 mm; gripper 80 mm. */
    world();
    O_gear->size[0] = O_gear->size[1] = 0.10;
    O_gear->size[2] = 0.12;
    go(GEAR, TOTE);
    REFUSED(ERANGE, WFS_CHECK_GRASPABLE, 0,
            "gear is 100 mm across at its narrowest. The gripper opens to 80 mm.\n");
    /* cap rests on gear: gear cannot be lifted. */
    world();
    add_box(CAP, GEAR, "cap", 0.03, 0.03, 0.01, 0.30, 0.20, 0.445, 0.02);
    go(GEAR, TOTE);
    REFUSED(ENOTEMPTY, WFS_CHECK_CLEAR, 0, "cap is on top of gear. Move cap first.\n");
    g_sc.objects[1].state = ST_LOST;                   /* a lost object is no longer there */
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
}

/* ---- 10 capacity, 11 load, 12 fit ------------------------------------------------------- */

static void fill_tote(int n) {          /* 6 x 6 nuts in a row at x = 0, -0.07, +0.07 */
    static const double dx[3] = {0.0, -0.07, 0.07};
    char name[8];
    for (int i = 0; i < n && i < 3; i++) {
        snprintf(name, sizeof name, "nut%d", i + 1);
        add_box(NUT1 + i, TOTE, name, 0.06, 0.06, 0.04, 0.20 + dx[i], -0.30, 0.22, 0.2);
    }
}

static void test_capacity(void) {
    /* Three nuts fill the 30 x 20 cm opening for a fourth 6 cm part (see test_placement_grid:
     * the row spans x in [-0.11, 0.11] with clearance, so no 6 cm spot is left in x or y).
     * Needs half the width 30 mm plus the 5 mm rim = 35 mm; clearance 10 mm. */
    world();
    fill_tote(3);
    go(GEAR, TOTE);
    REFUSED(ENOSPC, WFS_CHECK_CAPACITY, 0, "No free spot for gear on orders/1042: it needs "
            "35 mm from every edge and 10 mm from neighbours.\n");
    world();
    fill_tote(2);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);                   /* two nuts leave a spot */
    /* The 5 x 5 cm slot cannot take a 6 cm part: 30 mm + 0.15 * 0.04 = 36 mm. */
    world();
    go(GEAR, SLOT);
    REFUSED(ENOSPC, WFS_CHECK_CAPACITY, 0, "No free spot for gear on bench/slot: it needs "
            "36 mm from every edge and 10 mm from neighbours.\n");
}

static void test_load(void) {
    /* bolt 0.7 kg is in the tote (limit 1.0 kg); gear adds 0.5 kg: 1.2 > 1.0. */
    world();
    P_tote->load_limit_kg = 1.0;
    add_box(BOLT, TOTE, "bolt", 0.04, 0.04, 0.03, 0.30, -0.30, 0.215, 0.7);
    O_gear->mass_kg = 0.5;
    go(GEAR, TOTE);
    REFUSED(ENOSPC, WFS_CHECK_LOAD, 0,
            "orders/1042 holds 0.70 kg and is limited to 1.0 kg. gear adds 0.50 kg.\n");
    O_gear->mass_kg = 0.3;             /* 0.7 + 0.3 = 1.0: exactly the limit is allowed */
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    /* A site limit of 800 g on the same tote (the tote itself allows 5 kg). */
    world();
    P_tote->load_limit_kg = 5.0;
    add_box(BOLT, TOTE, "bolt", 0.04, 0.04, 0.03, 0.30, -0.30, 0.215, 0.7);
    O_gear->mass_kg = 0.5;
    rules("limit place on=orders/1042 load<=800\n");
    go(GEAR, TOTE);
    REFUSED(ENOSPC, WFS_CHECK_LOAD, 1,
            "Rule 1 in /world/.wfs/rules: limit place on=orders/1042 load<=800.\n");
    /* Both limits broken: the tighter one speaks. */
    P_tote->load_limit_kg = 1.1;       /* rule 0.8 is tighter */
    go(GEAR, TOTE);
    REFUSED(ENOSPC, WFS_CHECK_LOAD, 1,
            "Rule 1 in /world/.wfs/rules: limit place on=orders/1042 load<=800.\n");
    P_tote->load_limit_kg = 0.75;      /* the tote's own 0.75 is tighter */
    go(GEAR, TOTE);
    REFUSED(ENOSPC, WFS_CHECK_LOAD, 0,
            "orders/1042 holds 0.70 kg and is limited to 0.75 kg. gear adds 0.50 kg.\n");
}

static void test_fit(void) {
    world();                           /* 12 cm tall in a tote that holds 100 mm */
    O_gear->size[2] = 0.12;
    go(GEAR, TOTE);
    REFUSED(ENOSPC, WFS_CHECK_FIT, 0,
            "gear is 120 mm tall. orders/1042 holds items up to 100 mm.\n");
    O_gear->size[2] = 0.10;            /* exactly as tall as the tote is deep fits */
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
}

/* ---- 13 stability ----------------------------------------------------------------------- */

static void test_stability(void) {
    /* A bottle r = 2 cm, 30 cm tall: needs 0.15 * 300 = 45 mm of support but its own radius is
     * 20 mm, so it is short by 25 mm anywhere. */
    world();
    add_obj(EXTRA, SHELF, "bottle", SHAPE_CYLINDER, 0.02, 0.02, 0.30, 0.30, 0.20, 0.55, 0.3);
    go(EXTRA, BENCH);
    REFUSED(ENOSPC, WFS_CHECK_STABILITY, 0,
            "bottle would overhang bench by 25 mm. It needs 45 mm of support.\n");
    /* A ball (r = 3.5 cm) on the bench: a point support. The 6 x 6 cm gear sticks out by its
     * corner distance hypot(30, 30) = 42 mm; it needs 0.15 * 40 = 6.0 mm. */
    world();
    add_obj(EXTRA, BENCH, "ball", SHAPE_SPHERE, 0.035, 0.035, 0.035, 0.40, 0.0, 0.335, 0.1);
    go(GEAR, EXTRA);
    REFUSED(ENOSPC, WFS_CHECK_STABILITY, 0,
            "gear would overhang bench/ball by 42 mm. It needs 6.0 mm of support.\n");
    /* A puck r = 33 mm: top area 3421 mm2 is under the gear's 3600 mm2. The gear's corner
     * reaches 42.4 mm from the centre, 9.4 mm past the puck's 33 mm edge. */
    world();
    add_obj(EXTRA, BENCH, "puck", SHAPE_CYLINDER, 0.033, 0.033, 0.02, 0.40, 0.0, 0.31, 0.1);
    go(GEAR, EXTRA);
    REFUSED(ENOSPC, WFS_CHECK_STABILITY, 0,
            "gear would overhang bench/puck by 9.4 mm. It needs 6.0 mm of support.\n");
    /* PLACEHOLDER sentence: a flat but fragile support. */
    world();
    add_box(EXTRA, BENCH, "glass", 0.12, 0.12, 0.03, 0.40, 0.0, 0.315, 0.1)->fragile = 1;
    go(GEAR, EXTRA);
    REFUSED(ENOSPC, WFS_CHECK_STABILITY, 0,
            "bench/glass is fragile. Nothing can be stacked on it.\n");
}

/* ---- Order: the first failing check in the fixed order wins ------------------------------- */

static void test_order(void) {
    world();                           /* mode before existence */
    req(99, TOTE);
    g_rq.world.act = 0;
    run();
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_MODE);
    world();                           /* existence before freshness */
    g_sc.t_frame_ns = 0;
    go(99, TOTE);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_EXISTENCE);
    world();                           /* freshness before availability */
    g_sc.t_frame_ns = 0;
    O_gear->state = ST_HELD;
    go(GEAR, TOTE);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_FRESHNESS);
    world();                           /* availability before rules */
    O_gear->state = ST_HELD;
    rules("deny move name=gear\n");
    go(GEAR, TOTE);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_AVAILABILITY);
    world();                           /* rules before payload */
    O_gear->mass_kg = 9.0;
    rules("deny move name=gear\n");
    go(GEAR, TOTE);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_RULES);
    world();                           /* payload before graspable */
    O_gear->mass_kg = 9.0;
    O_gear->size[0] = O_gear->size[1] = 0.10;
    O_gear->size[2] = 0.12;
    go(GEAR, TOTE);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_PAYLOAD);
    world();                           /* graspable before clear */
    O_gear->size[0] = O_gear->size[1] = 0.10;
    O_gear->size[2] = 0.12;
    add_box(CAP, GEAR, "cap", 0.03, 0.03, 0.01, 0.30, 0.20, 0.485, 0.02);
    go(GEAR, TOTE);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_GRASPABLE);
    world();                           /* clear before capacity */
    fill_tote(3);
    add_box(CAP, GEAR, "cap", 0.03, 0.03, 0.01, 0.30, 0.20, 0.445, 0.02);
    go(GEAR, TOTE);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_CLEAR);
    world();                           /* capacity before load */
    fill_tote(3);
    P_tote->load_limit_kg = 0.5;
    go(GEAR, TOTE);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_CAPACITY);
    world();                           /* load before fit */
    P_tote->load_limit_kg = 0.2;
    O_gear->size[2] = 0.12;
    add_box(BOLT, TOTE, "bolt", 0.04, 0.04, 0.03, 0.30, -0.30, 0.215, 0.7);
    go(GEAR, TOTE);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_LOAD);
}

int main(void) {
    test_mode();
    test_existence();
    test_freshness();
    test_availability();
    test_rules();
    test_object_checks();
    test_capacity();
    test_load();
    test_fit();
    test_stability();
    test_order();
    return UT_DONE();
}
