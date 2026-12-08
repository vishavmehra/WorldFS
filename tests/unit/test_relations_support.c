// SOURCES: qnx/scene/relations.c
/* tests/unit/test_relations_support.c -- "on" and "in" relations and their tie-breaks. */
#include <string.h>

#include "../../qnx/scene/relations.h"
#include "ut.h"

static wfs_place_t make_place(uint32_t id, double x, double y, double top, double w, double d) {
    wfs_place_t p;
    memset(&p, 0, sizeof p);
    p.id = id;
    p.pose.p[0] = x; p.pose.p[1] = y; p.pose.p[2] = top;
    p.pose.q[0] = 1.0;
    p.extent[0] = w; p.extent[1] = d;
    return p;
}

/* Box w x d x h with its BOTTOM at z_bottom. */
static wfs_object_t make_box(uint32_t id, double x, double y, double z_bottom,
                             double w, double d, double h) {
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    o.id = id;
    o.shape = SHAPE_BOX;
    o.size[0] = w; o.size[1] = d; o.size[2] = h;
    o.pose.p[0] = x; o.pose.p[1] = y; o.pose.p[2] = z_bottom + 0.5 * h;
    o.pose.q[0] = 1.0;
    o.state = ST_RESTING;
    return o;
}

#define BENCH_ID 1u

static wfs_place_t bench(void) { return make_place(BENCH_ID, 0.5, 0.0, 0.0, 1.0, 0.6); }

static uint32_t parent_of(wfs_object_t *objs, uint32_t n, const wfs_place_t *pl, uint32_t np,
                          uint32_t idx) {
    relations_assign_parents(objs, n, pl, np);
    return objs[idx].parent_id;
}

static void test_on_place_and_gap(void) {
    wfs_place_t pl[1] = { bench() };
    wfs_object_t o[1];
    double gaps[]    = { 0.0, 0.006, -0.006, 0.020, 0.0085, -0.0085 };
    uint32_t want[]  = { BENCH_ID, BENCH_ID, BENCH_ID, 0, 0, 0 };
    for (int i = 0; i < 6; i++) {
        o[0] = make_box(10, 0.5, 0.0, gaps[i], 0.04, 0.04, 0.03);
        CHECK_EQ_INT(parent_of(o, 1, pl, 1, 0), want[i]);
    }
}

static void test_on_overlap(void) {
    wfs_place_t pl[1] = { bench() };          /* x from 0.0 to 1.0 */
    wfs_object_t o[1];
    o[0] = make_box(10, 0.0 + 0.01, 0.0, 0.0, 0.04, 0.04, 0.03);   /* 75% over the edge */
    CHECK_EQ_INT(parent_of(o, 1, pl, 1, 0), BENCH_ID);
    o[0] = make_box(10, 0.0 - 0.005, 0.0, 0.0, 0.04, 0.04, 0.03);  /* 37.5% over */
    CHECK_EQ_INT(parent_of(o, 1, pl, 1, 0), 0);
    o[0] = make_box(10, 2.0, 0.0, 0.0, 0.04, 0.04, 0.03);          /* beside the bench */
    CHECK_EQ_INT(parent_of(o, 1, pl, 1, 0), 0);
}

static void test_stack_of_objects(void) {
    wfs_place_t pl[1] = { bench() };
    wfs_object_t o[3];
    o[0] = make_box(10, 0.5, 0.0, 0.0, 0.06, 0.06, 0.03);
    o[1] = make_box(11, 0.5, 0.0, 0.03, 0.04, 0.04, 0.03);   /* on object 10 */
    o[2] = make_box(12, 0.5, 0.0, 0.06, 0.02, 0.02, 0.03);   /* on object 11 */
    relations_assign_parents(o, 3, pl, 1);
    CHECK_EQ_INT(o[0].parent_id, BENCH_ID);
    CHECK_EQ_INT(o[1].parent_id, 10);
    CHECK_EQ_INT(o[2].parent_id, 11);
}

