// SOURCES: qnx/referee/actuate.c qnx/referee/actuate_table.c qnx/referee/checks.c qnx/referee/placement.c
// SOURCES: qnx/referee/stability.c qnx/referee/rules.c qnx/referee/rules_match.c
// SOURCES: qnx/referee/why.c qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
// SOURCES: qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
/* tests/unit/test_referee_actuate.c -- doors and switches in the referee: placing into, or taking
 * out of, a closed cabinet is refused with EBUSY from the availability check, and so is a moving
 * door or a machine that is on. The fixed order of the checks holds (FS-110): a refusal by checks 1
 * to 5 stands, the door beats checks 6 and later, and an empty or missing table changes nothing.
 *
 * World (metres, base frame): bench, a shelf with a gear on it, a cabinet (a container place)
 * holding a nut and a tote, and a machine place. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/actuate.h"
#include "config.h"
#include "ut.h"

#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)

enum { BENCH = 1, SHELF, CABINET, SHELF_IN, MACHINE, ORPHAN };      /* places  */
enum { GEAR = 10, NUT = 20, TOTE = 30, LAMP = 40 };                 /* objects */

static wfs_scene_t g_sc;
static placement_grid_t g_grid;
static wfs_rules_t g_rules;
static referee_request_t g_rq;
static referee_verdict_t g_v;
static wfs_actuators_t g_acts;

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

static void world(void) {
    memset(&g_sc, 0, sizeof g_sc);
    memset(&g_rules, 0, sizeof g_rules);
    memset(&g_acts, 0, sizeof g_acts);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.t_frame_ns = NOW_NS - SEC / 10;
    add_place(BENCH, 0, "bench", 0.40, 0.00, 0.30, 0.50, 0.40);
    add_place(SHELF, 0, "shelf", 0.30, 0.20, 0.40, 0.40, 0.30);
    wfs_place_t *cab = add_place(CABINET, 0, "cabinet", 0.20, -0.30, 0.30, 0.30, 0.20);
    cab->is_container = 1;
    cab->opening[0] = 0.30;
    cab->opening[1] = 0.20;
    cab->opening[2] = 0.10;
    cab->load_limit_kg = 2.0;
    /* a shelf inside the cabinet: its own parent is the cabinet */
    add_place(SHELF_IN, CABINET, "inner", 0.20, -0.30, 0.30, 0.30, 0.20);
    add_place(MACHINE, 0, "press", 0.60, 0.20, 0.30, 0.30, 0.30);
    add_box(GEAR, SHELF, "gear", 0.06, 0.06, 0.04, 0.30, 0.20, 0.42, 0.2);
    add_box(NUT, CABINET, "nut", 0.03, 0.03, 0.03, 0.20, -0.30, 0.22, 0.05);
    wfs_object_t *tote = add_box(TOTE, CABINET, "tote", 0.12, 0.12, 0.06, 0.25, -0.30, 0.23, 0.1);
    tote->container = 1;
    add_box(LAMP, BENCH, "lamp", 0.06, 0.06, 0.10, 0.40, 0.00, 0.35, 0.3);
}

static void door(uint32_t id, uint32_t state) {
    CHECK_EQ_INT(actuate_set_state(&g_acts, id, ACTUATE_KIND_DOOR, state), 0);
}

static void power(uint32_t id, uint32_t state) {
    CHECK_EQ_INT(actuate_set_state(&g_acts, id, ACTUATE_KIND_POWER, state), 0);
}

static void req(uint32_t obj, uint32_t dst) {
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = obj;
    g_rq.msg.dst_id = dst;
    g_rq.world.act = 1;
}

static int judge(uint32_t obj, uint32_t dst) {
    req(obj, dst);
    return actuate_judge_move(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_acts, &g_v);
}

