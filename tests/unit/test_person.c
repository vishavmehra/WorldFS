// SOURCES: qnx/eyes/person.c qnx/eyes/frame.c qnx/eyes/backproject.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/armmask.c qnx/eyes/color.c qnx/eyes/crop.c qnx/plan/kin.c tests/synth/synth.c
/* tests/unit/test_person.c -- hand and body detection from depth geometry (P1-19).
 *
 * The classifier first, as a table of shapes (every branch and its boundary). Then whole frames
 * from the analytic renderer, with the camera where the real one is (1.1 m over the bench, looking
 * straight down, fovy 55 degrees): the warehouse bench with objects on it, then a forearm and a hand
 * that come in from the picture's edge, a chest that leans in, both at once, a long thin thing
 * that lies in the middle (not a hand), the arm in view (masked), depth noise, and bad input.
 * Tested against the real MuJoCo renders in tests/py/test_person_detect.py. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/person.h"
#include "../synth/synth.h"
#include "math3d.h"
#include "ut.h"

#define W    WFS_CAM_W
#define H    WFS_CAM_H
#define NPIX ((size_t)W * H)
#define MAXP 80

typedef struct {
    synth_prim_t prims[MAXP];
    int          n;
    wfs_place_t  places[WFS_MAX_PLACES];
    uint32_t     nplaces;
    wfs_object_t known[WFS_MAX_OBJECTS];
    uint32_t     nknown;
} world_t;

static uint16_t             g_depth[NPIX];
static wfs_person_scratch_t g_scr;
static wfs_person_t         g_out[WFS_PERSON_MAX];
static wfs_intrinsics_t     g_k;
static wfs_pose_t           g_cam;
static const double ARM_REST[WFS_ARM_NJOINTS] = { 0.0, -0.5, 0.0, -2.2, 0.0, 1.7, 0.785 };

static synth_prim_t box(double w, double d, double h, double x, double y, double z) {
    return (synth_prim_t){ SHAPE_BOX, { w, d, h }, { x, y, z }, 0.0 };
}

static synth_prim_t capsule(const double a[3], const double b[3], double r) {
    return (synth_prim_t){ SYNTH_CAPSULE, { b[0], b[1], b[2] }, { a[0], a[1], a[2] }, r };
}

static void add_place(world_t *w, const char *name, double x, double y, double top, double ex,
                      double ey) {
    wfs_place_t *p = &w->places[w->nplaces];
    memset(p, 0, sizeof *p);
    p->id = ++w->nplaces;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pose.p[0] = x; p->pose.p[1] = y; p->pose.p[2] = top; p->pose.q[0] = 1.0;
    p->extent[0] = ex; p->extent[1] = ey;
}

/* A thing on a support: the prim, and its entry in the known list when known is non-zero. */
static void thing(world_t *w, uint32_t shape, double a, double b, double c, double x, double y,
                  double z, int known) {
    w->prims[w->n++] = (synth_prim_t){ shape, { a, b, c }, { x, y, z }, 0.0 };
    if (known) {
        wfs_object_t *o = &w->known[w->nknown++];
        memset(o, 0, sizeof *o);
        o->id = w->nknown;
        o->shape = shape;
        o->size[0] = a; o->size[1] = b; o->size[2] = c;
        o->pose.p[0] = x; o->pose.p[1] = y; o->pose.p[2] = z; o->pose.q[0] = 1.0;
        o->state = ST_RESTING;
    }
}

/* The bench, the shelf, two totes and objects on all of them. With known == 0 the objects are
 * rendered but not in the tracker's list: things nobody has named yet. */
static void bench(world_t *w, int known) {
    memset(w, 0, sizeof *w);
    w->prims[w->n++] = box(1.02, 1.40, 0.04, 0.31, 0.0, -0.02);
    add_place(w, "bench", 0.31, 0.0, 0.0, 1.02, 1.40);
    add_place(w, "lower", 0.61, 0.0, 0.05, 0.12, 0.76);
    w->prims[w->n++] = box(0.12, 0.76, 0.05, 0.61, 0.0, 0.025);
    thing(w, SHAPE_BOX, 0.10, 0.08, 0.08, 0.61, 0.30, 0.09, known);       /* the motor     */
    thing(w, SHAPE_CYLINDER, 0.03, 0.03, 0.10, 0.61, -0.30, 0.10, known); /* the bottle    */
    thing(w, SHAPE_SPHERE, 0.03, 0.03, 0.03, 0.30, 0.45, 0.03, known);    /* the bearing   */
    thing(w, SHAPE_BOX, 0.12, 0.08, 0.05, 0.25, -0.30, 0.025, known);     /* a loose box   */
}

