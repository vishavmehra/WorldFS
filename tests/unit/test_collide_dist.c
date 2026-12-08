// SOURCES: qnx/plan/collide.c
/* Distance functions against hand-computed cases (docs/testing.md: pure logic gets a host test
 * in the same change). Every expected value below was worked out on paper. */
#include <stdint.h>

#include "ut.h"
#include "../../qnx/plan/collide.h"
#include "math3d.h"

#define SQRT2 1.4142135623730951
#define PI    3.14159265358979323846


static wfs_obb_t make_box(double cx, double cy, double cz, double hx, double hy, double hz,
                          double yaw_rad) {
    wfs_obb_t b;
    const double zaxis[3] = {0, 0, 1};
    math3d_set_v3(b.pose.p, cx, cy, cz);
    math3d_make_quat(zaxis, yaw_rad, b.pose.q);
    math3d_set_v3(b.half, hx, hy, hz);
    return b;
}

static void test_point_seg(void) {
    const double a[3] = {0, 0, 0}, b[3] = {2, 0, 0};
    double t;
    const double p1[3] = {1, 1, 0}, p2[3] = {3, 0, 0}, p3[3] = {-1, 1, 0}, p4[3] = {0.5, 0, 0};
    CHECK_NEAR(collide_dist_point_seg(p1, a, b, &t), 1.0, 1e-12);
    CHECK_NEAR(t, 0.5, 1e-12);
    CHECK_NEAR(collide_dist_point_seg(p2, a, b, &t), 1.0, 1e-12);
    CHECK_NEAR(t, 1.0, 1e-12);
    CHECK_NEAR(collide_dist_point_seg(p3, a, b, &t), SQRT2, 1e-12);
    CHECK_NEAR(t, 0.0, 1e-12);
    CHECK_NEAR(collide_dist_point_seg(p4, a, b, NULL), 0.0, 1e-12);
    /* zero-length segment is a point */
    const double pt[3] = {1, 1, 1}, q[3] = {1, 1, 4};
    CHECK_NEAR(collide_dist_point_seg(q, pt, pt, &t), 3.0, 1e-12);
    CHECK_NEAR(t, 0.0, 1e-12);
}