#define REFUSED_BUSY(sentence) do { CHECK_EQ_INT(g_v.err, EBUSY); \
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_AVAILABILITY); CHECK_STR_EQ(g_v.check, "availability"); \
    CHECK_STR_EQ(g_v.why, sentence); CHECK_EQ_INT(g_v.rule_line, 0); \
    CHECK_NEAR(g_v.speed_frac, 1.0, 0.0); CHECK_NEAR(g_v.placement.q[0], 1.0, 0.0); \
    CHECK_NEAR(g_v.placement.p[0], 0.0, 0.0); } while (0)

/* ---- The table -------------------------------------------------------------------------- */

static void test_table(void) {
    wfs_actuators_t t;
    memset(&t, 0, sizeof t);

    CHECK_EQ_INT(actuate_find_state(&t, 5, ACTUATE_KIND_DOOR), -1);
    CHECK_EQ_INT(actuate_set_state(&t, 5, ACTUATE_KIND_DOOR, ACTUATE_DOOR_OPEN), 0);
    CHECK_EQ_INT(actuate_find_state(&t, 5, ACTUATE_KIND_DOOR), ACTUATE_DOOR_OPEN);
    CHECK_EQ_INT(actuate_find_state(&t, 5, ACTUATE_KIND_POWER), -1);   /* kinds are separate */
    CHECK_EQ_INT(actuate_find_state(&t, 6, ACTUATE_KIND_DOOR), -1);
    CHECK_EQ_INT(actuate_set_state(&t, 5, ACTUATE_KIND_POWER, ACTUATE_POWER_ON), 0);
    CHECK_EQ_INT(t.n, 2);
    CHECK_EQ_INT(actuate_set_state(&t, 5, ACTUATE_KIND_DOOR, ACTUATE_DOOR_MOVING), 0);   /* upsert */
    CHECK_EQ_INT(t.n, 2);
    CHECK_EQ_INT(actuate_find_state(&t, 5, ACTUATE_KIND_DOOR), ACTUATE_DOOR_MOVING);

    CHECK_EQ_INT(actuate_set_state(&t, 0, ACTUATE_KIND_DOOR, 0), EINVAL);          /* no id 0 */
    CHECK_EQ_INT(actuate_set_state(&t, 7, ACTUATE_KIND_NONE, 0), EINVAL);
    CHECK_EQ_INT(actuate_set_state(&t, 7, 9, 0), EINVAL);
    CHECK_EQ_INT(actuate_set_state(&t, 7, ACTUATE_KIND_DOOR, 3), EINVAL);          /* no such state */
    CHECK_EQ_INT(actuate_set_state(&t, 7, ACTUATE_KIND_POWER, 2), EINVAL);         /* a switch has 2 */
    CHECK_EQ_INT(actuate_set_state(NULL, 7, ACTUATE_KIND_DOOR, 0), EINVAL);
    CHECK_EQ_INT(t.n, 2);
    CHECK_EQ_INT(actuate_find_state(NULL, 5, ACTUATE_KIND_DOOR), -1);

    for (uint32_t id = 100; t.n < ACTUATE_MAX; id++) {
        CHECK_EQ_INT(actuate_set_state(&t, id, ACTUATE_KIND_POWER, ACTUATE_POWER_OFF), 0);
    }
    CHECK_EQ_INT(actuate_set_state(&t, 999, ACTUATE_KIND_POWER, ACTUATE_POWER_ON), ENOSPC);
    CHECK_EQ_INT(actuate_set_state(&t, 5, ACTUATE_KIND_POWER, ACTUATE_POWER_OFF), 0);   /* upsert ok */

    /* a damaged table: an entry with a state its kind does not have reads as absent */
    memset(&t, 0, sizeof t);
    t.n = 1;
    t.a[0] = (wfs_actuator_t){5, ACTUATE_KIND_DOOR, 77, 0};
    CHECK_EQ_INT(actuate_find_state(&t, 5, ACTUATE_KIND_DOOR), -1);
    t.n = 0xFFFFFFFFu;                                 /* a count past the array is clamped */
    t.a[ACTUATE_MAX - 1] = (wfs_actuator_t){9, ACTUATE_KIND_POWER, ACTUATE_POWER_ON, 0};
    CHECK_EQ_INT(actuate_find_state(&t, 9, ACTUATE_KIND_POWER), ACTUATE_POWER_ON);
}