static void test_shapes(void) {
    wfs_place_t pl[1] = { bench() };
    wfs_object_t o[2];
    memset(o, 0, sizeof o);
    o[0].id = 10; o[0].shape = SHAPE_CYLINDER;
    o[0].size[0] = 0.02; o[0].size[1] = 0.02; o[0].size[2] = 0.06;
    o[0].pose.p[0] = 0.3; o[0].pose.p[2] = 0.03;
    o[1].id = 11; o[1].shape = SHAPE_SPHERE;
    o[1].size[0] = o[1].size[1] = o[1].size[2] = 0.02;
    o[1].pose.p[0] = 0.7; o[1].pose.p[2] = 0.02;     /* bottom = 0.02 - 0.02 = 0 */
    relations_assign_parents(o, 2, pl, 1);
    CHECK_EQ_INT(o[0].parent_id, BENCH_ID);
    CHECK_EQ_INT(o[1].parent_id, BENCH_ID);
    o[1].pose.p[2] = 0.04;                           /* sphere lifted by its own radius */
    relations_assign_parents(o, 2, pl, 1);
    CHECK_EQ_INT(o[1].parent_id, 0);
}

static void test_in_container_place(void) {
    wfs_place_t pl[2];
    pl[0] = bench();
    pl[1] = make_place(2, 0.3, 0.3, 0.08, 0.22, 0.17);   /* tote: rim plane at 0.08 */
    pl[1].is_container = 1;
    pl[1].opening[0] = 0.20; pl[1].opening[1] = 0.15; pl[1].opening[2] = 0.07;
    wfs_object_t o[1];
    o[0] = make_box(10, 0.3, 0.3, 0.012, 0.04, 0.04, 0.03);   /* centre z 0.027: inside */
    CHECK_EQ_INT(parent_of(o, 1, pl, 2, 0), 2);               /* "in" beats "on" the bench */
    o[0] = make_box(10, 0.3 + 0.11, 0.3, 0.0, 0.04, 0.04, 0.03);   /* centre outside the opening */
    CHECK_EQ_INT(parent_of(o, 1, pl, 2, 0), BENCH_ID);
    o[0] = make_box(10, 0.3, 0.3, 0.0, 0.04, 0.04, 0.01);    /* centre 0.005, below the tote floor */
    CHECK_EQ_INT(parent_of(o, 1, pl, 2, 0), BENCH_ID);
    o[0] = make_box(10, 0.3, 0.3, 0.08, 0.04, 0.04, 0.03);   /* resting on the rim plane */
    CHECK_EQ_INT(parent_of(o, 1, pl, 2, 0), 2);              /* centre above the rim: "on", not "in" */
}

static void test_in_container_object(void) {
    wfs_place_t pl[1] = { bench() };
    wfs_object_t o[3];
    o[0] = make_box(10, 0.5, 0.0, 0.0, 0.20, 0.15, 0.08);    /* a tote object */
    o[0].container = 1;
    o[1] = make_box(11, 0.5, 0.0, 0.01, 0.04, 0.04, 0.03);   /* inside it */
    o[2] = make_box(12, 0.5, 0.0, 0.08, 0.04, 0.04, 0.03);   /* resting on its top */
    relations_assign_parents(o, 3, pl, 1);
    CHECK_EQ_INT(o[0].parent_id, BENCH_ID);
    CHECK_EQ_INT(o[1].parent_id, 10);
    CHECK_EQ_INT(o[2].parent_id, 10);                        /* "on" the container's top */
}

static void test_held_object(void) {
    wfs_place_t pl[1] = { bench() };
    wfs_object_t o[2];
    o[0] = make_box(10, 0.5, 0.0, 0.0, 0.04, 0.04, 0.03);
    o[0].state = ST_HELD;
    o[1] = make_box(11, 0.5, 0.0, 0.03, 0.02, 0.02, 0.02);   /* above the held object */
    relations_assign_parents(o, 2, pl, 1);
    CHECK_EQ_INT(o[0].parent_id, 0);                         /* carried by the gripper */
    CHECK_EQ_INT(o[1].parent_id, 0);                         /* a held object supports nothing */
}

