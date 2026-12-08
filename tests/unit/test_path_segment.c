// SOURCES: qnx/plan/path.c
/* path_check_segment against a toy world: a box blocked in (q0, q1) space, every other joint
 * free. Sample counts are worked out by hand from WFS_PATH_CHECK_RAD = 0.035. */
#include <stdint.h>

#include "ut.h"
#include "../../qnx/plan/path.h"

typedef struct {
    double lo0, hi0, lo1, hi1;          /* the blocked box in (q0, q1)                 */
    int    calls;
    double seen[64][WFS_ARM_NJOINTS];   /* every configuration the callback was given  */
} toy_t;

static int toy_free(const double q[WFS_ARM_NJOINTS], void *ctx) {
    toy_t *t = ctx;
    if (t->calls < 64) {
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            t->seen[t->calls][j] = q[j];
        }
    }
    t->calls++;
    return !(q[0] >= t->lo0 && q[0] <= t->hi0 && q[1] >= t->lo1 && q[1] <= t->hi1);
}

static toy_t toy_box(double lo0, double hi0, double lo1, double hi1) {
    toy_t t = {lo0, hi0, lo1, hi1, 0, {{0}}};
    return t;
}

static void test_sampling(void) {
    toy_t w = toy_box(10, 11, 10, 11);                 /* far away: nothing is blocked */
    const double a[7] = {0, 0, 0, 0, 0, 0, 0};
    double b[7] = {0.3, 0, 0, 0, 0, 0, 0};
    /* widest move 0.3 rad: ceil(0.3 / 0.035) = 9 samples (q0 is not one of them) */
    CHECK_EQ_INT(path_check_segment(a, b, toy_free, &w), 1);
    CHECK_EQ_INT(w.calls, 9);
    CHECK_NEAR(w.seen[8][0], 0.3, 0.0);                /* the last sample is q1 exactly */
    CHECK_NEAR(w.seen[0][0], 0.3 / 9, 1e-15);          /* the first is one step from q0 */
    for (int k = 1; k < 9; k++) {                      /* no joint moves more than 0.035 */
        CHECK(fabs(w.seen[k][0] - w.seen[k - 1][0]) <= WFS_PATH_CHECK_RAD + 1e-12);
    }

    /* the widest joint sets the count, and all joints move together */
    w = toy_box(10, 11, 10, 11);
    b[0] = 0.3; b[3] = -0.5;
    CHECK_EQ_INT(path_check_segment(a, b, toy_free, &w), 1);
    CHECK_EQ_INT(w.calls, 15);                         /* ceil(0.5 / 0.035) = 15 */
    CHECK_NEAR(w.seen[14][3], -0.5, 0.0);
    CHECK_NEAR(w.seen[6][0], 0.3 * 7.0 / 15.0, 1e-15);
    CHECK_NEAR(w.seen[6][3], -0.5 * 7.0 / 15.0, 1e-15);

    /* identical ends: nothing to check */
    w = toy_box(-1, 1, -1, 1);                         /* q0 itself is inside, and not checked */
    CHECK_EQ_INT(path_check_segment(a, a, toy_free, &w), 1);
    CHECK_EQ_INT(w.calls, 0);
}

static void test_blocking(void) {
    const double a[7] = {-1, 0, 0, 0, 0, 0, 0}, b[7] = {1, 0, 0, 0, 0, 0, 0};
    toy_t w = toy_box(-0.2, 0.2, -0.5, 0.5);
    CHECK_EQ_INT(path_check_segment(a, b, toy_free, &w), 0);       /* through the box */
    CHECK(w.calls < 58);                                           /* stopped at the first hit */
    CHECK(w.calls > 1);

    /* passing beside the box */
    const double c[7] = {-1, 0.9, 0, 0, 0, 0, 0}, d[7] = {1, 0.9, 0, 0, 0, 0, 0};
    w = toy_box(-0.2, 0.2, -0.5, 0.5);
    CHECK_EQ_INT(path_check_segment(c, d, toy_free, &w), 1);

    /* the end point is blocked: q1 is checked */
    w = toy_box(0.9, 1.1, -0.5, 0.5);
    CHECK_EQ_INT(path_check_segment(a, b, toy_free, &w), 0);

    /* the start is blocked: q0 is the caller's, so leaving a blocked start reads free */
    w = toy_box(-1.02, -0.99, -0.5, 0.5);        /* first sample is at q0 = -0.9655 */
    CHECK_EQ_INT(path_check_segment(a, b, toy_free, &w), 1);

    /* a non-finite joint value never reads as free, and the callback is not called */
    double n[7] = {NAN, 0, 0, 0, 0, 0, 0}, f[7] = {INFINITY, 0, 0, 0, 0, 0, 0};
    w = toy_box(10, 11, 10, 11);
    CHECK_EQ_INT(path_check_segment(a, n, toy_free, &w), 0);
    CHECK_EQ_INT(path_check_segment(a, f, toy_free, &w), 0);
    CHECK_EQ_INT(w.calls, 0);
}

static uint64_t rng_state = 0xB5297A4D3F84D5B5ull;
static double rnd(double lo, double hi) {
    rng_state ^= rng_state >> 12; rng_state ^= rng_state << 25; rng_state ^= rng_state >> 27;
    uint64_t x = rng_state * 0x2545F4914F6CDD1Dull;
    return lo + (hi - lo) * ((double)(x >> 11) / 9007199254740992.0);
}

/* A wall 0.1 thick in q0 (more than the 0.035 sample spacing), tall in q1. A segment that
 * stays inside the wall's q1 band and goes from one side to the other must always be
 * caught, whatever the other joints do. */
static void test_thick_wall_never_missed(void) {
    int missed = 0;
    for (int k = 0; k < 500; k++) {
        double a[7], b[7];
        for (int j = 0; j < 7; j++) {
            a[j] = rnd(-1, 1);
            b[j] = rnd(-1, 1);
        }
        a[0] = rnd(-1.5, -0.06);
        b[0] = rnd(0.06, 1.5);
        a[1] = rnd(-0.4, 0.4);
        b[1] = rnd(-0.4, 0.4);
        toy_t w = toy_box(-0.05, 0.05, -0.5, 0.5);
        if (path_check_segment(a, b, toy_free, &w) != 0) {
            missed++;
        }
    }
    CHECK_EQ_INT(missed, 0);
}

int main(void) {
    test_sampling();
    test_blocking();
    test_thick_wall_never_missed();
    return UT_DONE();
}