/* ---- Sentences -------------------------------------------------------------------------- */

static void test_sentences(void) {
    char b[WFS_WHY_LEN];

    CHECK(actuate_format_closed(b, sizeof b, "cabinet") > 0);
    CHECK_STR_EQ(b, "cabinet is closed. Open it first.\n");
    CHECK(actuate_format_moving(b, sizeof b, "kitchen/cabinet") > 0);
    CHECK_STR_EQ(b, "kitchen/cabinet is moving. Try again in a moment.\n");
    CHECK(actuate_format_running(b, sizeof b, "press") > 0);
    CHECK_STR_EQ(b, "press is running. Switch it off first.\n");
    CHECK_EQ_INT(actuate_format_closed(NULL, 10, "x"), -1);
    CHECK_EQ_INT(actuate_format_closed(b, 0, "x"), -1);
    /* a small buffer is cut, never overrun, and still ends in a NUL */
    memset(b, 'z', sizeof b);
    CHECK_EQ_INT(actuate_format_closed(b, 8, "cabinet"), 7);
    CHECK_EQ_INT(b[7], '\0');
    CHECK_EQ_INT(b[8], 'z');
    CHECK(actuate_format_closed(b, sizeof b, NULL) > 0);
    CHECK_STR_EQ(b, " is closed. Open it first.\n");
}

/* ---- Placing into and taking out of a cabinet ------------------------------------------ */

static void test_closed_cabinet_refuses_placing(void) {
    world();
    CHECK_EQ_INT(judge(GEAR, CABINET), 0);                    /* no table: approved as before */
    door(CABINET, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(judge(GEAR, CABINET), EBUSY);
    REFUSED_BUSY("cabinet is closed. Open it first.\n");

    /* the check is the 5th, the errno is the spec's EBUSY, and the name is the check's */
    CHECK_EQ_INT(wfs_check_errno(WFS_CHECK_AVAILABILITY), EBUSY);

    door(CABINET, ACTUATE_DOOR_OPEN);
    CHECK_EQ_INT(judge(GEAR, CABINET), 0);
    CHECK_EQ_INT(g_v.err, 0);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_NONE);
    CHECK_STR_EQ(g_v.check, "");
    CHECK_STR_EQ(g_v.why, "");

    /* the same verdict as without the table, bit for bit where it matters */
    referee_verdict_t plain;
    req(GEAR, CABINET);
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &plain), 0);
    CHECK_NEAR(g_v.placement.p[0], plain.placement.p[0], 0.0);
    CHECK_NEAR(g_v.placement.p[1], plain.placement.p[1], 0.0);
    CHECK_NEAR(g_v.placement.p[2], plain.placement.p[2], 0.0);
    CHECK_NEAR(g_v.speed_frac, plain.speed_frac, 0.0);
}

static void test_moving_door_refuses(void) {
    world();
    door(CABINET, ACTUATE_DOOR_MOVING);
    CHECK_EQ_INT(judge(GEAR, CABINET), EBUSY);
    REFUSED_BUSY("cabinet is moving. Try again in a moment.\n");
}

