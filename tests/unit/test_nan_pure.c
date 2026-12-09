// SOURCES: qnx/referee/placement.c qnx/referee/stability.c qnx/common/math3d.c
/* tests/unit/test_nan_pure.c -- placement.c and stability.c on their own: a number they cannot
 * read must mean "no room" and "does not rest", never a pass. The referee looks at its inputs
 * first (test_nan_closed.c), but these two files are called on their own too, and they used to
 * lose a NaN in fmin, fmax or a ?: pair, or cast one to int (undefined). Each argument is tried
 * with NaN, +inf and -inf, and with a negative where a negative has no meaning, against a finite
 * control that must still work. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/placement.h"
#include "../../qnx/referee/stability.h"
#include "config.h"
#include "ut.h"

static placement_grid_t g_grid;

static const double BAD[3] = {NAN, INFINITY, -INFINITY};
static const char *const BAD_NAME[3] = {"NaN", "+inf", "-inf"};

/* ---- placement_find ------------------------------------------------------------------- */

typedef struct {
    placement_region_t reg;
    placement_foot_t   foot;
    placement_rect_t   obst;     /* one neighbour, far from the middle */
} scene_t;

static scene_t fresh(void) {
    scene_t s = {{{0.40, 0.30}, 0.005, WFS_CLEARANCE_M}, {0.02, 0.02, 0.05, 0},
                 {0.15, 0.10, 0.02, 0.02}};
    return s;
}

static int find(const scene_t *s) {
    placement_pose_t p;
    return placement_find(&g_grid, &s->reg, &s->obst, 1, &s->foot, &p);
}

/* Which double of the scene to set: a pointer into a copy, by index. */
static double *field(scene_t *s, int i) {
    double *f[] = {&s->reg.extent[0], &s->reg.extent[1], &s->reg.edge_margin_m,
                   &s->reg.clearance_m, &s->foot.hx, &s->foot.hy, &s->obst.cx, &s->obst.cy,
                   &s->obst.hx, &s->obst.hy};
    return f[i];
}

static const char *const FIELD[] = {"extent 0", "extent 1", "edge margin", "clearance",
                                    "foot hx", "foot hy", "obstacle cx", "obstacle cy",
                                    "obstacle hx", "obstacle hy"};

static void test_placement_refuses_what_it_cannot_read(void) {
    CHECK_EQ_INT(find(&(scene_t){{{0.40, 0.30}, 0.005, WFS_CLEARANCE_M},
                                 {0.02, 0.02, 0.05, 0}, {0.15, 0.10, 0.02, 0.02}}), 0);
    for (int i = 0; i < (int)(sizeof FIELD / sizeof FIELD[0]); i++) {
        for (int k = 0; k < 3; k++) {
            scene_t s = fresh();
            *field(&s, i) = BAD[k];
            int rc = find(&s);
            if (rc == 0) {
                fprintf(stderr, "  %s = %s found room\n", FIELD[i], BAD_NAME[k]);
            }
            CHECK(rc != 0);
        }
        if (i != 6 && i != 7) {                  /* a position may be negative; a size may not */
            scene_t s = fresh();
            *field(&s, i) = -0.02;
            if (find(&s) == 0) {
                fprintf(stderr, "  %s = -0.02 found room\n", FIELD[i]);
            }
            CHECK(find(&s) != 0);
        }
    }
}

/* An obstacle whose numbers cannot be read blocks the whole region (it may be anywhere); one
 * that is merely far away or huge is read as it is. Neither may be cast to int out of range. */
