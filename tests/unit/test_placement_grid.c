// SOURCES: qnx/referee/placement.c
/* tests/unit/test_placement_grid.c -- occupancy grid and footprint search, hand-computed.
 * config.h: WFS_GRID_M 0.005, WFS_PLACE_ORIENTS 4, WFS_CLEARANCE_M 0.010, WFS_CONTAINER_RIM_M
 * 0.005. Positions are in the place frame (origin at the surface centre). */
#include <math.h>
#include <stdlib.h>

#include "../../qnx/referee/placement.h"
#include "config.h"
#include "math3d.h"
#include "ut.h"

static placement_grid_t g_grid;      /* ~250 kB: static, as the referee process holds it */

static placement_foot_t box(double w, double d) {
    placement_foot_t f = {0.5 * w, 0.5 * d, 0.05, 0};
    return f;
}

static placement_region_t region(double w, double d, double edge) {
    placement_region_t r = {{w, d}, edge, WFS_CLEARANCE_M};
    return r;
}

static void test_empty_surface(void) {
    placement_foot_t gear = box(0.06, 0.06);
    placement_region_t r = region(0.40, 0.30, 0.005);
    placement_pose_t p;
    CHECK_EQ_INT(placement_find(&g_grid, &r, NULL, 0, &gear, &p), 0);
    CHECK_NEAR(p.cx, 0.0, 1e-12);
    CHECK_NEAR(p.cy, 0.0, 1e-12);
    CHECK_EQ_INT(p.orient, 0);
    CHECK_NEAR(p.yaw_rad, 0.0, 1e-12);
}

static void test_one_neighbour(void) {
    /* A 6 cm square sits in the middle. Inflated by 10 mm it reaches 40 mm from the centre; the
     * 6 cm gear (half 30 mm) then needs its centre 70 mm out. Four spots tie at 70 mm; the
     * documented tie-break (lowest y, then lowest x) picks (0, -0.07). */
    placement_foot_t gear = box(0.06, 0.06);
    placement_region_t r = region(0.40, 0.30, 0.005);
    placement_rect_t nb = {0.0, 0.0, 0.03, 0.03};
    placement_pose_t p;
    CHECK_EQ_INT(placement_find(&g_grid, &r, &nb, 1, &gear, &p), 0);
    CHECK_NEAR(p.cx, 0.0, 1e-9);
    CHECK_NEAR(p.cy, -0.07, 1e-9);
    /* Same call again: same answer (determinism). */
    placement_pose_t q;
    CHECK_EQ_INT(placement_find(&g_grid, &r, &nb, 1, &gear, &q), 0);
    CHECK(q.cx == p.cx && q.cy == p.cy && q.orient == p.orient);
    /* Block the south spot too: the next tie in order is (-0.07, 0). */
    placement_rect_t two[2] = {{0.0, 0.0, 0.03, 0.03}, {0.0, -0.10, 0.03, 0.03}};
    CHECK_EQ_INT(placement_find(&g_grid, &r, two, 2, &gear, &p), 0);
    CHECK_NEAR(p.cx, -0.07, 1e-9);
    CHECK_NEAR(p.cy, 0.0, 1e-9);
}

static void test_clearance_is_respected(void) {
    /* A neighbour 70 mm away is fine; at 69 mm the 10 mm gap is gone, and the grid (5 mm cells)
     * rounds outward, so the gear moves a whole cell to 75 mm. Never closer than 70. */
    placement_foot_t gear = box(0.06, 0.06);
    placement_region_t r = region(0.10, 0.30, 0.005);      /* a 10 cm wide shelf strip */
    placement_pose_t p;
    placement_rect_t nb = {0.0, 0.0, 0.03, 0.03};
    CHECK_EQ_INT(placement_find(&g_grid, &r, &nb, 1, &gear, &p), 0);
    CHECK_NEAR(fabs(p.cy), 0.07, 1e-9);                    /* strip is too narrow to go sideways */
    CHECK_NEAR(p.cx, 0.0, 1e-9);
    placement_rect_t near_nb = {0.0, 0.0, 0.029, 0.029};   /* 1 mm smaller: inflated 39 mm  */
    CHECK_EQ_INT(placement_find(&g_grid, &r, &near_nb, 1, &gear, &p), 0);
    CHECK_NEAR(fabs(p.cy), 0.07, 1e-9);                    /* 39 + 30 = 69 -> next cell: 70 */
}

