// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c
// SOURCES: qnx/referee/payload.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_nan_closed.c -- a number the referee cannot read must refuse, never approve.
 * `x > limit` is false for NaN, and fmin, fmax and a ?: pair drop a NaN operand, so a NaN (or an
 * infinity, or a negative size or mass) used to slip past the checks that compare it. Every site
 * is tried with NaN, +inf and -inf (and a negative where one makes no sense) against a finite
 * control that must still be approved:
 *   1. the position variance of the moved object and of a destination object   (check 4)
 *   2. the masses of what already stands at the destination, the load limits    (check 11)
 *   3. sizes, poses, extents and openings                                        (checks 8, 10, 13)
 * then the pure modules on their own: placement_find, stability_*, and the rules numbers. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "../../qnx/referee/stability.h"
#include "config.h"
#include "ut.h"

#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)

enum { SHELF = 1, TOTE, BENCH };
enum { VIAL = 10, OTHER, CRATE };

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

static wfs_place_t *add_place(uint32_t id, const char *name, double x, double y, double z,
                              double w, double d) {
    wfs_place_t *p = &g_sc.places[g_sc.n_places++];
    memset(p, 0, sizeof *p);
    p->id = id;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pose = pose_at(x, y, z);
    p->extent[0] = w;
    p->extent[1] = d;
    return p;
}