static void render(const world_t *w, double noise_m) {
    synth_render_depth(g_depth, NULL, W, H, &g_k, &g_cam, w->prims, w->n, noise_m, 1);
}

static int find(const world_t *w, const double *arm_q, int use_known, int max) {
    wfs_frame_in_t in;
    memset(&in, 0, sizeof in);
    in.depth_mm = g_depth;
    in.w = W;
    in.h = H;
    in.k = g_k;
    in.cam_to_bench = g_cam;
    in.arm_q = arm_q;
    in.places = w->places;
    in.n_places = w->nplaces;
    in.seed = 5;
    memset(g_out, 0, sizeof g_out);
    return person_find(&in, use_known ? w->known : NULL, use_known ? w->nknown : 0, &g_scr,
                       g_out, max);
}

static int count_kind(int n, person_kind_e k) {
    int c = 0;
    for (int i = 0; i < n; i++) {
        c += g_out[i].kind == (uint32_t)k;
    }
    return c;
}

/* A forearm of radius r that lies at height z from (x, y0) to (x, y1), and a hand at its end. */
static void forearm(world_t *w, double x, double y0, double y1, double z) {
    const double a[3] = { x, y0, z }, b[3] = { x, y1, z };
    w->prims[w->n++] = capsule(a, b, 0.035);
    w->prims[w->n++] = box(0.10, 0.12, 0.05, x, y1 + (y1 > y0 ? 0.04 : -0.04), z);
}

static wfs_person_t shape(double len, double wid, double top, double area, int edge) {
    wfs_person_t c;
    memset(&c, 0, sizeof c);
    c.length_m = len; c.width_m = wid; c.top_m = top; c.area_m2 = area; c.at_edge = (uint8_t)edge;
    return c;
}

static void test_classify(void) {
    wfs_person_t hand = shape(0.30, 0.09, 0.08, 0.027, 1);
    CHECK_EQ_INT(person_classify(&hand), PERSON_HAND);
    CHECK_EQ_INT(person_classify(NULL), PERSON_NONE);
    wfs_person_t inside = hand;
    inside.at_edge = 0;
    CHECK_EQ_INT(person_classify(&inside), PERSON_NONE);          /* an object stays inside */

    wfs_person_t short_one = shape(WFS_PERSON_HAND_LEN_MIN_M - 0.01, 0.05, 0.05, 0.006, 1);
    CHECK_EQ_INT(person_classify(&short_one), PERSON_NONE);       /* a corner cut by the edge */
    wfs_person_t just_long = shape(WFS_PERSON_HAND_LEN_MIN_M, 0.05, 0.05, 0.006, 1);
    CHECK_EQ_INT(person_classify(&just_long), PERSON_HAND);
    wfs_person_t wide = shape(0.40, WFS_PERSON_HAND_WID_MAX_M + 0.01, 0.08, 0.06, 1);
    CHECK_EQ_INT(person_classify(&wide), PERSON_NONE);            /* wide, low, not large enough */
    wfs_person_t fat_ok = shape(0.40, WFS_PERSON_HAND_WID_MAX_M, 0.08, 0.04, 1);
    CHECK_EQ_INT(person_classify(&fat_ok), PERSON_HAND);
    wfs_person_t round = shape(0.14, 0.13, 0.08, 0.015, 1);
    CHECK_EQ_INT(person_classify(&round), PERSON_NONE);           /* not elongated */
    wfs_person_t high = shape(0.30, 0.09, WFS_PERSON_HAND_TOP_MAX_M + 0.01, 0.027, 1);
    CHECK_EQ_INT(person_classify(&high), PERSON_NONE);
    wfs_person_t zero_w = shape(0.30, 0.0, 0.08, 0.027, 1);
    CHECK_EQ_INT(person_classify(&zero_w), PERSON_NONE);

    wfs_person_t body = shape(0.40, 0.30, 0.35, 0.12, 1);
    CHECK_EQ_INT(person_classify(&body), PERSON_BODY);
    wfs_person_t body_wide = shape(0.60, WFS_PERSON_BODY_WID_M, 0.08, WFS_PERSON_BODY_AREA_M2, 1);
    CHECK_EQ_INT(person_classify(&body_wide), PERSON_BODY);       /* low but wide and large */
    wfs_person_t body_tall = shape(0.30, 0.17, WFS_PERSON_BODY_TOP_M, 0.06, 1);
    CHECK_EQ_INT(person_classify(&body_tall), PERSON_BODY);
    wfs_person_t small_tall = shape(0.20, 0.15, 0.40, WFS_PERSON_BODY_AREA_M2 - 0.01, 1);
    CHECK_EQ_INT(person_classify(&small_tall), PERSON_NONE);      /* a tall thing, too small */
    wfs_person_t body_inside = body;
    body_inside.at_edge = 0;
    CHECK_EQ_INT(person_classify(&body_inside), PERSON_NONE);
}