static void test_tie_breaks(void) {
    wfs_object_t o[1];
    wfs_place_t pl[3];

    /* Same geometry: the lower id wins whatever the array order. */
    pl[0] = make_place(5, 0.5, 0.0, 0.0, 1.0, 0.6);
    pl[1] = make_place(3, 0.5, 0.0, 0.0, 1.0, 0.6);
    o[0] = make_box(10, 0.5, 0.0, 0.0, 0.04, 0.04, 0.03);
    CHECK_EQ_INT(parent_of(o, 1, pl, 2, 0), 3);
    wfs_place_t swap = pl[0]; pl[0] = pl[1]; pl[1] = swap;
    CHECK_EQ_INT(parent_of(o, 1, pl, 2, 0), 3);

    /* More overlap beats a lower id. Place 2 (x 0.0..1.0) covers 67.5% of the object, place 8
     * (x 0.5..1.5) covers all of it. */
    pl[0] = make_place(2, 0.5, 0.0, 0.0, 1.0, 0.6);
    pl[1] = make_place(8, 1.0, 0.0, 0.0, 1.0, 0.6);
    o[0] = make_box(10, 1.0 - 0.007, 0.0, 0.0, 0.04, 0.04, 0.03);
    CHECK_EQ_INT(parent_of(o, 1, pl, 2, 0), 8);

    /* Equal overlap: the smaller vertical gap wins. */
    pl[0] = make_place(2, 0.5, 0.0, 0.004, 1.0, 0.6);
    pl[1] = make_place(8, 0.5, 0.0, 0.001, 1.0, 0.6);
    o[0] = make_box(10, 0.5, 0.0, 0.0, 0.04, 0.04, 0.03);
    CHECK_EQ_INT(parent_of(o, 1, pl, 2, 0), 8);

    /* A place and an object tie: the place wins even with the higher id. */
    wfs_object_t two[2];
    pl[0] = make_place(9, 0.5, 0.0, 0.03, 1.0, 0.6);
    two[0] = make_box(2, 0.5, 0.0, 0.0, 0.2, 0.2, 0.03);                 /* top at 0.03 too */
    two[1] = make_box(10, 0.5, 0.0, 0.03, 0.04, 0.04, 0.03);
    relations_assign_parents(two, 2, pl, 1);
    CHECK_EQ_INT(two[1].parent_id, 9);
}

static void test_order_independent(void) {
    wfs_place_t pl[2] = { bench(), make_place(2, 0.3, 0.3, 0.08, 0.22, 0.17) };
    pl[1].is_container = 1;
    pl[1].opening[0] = 0.20; pl[1].opening[1] = 0.15; pl[1].opening[2] = 0.07;
    wfs_object_t a[4], b[4];
    a[0] = make_box(10, 0.5, 0.0, 0.0, 0.06, 0.06, 0.03);
    a[1] = make_box(11, 0.5, 0.0, 0.03, 0.04, 0.04, 0.03);
    a[2] = make_box(12, 0.3, 0.3, 0.012, 0.04, 0.04, 0.03);
    a[3] = make_box(13, 0.9, 0.2, 0.0, 0.04, 0.04, 0.03);
    for (int i = 0; i < 4; i++) {
        b[i] = a[3 - i];
    }
    relations_assign_parents(a, 4, pl, 2);
    relations_assign_parents(b, 4, pl, 2);
    for (int i = 0; i < 4; i++) {
        CHECK_EQ_INT(a[i].parent_id, b[3 - i].parent_id);
    }
    CHECK_EQ_INT(a[0].parent_id, BENCH_ID);
    CHECK_EQ_INT(a[1].parent_id, 10);
    CHECK_EQ_INT(a[2].parent_id, 2);
    CHECK_EQ_INT(a[3].parent_id, BENCH_ID);
}

static void test_degenerate(void) {
    wfs_place_t pl[1] = { bench() };
    wfs_object_t o[1];
    memset(o, 0, sizeof o);                 /* zero size: no footprint, nothing supports it */
    o[0].id = 10;
    relations_assign_parents(o, 1, pl, 1);
    CHECK_EQ_INT(o[0].parent_id, 0);
    relations_assign_parents(o, 0, pl, 1);  /* empty input is fine */
    relations_assign_parents(o, 1, NULL, 0);
    CHECK_EQ_INT(o[0].parent_id, 0);
}

int main(void) {
    test_on_place_and_gap();
    test_on_overlap();
    test_stack_of_objects();
    test_shapes();
    test_in_container_place();
    test_in_container_object();
    test_held_object();
    test_tie_breaks();
    test_order_independent();
    test_degenerate();
    return UT_DONE();
}
