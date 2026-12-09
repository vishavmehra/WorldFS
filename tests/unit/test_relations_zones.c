// SOURCES: qnx/scene/relations.c
/* tests/unit/test_relations_zones.c -- an object takes the smallest place that carries it, so a
 * zone beats the surface it lies on (FS-24); equal places fall back to the lower id. */
#include <string.h>

#include "../../qnx/scene/relations.h"
#include "ut.h"

enum { SURFACE = 7, ZONE = 20, INNER = 21, TWIN_A = 30, TWIN_B = 31, LOW_ZONE = 3 };

static wfs_place_t place(uint32_t id, double x, double y, double w, double d) {
    wfs_place_t p;
    memset(&p, 0, sizeof p);
    p.id = id;
    p.pose.p[0] = x, p.pose.p[1] = y, p.pose.q[0] = 1.0;     /* top at z = 0 */
    p.extent[0] = w, p.extent[1] = d;
    return p;
}

static wfs_object_t box(uint32_t id, double x, double y, double w, double d) {
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    o.id = id;
    o.shape = SHAPE_BOX;
    o.size[0] = w, o.size[1] = d, o.size[2] = 0.03;
    o.pose.p[0] = x, o.pose.p[1] = y, o.pose.p[2] = 0.015, o.pose.q[0] = 1.0;
    o.state = ST_RESTING;
    return o;
}

static uint32_t parent_of(wfs_object_t o, const wfs_place_t *pl, uint32_t n) {
    relations_assign_parents(&o, 1, pl, n);
    return o.parent_id;
}

/* The same answer whichever order the places come in. */
static void expect(wfs_object_t o, const wfs_place_t *pl, uint32_t n, uint32_t want) {
    wfs_place_t rev[8];
    for (uint32_t i = 0; i < n; i++) {
        rev[i] = pl[n - 1 - i];
    }
    CHECK_EQ_INT(parent_of(o, pl, n), want);
    CHECK_EQ_INT(parent_of(o, rev, n), want);
}

static void test_zone_beats_surface(void) {
    wfs_place_t pl[2] = { place(SURFACE, 0.0, 0.0, 1.0, 1.0), place(ZONE, 0.25, 0.0, 0.4, 0.4) };
    expect(box(50, 0.25, 0.0, 0.04, 0.04), pl, 2, ZONE);             /* in the zone */
    expect(box(50, -0.3, 0.0, 0.04, 0.04), pl, 2, SURFACE);          /* on the surface, no zone */
    expect(box(50, 0.25, 0.19, 0.04, 0.02), pl, 2, ZONE);            /* against the zone's edge */
    expect(box(50, 0.25, 0.21, 0.04, 0.04), pl, 2, SURFACE);         /* just outside it */
    expect(box(50, 2.0, 0.0, 0.04, 0.04), pl, 2, 0);                 /* off both */
    pl[1].id = LOW_ZONE;                                             /* id below the surface's */
    expect(box(50, 0.25, 0.0, 0.04, 0.04), pl, 2, LOW_ZONE);
    expect(box(50, -0.3, 0.0, 0.04, 0.04), pl, 2, SURFACE);
}

static void test_straddling_keeps_the_larger_overlap(void) {
    wfs_place_t pl[2] = { place(SURFACE, 0.0, 0.0, 1.0, 1.0), place(ZONE, 0.25, 0.0, 0.4, 0.4) };
    /* 0.04 square centred on the zone's edge x = 0.05: half of it is over the zone, all of it
     * over the surface, so the surface carries it. */
    expect(box(50, 0.05, 0.0, 0.04, 0.04), pl, 2, SURFACE);
    expect(box(50, 0.08, 0.0, 0.04, 0.04), pl, 2, ZONE);             /* wholly over the zone */
}

static void test_nested_zones(void) {
    wfs_place_t pl[3] = { place(SURFACE, 0.0, 0.0, 1.0, 1.0), place(ZONE, 0.25, 0.0, 0.4, 0.4),
                          place(INNER, 0.25, 0.0, 0.1, 0.1) };
    expect(box(50, 0.25, 0.0, 0.04, 0.04), pl, 3, INNER);            /* the innermost */
    expect(box(50, 0.4, 0.0, 0.04, 0.04), pl, 3, ZONE);              /* in the zone only */
    expect(box(50, -0.3, 0.0, 0.04, 0.04), pl, 3, SURFACE);
}

static void test_equal_places_are_deterministic(void) {
    wfs_place_t pl[3] = { place(SURFACE, 0.0, 0.0, 1.0, 1.0), place(TWIN_B, 0.25, 0.0, 0.4, 0.4),
                          place(TWIN_A, 0.25, 0.0, 0.4, 0.4) };
    expect(box(50, 0.25, 0.0, 0.04, 0.04), pl, 3, TWIN_A);           /* same area: the lower id */
    pl[2].extent[0] = 0.4 + 1e-12;                                   /* closer than the tolerance */
    expect(box(50, 0.25, 0.0, 0.04, 0.04), pl, 3, TWIN_A);
    pl[2].extent[0] = 0.5;                                           /* A clearly bigger: B wins */
    expect(box(50, 0.25, 0.0, 0.04, 0.04), pl, 3, TWIN_B);
    wfs_place_t two[2] = { place(9, 0.0, 0.0, 1.0, 1.0), place(4, 0.0, 0.0, 1.0, 1.0) };
    expect(box(50, 0.0, 0.0, 0.04, 0.04), two, 2, 4);                /* the old rule still holds */
}

static void test_objects_are_not_affected(void) {
    wfs_place_t pl[2] = { place(SURFACE, 0.0, 0.0, 1.0, 1.0), place(ZONE, 0.25, 0.0, 0.4, 0.4) };
    wfs_object_t o[2];
    o[0] = box(50, 0.25, 0.0, 0.1, 0.1);                             /* in the zone */
    o[1] = box(51, 0.25, 0.0, 0.04, 0.04);                           /* stacked on it */
    o[1].pose.p[2] = 0.045;
    relations_assign_parents(o, 2, pl, 2);
    CHECK_EQ_INT(o[0].parent_id, ZONE);
    CHECK_EQ_INT(o[1].parent_id, 50);                                /* an object, not a place */
    o[1].pose.p[2] = 0.015;                                          /* beside it on the floor */
    o[1].pose.p[0] = 0.4;
    relations_assign_parents(o, 2, pl, 2);
    CHECK_EQ_INT(o[1].parent_id, ZONE);
    o[1].state = ST_HELD;                                            /* held: nothing carries it */
    relations_assign_parents(o, 2, pl, 2);
    CHECK_EQ_INT(o[1].parent_id, 0);
}

int main(void) {
    test_zone_beats_surface();
    test_straddling_keeps_the_larger_overlap();
    test_nested_zones();
    test_equal_places_are_deterministic();
    test_objects_are_not_affected();
    return UT_DONE();
}
