// SOURCES: qnx/common/math3d.c
/* tests/unit/test_math3d_conv.c -- conversions between rotation forms: math3d_quat_from_mat3
 * (rotation matrix to quaternion, Shepperd) and math3d_rotvec_quat (quaternion to rotation
 * vector). Round trips over random rotations that hit every branch, plus hand cases. */
#include <stdint.h>

#include "math3d.h"
#include "ut.h"

#define TOL 1e-12
#define PI 3.14159265358979323846   /* M_PI is hidden under -std=c11 */

static uint64_t g_lcg = 0x2545F4914F6CDD1Dull;
static double rnd(double lo, double hi) {
    g_lcg = g_lcg * 6364136223846793005ull + 1442695040888963407ull;
    return lo + (hi - lo) * ((double)(g_lcg >> 11) * (1.0 / 9007199254740992.0));
}

static void rand_quat(double q[4]) {
    for (;;) {                                            /* uniform in the 4-ball, then unit */
        double n2 = 0.0;
        for (int i = 0; i < 4; i++) {
            q[i] = rnd(-1.0, 1.0);
            n2 += q[i] * q[i];
        }
        if (n2 > 0.1 && n2 <= 1.0) {
            break;
        }
    }
    math3d_normalize_quat(q);
}

static void check_v3(const double a[3], double x, double y, double z) {
    CHECK_NEAR(a[0], x, TOL);
    CHECK_NEAR(a[1], y, TOL);
    CHECK_NEAR(a[2], z, TOL);
}

static void check_quat(const double a[4], double w, double x, double y, double z) {
    CHECK_NEAR(a[0], w, TOL);
    CHECK_NEAR(a[1], x, TOL);
    CHECK_NEAR(a[2], y, TOL);
    CHECK_NEAR(a[3], z, TOL);
}

/* Compare orientations that may differ in sign, and insist on w >= 0 and unit length. */
static void check_quat_from_mat(const double q[4]) {
    double R[3][3], r[4];
    math3d_mat3_from_quat(q, R);
    math3d_quat_from_mat3(R, r);
    CHECK(r[0] >= 0.0);
    CHECK_NEAR(r[0] * r[0] + r[1] * r[1] + r[2] * r[2] + r[3] * r[3], 1.0, 1e-14);
    CHECK_NEAR(math3d_angle_quat(q, r), 0.0, 1e-12);
    double s = q[0] < 0.0 ? -1.0 : 1.0;                    /* same sign convention: w >= 0 */
    if (fabs(q[0]) > 1e-9) {
        for (int i = 0; i < 4; i++) {
            CHECK_NEAR(r[i], s * q[i], 1e-12);
        }
    }
}

static void test_quat_from_mat3(void) {
    /* 1: hand cases, 90 degrees about each axis. */
    double R[3][3] = {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}, q[4];
    math3d_quat_from_mat3(R, q);
    check_quat(q, sqrt(0.5), 0, 0, sqrt(0.5));
    double Rx[3][3] = {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}};
    math3d_quat_from_mat3(Rx, q);
    check_quat(q, sqrt(0.5), sqrt(0.5), 0, 0);
    double Ry[3][3] = {{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}};
    math3d_quat_from_mat3(Ry, q);
    check_quat(q, sqrt(0.5), 0, sqrt(0.5), 0);
    double I3[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    math3d_quat_from_mat3(I3, q);
    check_quat(q, 1, 0, 0, 0);

    /* 2: half turns about each axis: w = 0, so only w >= 0 and the rotation are checked. */
    double Rz180[3][3] = {{-1, 0, 0}, {0, -1, 0}, {0, 0, 1}};
    math3d_quat_from_mat3(Rz180, q);
    CHECK_NEAR(fabs(q[3]), 1.0, 1e-14);
    CHECK(q[0] >= 0.0);
    double Rx180[3][3] = {{1, 0, 0}, {0, -1, 0}, {0, 0, -1}};
    math3d_quat_from_mat3(Rx180, q);
    CHECK_NEAR(fabs(q[1]), 1.0, 1e-14);
    double Ry180[3][3] = {{-1, 0, 0}, {0, 1, 0}, {0, 0, -1}};
    math3d_quat_from_mat3(Ry180, q);
    CHECK_NEAR(fabs(q[2]), 1.0, 1e-14);

    /* 3: random rotations: every branch of Shepperd (w, x, y, z largest) is hit. */
    int hit[4] = {0, 0, 0, 0};
    for (int n = 0; n < 4000; n++) {
        double r[4];
        rand_quat(r);
        int k = 0;
        for (int i = 1; i < 4; i++) {
            if (fabs(r[i]) > fabs(r[k])) {
                k = i;
            }
        }
        hit[k]++;
        check_quat_from_mat(r);
    }
    for (int k = 0; k < 4; k++) {
        CHECK(hit[k] > 100);
    }

    /* 4: a rotation matrix that is only nearly orthonormal still gives a unit quaternion. */
    double ax[3] = {0.3, -0.5, 0.8}, Rn[3][3];
    math3d_normalize_v3(ax);
    math3d_make_quat(ax, 1.1, q);
    math3d_mat3_from_quat(q, Rn);
    Rn[0][0] *= 1.0 + 1e-9;
    double r2[4];
    math3d_quat_from_mat3(Rn, r2);
    CHECK_NEAR(r2[0] * r2[0] + r2[1] * r2[1] + r2[2] * r2[2] + r2[3] * r2[3], 1.0, 1e-14);
    CHECK_NEAR(math3d_angle_quat(q, r2), 0.0, 1e-8);
}

static void test_rotvec(void) {
    double ax[3] = {2.0, -1.0, 2.0}, q[4], rv[3];
    math3d_normalize_v3(ax);
    double angles[] = {0.0, 1e-12, 1e-10, 1e-5, 0.3, 1.5, 3.0, 4.0, -0.4, -3.5};
    for (unsigned k = 0; k < sizeof angles / sizeof angles[0]; k++) {
        double a = angles[k];
        double want = a;                          /* the shorter way round, in -pi..pi */
        while (want > PI) { want -= 2.0 * PI; }
        while (want < -PI) { want += 2.0 * PI; }
        math3d_make_quat(ax, a, q);
        math3d_rotvec_quat(q, rv);
        CHECK_NEAR(rv[0], want * ax[0], 1e-12 * (fabs(want) + 1e-3));
        CHECK_NEAR(rv[1], want * ax[1], 1e-12 * (fabs(want) + 1e-3));
        CHECK_NEAR(rv[2], want * ax[2], 1e-12 * (fabs(want) + 1e-3));
        double nq[4] = {-q[0], -q[1], -q[2], -q[3]};          /* q and -q: same rotation */
        double rv2[3];
        math3d_rotvec_quat(nq, rv2);
        check_v3(rv2, rv[0], rv[1], rv[2]);
    }
    double id[4];
    math3d_identity_quat(id);
    math3d_rotvec_quat(id, rv);
    check_v3(rv, 0.0, 0.0, 0.0);
}

int main(void) {
    test_quat_from_mat3();
    test_rotvec();
    return UT_DONE();
}