static void test_a_huge_neighbour_is_read_not_cast(void) {
    scene_t s = fresh();
    s.obst.cx = 1e300;                           /* a long way off: nothing in the way */
    CHECK_EQ_INT(find(&s), 0);
    s.obst.cx = -1e300;
    CHECK_EQ_INT(find(&s), 0);
    s = fresh();
    s.obst.hx = s.obst.hy = 1e300;               /* the whole region */
    CHECK(find(&s) != 0);
    s = fresh();
    s.reg.extent[0] = 1e300;                     /* a region too big for the grid: coarser cells */
    s.reg.extent[1] = 1e300;
    s.obst.cx = s.obst.cy = 0.0;
    int rc = find(&s);
    CHECK(rc == 0 || rc == -1);                  /* no crash, no undefined cast; either answer */
}

/* ---- stability.c ---------------------------------------------------------------------- */

static void test_margin(void) {
    CHECK_NEAR(stability_margin_m(0.08), 0.012, 1e-12);
    CHECK_NEAR(stability_margin_m(0.01), WFS_STAB_MIN_M, 1e-12);
    for (int k = 0; k < 3; k++) {
        double m = stability_margin_m(BAD[k]);
        if (!(m > 1.0)) {
            fprintf(stderr, "  margin(%s) = %g\n", BAD_NAME[k], m);
        }
        CHECK(!(m <= 1.0));                      /* nothing can have an infinite margin */
    }
}

/* ex, ey, cx, cy, sx, sy, height */
static void test_on_surface(void) {
    const char *const arg[] = {"ex", "ey", "cx", "cy", "sx", "sy", "height"};
    double c[7] = {0.02, 0.02, 0.03, -0.02, 0.20, 0.15, 0.08};
    stability_result_t r;
    CHECK_EQ_INT(stability_on_surface(c[0], c[1], c[2], c[3], c[4], c[5], c[6], &r), 1);
    CHECK_EQ_INT(stability_on_surface(c[0], c[1], c[2], c[3], c[4], c[5], c[6], NULL), 1);
    for (int a = 0; a < 7; a++) {
        for (int k = 0; k < 3; k++) {
            double v[7];
            memcpy(v, c, sizeof v);
            v[a] = BAD[k];
            int rest = stability_on_surface(v[0], v[1], v[2], v[3], v[4], v[5], v[6], &r);
            if (rest != 0) {
                fprintf(stderr, "  %s = %s rests\n", arg[a], BAD_NAME[k]);
            }
            CHECK_EQ_INT(rest, 0);
            CHECK(!(r.margin_m >= r.need_m));    /* and the numbers say so too */
            CHECK_EQ_INT(stability_on_surface(v[0], v[1], v[2], v[3], v[4], v[5], v[6], NULL), 0);
        }
    }
    CHECK_EQ_INT(stability_on_surface(-0.02, 0.02, 0, 0, 0.2, 0.15, 0.08, &r), 0);   /* negative */
    CHECK_EQ_INT(stability_on_surface(0.02, -0.02, 0, 0, 0.2, 0.15, 0.08, &r), 0);
}

static void test_stack_ok(void) {
    CHECK_EQ_INT(stability_stack_ok(SHAPE_BOX, 0, 0.04, 0.0016), 1);
    CHECK_EQ_INT(stability_stack_ok(SHAPE_CYLINDER, 0, 0.04, 0.0016), 1);
    for (int k = 0; k < 3; k++) {
        int a = stability_stack_ok(SHAPE_BOX, 0, BAD[k], 0.0016);
        int b = stability_stack_ok(SHAPE_BOX, 0, 0.04, BAD[k]);
        if (a != 0 || b != 0) {
            fprintf(stderr, "  stack_ok top %s -> %d, footprint %s -> %d\n", BAD_NAME[k], a,
                    BAD_NAME[k], b);
        }
        CHECK_EQ_INT(a, 0);
        CHECK_EQ_INT(b, 0);
    }
    CHECK_EQ_INT(stability_stack_ok(SHAPE_BOX, 0, 0.04, -0.01), 0);   /* a negative area */
}

int main(void) {
    test_placement_refuses_what_it_cannot_read();
    test_a_huge_neighbour_is_read_not_cast();
    test_margin();
    test_on_surface();
    test_stack_ok();
    return UT_DONE();
}
