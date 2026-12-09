// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_referee_allow.c -- moves the referee must approve: the verdict, where the
 * object comes to rest, how fast the arm may go, and the edges of each limit. The standard
 * world is the one in test_referee_refusals.c (metres, base frame):
 *   shelf (0.30, 0.20, 0.40) 0.40 x 0.30;  tote 1042 at (0.20,-0.30, 0.30), opening 0.30 x 0.20,
 *   depth 0.10;  bench (0.40, 0.00, 0.30) 0.50 x 0.40;  gear 6 x 6 x 4 cm, 0.2 kg, on the shelf. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "config.h"
#include "ut.h"

#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)

enum { SHELF = 1, ORDERS, TOTE, BENCH };                          /* places  */
enum { GEAR = 10, NUT1 = 20, BOLT = 30, EXTRA = 40 };             /* objects */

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

#define APPROVED() do { CHECK_EQ_INT(g_v.err, 0); CHECK_EQ_INT(g_v.check_id, WFS_CHECK_NONE); \
    CHECK_STR_EQ(g_v.check, ""); CHECK_STR_EQ(g_v.why, ""); \
    CHECK_EQ_INT(g_v.rule_line, 0); } while (0)

#define AT(x, y, z) do { CHECK_NEAR(g_v.placement.p[0], (x), 1e-9); \
    CHECK_NEAR(g_v.placement.p[1], (y), 1e-9); \
    CHECK_NEAR(g_v.placement.p[2], (z), 1e-9); } while (0)

/* ---- Where the object comes to rest ------------------------------------------------------ */

static void test_into_the_tote(void) {
    /* Empty tote: the first candidate is the centre of the opening. The gear's centre is
     * 0.5 * 40 mm = 20 mm above the floor, which is the rim (0.30) less the depth (0.10). */
    world();
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    APPROVED();
    AT(0.20, -0.30, 0.22);
    CHECK_NEAR(g_v.placement.q[0], 1.0, 1e-12);
    CHECK_NEAR(g_v.placement.q[3], 0.0, 1e-12);
    CHECK_NEAR(g_v.speed_frac, 1.0, 0.0);
    /* A 6 x 6 cm nut already stands at the centre. Neighbours are inflated by 10 mm, so the
     * gear's centre must be 30 + 10 + 30 = 70 mm away; the spots (0, -0.07) and (0, +0.07)
     * would stand within 5 mm of the +-0.10 wall (the rim keeps 5 mm, the gear needs 30), so
     * the first free one at 70 mm is (-0.07, 0) by the documented order: world (0.13, -0.30). */
    world();
    add_box(NUT1, TOTE, "nut1", 0.06, 0.06, 0.04, 0.20, -0.30, 0.22, 0.2);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    AT(0.13, -0.30, 0.22);
    double gap = (0.20 - 0.03) - (g_v.placement.p[0] + 0.03);
    CHECK(gap >= WFS_CLEARANCE_M - 1e-9);                          /* 10 mm to the neighbour */
    CHECK(fabs(g_v.placement.p[0] - 0.20) + 0.03 <= 0.15 - WFS_CONTAINER_RIM_M + 1e-9);
    CHECK(fabs(g_v.placement.p[1] + 0.30) + 0.03 <= 0.10 - WFS_CONTAINER_RIM_M + 1e-9);
    /* The same scene gives the same pose twice. */
    referee_verdict_t first = g_v;
    go(GEAR, TOTE);
    CHECK(memcmp(&first, &g_v, sizeof g_v) == 0);
    /* A lost object is not an obstacle. */
    g_sc.objects[1].state = ST_LOST;
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    AT(0.20, -0.30, 0.22);
    /* An object already in the tote is not its own neighbour. */
    world();
    add_box(NUT1, TOTE, "nut1", 0.06, 0.06, 0.04, 0.20, -0.30, 0.22, 0.2);
    CHECK_EQ_INT(go(NUT1, TOTE), 0);
    AT(0.20, -0.30, 0.22);
}

static void test_rotated_tote(void) {
    /* The tote turned 90 degrees about Z: its local +X is the world +Y. The free spot is the
     * same in the tote's frame, local (-0.07, 0), which is world (0, -0.07) from the centre;
     * the gear is turned with the tote: yaw 90 degrees, quaternion (cos 45, 0, 0, sin 45). */
    world();
    P_tote->pose.q[0] = P_tote->pose.q[3] = sqrt(0.5);
    add_box(NUT1, TOTE, "nut1", 0.06, 0.06, 0.04, 0.20, -0.30, 0.22, 0.2);
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    AT(0.20, -0.37, 0.22);
    CHECK_NEAR(g_v.placement.q[0], sqrt(0.5), 1e-9);
    CHECK_NEAR(g_v.placement.q[3], sqrt(0.5), 1e-9);
}