static void test_taking_out_of_a_closed_cabinet(void) {
    world();
    door(CABINET, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(judge(NUT, BENCH), EBUSY);                   /* the source is behind the door */
    REFUSED_BUSY("cabinet is closed. Open it first.\n");
    door(CABINET, ACTUATE_DOOR_OPEN);
    CHECK_EQ_INT(judge(NUT, BENCH), 0);
    /* an object elsewhere is not held up by a door it does not touch */
    door(CABINET, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(judge(GEAR, BENCH), 0);
    CHECK_EQ_INT(judge(LAMP, SHELF), 0);
}

static void test_nested_places_and_containers(void) {
    uint32_t blocker = 0;
    char why[WFS_WHY_LEN];

    world();
    door(CABINET, ACTUATE_DOOR_CLOSED);
    /* a place inside the cabinet, and a tote (a container object) inside it, are as closed */
    CHECK_EQ_INT(judge(GEAR, SHELF_IN), EBUSY);
    REFUSED_BUSY("cabinet is closed. Open it first.\n");
    CHECK_EQ_INT(judge(GEAR, TOTE), EBUSY);
    REFUSED_BUSY("cabinet is closed. Open it first.\n");
    CHECK_EQ_INT(actuate_check_move(&g_sc, &g_acts, GEAR, SHELF_IN, &blocker, why, sizeof why),
                 EBUSY);
    CHECK_EQ_INT(blocker, CABINET);                           /* the door, not the shelf */
    CHECK_STR_EQ(why, "cabinet is closed. Open it first.\n");
    /* a door on the inner place itself stops it, with its own tree name */
    door(CABINET, ACTUATE_DOOR_OPEN);
    door(SHELF_IN, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(judge(GEAR, SHELF_IN), EBUSY);
    REFUSED_BUSY("cabinet/inner is closed. Open it first.\n");
    CHECK_EQ_INT(judge(GEAR, TOTE), 0);                       /* the tote is not behind it */
    /* an object that is no place's child, and a dst that is itself the closed place */
    door(SHELF_IN, ACTUATE_DOOR_OPEN);
    door(CABINET, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(actuate_check_move(&g_sc, &g_acts, GEAR, CABINET, &blocker, NULL, 0), EBUSY);
    CHECK_EQ_INT(blocker, CABINET);
}

static void test_machine_that_is_on(void) {
    world();
    power(MACHINE, ACTUATE_POWER_OFF);
    CHECK_EQ_INT(judge(GEAR, MACHINE), 0);
    power(MACHINE, ACTUATE_POWER_ON);
    CHECK_EQ_INT(judge(GEAR, MACHINE), EBUSY);
    REFUSED_BUSY("press is running. Switch it off first.\n");
    power(MACHINE, ACTUATE_POWER_OFF);
    CHECK_EQ_INT(judge(GEAR, MACHINE), 0);
    /* a lamp that is on blocks nothing, and neither does a switch on the moved object itself */
    power(LAMP, ACTUATE_POWER_ON);
    power(GEAR, ACTUATE_POWER_ON);
    CHECK_EQ_INT(judge(GEAR, BENCH), 0);
    CHECK_EQ_INT(judge(LAMP, SHELF), 0);
    /* on one id a closed door is told before a switch that is on */
    door(CABINET, ACTUATE_DOOR_CLOSED);
    power(CABINET, ACTUATE_POWER_ON);
    CHECK_EQ_INT(judge(GEAR, CABINET), EBUSY);
    REFUSED_BUSY("cabinet is closed. Open it first.\n");
}

/* ---- The fixed order of the checks (FS-110) ---------------------------------------------- */

static void test_order_of_checks(void) {
    world();
    door(CABINET, ACTUATE_DOOR_CLOSED);

    /* 1 mode: observe and the stop both come first */
    req(GEAR, CABINET);
    g_rq.world.act = 0;
    CHECK_EQ_INT(actuate_judge_move(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_acts, &g_v),
                 EROFS);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_MODE);
    req(GEAR, CABINET);
    g_rq.world.stopped = 1;
    CHECK_EQ_INT(actuate_judge_move(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_acts, &g_v),
                 ECANCELED);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_MODE);

    /* 2 existence: a missing object or place is ENOENT, whatever the door */
    CHECK_EQ_INT(judge(999, CABINET), ENOENT);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_EXISTENCE);
    CHECK_EQ_INT(judge(GEAR, 999), ENOENT);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_EXISTENCE);

    /* 4 freshness: a stale gear is ESTALE */
    world();
    door(CABINET, ACTUATE_DOOR_CLOSED);
    for (uint32_t i = 0; i < g_sc.n_objects; i++) {
        if (g_sc.objects[i].id == GEAR) {
            g_sc.objects[i].t_seen_ns = NOW_NS - 5 * SEC;
        }
    }
    CHECK_EQ_INT(judge(GEAR, CABINET), ESTALE);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_FRESHNESS);

    /* 5 availability: a held object is EBUSY by its own sentence, not the door's */
    world();
    door(CABINET, ACTUATE_DOOR_CLOSED);
    for (uint32_t i = 0; i < g_sc.n_objects; i++) {
        if (g_sc.objects[i].id == GEAR) {
            g_sc.objects[i].state = ST_HELD;
        }
    }
    CHECK_EQ_INT(judge(GEAR, CABINET), EBUSY);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_AVAILABILITY);
    CHECK(strstr(g_v.why, "closed") == NULL);
}