static void test_full_surface(void) {
    placement_foot_t gear = box(0.06, 0.06);
    placement_region_t r = region(0.10, 0.10, 0.005);
    placement_rect_t whole = {0.0, 0.0, 0.05, 0.05};       /* inflated to 0.06: covers all */
    placement_pose_t p;
    CHECK_EQ_INT(placement_find(&g_grid, &r, &whole, 1, &gear, &p), -1);
    /* Too big for the region at any orientation, with nothing in it. */
    placement_foot_t big = box(0.12, 0.12);
    CHECK_EQ_INT(placement_find(&g_grid, &r, NULL, 0, &big, &p), -1);
    /* Exactly fits with its margin: 0.10 - 2*0.005 = 0.09 wide. */
    placement_foot_t snug = box(0.09, 0.09);
    CHECK_EQ_INT(placement_find(&g_grid, &r, NULL, 0, &snug, &p), 0);
    CHECK_NEAR(p.cx, 0.0, 1e-9);
    placement_foot_t too = box(0.0905, 0.0905);
    CHECK_EQ_INT(placement_find(&g_grid, &r, NULL, 0, &too, &p), -1);
}

static void test_orientations(void) {
    /* A 12 x 2 cm bar on a 10 cm wide strip fits only turned: 45 degrees is 49.5 mm wide each
     * side (too wide with a 5 mm margin), 90 degrees is 10 mm. */
    placement_foot_t bar = box(0.12, 0.02);
    placement_region_t r = region(0.10, 0.30, 0.005);
    placement_pose_t p;
    CHECK_EQ_INT(placement_find(&g_grid, &r, NULL, 0, &bar, &p), 0);
    CHECK_EQ_INT(p.orient, 2);
    CHECK_NEAR(p.yaw_rad, 1.57079632679489661923, 1e-12);
    CHECK_NEAR(p.cx, 0.0, 1e-9);
    CHECK_NEAR(p.cy, 0.0, 1e-9);
    /* A neighbour that leaves no room for it lengthways: 4 cm square in the middle. */
    placement_rect_t nb = {0.0, 0.0, 0.04, 0.04};
    CHECK_EQ_INT(placement_find(&g_grid, &r, &nb, 1, &bar, &p), -1);
    /* Round things never rotate: orientation 0, whatever the count in config.h. */
    placement_foot_t disc = {0.03, 0.03, 0.02, 1};
    CHECK_EQ_INT(placement_find(&g_grid, &r, NULL, 0, &disc, &p), 0);
    CHECK_EQ_INT(p.orient, 0);
    CHECK_EQ_INT(WFS_PLACE_ORIENTS, 4);
}

static void test_container_rim(void) {
    /* A tote opening of 30 x 20 cm with the 5 mm rim margin; a 6 cm gear. The centre may go out
     * to 150 - 5 - 30 = 115 mm. A divider 6 cm half-wide, 10 cm half-deep (inflated 70 mm and
     * 110 mm) pushes the gear to x = -100 mm. */
    placement_foot_t gear = box(0.06, 0.06);
    placement_region_t r = region(0.30, 0.20, WFS_CONTAINER_RIM_M);
    placement_rect_t wall = {0.0, 0.0, 0.06, 0.10};
    placement_pose_t p;
    CHECK_EQ_INT(placement_find(&g_grid, &r, &wall, 1, &gear, &p), 0);
    CHECK_NEAR(p.cx, -0.10, 1e-9);
    CHECK_NEAR(p.cy, 0.0, 1e-9);
    placement_rect_t wide = {0.0, 0.0, 0.08, 0.10};        /* inflated 90 mm: needs x = 120 */
    CHECK_EQ_INT(placement_find(&g_grid, &r, &wide, 1, &gear, &p), -1);
}

/* True geometry: does the footprint at (cx, cy) with half extents overlap the neighbour grown
 * by the clearance? Strictly: touching exactly is allowed. */
