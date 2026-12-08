// SOURCES: qnx/referee/stability.c
/* tests/unit/test_stability_support.c -- support and tipping tests, with hand-computed cases.
 * Constants from config.h: WFS_STAB_MIN_M 0.005 m, WFS_STAB_HEIGHT_K 0.15. */
#include "../../qnx/referee/stability.h"
#include "ut.h"

static void test_margin(void) {
    CHECK_NEAR(stability_margin_m(0.0), 0.005, 1e-12);
    CHECK_NEAR(stability_margin_m(0.02), 0.005, 1e-12);    /* 0.15 * 0.02 = 3 mm < minimum */
    CHECK_NEAR(stability_margin_m(0.06), 0.009, 1e-12);    /* the 6 cm vial: 9 mm          */
    CHECK_NEAR(stability_margin_m(0.12), 0.018, 1e-12);    /* the 12 cm bottle: 18 mm      */
}

static void test_cube_in_the_middle(void) {
    stability_result_t r;
    /* 5 cm cube, centred on a 20 x 20 cm top: the contact footprint is the whole cube. */
    CHECK(stability_on_surface(0.025, 0.025, 0.0, 0.0, 0.1, 0.1, 0.05, &r));
    CHECK_NEAR(r.margin_m, 0.025, 1e-12);
    CHECK_NEAR(r.need_m, 0.0075, 1e-12);
    CHECK_NEAR(r.overhang_m, 0.0, 1e-12);
}

static void test_tall_thin_box(void) {
    stability_result_t r;
    /* 2 x 2 cm and 20 cm tall: it needs 30 mm of margin but is only 10 mm to its own edge,
     * so it tips even in the middle of a large surface. */
    CHECK(!stability_on_surface(0.01, 0.01, 0.0, 0.0, 0.2, 0.2, 0.20, &r));
    CHECK_NEAR(r.margin_m, 0.01, 1e-12);
    CHECK_NEAR(r.need_m, 0.03, 1e-12);
    /* The same 2 x 2 cm box only 6 cm tall (need 9 mm) is fine in the middle ... */
    CHECK(stability_on_surface(0.01, 0.01, 0.0, 0.0, 0.2, 0.2, 0.06, &r));
    /* ... and near the edge it tips: centre 5 mm from the edge, 5 mm of it overhanging. */
    CHECK(!stability_on_surface(0.01, 0.01, 0.095, 0.0, 0.1, 0.1, 0.06, &r));
    CHECK_NEAR(r.margin_m, 0.005, 1e-12);
    CHECK_NEAR(r.overhang_m, 0.005, 1e-12);
}

static void test_vial_overhang_limit(void) {
    stability_result_t r;
    /* Vial: radius 12.5 mm, 6 cm tall, need 9 mm. The centre may be as little as 9 mm from the
     * support's edge, so 3.5 mm of the vial may hang over it, and not a hair more. */
    CHECK(stability_on_surface(0.0125, 0.0125, 0.1 - 0.0125, 0.0, 0.1, 0.1, 0.06, &r));
    CHECK_NEAR(r.margin_m, 0.0125, 1e-12);
    CHECK(stability_on_surface(0.0125, 0.0125, 0.1 - 0.009, 0.0, 0.1, 0.1, 0.06, &r));
    CHECK_NEAR(r.margin_m, 0.009, 1e-12);
    CHECK_NEAR(r.overhang_m, 0.0035, 1e-12);
    CHECK(!stability_on_surface(0.0125, 0.0125, 0.1 - 0.0085, 0.0, 0.1, 0.1, 0.06, &r));
    CHECK_NEAR(r.overhang_m, 0.004, 1e-12);
    /* The same holds on every side. */
    CHECK(!stability_on_surface(0.0125, 0.0125, 0.0, -(0.1 - 0.0085), 0.1, 0.1, 0.06, NULL));
    CHECK(!stability_on_surface(0.0125, 0.0125, -(0.1 - 0.0085), 0.0, 0.1, 0.1, 0.06, NULL));
    CHECK(stability_on_surface(0.0125, 0.0125, 0.0, 0.1 - 0.009, 0.1, 0.1, 0.06, NULL));
}

static void test_off_the_support(void) {
    stability_result_t r;
    CHECK(!stability_on_surface(0.025, 0.025, 0.2, 0.0, 0.1, 0.1, 0.05, &r));
    CHECK_NEAR(r.margin_m, -0.1, 1e-12);                   /* the centre is 10 cm off the edge */
    CHECK_NEAR(r.overhang_m, 0.125, 1e-12);
}

static void test_point_support(void) {
    stability_result_t r;
    CHECK(!stability_on_surface(0.03, 0.03, 0.0, 0.0, 0.0, 0.0, 0.02, &r));
    CHECK(r.overhang_m >= 0.03 - 1e-12);                   /* all of it hangs over */
}

static void test_stack_rules(void) {
    /* Footprint of a 6 cm cube: 0.0036 m2. */
    CHECK(stability_stack_ok(SHAPE_BOX, 0, 0.0036, 0.0036));        /* equal area: allowed   */
    CHECK(stability_stack_ok(SHAPE_BOX, 0, 0.01, 0.0036));
    CHECK(!stability_stack_ok(SHAPE_BOX, 0, 0.0035, 0.0036));       /* a little too small    */
    CHECK(stability_stack_ok(SHAPE_CYLINDER, 0, 0.0036, 0.0036));   /* flat end of a cylinder */
    CHECK(!stability_stack_ok(SHAPE_SPHERE, 0, 1.0, 0.0036));       /* nothing on a sphere   */
    CHECK(!stability_stack_ok(SHAPE_BOX, 1, 1.0, 0.0036));          /* nothing on a fragile  */
    CHECK(!stability_stack_ok(SHAPE_BOX, 0, 0.0, 0.0036));          /* no top at all         */
}

int main(void) {
    test_margin();
    test_cube_in_the_middle();
    test_tall_thin_box();
    test_vial_overhang_limit();
    test_off_the_support();
    test_point_support();
    test_stack_rules();
    return UT_DONE();
}
