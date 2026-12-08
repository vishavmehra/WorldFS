// SOURCES: qnx/eyes/armmask.c
/* tests/unit/test_geom_armmask.c -- arm capsules removed from the cloud. */
#include "../../qnx/eyes/geom.h"
#include "ut.h"

/* A capsule along X from (0,0,0.5) to (0.4,0,0.5), radius 5 cm. */
static const wfs_capsule_t CAP = { { 0.0, 0.0, 0.5 }, { 0.4, 0.0, 0.5 }, 0.05 };
#define REACH (0.05 + WFS_ARMMASK_PAD_M)

static void test_shell(void) {
    wfs_pt_t p[] = {
        { 0.2f, 0.0f, 0.5f },                                   /* on the axis: removed */
        { 0.2f, (float)(REACH - 0.001), 0.5f },                 /* just inside the shell */
        { 0.2f, (float)(REACH + 0.001), 0.5f },                 /* just outside: kept */
        { 0.2f, 0.0f, (float)(0.5 - REACH - 0.001) },           /* below, outside: kept */
        { 0.2f, 0.0f, (float)(0.5 + REACH - 0.001) },           /* above, inside: removed */
    };
    size_t n = armmask_remove_points(p, 5, &CAP, 1);
    CHECK_EQ_INT(n, 2);
    CHECK_NEAR(p[0].y, REACH + 0.001, 1e-6);          /* order is kept */
    CHECK_NEAR(p[1].z, 0.5 - REACH - 0.001, 1e-6);
}

static void test_end_caps(void) {
    /* Past the end the capsule is a sphere: 0.06 m beyond the end is inside, 0.08 m is not. */
    wfs_pt_t p[] = { { 0.46f, 0.0f, 0.5f }, { 0.48f, 0.0f, 0.5f }, { -0.06f, 0.0f, 0.5f },
                     { -0.08f, 0.0f, 0.5f } };
    size_t n = armmask_remove_points(p, 4, &CAP, 1);
    CHECK_EQ_INT(n, 2);
    CHECK_NEAR(p[0].x, 0.48, 1e-6);
    CHECK_NEAR(p[1].x, -0.08, 1e-6);
}

static void test_many_and_degenerate(void) {
    wfs_capsule_t caps[3] = {
        { { 0.0, 0.0, 0.5 }, { 0.4, 0.0, 0.5 }, 0.05 },
        { { 0.0, 0.5, 0.2 }, { 0.0, 0.5, 0.2 }, 0.05 },        /* a == b: a sphere */
        { { 0.0, -0.5, 0.0 }, { 0.0, -0.5, 0.4 }, 0.03 },
    };
    wfs_pt_t p[] = { { 0.2f, 0.0f, 0.5f }, { 0.0f, 0.55f, 0.2f }, { 0.0f, -0.5f, 0.3f },
                     { 0.0f, -0.4f, 0.3f }, { 0.0f, 0.2f, 0.2f } };
    size_t n = armmask_remove_points(p, 5, caps, 3);
    CHECK_EQ_INT(n, 2);
    CHECK_NEAR(p[0].y, -0.4, 1e-6);
    CHECK_NEAR(p[1].y, 0.2, 1e-6);
}

static void test_edges(void) {
    wfs_pt_t p[2] = { { 0.2f, 0.0f, 0.5f }, { 1.0f, 1.0f, 1.0f } };
    CHECK_EQ_INT(armmask_remove_points(p, 2, NULL, 0), 2);     /* no capsules: all kept */
    CHECK_EQ_INT(armmask_remove_points(p, 2, &CAP, 0), 2);
    CHECK_EQ_INT(armmask_remove_points(p, 0, &CAP, 1), 0);     /* no points */
}

int main(void) {
    test_shell();
    test_end_caps();
    test_many_and_degenerate();
    test_edges();
    return UT_DONE();
}