static int overlaps(double cx, double cy, double ex, double ey, const placement_rect_t *n) {
    double c = WFS_CLEARANCE_M;
    return fabs(cx - n->cx) < ex + n->hx + c - 1e-9 && fabs(cy - n->cy) < ey + n->hy + c - 1e-9;
}

static void test_fill_until_full_never_overlaps(void) {
    placement_foot_t gear = box(0.06, 0.06);
    placement_region_t r = region(0.30, 0.20, 0.005);
    placement_rect_t placed[32];
    int n = 0;
    for (;;) {
        placement_pose_t p;
        if (placement_find(&g_grid, &r, placed, (uint32_t)n, &gear, &p) != 0 || n >= 32) {
            break;
        }
        double ex, ey;
        placement_foot_box(&gear, p.yaw_rad, &ex, &ey);
        CHECK(fabs(p.cx) + ex <= 0.15 - 0.005 + 1e-9);             /* inside, margin kept */
        CHECK(fabs(p.cy) + ey <= 0.10 - 0.005 + 1e-9);
        for (int i = 0; i < n; i++) {
            CHECK(!overlaps(p.cx, p.cy, ex, ey, &placed[i]));
        }
        placed[n].cx = p.cx;
        placed[n].cy = p.cy;
        placed[n].hx = ex;
        placed[n].hy = ey;
        n++;
    }
    /* Hand count. The first gear takes the centre. Its inflated box reaches 40 mm, so the next
     * centre is 70 mm out, and the deepest centre allowed in y is 100 - 5 - 30 = 65 mm: it must
     * go sideways, to x = -70 and then +70. A fourth would need x = 140 > 115. A second row would
     * need y = 70 > 65. So exactly three gears fit, then the search says no. */
    CHECK_EQ_INT(n, 3);
    CHECK_NEAR(placed[1].cx, -0.07, 1e-9);
    CHECK_NEAR(placed[2].cx, 0.07, 1e-9);
}

static void test_coarse_grid_for_a_big_region(void) {
    /* 3 m wide: 256 cells cannot cover it at 5 mm, so the cell grows to 11.7 mm. The answer
     * must still never overlap the true neighbour. */
    placement_foot_t gear = box(0.06, 0.06);
    placement_region_t r = region(3.0, 0.5, 0.005);
    placement_rect_t nb = {0.0, 0.0, 0.10, 0.10};
    placement_pose_t p;
    CHECK_EQ_INT(placement_find(&g_grid, &r, &nb, 1, &gear, &p), 0);
    CHECK(!overlaps(p.cx, p.cy, 0.03, 0.03, &nb));
    CHECK(sqrt(p.cx * p.cx + p.cy * p.cy) < 0.2);          /* and still close to the centre */
}

static void test_bad_arguments(void) {
    placement_foot_t gear = box(0.06, 0.06);
    placement_region_t r = region(0.40, 0.30, 0.005);
    placement_pose_t p;
    CHECK_EQ_INT(placement_find(NULL, &r, NULL, 0, &gear, &p), -2);
    CHECK_EQ_INT(placement_find(&g_grid, &r, NULL, 3, &gear, &p), -2);
    CHECK_EQ_INT(placement_find(&g_grid, &r, NULL, 0, &gear, NULL), -2);
    placement_region_t zero = region(0.0, 0.3, 0.005);
    CHECK_EQ_INT(placement_find(&g_grid, &zero, NULL, 0, &gear, &p), -1);
}

