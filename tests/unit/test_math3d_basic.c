// SOURCES: qnx/common/math3d.c
/* tests/unit/test_math3d_basic.c -- every function in math3d.h, plus math3d_quat_from_mat3.
 * Hand-computed cases first, then aliasing (output equals input), then identities that tie the
 * functions to each other (invert then compose, rotate against mat3 times v). */
#include <stdint.h>

#include "math3d.h"
#include "ut.h"

#define TOL 1e-12
#define PI 3.14159265358979323846   /* M_PI is hidden under -std=c11 */

/* Tiny deterministic generator so the test needs no library state. */
static uint64_t g_lcg = 0x9E3779B97F4A7C15ull;
static double rnd01(void) {
    g_lcg = g_lcg * 6364136223846793005ull + 1442695040888963407ull;
    return (double)(g_lcg >> 11) * (1.0 / 9007199254740992.0);
}
static double rnd(double lo, double hi) { return lo + (hi - lo) * rnd01(); }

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

static void test_vectors(void) {
    double a[3] = {1.0, 2.0, 3.0}, b[3] = {-4.0, 5.0, 0.5}, o[3];

    math3d_set_v3(o, 7.0, 8.0, 9.0);
    check_v3(o, 7.0, 8.0, 9.0);
    math3d_copy_v3(a, o);
    check_v3(o, 1.0, 2.0, 3.0);
    math3d_add_v3(a, b, o);
    check_v3(o, -3.0, 7.0, 3.5);
    math3d_sub_v3(a, b, o);
    check_v3(o, 5.0, -3.0, 2.5);
    math3d_scale_v3(a, -2.0, o);
    check_v3(o, -2.0, -4.0, -6.0);
    math3d_axpy_v3(a, 2.0, b, o);
    check_v3(o, -7.0, 12.0, 4.0);
    CHECK_NEAR(math3d_dot_v3(a, b), -4.0 + 10.0 + 1.5, TOL);

    double x[3] = {1, 0, 0}, y[3] = {0, 1, 0};
    math3d_cross_v3(x, y, o);
    check_v3(o, 0.0, 0.0, 1.0);
    math3d_cross_v3(y, x, o);
    check_v3(o, 0.0, 0.0, -1.0);
    math3d_cross_v3(a, a, o);
    check_v3(o, 0.0, 0.0, 0.0);
    math3d_cross_v3(a, b, o);                              /* (2*0.5-3*5, 3*-4-1*0.5, 1*5-2*-4) */
    check_v3(o, -14.0, -12.5, 13.0);

    double c[3] = {3.0, 4.0, 12.0};
    CHECK_NEAR(math3d_norm_v3(c), 13.0, TOL);
    double z[3] = {0.0, 0.0, 0.0};
    CHECK_NEAR(math3d_dist_v3(c, z), 13.0, TOL);
    CHECK_NEAR(math3d_dist_v3(a, a), 0.0, TOL);

    CHECK_EQ_INT(math3d_normalize_v3(c), 0);
    check_v3(c, 3.0 / 13.0, 4.0 / 13.0, 12.0 / 13.0);
    CHECK_NEAR(math3d_norm_v3(c), 1.0, TOL);
    CHECK_EQ_INT(math3d_normalize_v3(z), -1);              /* zero length: refused, unchanged */
    check_v3(z, 0.0, 0.0, 0.0);
    double nan3[3] = {NAN, 1.0, 0.0};
    CHECK_EQ_INT(math3d_normalize_v3(nan3), -1);
    CHECK(isnan(nan3[0]) && nan3[1] == 1.0 && nan3[2] == 0.0);
}

static void test_vector_aliasing(void) {
    double a[3] = {1.0, 2.0, 3.0}, b[3] = {-4.0, 5.0, 0.5};
    double t[3];

    math3d_copy_v3(a, t);
    math3d_add_v3(t, b, t);                                /* output is the first input */
    check_v3(t, -3.0, 7.0, 3.5);
    math3d_copy_v3(a, t);
    math3d_add_v3(b, t, t);                                /* output is the second input */
    check_v3(t, -3.0, 7.0, 3.5);
    math3d_copy_v3(a, t);
    math3d_sub_v3(t, b, t);
    check_v3(t, 5.0, -3.0, 2.5);
    math3d_copy_v3(a, t);
    math3d_sub_v3(b, t, t);
    check_v3(t, -5.0, 3.0, -2.5);
    math3d_copy_v3(a, t);
    math3d_scale_v3(t, 3.0, t);
    check_v3(t, 3.0, 6.0, 9.0);
    math3d_copy_v3(a, t);
    math3d_axpy_v3(t, 2.0, t, t);                          /* t + 2 t */
    check_v3(t, 3.0, 6.0, 9.0);
    math3d_copy_v3(a, t);
    math3d_cross_v3(t, b, t);
    check_v3(t, -14.0, -12.5, 13.0);
    math3d_copy_v3(b, t);
    math3d_cross_v3(a, t, t);
    check_v3(t, -14.0, -12.5, 13.0);
}

