// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_referee_height.c -- D-117: an object whose height is unknown (the camera gave no
 * depth, shm.h height_unknown) never lets a check approve something because it looks short.
 * Four places in the referee: a container whose opening depth is unknown (nothing goes in), an
 * object whose top is unknown (nothing is stacked on it), the mover whose height is only a bound
 * (the fit refusal says so, not "250 mm tall"), and the grasp (size[2] never decides it). Each
 * case has a control with the flag off, so the refusal is the flag's doing. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "config.h"
#include "ut.h"

#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)

enum { SHELF = 1, TOTE = 2, BENCH = 3 };
enum { GEAR = 10, HOLDER = 11 };

static wfs_scene_t g_sc;
static placement_grid_t g_grid;
static referee_request_t g_rq;
static referee_verdict_t g_v;

static void add_place(uint32_t id, const char *name, double x, double y, int container) {
    wfs_place_t *p = &g_sc.places[g_sc.n_places++];
    memset(p, 0, sizeof *p);
    p->id = id;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pose.p[0] = x;
    p->pose.p[1] = y;
    p->pose.p[2] = 0.30;
    p->pose.q[0] = 1.0;
    p->extent[0] = 0.40;
    p->extent[1] = 0.30;
    p->is_container = container;
    if (container) {
        p->opening[0] = 0.30;
        p->opening[1] = 0.20;
        p->opening[2] = 0.10;
    }
}