static void test_door_beats_later_checks(void) {
    const char *deny = "deny move name=gear\n";
    wfs_rules_error_t e;

    /* 6 rules: a deny rule would refuse with EACCES; the closed door is found first */
    world();
    CHECK_EQ_INT(rules_parse(deny, strlen(deny), &g_rules, &e), 0);
    CHECK_EQ_INT(judge(GEAR, CABINET), EACCES);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_RULES);
    door(CABINET, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(judge(GEAR, CABINET), EBUSY);
    REFUSED_BUSY("cabinet is closed. Open it first.\n");
    CHECK_EQ_INT(judge(GEAR, BENCH), EACCES);                 /* elsewhere the rule still speaks */

    /* 7 payload: a 5 kg gear is too heavy for the arm; with an open door that is the refusal,
     * with a closed one the door is */
    world();
    for (uint32_t i = 0; i < g_sc.n_objects; i++) {
        if (g_sc.objects[i].id == GEAR) {
            g_sc.objects[i].mass_kg = 5.0;
        }
    }
    CHECK_EQ_INT(judge(GEAR, CABINET), EFBIG);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_PAYLOAD);
    door(CABINET, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(judge(GEAR, CABINET), EBUSY);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_AVAILABILITY);
}

/* ---- Callers that pass nothing, or a damaged world ------------------------------------- */

static void test_null_and_empty(void) {
    referee_verdict_t plain;

    world();
    req(GEAR, CABINET);
    /* NULL table: it IS referee_judge() */
    CHECK_EQ_INT(actuate_judge_move(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, NULL, &g_v), 0);
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &plain), 0);
    CHECK_EQ_INT(memcmp(&g_v, &plain, sizeof g_v), 0);
    /* an empty table too */
    CHECK_EQ_INT(actuate_judge_move(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_acts, &g_v), 0);
    CHECK_EQ_INT(memcmp(&g_v, &plain, sizeof g_v), 0);
    /* a closed door on a place no move touches changes nothing */
    door(BENCH, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(judge(GEAR, CABINET), 0);

    /* NULL arguments follow referee_judge() */
    CHECK_EQ_INT(actuate_judge_move(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_acts, NULL),
                 EINVAL);
    CHECK_EQ_INT(actuate_judge_move(NULL, &g_rq, NOW_NS, &g_rules, &g_grid, &g_acts, &g_v), EIO);
    CHECK_EQ_INT(actuate_judge_move(&g_sc, NULL, NOW_NS, &g_rules, &g_grid, &g_acts, &g_v), EIO);
    CHECK_EQ_INT(actuate_check_move(NULL, &g_acts, GEAR, CABINET, NULL, NULL, 0), 0);
    CHECK_EQ_INT(actuate_check_move(&g_sc, NULL, GEAR, CABINET, NULL, NULL, 0), 0);
}