static void test_onto_a_place_and_an_object(void) {
    world();                           /* an empty bench: its centre, the gear lying on top */
    CHECK_EQ_INT(go(GEAR, BENCH), 0);
    APPROVED();
    AT(0.40, 0.0, 0.32);               /* 0.30 + half of 40 mm */
    world();                           /* on a 10 x 10 x 2 cm plate: its top is at 0.32 */
    add_box(EXTRA, BENCH, "plate", 0.10, 0.10, 0.02, 0.40, 0.0, 0.31, 0.1);
    CHECK_EQ_INT(go(GEAR, EXTRA), 0);
    AT(0.40, 0.0, 0.34);
    /* A plate exactly the gear's size (6 x 6 cm) still carries it, centred. */
    g_sc.objects[1].size[0] = g_sc.objects[1].size[1] = 0.06;
    CHECK_EQ_INT(go(GEAR, EXTRA), 0);
    g_sc.objects[1].size[0] = g_sc.objects[1].size[1] = 0.059;   /* 1 mm too small */
    CHECK_EQ_INT(go(GEAR, EXTRA), ENOSPC);
}

/* ---- Modes, the dry run, rules that do not apply ----------------------------------------- */

static void test_modes_and_flags(void) {
    world();
    req(GEAR, TOTE);
    g_rq.world.act = 1;                                /* simulate and act both set it */
    CHECK_EQ_INT(run(), 0);
    referee_verdict_t real = g_v;
    g_rq.msg.flags = WFS_REQ_F_DRY_RUN;                /* the dry run changes nothing here */
    CHECK_EQ_INT(run(), 0);
    CHECK(memcmp(&real, &g_v, sizeof g_v) == 0);
    /* No rules at all (NULL) is fine. */
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, NULL, &g_grid, &g_v), 0);
    /* A clock slightly behind the frame is not "stale". */
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS - 10 * SEC, &g_rules, &g_grid, &g_v), 0);
    /* Rules that do not match leave the move alone. */
    rules("deny move name=nut\nzone bench closed when hand_present\n"
          "limit place on=bench load<=1\n");
    CHECK_EQ_INT(run(), 0);
    /* `busy` says the job id is real: a held object with no running job names no id (job 0). */
    O_gear->state = ST_HELD;
    g_rq.world.active_job_id = 7;
    CHECK_EQ_INT(run(), EBUSY);
    CHECK_STR_EQ(g_v.why, "gear is already being moved (job 0).\n");
    g_rq.world.busy = 1;
    CHECK_EQ_INT(run(), EBUSY);
    CHECK_STR_EQ(g_v.why, "gear is already being moved (job 7).\n");
}

/* ---- Speed ------------------------------------------------------------------------------- */

static void test_speed(void) {
    world();
    O_gear->fragile = 1;                               /* fragile: 0.25 of full speed */
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    CHECK_NEAR(g_v.speed_frac, WFS_FRAGILE_SPEED_FRAC, 0.0);
    CHECK_NEAR(g_v.speed_frac, 0.25, 0.0);
    world();
    rules("slow any speed<=0.6\n");                    /* a site rule; the gear is not fragile */
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    CHECK_NEAR(g_v.speed_frac, 0.6, 1e-12);
    rules("slow name=bolt speed<=0.2\n");              /* names another object: full speed */
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    CHECK_NEAR(g_v.speed_frac, 1.0, 0.0);
    world();                           /* the slowest of fragile (0.25) and the rule wins */
    O_gear->fragile = 1;
    rules("slow any speed<=0.1\n");
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    CHECK_NEAR(g_v.speed_frac, 0.1, 1e-12);
    rules("slow any speed<=0.6\n");
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    CHECK_NEAR(g_v.speed_frac, 0.25, 0.0);
}

static wfs_object_t *add_crate(void) {              /* 20 x 15 x 7 cm container on the shelf */
    wfs_object_t *c = add_box(EXTRA, SHELF, "crate", 0.20, 0.15, 0.07, 0.30, 0.20, 0.435, 0.3);
    c->container = 1;
    return c;
}

static void test_container(void) {
    /* The crate's floor is at 0.40; a 3 cm bolt on it tops out at 0.43, under the rim (0.47)
     * less the 5 mm rim allowance. It rides along at WFS_LOADED_SPEED_FRAC (0.5). The crate
     * is gripped like any object: its narrowest way across is its 7 cm height, under 8 cm. */
    world();
    add_crate();
    add_box(BOLT, EXTRA, "bolt", 0.04, 0.04, 0.03, 0.30, 0.20, 0.415, 0.2);
    CHECK_EQ_INT(go(EXTRA, BENCH), 0);
    APPROVED();
    CHECK_NEAR(g_v.speed_frac, WFS_LOADED_SPEED_FRAC, 0.0);
    CHECK_NEAR(g_v.speed_frac, 0.5, 0.0);
    AT(0.40, 0.0, 0.335);              /* centre 35 mm above the bench */
    g_sc.objects[1].fragile = 1;       /* a fragile crate: the slower of 0.25 and 0.5 */
    CHECK_EQ_INT(go(EXTRA, BENCH), 0);
    CHECK_NEAR(g_v.speed_frac, 0.25, 0.0);
    /* An empty crate goes at full speed. */
    world();
    add_crate();
    CHECK_EQ_INT(go(EXTRA, BENCH), 0);
    CHECK_NEAR(g_v.speed_frac, 1.0, 0.0);
    /* A tall item sticks out above the rim: it is on top, not inside. */
    world();
    add_crate();
    add_box(BOLT, EXTRA, "tall", 0.04, 0.04, 0.12, 0.30, 0.20, 0.46, 0.2);
    go(EXTRA, BENCH);
    CHECK_EQ_INT(g_v.err, ENOTEMPTY);
    CHECK_STR_EQ(g_v.why, "tall is on top of crate. Move tall first.\n");
}