static void test_bad_arguments(void) {
    world_t *w = &(world_t){ 0 };
    bench(w, 1);
    render(w, 0.0);
    wfs_frame_in_t in;
    memset(&in, 0, sizeof in);
    in.depth_mm = g_depth; in.w = W; in.h = H; in.k = g_k; in.cam_to_bench = g_cam;
    in.places = w->places; in.n_places = w->nplaces;
    CHECK_EQ_INT(person_find(NULL, NULL, 0, &g_scr, g_out, 4), -1);
    CHECK_EQ_INT(person_find(&in, NULL, 0, NULL, g_out, 4), -1);
    CHECK_EQ_INT(person_find(&in, NULL, 0, &g_scr, NULL, 4), -1);
    CHECK_EQ_INT(person_find(&in, NULL, 0, &g_scr, g_out, 0), -1);
    CHECK_EQ_INT(person_find(&in, NULL, 0, &g_scr, g_out, -3), -1);
    wfs_frame_in_t bad = in;
    bad.w = W - 1;
    CHECK_EQ_INT(person_find(&bad, NULL, 0, &g_scr, g_out, 4), -1);
    bad = in;
    bad.depth_mm = NULL;
    CHECK_EQ_INT(person_find(&bad, NULL, 0, &g_scr, g_out, 4), -1);
    bad = in;
    bad.k.fx = NAN;
    CHECK_EQ_INT(person_find(&bad, NULL, 0, &g_scr, g_out, 4), -1);
    bad = in;
    bad.k.cx = 5000.0;
    CHECK_EQ_INT(person_find(&bad, NULL, 0, &g_scr, g_out, 4), -1);
    /* A tracked object with NaN numbers is ignored, not trusted and not a crash. */
    wfs_object_t junk[2];
    memset(junk, 0, sizeof junk);
    junk[0].size[0] = NAN; junk[0].size[1] = NAN; junk[0].size[2] = NAN;
    junk[1].size[0] = 1e300; junk[1].size[1] = 1e300; junk[1].size[2] = 1e300;
    junk[1].pose.p[2] = NAN;
    CHECK(person_find(&in, junk, 2, &g_scr, g_out, 4) >= 0);
    /* No depth at all: no support, no components. */
    static uint16_t empty[NPIX];
    in.depth_mm = empty;
    CHECK_EQ_INT(person_find(&in, NULL, 0, &g_scr, g_out, 4), 0);
}

static void test_empty_bench(void) {
    world_t *w = &(world_t){ 0 };
    bench(w, 1);
    render(w, 0.0);
    int n = find(w, NULL, 1, WFS_PERSON_MAX);
    CHECK_EQ_INT(n, 0);                                   /* known objects are cut out */

    bench(w, 0);                                          /* the same things, unnamed */
    render(w, 0.0);
    n = find(w, NULL, 0, WFS_PERSON_MAX);
    CHECK_EQ_INT(n, 2);        /* the box and the motor: the others are under MIN_AREA_M2 */
    CHECK_EQ_INT(count_kind(n, PERSON_HAND) + count_kind(n, PERSON_BODY), 0);
    for (int i = 0; i < n; i++) {
        CHECK_EQ_INT(g_out[i].at_edge, 0);                /* none reaches the edge */
        CHECK(g_out[i].area_m2 >= WFS_PERSON_MIN_AREA_M2);
        if (i > 0) {
            CHECK(g_out[i - 1].area_m2 >= g_out[i].area_m2);   /* biggest first */
        }
    }
    CHECK(g_out[0].pts > 1000 && g_out[1].pts > 1000);
}