/* A scene block is written by another process: a parent that loops must not hang the walk. */
static void test_parent_cycle_ends(void) {
    uint32_t blocker = 0;

    world();
    add_place(ORPHAN, ORPHAN, "loop", 0.0, 0.0, 0.3, 0.1, 0.1);          /* its own parent */
    CHECK_EQ_INT(actuate_check_move(&g_sc, &g_acts, GEAR, ORPHAN, &blocker, NULL, 0), 0);
    door(ORPHAN, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(actuate_check_move(&g_sc, &g_acts, GEAR, ORPHAN, &blocker, NULL, 0), EBUSY);
    CHECK_EQ_INT(blocker, ORPHAN);
    /* a longer loop: A's parent is B, B's parent is A, and no door anywhere */
    world();
    g_sc.n_places = 0;
    add_place(2, 3, "a", 0, 0, 0.3, 0.1, 0.1);
    add_place(3, 2, "b", 0, 0, 0.3, 0.1, 0.1);
    door(9, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(actuate_check_move(&g_sc, &g_acts, GEAR, 2, &blocker, NULL, 0), 0);
    CHECK_EQ_INT(blocker, 0);
    /* an id that is nowhere in the scene has no parent and stops the walk */
    CHECK_EQ_INT(actuate_check_move(&g_sc, &g_acts, GEAR, 12345, &blocker, NULL, 0), 0);
}

static void test_dry_run_flag_changes_nothing(void) {
    world();
    door(CABINET, ACTUATE_DOOR_CLOSED);
    req(GEAR, CABINET);
    g_rq.msg.flags = WFS_REQ_F_DRY_RUN;
    CHECK_EQ_INT(actuate_judge_move(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_acts, &g_v),
                 EBUSY);
    REFUSED_BUSY("cabinet is closed. Open it first.\n");
}

/* A table from another process is checked before the referee judges on it. */
static void test_table_check(void) {
    wfs_actuators_t t;
    memset(&t, 0, sizeof t);
    CHECK_EQ_INT(actuate_table_check(&t), 0);                    /* nothing has a door or a switch */
    CHECK_EQ_INT(actuate_table_check(NULL), EBADMSG);
    CHECK_EQ_INT(actuate_set_state(&t, 5, ACTUATE_KIND_DOOR, ACTUATE_DOOR_MOVING), 0);
    CHECK_EQ_INT(actuate_set_state(&t, 6, ACTUATE_KIND_POWER, ACTUATE_POWER_ON), 0);
    CHECK_EQ_INT(actuate_table_check(&t), 0);
    wfs_actuators_t bad = t;
    bad.a[1].state = 2;                                          /* a switch has two states */
    CHECK_EQ_INT(actuate_table_check(&bad), EBADMSG);
    bad = t;
    bad.a[0].kind = 9;
    CHECK_EQ_INT(actuate_table_check(&bad), EBADMSG);
    bad = t;
    bad.a[0].target_id = 0;
    CHECK_EQ_INT(actuate_table_check(&bad), EBADMSG);
    bad = t;
    bad.n = ACTUATE_MAX + 1;                                     /* a count that walks off the end */
    CHECK_EQ_INT(actuate_table_check(&bad), EBADMSG);
    bad = t;
    bad.a[ACTUATE_MAX - 1].kind = 9;                             /* rows from n up are not read */
    CHECK_EQ_INT(actuate_table_check(&bad), 0);
}

int main(void) {
    test_table();
    test_table_check();
    test_sentences();
    test_closed_cabinet_refuses_placing();
    test_moving_door_refuses();
    test_taking_out_of_a_closed_cabinet();
    test_nested_places_and_containers();
    test_machine_that_is_on();
    test_order_of_checks();
    test_door_beats_later_checks();
    test_null_and_empty();
    test_parent_cycle_ends();
    test_dry_run_flag_changes_nothing();
    return UT_DONE();
}