/* ---- Limits: the value exactly at the limit is allowed ----------------------------------- */

static void test_container_is_gripped_like_anything(void) {
    /* The planner's top-down grasp closes across the object, containers included. A crate
     * 20 x 15 x 12 cm is 120 mm at its narrowest (the 150 mm width and the 120 mm height, the
     * smaller): refused. 7 cm tall it is 70 mm across: allowed. A small tray is allowed. */
    world();
    add_crate()->size[2] = 0.12;
    go(EXTRA, BENCH);
    CHECK_EQ_INT(g_v.err, ERANGE);
    CHECK_EQ_INT(g_v.check_id, WFS_CHECK_GRASPABLE);
    CHECK_STR_EQ(g_v.why, "crate is 120 mm across at its narrowest. The gripper opens to 80 mm.\n");
    world();                           /* 20 cm wide, 30 cm deep, 7 cm tall: 70 mm */
    add_crate()->size[1] = 0.30;
    CHECK_EQ_INT(go(EXTRA, BENCH), 0);
    world();                           /* a squat 12 x 11 x 20 cm box: 110 mm */
    wfs_object_t *c = add_crate();
    c->size[0] = 0.12;
    c->size[1] = 0.11;
    c->size[2] = 0.20;
    go(EXTRA, BENCH);
    CHECK_EQ_INT(g_v.err, ERANGE);
    CHECK_STR_EQ(g_v.why, "crate is 110 mm across at its narrowest. The gripper opens to 80 mm.\n");
    world();                           /* a small tray, 10 x 7 x 5 cm, goes */
    c = add_crate();
    c->size[0] = 0.10;
    c->size[1] = 0.07;
    c->size[2] = 0.05;
    CHECK_EQ_INT(go(EXTRA, BENCH), 0);
}

static void test_edges(void) {
    /* Gripper opening 80 mm: an 80 mm cube goes, an 81 mm cube does not. */
    world();
    O_gear->size[0] = O_gear->size[1] = O_gear->size[2] = 0.08;
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    O_gear->size[0] = O_gear->size[1] = O_gear->size[2] = 0.081;
    CHECK_EQ_INT(go(GEAR, TOTE), ERANGE);
    /* The narrowest way across includes the height: a 12 x 12 x 5 cm plate is gripped across
     * its 5 cm thickness. */
    world();
    O_gear->size[0] = O_gear->size[1] = 0.12;
    O_gear->size[2] = 0.05;
    CHECK_EQ_INT(go(GEAR, BENCH), 0);
    AT(0.40, 0.0, 0.325);
    /* The tote keeps 5 mm to every wall (the rim). A 28 x 18 cm tray leaves 10 mm each side and
     * goes in; at 29.1 cm wide it would leave 4.5 mm and does not. It is a container, so the
     * gripper test does not apply to it. */
    world();
    O_gear->container = 1;
    O_gear->size[0] = 0.28;
    O_gear->size[1] = 0.18;
    O_gear->size[2] = 0.04;
    CHECK_EQ_INT(go(GEAR, TOTE), 0);
    O_gear->size[0] = 0.291;
    CHECK_EQ_INT(go(GEAR, TOTE), ENOSPC);
}

static void test_verdict_is_clean(void) {
    world();
    O_gear->state = ST_HELD;
    go(GEAR, TOTE);
    CHECK_EQ_INT(g_v.err, EBUSY);      /* a refusal carries no pose and full speed */
    CHECK_NEAR(g_v.placement.p[0], 0.0, 0.0);
    CHECK_NEAR(g_v.placement.p[2], 0.0, 0.0);
    CHECK_NEAR(g_v.speed_frac, 1.0, 0.0);
    referee_verdict_t first = g_v;
    go(GEAR, TOTE);
    CHECK(memcmp(&first, &g_v, sizeof g_v) == 0);      /* same request, same verdict */
    CHECK_EQ_INT(referee_judge(NULL, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v), EIO);
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, NULL), EINVAL);
    CHECK_EQ_INT(referee_judge(&g_sc, NULL, NOW_NS, &g_rules, &g_grid, &g_v), EIO);
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, NULL, &g_v), EIO);
}

int main(void) {
    test_into_the_tote();
    test_rotated_tote();
    test_onto_a_place_and_an_object();
    test_modes_and_flags();
    test_speed();
    test_container();
    test_container_is_gripped_like_anything();
    test_edges();
    test_verdict_is_clean();
    return UT_DONE();
}