static void test_seg_seg(void) {
    /* skew and perpendicular: x axis piece against a y piece one metre up in z */
    {
        const double a0[3] = {0, 0, 0}, a1[3] = {2, 0, 0}, b0[3] = {1, -1, 1}, b1[3] = {1, 1, 1};
        CHECK_NEAR(collide_dist_seg_seg(a0, a1, b0, b1), 1.0, 1e-12);
        CHECK_NEAR(collide_dist_seg_seg(b0, b1, a0, a1), 1.0, 1e-12);   /* symmetric */
    }
    /* parallel, side by side */
    {
        const double a0[3] = {0, 0, 0}, a1[3] = {2, 0, 0}, b0[3] = {0, 1, 0}, b1[3] = {2, 1, 0};
        CHECK_NEAR(collide_dist_seg_seg(a0, a1, b0, b1), 1.0, 1e-12);
    }
    /* parallel, no overlap along the axis: ends (1,0,0) and (3,1,0), so sqrt(4 + 1) */
    {
        const double a0[3] = {0, 0, 0}, a1[3] = {1, 0, 0}, b0[3] = {3, 1, 0}, b1[3] = {5, 1, 0};
        CHECK_NEAR(collide_dist_seg_seg(a0, a1, b0, b1), sqrt(5.0), 1e-12);
    }
    /* antiparallel, overlapping */
    {
        const double a0[3] = {0, 0, 0}, a1[3] = {2, 0, 0}, b0[3] = {3, 1, 0}, b1[3] = {1, 1, 0};
        CHECK_NEAR(collide_dist_seg_seg(a0, a1, b0, b1), 1.0, 1e-12);
    }
    /* crossing in a plane */
    {
        const double a0[3] = {0, 0, 0}, a1[3] = {2, 2, 0}, b0[3] = {0, 2, 0}, b1[3] = {2, 0, 0};
        CHECK_NEAR(collide_dist_seg_seg(a0, a1, b0, b1), 0.0, 1e-12);
    }
    /* T junction: end of one lies on the other */
    {
        const double a0[3] = {0, 0, 0}, a1[3] = {2, 0, 0}, b0[3] = {1, 0, 0}, b1[3] = {1, 3, 0};
        CHECK_NEAR(collide_dist_seg_seg(a0, a1, b0, b1), 0.0, 1e-12);
    }
    /* collinear, overlapping and then disjoint (gap 2) */
    {
        const double a0[3] = {0, 0, 0}, a1[3] = {2, 0, 0}, b0[3] = {1, 0, 0}, b1[3] = {4, 0, 0};
        const double c0[3] = {3, 0, 0}, c1[3] = {4, 0, 0}, d0[3] = {0, 0, 0}, d1[3] = {1, 0, 0};
        CHECK_NEAR(collide_dist_seg_seg(a0, a1, b0, b1), 0.0, 1e-12);
        CHECK_NEAR(collide_dist_seg_seg(d0, d1, c0, c1), 2.0, 1e-12);
    }
    /* end to end: (1,0,0) and (2,1,0) */
    {
        const double a0[3] = {0, 0, 0}, a1[3] = {1, 0, 0}, b0[3] = {2, 1, 0}, b1[3] = {3, 3, 0};
        CHECK_NEAR(collide_dist_seg_seg(a0, a1, b0, b1), SQRT2, 1e-12);
    }
    /* skew, not perpendicular: nearest are (0.5,0,0) and (0.5,1,1) */
    {
        const double a0[3] = {0, 0, 0}, a1[3] = {1, 0, 0}, b0[3] = {0.5, 1, 1}, b1[3] = {0.5, 1, 3};
        CHECK_NEAR(collide_dist_seg_seg(a0, a1, b0, b1), SQRT2, 1e-12);
    }
    /* degenerate: a point against a segment, and a point against a point */
    {
        const double a0[3] = {-1, 0, 0}, a1[3] = {1, 0, 0}, p[3] = {0, 2, 0};
        const double u[3] = {0, 0, 0}, v[3] = {3, 4, 0};
        CHECK_NEAR(collide_dist_seg_seg(p, p, a0, a1), 2.0, 1e-12);
        CHECK_NEAR(collide_dist_seg_seg(a0, a1, p, p), 2.0, 1e-12);
        CHECK_NEAR(collide_dist_seg_seg(u, u, v, v), 5.0, 1e-12);
    }
    /* nearly parallel (sin^2 below the parallel threshold) must still be right */
    {
        const double a0[3] = {0, 0, 0}, a1[3] = {2, 0, 0};
        const double b0[3] = {0, 1, 0}, b1[3] = {2, 1.0000001, 0};
        CHECK_NEAR(collide_dist_seg_seg(a0, a1, b0, b1), 1.0, 1e-6);
    }
}

/* xorshift64*: deterministic on every host. */
static uint64_t rng_state = 0x9E3779B97F4A7C15ull;
static double rnd(double lo, double hi) {
    rng_state ^= rng_state >> 12; rng_state ^= rng_state << 25; rng_state ^= rng_state >> 27;
    uint64_t x = rng_state * 0x2545F4914F6CDD1Dull;
    return lo + (hi - lo) * ((double)(x >> 11) / 9007199254740992.0);
}

/* Cross-check against brute force: sample one segment and take its distance to the other,
 * which is the exactly-validated point-segment distance. The sampled minimum can only be too
 * large, and by at most (length / 2 / N) because the function is 1-Lipschitz. */
static void test_seg_seg_random(void) {
    enum { N = 2000 };
    int bad = 0;
    for (int k = 0; k < 200; k++) {
        double a0[3], a1[3], b0[3], b1[3];
        for (int i = 0; i < 3; i++) {
            a0[i] = rnd(-1, 1); a1[i] = rnd(-1, 1); b0[i] = rnd(-1, 1); b1[i] = rnd(-1, 1);
        }
        double len = math3d_dist_v3(a0, a1), sampled = 1e9, d[3], p[3];
        math3d_sub_v3(a1, a0, d);
        for (int s = 0; s <= N; s++) {
            math3d_axpy_v3(a0, (double)s / N, d, p);
            double v = collide_dist_point_seg(p, b0, b1, NULL);
            if (v < sampled) {
                sampled = v;
            }
        }
        double got = collide_dist_seg_seg(a0, a1, b0, b1);
        if (got > sampled + 1e-9 || sampled - got > len / (2.0 * N) + 1e-9) {
            bad++;
        }
    }
    CHECK_EQ_INT(bad, 0);
}