static void test_quat_basics(void) {
    double q[4], r[4], o[4];

    math3d_identity_quat(q);
    check_quat(q, 1, 0, 0, 0);
    double a[4] = {0.5, 0.5, -0.5, 0.5};
    math3d_copy_quat(a, r);
    check_quat(r, 0.5, 0.5, -0.5, 0.5);

    /* Hamilton products: i j = k, j i = -k, i i = -1. */
    double qi[4] = {0, 1, 0, 0}, qj[4] = {0, 0, 1, 0};
    math3d_mul_quat(qi, qj, o);
    check_quat(o, 0, 0, 0, 1);
    math3d_mul_quat(qj, qi, o);
    check_quat(o, 0, 0, 0, -1);
    math3d_mul_quat(qi, qi, o);
    check_quat(o, -1, 0, 0, 0);
    math3d_mul_quat(a, q, o);                              /* identity on the right */
    check_quat(o, 0.5, 0.5, -0.5, 0.5);
    math3d_mul_quat(q, a, o);                              /* identity on the left */
    check_quat(o, 0.5, 0.5, -0.5, 0.5);

    math3d_conj_quat(a, o);
    check_quat(o, 0.5, -0.5, 0.5, -0.5);
    double prod[4];
    math3d_mul_quat(a, o, prod);                           /* unit q times its conjugate */
    check_quat(prod, 1, 0, 0, 0);

    double n[4] = {2.0, 0.0, 0.0, 0.0};
    CHECK_EQ_INT(math3d_normalize_quat(n), 0);
    check_quat(n, 1, 0, 0, 0);
    double n2[4] = {1.0, 2.0, 2.0, 4.0};
    CHECK_EQ_INT(math3d_normalize_quat(n2), 0);            /* length 5 */
    check_quat(n2, 0.2, 0.4, 0.4, 0.8);
    double zero[4] = {0, 0, 0, 0};
    CHECK_EQ_INT(math3d_normalize_quat(zero), -1);
    check_quat(zero, 0, 0, 0, 0);
    double nanq[4] = {NAN, 0, 0, 0};
    CHECK_EQ_INT(math3d_normalize_quat(nanq), -1);

    /* make_quat: 90 degrees about z. */
    double z[3] = {0, 0, 1};
    math3d_make_quat(z, PI / 2.0, o);
    check_quat(o, sqrt(0.5), 0, 0, sqrt(0.5));
    math3d_make_quat(z, 0.0, o);
    check_quat(o, 1, 0, 0, 0);
}

static void test_quat_aliasing(void) {
    double a[4], b[4], ref[4], t[4];
    rand_quat(a);
    rand_quat(b);
    math3d_mul_quat(a, b, ref);

    math3d_copy_quat(a, t);
    math3d_mul_quat(t, b, t);                              /* output is the first input */
    check_quat(t, ref[0], ref[1], ref[2], ref[3]);
    math3d_copy_quat(b, t);
    math3d_mul_quat(a, t, t);                              /* output is the second input */
    check_quat(t, ref[0], ref[1], ref[2], ref[3]);
    math3d_copy_quat(a, t);
    math3d_mul_quat(t, t, ref);
    math3d_mul_quat(t, t, t);                              /* both inputs and output the same */
    check_quat(t, ref[0], ref[1], ref[2], ref[3]);
    math3d_copy_quat(a, t);
    math3d_conj_quat(t, t);
    check_quat(t, a[0], -a[1], -a[2], -a[3]);
}