static void test_hand(void) {
    world_t *w = &(world_t){ 0 };
    bench(w, 1);
    forearm(w, 0.10, -1.05, -0.45, 0.07);                 /* from beyond the right-hand edge */
    render(w, 0.0);
    int n = find(w, NULL, 1, WFS_PERSON_MAX);
    CHECK_EQ_INT(n, 1);
    CHECK_EQ_INT(g_out[0].kind, PERSON_HAND);
    CHECK_EQ_INT(g_out[0].at_edge, 1);
    CHECK(g_out[0].centre[1] < -0.45 && g_out[0].centre[1] > -0.80);
    CHECK_NEAR(g_out[0].centre[0], 0.10, 0.03);
    CHECK(g_out[0].length_m > 0.25 && g_out[0].length_m < 0.45);
    CHECK(g_out[0].width_m > 0.05 && g_out[0].width_m <= WFS_PERSON_HAND_WID_MAX_M);
    CHECK(fabs(g_out[0].axis[1]) > 0.95);                 /* it lies along y */
    CHECK_NEAR(hypot(g_out[0].axis[0], g_out[0].axis[1]), 1.0, 1e-9);
    CHECK(g_out[0].top_m > 0.05 && g_out[0].top_m < 0.14);
    CHECK(g_out[0].pts > 2000);

    /* The same, from the other side, further along x, among objects nobody has named. */
    bench(w, 0);
    forearm(w, 0.45, 1.05, 0.50, 0.09);
    render(w, 0.0);
    n = find(w, NULL, 0, WFS_PERSON_MAX);
    CHECK_EQ_INT(n, 3);                                   /* the hand, the box and the motor */
    CHECK_EQ_INT(count_kind(n, PERSON_HAND), 1);
    CHECK_EQ_INT(count_kind(n, PERSON_BODY), 0);
    CHECK(g_out[0].kind == PERSON_HAND && g_out[0].centre[1] > 0.4);

    /* A small hand-held object in the fingers does not change what it is. */
    bench(w, 1);
    forearm(w, 0.10, -1.05, -0.45, 0.07);
    thing(w, SHAPE_BOX, 0.04, 0.04, 0.04, 0.10, -0.40, 0.07, 0);
    render(w, 0.0);
    n = find(w, NULL, 1, WFS_PERSON_MAX);
    CHECK_EQ_INT(count_kind(n, PERSON_HAND), 1);
}

static void test_body_and_both(void) {
    world_t *w = &(world_t){ 0 };
    bench(w, 1);
    w->prims[w->n++] = box(0.30, 0.40, 0.20, 0.30, -0.45, 0.20);   /* a chest over the right edge */
    render(w, 0.0);
    int n = find(w, NULL, 1, WFS_PERSON_MAX);
    CHECK_EQ_INT(n, 1);
    CHECK_EQ_INT(g_out[0].kind, PERSON_BODY);
    CHECK_EQ_INT(g_out[0].at_edge, 1);
    CHECK(g_out[0].top_m > 0.15);

    forearm(w, 0.10, 1.05, 0.50, 0.07);                            /* and a hand from the left */
    render(w, 0.0);
    n = find(w, NULL, 1, WFS_PERSON_MAX);
    CHECK_EQ_INT(n, 2);
    CHECK_EQ_INT(count_kind(n, PERSON_BODY), 1);
    CHECK_EQ_INT(count_kind(n, PERSON_HAND), 1);
    CHECK(g_out[0].area_m2 >= g_out[1].area_m2);
    CHECK_EQ_INT(g_out[0].kind, PERSON_BODY);                      /* the bigger first */

    n = find(w, NULL, 1, 1);

    CHECK_EQ_INT(n, 1);
    CHECK_EQ_INT(g_out[0].kind, PERSON_BODY);
}