static void test_point_box(void) {
    wfs_obb_t b = make_box(0, 0, 0, 0.5, 0.25, 0.1, 0.0);
    const double p1[3] = {1, 0, 0}, p2[3] = {0.2, 0.1, 0.05}, p3[3] = {1, 1, 0};
    const double p4[3] = {0.7, 0.5, 0.3};
    CHECK_NEAR(collide_dist_point_box(p1, &b), 0.5, 1e-12);          /* face */
    CHECK_NEAR(collide_dist_point_box(p2, &b), 0.0, 1e-12);          /* inside */
    CHECK_NEAR(collide_dist_point_box(p3, &b), sqrt(0.8125), 1e-12); /* edge: .5^2 + .75^2 */
    CHECK_NEAR(collide_dist_point_box(p4, &b), sqrt(0.1425), 1e-12); /* corner */

    /* yawed 90 degrees: the box is 0.25 wide in x and 0.5 in y in the bench frame */
    wfs_obb_t r = make_box(0, 0, 0, 0.5, 0.25, 0.1, PI / 2);
    const double q1[3] = {1, 0, 0}, q2[3] = {0, 1, 0};
    CHECK_NEAR(collide_dist_point_box(q1, &r), 0.75, 1e-12);
    CHECK_NEAR(collide_dist_point_box(q2, &r), 0.5, 1e-12);

    /* translated: the same query moves with the box */
    wfs_obb_t t = make_box(1, 2, 3, 0.5, 0.25, 0.1, 0.0);
    const double s1[3] = {2, 2, 3};
    CHECK_NEAR(collide_dist_point_box(s1, &t), 0.5, 1e-12);

    /* unit box turned 45 deg is a diamond with corners at distance sqrt2 on the axes.
     * (2,0,0) is nearest the corner (sqrt2,0): 2 - sqrt2. (1.2,0.6,0) is nearest the middle
     * of an edge: (1.2 + 0.6 - sqrt2) / sqrt2. */
    wfs_obb_t d = make_box(0, 0, 0, 1, 1, 1, PI / 4);
    const double e1[3] = {2, 0, 0}, e2[3] = {1.2, 0.6, 0};
    CHECK_NEAR(collide_dist_point_box(e1, &d), 2.0 - SQRT2, 1e-12);
    CHECK_NEAR(collide_dist_point_box(e2, &d), 1.8 / SQRT2 - 1.0, 1e-12);
}

static void test_seg_box(void) {
    wfs_obb_t b = make_box(0, 0, 0, 1, 1, 1, 0.0);
    {   /* straight away from a face */
        const double a[3] = {3, 0, 0}, c[3] = {5, 0, 0};
        CHECK_NEAR(collide_dist_seg_box(a, c, &b), 2.0, 1e-9);
    }
    {   /* the middle of the segment passes the edge at (y,z) = (1,1): nearest is interior */
        const double a[3] = {0, 3, 0}, c[3] = {0, 0, 3};
        CHECK_NEAR(collide_dist_seg_box(a, c, &b), sqrt(0.5), 1e-9);
    }
    {   /* through the box, and ending inside it */
        const double a[3] = {-2, 0, 0}, c[3] = {2, 0, 0}, e[3] = {5, 0, 0}, o[3] = {0, 0, 0};
        CHECK_NEAR(collide_dist_seg_box(a, c, &b), 0.0, 1e-9);
        CHECK_NEAR(collide_dist_seg_box(e, o, &b), 0.0, 1e-9);
    }
    {   /* parallel to the top face, 0.4 above it */
        const double a[3] = {-3, 0, 1.4}, c[3] = {3, 0, 1.4};
        CHECK_NEAR(collide_dist_seg_box(a, c, &b), 0.4, 1e-9);
    }
    {   /* nearest at a segment end, near a corner: sqrt(3) */
        const double a[3] = {2, 2, 2}, c[3] = {3, 3, 3};
        CHECK_NEAR(collide_dist_seg_box(a, c, &b), sqrt(3.0), 1e-9);
    }
    {   /* zero-length segment equals the point distance */
        const double a[3] = {1, 1, 4};
        CHECK_NEAR(collide_dist_seg_box(a, a, &b), 3.0, 1e-9);
    }
    {   /* turned box: nearest the corner (sqrt2,0); the plateau along z is harmless */
        wfs_obb_t d = make_box(0, 0, 0, 1, 1, 1, PI / 4);
        const double a[3] = {2, 0, 0}, c[3] = {2, 0, 5};
        CHECK_NEAR(collide_dist_seg_box(a, c, &d), 2.0 - SQRT2, 1e-9);
    }
}