static void test_footprints(void) {
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    placement_foot_t f;
    o.shape = SHAPE_BOX;
    o.size[0] = 0.10; o.size[1] = 0.08; o.size[2] = 0.08;          /* the motor, roughly */
    placement_foot_of(&o, &f);
    CHECK_NEAR(f.hx, 0.05, 1e-12);
    CHECK_NEAR(f.hy, 0.04, 1e-12);
    CHECK_NEAR(f.height, 0.08, 1e-12);
    CHECK_NEAR(placement_foot_area_m2(&f), 0.008, 1e-12);
    double ex, ey;
    placement_foot_box(&f, 1.57079632679489661923, &ex, &ey);      /* turned 90 degrees */
    CHECK_NEAR(ex, 0.04, 1e-9);
    CHECK_NEAR(ey, 0.05, 1e-9);
    placement_foot_box(&f, 0.78539816339744830962, &ex, &ey);      /* 45 degrees */
    CHECK_NEAR(ex, 0.09 * 0.70710678118654752440, 1e-9);
    CHECK_NEAR(ey, ex, 1e-12);
    o.shape = SHAPE_CYLINDER;
    o.size[0] = 0.03; o.size[1] = 0.03; o.size[2] = 0.02;          /* the gear: r 3 cm, 2 cm */
    placement_foot_of(&o, &f);
    CHECK_NEAR(f.hx, 0.03, 1e-12);
    CHECK_NEAR(f.height, 0.02, 1e-12);
    CHECK(f.round);
    CHECK_NEAR(placement_foot_area_m2(&f), 3.14159265358979 * 0.0009, 1e-9);
    placement_foot_box(&f, 0.3, &ex, &ey);
    CHECK_NEAR(ex, 0.03, 1e-12);
    o.shape = SHAPE_SPHERE;
    o.size[0] = o.size[1] = o.size[2] = 0.0375;                    /* the apple */
    placement_foot_of(&o, &f);
    CHECK_NEAR(f.height, 0.075, 1e-12);
}

static void test_frames(void) {
    /* A surface at (0.5, 0.2, 0.4) turned 90 degrees about Z. Its local +X points along world +Y. */
    wfs_pose_t s;
    double axis[3] = {0, 0, 1};
    s.p[0] = 0.5; s.p[1] = 0.2; s.p[2] = 0.4;
    math3d_make_quat(axis, 1.57079632679489661923, s.q);
    wfs_pose_t w;
    placement_to_world(&s, 0.1, 0.0, 0.01, 0.0, &w);
    CHECK_NEAR(w.p[0], 0.5, 1e-9);
    CHECK_NEAR(w.p[1], 0.3, 1e-9);
    CHECK_NEAR(w.p[2], 0.41, 1e-9);
    CHECK_NEAR(placement_yaw_of(w.q), 1.57079632679489661923, 1e-9);
    double x, y;
    placement_to_local(&s, w.p, &x, &y);
    CHECK_NEAR(x, 0.1, 1e-9);
    CHECK_NEAR(y, 0.0, 1e-9);
    /* An extra yaw adds to the surface's. */
    placement_to_world(&s, 0.0, 0.0, 0.0, 0.5235987755982988, &w);       /* + 30 degrees */
    CHECK_NEAR(placement_yaw_of(w.q), 1.57079632679489661923 + 0.5235987755982988, 1e-9);
    /* Obstacle rectangle of an object lying on that surface, turned 90 degrees in the world:
     * relative to the surface it is at yaw 0, so a 10 x 8 box keeps its 5 x 4 half extents. */
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    o.shape = SHAPE_BOX;
    o.size[0] = 0.10; o.size[1] = 0.08; o.size[2] = 0.05;
    o.pose.p[0] = 0.5; o.pose.p[1] = 0.25; o.pose.p[2] = 0.425;
    memcpy(o.pose.q, s.q, sizeof s.q);
    placement_rect_t r;
    placement_rect_of(&o, &s, &r);
    CHECK_NEAR(r.cx, 0.05, 1e-9);
    CHECK_NEAR(r.cy, 0.0, 1e-9);
    CHECK_NEAR(r.hx, 0.05, 1e-9);
    CHECK_NEAR(r.hy, 0.04, 1e-9);
    memset(o.pose.q, 0, sizeof o.pose.q);
    o.pose.q[0] = 1.0;                                    /* world yaw 0: 90 degrees off the surface */
    placement_rect_of(&o, &s, &r);
    CHECK_NEAR(r.hx, 0.04, 1e-9);
    CHECK_NEAR(r.hy, 0.05, 1e-9);
}

int main(void) {
    test_empty_surface();
    test_one_neighbour();
    test_clearance_is_respected();
    test_full_surface();
    test_orientations();
    test_container_rim();
    test_fill_until_full_never_overlaps();
    test_coarse_grid_for_a_big_region();
    test_bad_arguments();
    test_footprints();
    test_frames();
    return UT_DONE();
}