static void test_rotate_and_matrix(void) {
    double z[3] = {0, 0, 1}, x[3] = {1, 0, 0}, o[3], q[4];

    /* 90 degrees about z takes x to y; 90 degrees about x takes y to z. */
    math3d_make_quat(z, PI / 2.0, q);
    math3d_rotate_v3(q, x, o);
    check_v3(o, 0.0, 1.0, 0.0);
    double y[3] = {0, 1, 0};
    math3d_make_quat(x, PI / 2.0, q);
    math3d_rotate_v3(q, y, o);
    check_v3(o, 0.0, 0.0, 1.0);

    /* The hand-computed matrix of 90 degrees about z. */
    double R[3][3];
    math3d_make_quat(z, PI / 2.0, q);
    math3d_mat3_from_quat(q, R);
    CHECK_NEAR(R[0][0], 0.0, TOL); CHECK_NEAR(R[0][1], -1.0, TOL); CHECK_NEAR(R[0][2], 0.0, TOL);
    CHECK_NEAR(R[1][0], 1.0, TOL); CHECK_NEAR(R[1][1], 0.0, TOL);  CHECK_NEAR(R[1][2], 0.0, TOL);
    CHECK_NEAR(R[2][0], 0.0, TOL); CHECK_NEAR(R[2][1], 0.0, TOL);  CHECK_NEAR(R[2][2], 1.0, TOL);

    double qi[4];
    math3d_identity_quat(qi);
    math3d_mat3_from_quat(qi, R);
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            CHECK_NEAR(R[i][j], i == j ? 1.0 : 0.0, TOL);
        }
    }

    /* rotate_v3 agrees with mat3 times v, and rotate_v3 may write over its input. */
    for (int n = 0; n < 200; n++) {
        double v[3] = {rnd(-5, 5), rnd(-5, 5), rnd(-5, 5)}, r1[3], r2[3];
        rand_quat(q);
        math3d_mat3_from_quat(q, R);
        math3d_mulv_mat3(R, v, r1);
        math3d_rotate_v3(q, v, r2);
        check_v3(r2, r1[0], r1[1], r1[2]);
        CHECK_NEAR(math3d_norm_v3(r2), math3d_norm_v3(v), 1e-11);
        math3d_rotate_v3(q, v, v);
        check_v3(v, r1[0], r1[1], r1[2]);
        /* R is orthonormal: R^T R = I, det = +1 */
        double Rt[3][3], I3[3][3];
        math3d_transpose_mat3(R, Rt);
        math3d_mul_mat3(Rt, R, I3);
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                CHECK_NEAR(I3[i][j], i == j ? 1.0 : 0.0, 1e-12);
            }
        }
    }

    /* Rotating by q then p equals rotating by the product p * q. */
    double p[4], pq[4], v[3] = {0.3, -1.2, 2.5}, s1[3], s2[3];
    rand_quat(q);
    rand_quat(p);
    math3d_mul_quat(p, q, pq);
    math3d_rotate_v3(q, v, s1);
    math3d_rotate_v3(p, s1, s1);
    math3d_rotate_v3(pq, v, s2);
    check_v3(s2, s1[0], s1[1], s1[2]);
}

static void test_mat3(void) {
    double A[3][3] = {{1, 2, 3}, {4, 5, 6}, {7, 8, 10}};
    double B[3][3] = {{0, 1, 0}, {1, 0, 2}, {3, 0, 1}};
    double O[3][3];

    /* Hand-computed product A B. */
    math3d_mul_mat3(A, B, O);
    double want[3][3] = {{11, 1, 7}, {23, 4, 16}, {38, 7, 26}};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            CHECK_NEAR(O[i][j], want[i][j], TOL);
        }
    }

    double X[3][3], Y[3][3];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            X[i][j] = A[i][j];
            Y[i][j] = B[i][j];
        }
    }
    math3d_mul_mat3(X, B, X);                              /* output is A */
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            CHECK_NEAR(X[i][j], want[i][j], TOL);
            Y[i][j] = B[i][j];
        }
    }
    math3d_mul_mat3(A, Y, Y);                              /* output is B */
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            CHECK_NEAR(Y[i][j], want[i][j], TOL);
        }
    }

    /* Transpose, also in place. */
    math3d_transpose_mat3(A, O);
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            CHECK_NEAR(O[i][j], A[j][i], TOL);
            X[i][j] = A[i][j];
        }
    }
    math3d_transpose_mat3(X, X);
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            CHECK_NEAR(X[i][j], A[j][i], TOL);
        }
    }

    double v[3] = {1, -1, 2}, o[3];
    math3d_mulv_mat3(A, v, o);                             /* (1-2+6, 4-5+12, 7-8+20) */
    check_v3(o, 5.0, 11.0, 19.0);
    math3d_mulv_mat3(A, v, v);                             /* output is the input */
    check_v3(v, 5.0, 11.0, 19.0);
}

static double pose_dist(const wfs_pose_t *a, const wfs_pose_t *b) {
    return math3d_dist_v3(a->p, b->p) + math3d_angle_quat(a->q, b->q);
}

static void rand_pose(wfs_pose_t *T) {
    math3d_set_v3(T->p, rnd(-2, 2), rnd(-2, 2), rnd(-2, 2));
    rand_quat(T->q);
}