/* Golden-section against dense sampling, random boxes (random yaw, offset) and segments. */
static void test_seg_box_random(void) {
    enum { N = 4000 };
    int bad = 0;
    for (int k = 0; k < 300; k++) {
        wfs_obb_t b = make_box(rnd(-0.5, 0.5), rnd(-0.5, 0.5), rnd(-0.5, 0.5),
                               rnd(0.05, 0.5), rnd(0.05, 0.5), rnd(0.05, 0.5), rnd(-3.1, 3.1));
        /* tilt the box about x as well so all three axes are generic */
        const double xaxis[3] = {1, 0, 0};
        double tilt[4], q[4];
        math3d_make_quat(xaxis, rnd(-1.5, 1.5), tilt);
        math3d_mul_quat(b.pose.q, tilt, q);
        math3d_copy_quat(q, b.pose.q);
        double a[3], c[3], d[3], p[3], sampled = 1e9;
        for (int i = 0; i < 3; i++) {
            a[i] = rnd(-1.5, 1.5); c[i] = rnd(-1.5, 1.5);
        }
        math3d_sub_v3(c, a, d);
        for (int s = 0; s <= N; s++) {
            math3d_axpy_v3(a, (double)s / N, d, p);
            double v = collide_dist_point_box(p, &b);
            if (v < sampled) {
                sampled = v;
            }
        }
        double got = collide_dist_seg_box(a, c, &b), len = math3d_norm_v3(d);
        if (got > sampled + 1e-9 || sampled - got > len / (2.0 * N) + 1e-9) {
            bad++;
        }
    }
    CHECK_EQ_INT(bad, 0);
}

static void test_clearances(void) {
    wfs_obb_t b = make_box(0, 0, 0, 1, 1, 1, 0.0);
    {   /* capsule parallel to the top face: axis 0.4 away, radius 0.1 */
        wfs_capsule_t c = {{-3, 0, 1.4}, {3, 0, 1.4}, 0.1};
        CHECK_NEAR(collide_clear_capsule_box(&c, &b), 0.3, 1e-9);
        c.a[2] = c.b[2] = 0.5;                          /* axis inside the box: -r */
        CHECK_NEAR(collide_clear_capsule_box(&c, &b), -0.1, 1e-9);
    }
    {   /* sphere beside and inside the box */
        wfs_sphere_t s = {{3, 0, 0}, 0.5}, in = {{0, 0, 0}, 0.5};
        CHECK_NEAR(collide_clear_sphere_box(&s, &b), 1.5, 1e-12);
        CHECK_NEAR(collide_clear_sphere_box(&in, &b), -0.5, 1e-12);
    }
    {   /* capsule against a sphere: axis distance 1, radii 0.1 and 0.25 */
        wfs_capsule_t c = {{0, 0, 0}, {2, 0, 0}, 0.1};
        wfs_sphere_t s = {{1, 1, 0}, 0.25};
        CHECK_NEAR(collide_clear_capsule_sphere(&c, &s), 0.65, 1e-12);
    }
    {   /* capsule against capsule: axis distance 1 (apart) and 0 (crossing) */
        wfs_capsule_t c1 = {{0, 0, 0}, {2, 0, 0}, 0.1};
        wfs_capsule_t c2 = {{1, -1, 1}, {1, 1, 1}, 0.2};
        wfs_capsule_t c3 = {{1, -1, 0}, {1, 1, 0}, 0.2};
        CHECK_NEAR(collide_clear_capsule_capsule(&c1, &c2), 0.7, 1e-12);
        CHECK_NEAR(collide_clear_capsule_capsule(&c1, &c3), -0.3, 1e-12);
    }
}

int main(void) {
    test_point_seg();
    test_seg_seg();
    test_seg_seg_random();
    test_point_box();
    test_seg_box();
    test_seg_box_random();
    test_clearances();
    return UT_DONE();
}