static void test_not_a_person(void) {
    world_t *w = &(world_t){ 0 };
    bench(w, 1);
    /* A long thin thing lying in the middle of the bench, not named: not at the edge. */
    w->prims[w->n++] = box(0.03, 0.26, 0.03, 0.20, 0.10, 0.015);
    render(w, 0.0);
    int n = find(w, NULL, 1, WFS_PERSON_MAX);
    CHECK_EQ_INT(n, 1);
    CHECK_EQ_INT(g_out[0].kind, PERSON_NONE);
    CHECK_EQ_INT(g_out[0].at_edge, 0);
    CHECK(g_out[0].length_m > 0.24 && g_out[0].width_m < 0.06);

    /* The documented limit: the same thing laid across the picture's edge is a hand to it. */
    w->prims[w->n++] = box(0.03, 0.40, 0.12, 0.20, -0.62, 0.06);  /* top in view to the edge */
    w->prims[w->n++] = box(0.03, 0.40, 0.03, 0.20, -0.62, 0.015);
    render(w, 0.0);
    n = find(w, NULL, 1, WFS_PERSON_MAX);
    CHECK_EQ_INT(count_kind(n, PERSON_HAND), 1);

    /* A person wholly outside the picture is not seen. */
    bench(w, 1);
    forearm(w, 0.10, -1.60, -1.00, 0.07);
    render(w, 0.0);
    CHECK_EQ_INT(find(w, NULL, 1, WFS_PERSON_MAX), 0);
}

static void test_arm_and_noise(void) {
    world_t *w = &(world_t){ 0 };
    bench(w, 1);
    wfs_capsule_t caps[WFS_FRAME_ARM_NCAPS];
    CHECK_EQ_INT(frame_arm_capsules(ARM_REST, caps, WFS_FRAME_ARM_NCAPS), WFS_FRAME_ARM_NCAPS);
    for (int i = 0; i < WFS_FRAME_ARM_NCAPS; i++) {
        w->prims[w->n++] = capsule(caps[i].a, caps[i].b, caps[i].r);
    }
    render(w, 0.0);
    int n = find(w, ARM_REST, 1, WFS_PERSON_MAX);
    CHECK_EQ_INT(count_kind(n, PERSON_HAND) + count_kind(n, PERSON_BODY), 0);

    bench(w, 1);
    forearm(w, 0.10, -1.05, -0.45, 0.07);
    render(w, 0.002);                                              /* 2 mm of depth noise */
    n = find(w, NULL, 1, WFS_PERSON_MAX);
    CHECK_EQ_INT(count_kind(n, PERSON_HAND), 1);
    CHECK_EQ_INT(count_kind(n, PERSON_BODY), 0);
}

static void test_deterministic(void) {
    world_t *w = &(world_t){ 0 };
    bench(w, 1);
    forearm(w, 0.10, -1.05, -0.45, 0.07);
    render(w, 0.001);
    int n1 = find(w, NULL, 1, WFS_PERSON_MAX);
    wfs_person_t first[WFS_PERSON_MAX];
    memcpy(first, g_out, sizeof first);
    int n2 = find(w, NULL, 1, WFS_PERSON_MAX);
    CHECK_EQ_INT(n1, n2);
    CHECK(memcmp(first, g_out, sizeof first) == 0);
}

int main(void) {
    const double f = (0.5 * H) / tan(27.5 * WFS_GEOM_PI / 180.0);
    g_k = (wfs_intrinsics_t){ f, f, 0.5 * W - 0.5, 0.5 * H - 0.5 };
    /* Camera x right = -y, camera y down = -x, optical axis down: a half turn about (1, -1, 0). */
    g_cam = (wfs_pose_t){ { 0.32, 0.0, 1.1 },
                          { 0.0, 0.70710678118654752, -0.70710678118654752, 0.0 } };
    test_classify();
    test_bad_arguments();
    test_empty_bench();
    test_hand();
    test_body_and_both();
    test_not_a_person();
    test_arm_and_noise();
    test_deterministic();
    return UT_DONE();
}