/* A box standing on the shelf (top at z 0.30): w x d x h, centre at the bottom plus h / 2. */
static wfs_object_t *add_box(uint32_t id, const char *name, double x, double w, double d,
                             double h) {
    wfs_object_t *o = &g_sc.objects[g_sc.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->parent_id = SHELF;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", name);
    o->shape = SHAPE_BOX;
    o->size[0] = w;
    o->size[1] = d;
    o->size[2] = h;
    o->pose.p[0] = x;
    o->pose.p[1] = 0.20;
    o->pose.p[2] = 0.30 + 0.5 * h;
    o->pose.q[0] = 1.0;
    o->pos_var = 1e-6;
    o->mass_kg = 0.2;
    o->mass_src = MASS_MEASURED;
    o->confidence = 0.9f;
    o->state = ST_RESTING;
    o->t_first_ns = o->t_seen_ns = NOW_NS - SEC / 5;
    return o;
}

/* The camera gave where it stands and how wide it is: size[2] is the bound, the centre sits half
 * the bound above the bottom (shm.h). */
static void lose_height(wfs_object_t *o) {
    o->height_unknown = 1;
    o->size[2] = WFS_OBJ_MAX_M;
    o->pose.p[2] = 0.30 + 0.5 * WFS_OBJ_MAX_M;
}

static void world(void) {
    memset(&g_sc, 0, sizeof g_sc);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.t_frame_ns = NOW_NS - SEC / 10;
    add_place(SHELF, "shelf", 0.30, 0.20, 0);
    add_place(TOTE, "1042", 0.20, -0.30, 1);
    add_place(BENCH, "bench", 0.60, 0.20, 0);
    add_box(GEAR, "gear", 0.20, 0.04, 0.04, 0.04);
}

static int go(uint32_t obj, uint32_t dst) {
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = obj;
    g_rq.msg.dst_id = dst;
    g_rq.msg.uid = 1001;
    g_rq.msg.gid = 100;
    g_rq.world.act = 1;
    return referee_judge(&g_sc, &g_rq, NOW_NS, NULL, &g_grid, &g_v);
}

static void test_the_mover_has_a_bound_not_a_height(void) {
    world();
    CHECK_EQ_INT(go(GEAR, TOTE), 0);                   /* known 4 cm: goes in the 10 cm tote */
    lose_height(&g_sc.objects[0]);
    CHECK_EQ_INT(go(GEAR, TOTE), ENOSPC);              /* bound 25 cm: refused, and says why */
    CHECK_STR_EQ(g_v.check, "fit");
    CHECK_STR_EQ(g_v.why, "gear was seen by a camera without depth, so its height is unknown; "
                          "fitting it into a container is refused to be safe.\n");
    world();                                           /* a MEASURED 25 cm keeps its old sentence */
    g_sc.objects[0].size[2] = WFS_OBJ_MAX_M;
    CHECK_EQ_INT(go(GEAR, TOTE), ENOSPC);
    CHECK_STR_EQ(g_v.check, "fit");
    CHECK_STR_EQ(g_v.why, "gear is 250 mm tall. 1042 holds items up to 100 mm.\n");
    world();                       /* on a flat place the bound is 25 cm: a 4 cm gear would */
    lose_height(&g_sc.objects[0]); /* topple (it needs 15% of 25 cm = 38 mm each side) */
    CHECK_EQ_INT(go(GEAR, BENCH), ENOSPC);
    CHECK_STR_EQ(g_v.check, "stability");
    CHECK_STR_EQ(g_v.why, "gear was seen by a camera without depth, so its height is unknown; "
                          "standing it on a surface is refused to be safe.\n");
    world();                       /* 7.8 cm wide stands even at the bound (39 mm): allowed */
    g_sc.objects[0].size[0] = g_sc.objects[0].size[1] = 0.078;
    lose_height(&g_sc.objects[0]);
    CHECK_EQ_INT(go(GEAR, BENCH), 0);
    CHECK_NEAR(g_v.placement.p[2], 0.30 + 0.5 * WFS_OBJ_MAX_M, 1e-9);   /* bottom on the bench */
}

static void test_no_depth_container_takes_nothing(void) {
    world();
    wfs_object_t *holder = add_box(HOLDER, "holder", 0.35, 0.20, 0.15, 0.07);
    holder->container = 1;
    CHECK_EQ_INT(go(GEAR, HOLDER), 0);                 /* control: a 7 cm container takes it */
    lose_height(holder);
    CHECK_EQ_INT(go(GEAR, HOLDER), ENOSPC);            /* depth of the opening unknown */
    CHECK_STR_EQ(g_v.check, "fit");
    CHECK_STR_EQ(g_v.why, "shelf/holder was seen by a camera without depth, so its height is "
                          "unknown; placing anything in it is refused to be safe.\n");
}

static void test_no_depth_object_is_no_support(void) {
    world();
    wfs_object_t *block = add_box(HOLDER, "block", 0.35, 0.20, 0.20, 0.10);
    CHECK_EQ_INT(go(GEAR, HOLDER), 0);                 /* control: a 4 cm gear on a 20 cm block */
    lose_height(block);
    CHECK_EQ_INT(go(GEAR, HOLDER), ENOSPC);            /* its top is unknown */
    CHECK_STR_EQ(g_v.check, "stability");
    CHECK_STR_EQ(g_v.why, "shelf/block was seen by a camera without depth, so its height is "
                          "unknown; stacking onto it is refused to be safe.\n");
}

static void test_size_never_decides_the_grasp(void) {
    world();
    wfs_object_t *g = &g_sc.objects[0];
    g->size[0] = g->size[1] = 0.09;                    /* wider than the 80 mm gripper */
    g->size[2] = 0.05;
    g->pose.p[2] = 0.30 + 0.025;
    CHECK_EQ_INT(go(GEAR, BENCH), 0);                  /* control: 50 mm tall is its narrow way */
    g->height_unknown = 1;                             /* size[2] is not a measurement: refuse */
    CHECK_EQ_INT(go(GEAR, BENCH), ERANGE);
    CHECK_STR_EQ(g_v.check, "graspable");
    CHECK_STR_EQ(g_v.why, "gear is 90 mm across at its narrowest. The gripper opens to 80 mm.\n");
}

int main(void) {
    test_the_mover_has_a_bound_not_a_height();
    test_no_depth_container_takes_nothing();
    test_no_depth_object_is_no_support();
    test_size_never_decides_the_grasp();
    return UT_DONE();
}