static void test_angle(void) {
    double q[4], r[4], ax[3] = {1.0, 2.0, -2.0};
    math3d_normalize_v3(ax);
    math3d_identity_quat(q);
    math3d_make_quat(ax, 0.7, r);
    CHECK_NEAR(math3d_angle_quat(q, r), 0.7, 1e-12);
    CHECK_NEAR(math3d_angle_quat(r, q), 0.7, 1e-12);
    CHECK_NEAR(math3d_angle_quat(r, r), 0.0, 1e-12);
    double nr[4] = {-r[0], -r[1], -r[2], -r[3]};          /* q and -q are the same rotation */
    CHECK_NEAR(math3d_angle_quat(r, nr), 0.0, 1e-12);
    math3d_make_quat(ax, 3.0 * PI / 2.0, r);            /* 270 degrees is 90 the other way */
    CHECK_NEAR(math3d_angle_quat(q, r), PI / 2.0, 1e-12);
    math3d_make_quat(ax, PI, r);
    CHECK_NEAR(math3d_angle_quat(q, r), PI, 1e-12);
    /* between two rotations about one axis: the difference of the angles */
    double a1[4], a2[4];
    math3d_make_quat(ax, 0.4, a1);
    math3d_make_quat(ax, 1.5, a2);
    CHECK_NEAR(math3d_angle_quat(a1, a2), 1.1, 1e-12);
}

static void test_poses(void) {
    wfs_pose_t I, T, U, A, B, O, P, Q;
    double z[3] = {0, 0, 1}, p[3] = {1, 0, 0}, o[3];

    math3d_identity_pose(&I);
    check_v3(I.p, 0, 0, 0);
    check_quat(I.q, 1, 0, 0, 0);

    /* 90 degrees about z plus (1,2,3): (1,0,0) -> (0,1,0) -> (1,3,3). */
    math3d_set_v3(T.p, 1.0, 2.0, 3.0);
    math3d_make_quat(z, PI / 2.0, T.q);
    math3d_apply_pose(&T, p, o);
    check_v3(o, 1.0, 3.0, 3.0);
    math3d_copy_v3(p, o);
    math3d_apply_pose(&T, o, o);                           /* output is the input point */
    check_v3(o, 1.0, 3.0, 3.0);
    math3d_apply_pose(&I, p, o);
    check_v3(o, 1.0, 0.0, 0.0);

    /* Compose applies B first (in A's frame), then A. */
    for (int n = 0; n < 200; n++) {
        double pt[3] = {rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)}, s1[3], s2[3];
        rand_pose(&A);
        rand_pose(&B);
        math3d_compose_pose(&A, &B, &O);
        math3d_apply_pose(&B, pt, s1);
        math3d_apply_pose(&A, s1, s1);
        math3d_apply_pose(&O, pt, s2);
        check_v3(s2, s1[0], s1[1], s1[2]);

        /* compose with identity on either side */
        math3d_compose_pose(&A, &I, &P);
        CHECK_NEAR(pose_dist(&P, &A), 0.0, 1e-12);
        math3d_compose_pose(&I, &A, &P);
        CHECK_NEAR(pose_dist(&P, &A), 0.0, 1e-12);

        /* invert then compose gives the identity, both orders */
        math3d_invert_pose(&A, &U);
        math3d_compose_pose(&U, &A, &P);
        CHECK_NEAR(pose_dist(&P, &I), 0.0, 1e-12);
        math3d_compose_pose(&A, &U, &P);
        CHECK_NEAR(pose_dist(&P, &I), 0.0, 1e-12);

        /* aliasing: output equals the first input, the second input, and invert in place */
        math3d_compose_pose(&A, &B, &O);
        Q = A;
        math3d_compose_pose(&Q, &B, &Q);
        CHECK_NEAR(pose_dist(&Q, &O), 0.0, 1e-12);
        Q = B;
        math3d_compose_pose(&A, &Q, &Q);
        CHECK_NEAR(pose_dist(&Q, &O), 0.0, 1e-12);
        Q = A;
        math3d_invert_pose(&Q, &Q);
        CHECK_NEAR(pose_dist(&Q, &U), 0.0, 1e-12);
    }

    /* Hand case: inverse of the pose above maps (1,3,3) back to (1,0,0). */
    math3d_invert_pose(&T, &U);
    double back[3] = {1.0, 3.0, 3.0};
    math3d_apply_pose(&U, back, o);
    check_v3(o, 1.0, 0.0, 0.0);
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
        double want = a;                                      /* the shorter way round, in -pi..pi */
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
    test_vectors();
    test_vector_aliasing();
    test_quat_basics();
    test_quat_aliasing();
    test_rotate_and_matrix();
    test_mat3();
    test_angle();
    test_poses();
    test_quat_from_mat3();
    test_rotvec();
    return UT_DONE();
}