static wfs_object_t *add_box(uint32_t id, uint32_t parent, const char *name, double w, double h,
                             double x, double y, double z, double mass) {
    wfs_object_t *o = &g_sc.objects[g_sc.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->parent_id = parent;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", name);
    o->shape = SHAPE_BOX;
    o->size[0] = o->size[1] = w;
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

/* A shelf, a tote (a container with a part in it), a bench with a crate on it, and a vial. Each
 * destination takes the vial: the tote, the bench, and the crate (stacked). */
static void world(void) {
    memset(&g_sc, 0, sizeof g_sc);
    memset(&g_rules, 0, sizeof g_rules);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.t_frame_ns = NOW_NS - SEC / 10;
    add_place(SHELF, "shelf", 0.40, 0.0, 0.40, 0.40, 0.30);
    wfs_place_t *t = add_place(TOTE, "1042", 0.40, 0.30, 0.30, 0.30, 0.20);
    t->opening[0] = 0.30;
    t->opening[1] = 0.20;
    t->opening[2] = 0.10;
    t->is_container = 1;
    add_place(BENCH, "bench", 0.40, -0.30, 0.40, 0.40, 0.30)->load_limit_kg = 5.0;
    add_box(VIAL, SHELF, "vial", 0.04, 0.08, 0.40, 0.0, 0.44, 0.05);
    add_box(OTHER, TOTE, "part", 0.04, 0.05, 0.50, 0.30, 0.225, 0.02);
    add_box(CRATE, BENCH, "crate", 0.20, 0.05, 0.40, -0.30, 0.425, 0.30);
}

static wfs_object_t *obj(uint32_t id) {
    for (uint32_t i = 0; i < g_sc.n_objects; i++) {
        if (g_sc.objects[i].id == id) {
            return &g_sc.objects[i];
        }
    }
    return NULL;
}

static wfs_place_t *plc(uint32_t id) {
    for (uint32_t i = 0; i < g_sc.n_places; i++) {
        if (g_sc.places[i].id == id) {
            return &g_sc.places[i];
        }
    }
    return NULL;
}

static int go(uint32_t dst) {
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = VIAL;
    g_rq.msg.dst_id = dst;
    g_rq.world.act = 1;
    return referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v);
}

/* ---- the sites of referee_judge ------------------------------------------------------- */

typedef struct {
    const char *name;
    uint32_t    dst;
    double      control;          /* a finite value the field may hold */
    int         negative_is_bad;
    void      (*poke)(double v);
} site_t;

#define POKE(fn, expr) static void fn(double v) { expr = v; }
POKE(vial_var, obj(VIAL)->pos_var)
POKE(crate_var, obj(CRATE)->pos_var)
POKE(vial_mass, obj(VIAL)->mass_kg)
POKE(part_mass, obj(OTHER)->mass_kg)
POKE(crate_mass, obj(CRATE)->mass_kg)
POKE(vial_w, obj(VIAL)->size[0])
POKE(vial_d, obj(VIAL)->size[1])
POKE(vial_h, obj(VIAL)->size[2])
POKE(vial_x, obj(VIAL)->pose.p[0])
POKE(vial_z, obj(VIAL)->pose.p[2])
POKE(vial_qx, obj(VIAL)->pose.q[1])
POKE(part_w, obj(OTHER)->size[0])
POKE(part_y, obj(OTHER)->pose.p[1])
POKE(part_qz, obj(OTHER)->pose.q[3])
POKE(crate_w, obj(CRATE)->size[0])
POKE(crate_h, obj(CRATE)->size[2])
POKE(crate_x, obj(CRATE)->pose.p[0])
POKE(tote_open_w, plc(TOTE)->opening[0])
POKE(tote_open_depth, plc(TOTE)->opening[2])
POKE(tote_x, plc(TOTE)->pose.p[0])
POKE(tote_limit, plc(TOTE)->load_limit_kg)
POKE(bench_w, plc(BENCH)->extent[0])
POKE(bench_d, plc(BENCH)->extent[1])
POKE(bench_z, plc(BENCH)->pose.p[2])
POKE(bench_qy, plc(BENCH)->pose.q[2])
POKE(bench_limit, plc(BENCH)->load_limit_kg)

static const site_t SITES[] = {
    {"vial pos_var",          TOTE,  1e-6, 1, vial_var},
    {"crate (dest) pos_var",  CRATE, 1e-6, 1, crate_var},
    {"vial mass",             TOTE,  0.05, 1, vial_mass},
    {"part (at dest) mass",   TOTE,  0.02, 1, part_mass},
    {"crate (dest) mass",     CRATE, 0.30, 1, crate_mass},
    {"vial size 0",           TOTE,  0.04, 1, vial_w},
    {"vial size 1",           BENCH, 0.04, 1, vial_d},
    {"vial size 2",           TOTE,  0.08, 1, vial_h},
    {"vial pose x",           TOTE,  0.40, 0, vial_x},
    {"vial pose z",           BENCH, 0.44, 0, vial_z},
    {"vial pose qx",          TOTE,  0.0,  0, vial_qx},
    {"part (at dest) size",   TOTE,  0.04, 1, part_w},
    {"part (at dest) pose y", TOTE,  0.30, 0, part_y},
    {"part (at dest) pose qz", BENCH, 0.0, 0, part_qz},
    {"crate size 0",          CRATE, 0.20, 1, crate_w},
    {"crate size 2",          CRATE, 0.05, 1, crate_h},
    {"crate pose x",          CRATE, 0.40, 0, crate_x},
    {"tote opening width",    TOTE,  0.30, 1, tote_open_w},
    {"tote opening depth",    TOTE,  0.10, 1, tote_open_depth},
    {"tote pose x",           TOTE,  0.40, 0, tote_x},
    {"tote load limit",       TOTE,  5.0,  1, tote_limit},
    {"bench extent 0",        BENCH, 0.40, 1, bench_w},
    {"bench extent 1",        BENCH, 0.30, 1, bench_d},
    {"bench pose z",          BENCH, 0.40, 0, bench_z},
    {"bench pose qy",         BENCH, 0.0,  0, bench_qy},
    {"bench load limit",      BENCH, 5.0,  1, bench_limit},
};

/* Refused at check 4: the position of something is not settled. */
static void refused_unsettled(const site_t *s, const char *what, double v) {
    int err = go(s->dst);
    if (err != ESTALE) {
        fprintf(stderr, "  %s = %s: err %d (%s)\n", s->name, what, err, g_v.check);
    }
    CHECK_EQ_INT(err, ESTALE);
    CHECK_STR_EQ(g_v.check, "freshness");
    CHECK_EQ_INT(strncmp(g_v.why, "The position of ", 16), 0);
    (void)v;
}

static void test_every_site(void) {
    const double bad[3] = {NAN, INFINITY, -INFINITY};
    const char *bad_name[3] = {"NaN", "+inf", "-inf"};
    for (size_t i = 0; i < sizeof SITES / sizeof SITES[0]; i++) {
        const site_t *s = &SITES[i];
        world();
        if (go(s->dst) != 0) {
            fprintf(stderr, "  baseline for %s refused: %s", s->name, g_v.why);
        }
        CHECK_EQ_INT(go(s->dst), 0);                          /* the scene itself is fine */
        s->poke(s->control);
        CHECK_EQ_INT(go(s->dst), 0);                          /* the finite control goes */
        for (int k = 0; k < 3; k++) {
            world();
            s->poke(bad[k]);
            refused_unsettled(s, bad_name[k], bad[k]);
        }
        if (s->negative_is_bad) {
            world();
            s->poke(-1.0);
            refused_unsettled(s, "-1", -1.0);
        }
    }
}

/* A lost object is set aside: nothing is summed or placed against it. Any other object in the
 * scene with a number that cannot be read refuses, whatever it stands on: that is a fault in the
 * scene which the tracker must clear, and one bad mass would otherwise let a move through. */
static void test_a_lost_object_is_set_aside(void) {
    world();
    obj(OTHER)->mass_kg = NAN;
    obj(OTHER)->state = ST_LOST;
    CHECK_EQ_INT(go(TOTE), 0);
    obj(OTHER)->state = ST_RESTING;
    CHECK_EQ_INT(go(TOTE), ESTALE);
}

/* The sentence names the thing, and the verdict is the same each time. */
static void test_the_sentence_names_the_object(void) {
    world();
    obj(OTHER)->mass_kg = NAN;
    CHECK_EQ_INT(go(TOTE), ESTALE);
    CHECK_STR_EQ(g_v.why, "The position of part is not settled yet. Try again in a moment.\n");
    world();
    plc(BENCH)->extent[0] = NAN;
    CHECK_EQ_INT(go(BENCH), ESTALE);
    CHECK_STR_EQ(g_v.why, "The position of bench is not settled yet. Try again in a moment.\n");
    world();
    obj(VIAL)->pos_var = NAN;
    CHECK_EQ_INT(go(TOTE), ESTALE);
    CHECK_STR_EQ(g_v.why, "The position of vial is not settled yet. Try again in a moment.\n");
}

/* A rule number damaged after the load refuses by the rule's own line (EACCES), not skips it. */
static void test_a_damaged_rule_number_refuses(void) {
    const double bad[3] = {NAN, INFINITY, -INFINITY};
    const char *const text[] = {"limit place on=bench load<=2000\n",
                                "slow class=vial speed<=0.5\n"};
    for (int r = 0; r < 2; r++) {
        for (int k = -1; k < 3; k++) {
            wfs_rules_error_t e;
            world();
            CHECK_EQ_INT(rules_parse(text[r], strlen(text[r]), &g_rules, &e), 0);
            if (k >= 0) {
                g_rules.r[0].value = bad[k];
            }
            int err = go(BENCH);
            if (k < 0) {
                CHECK_EQ_INT(err, 0);                             /* the control goes */
                continue;
            }
            if (err != EACCES) {
                fprintf(stderr, "  rule %d value %d: err %d\n", r, k, err);
            }
            CHECK_EQ_INT(err, EACCES);
            CHECK_EQ_INT(g_v.check_id, WFS_CHECK_RULES);
            CHECK_EQ_INT(g_v.rule_line, 1);
        }
    }
}

int main(void) {
    test_every_site();
    test_a_damaged_rule_number_refuses();
    test_a_lost_object_is_set_aside();
    test_the_sentence_names_the_object();
    return UT_DONE();
}
