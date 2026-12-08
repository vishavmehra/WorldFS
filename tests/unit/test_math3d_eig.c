// SOURCES: qnx/common/math3d.c
/* tests/unit/test_math3d_eig.c -- math3d_eig_sym3 against NumPy on 1000 symmetric matrices.
 *
 * The cases come from tests/gen_eig_cases.py (eig_cases.gen.h): generic, diagonal, repeated and
 * near-degenerate eigenvalues, rank-deficient matrices, and scaling by 1e-6 and 1e3.
 * Per case: eigenvalues match numpy.linalg.eigh to 1e-9 of the largest |eigenvalue|,
 * A v = lambda v to 1e-9 of the matrix norm, V orthonormal to 1e-9, det V = +1, ascending.
 * Relative to the matrix size, so the 1e-6 and 1e3 cases are judged as hard as the others. */
#include "math3d.h"
#include "eig_cases.gen.h"
#include "ut.h"

#define TOL 1e-9

static void run_case(int n, int *fail_by_kind) {
    const double *e = EIG_A[n];
    double A[3][3] = {{e[0], e[1], e[2]}, {e[1], e[3], e[4]}, {e[2], e[4], e[5]}};
    double w[3], V[3][3];
    int before = UT_FAILED;

    int rc = math3d_eig_sym3(A, w, V);
    CHECK_EQ_INT(rc, 0);
    if (rc != 0) {
        fail_by_kind[EIG_KIND[n]]++;
        return;
    }

    double norm = 0.0;                                      /* Frobenius norm of A */
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            norm += A[i][j] * A[i][j];
        }
    }
    norm = sqrt(norm);
    double wmax = fmax(fabs(EIG_W[n][0]), fabs(EIG_W[n][2]));

    for (int k = 0; k < 3; k++) {
        CHECK_NEAR(w[k], EIG_W[n][k], TOL * wmax);
    }
    CHECK(w[0] <= w[1] && w[1] <= w[2]);

    for (int k = 0; k < 3; k++) {                           /* residual of each eigenpair */
        double v[3] = {V[0][k], V[1][k], V[2][k]}, Av[3];
        math3d_mulv_mat3(A, v, Av);
        double res = 0.0;
        for (int i = 0; i < 3; i++) {
            res += (Av[i] - w[k] * v[i]) * (Av[i] - w[k] * v[i]);
        }
        CHECK_NEAR(sqrt(res), 0.0, TOL * norm);
    }

    for (int a = 0; a < 3; a++) {                           /* V^T V = I */
        for (int b = 0; b < 3; b++) {
            double d = 0.0;
            for (int i = 0; i < 3; i++) {
                d += V[i][a] * V[i][b];
            }
            CHECK_NEAR(d, a == b ? 1.0 : 0.0, TOL);
        }
    }
    double c0[3] = {V[0][0], V[1][0], V[2][0]}, c1[3] = {V[0][1], V[1][1], V[2][1]};
    double c2[3] = {V[0][2], V[1][2], V[2][2]}, x[3];
    math3d_cross_v3(c0, c1, x);
    CHECK_NEAR(math3d_dot_v3(x, c2), 1.0, TOL);              /* right-handed */

    if (UT_FAILED != before) {
        fail_by_kind[EIG_KIND[n]]++;
    }
}

static void test_cases(void) {
    int fail_by_kind[EIG_NKINDS] = {0};
    int count_by_kind[EIG_NKINDS] = {0};
    for (int n = 0; n < EIG_NCASES; n++) {
        count_by_kind[EIG_KIND[n]]++;
        run_case(n, fail_by_kind);
    }
    for (int k = 0; k < EIG_NKINDS; k++) {
        printf("  %-16s %4d cases, %d failed\n", EIG_KIND_NAME[k], count_by_kind[k],
               fail_by_kind[k]);
    }
}

static void test_special(void) {
    double w[3], V[3][3];
    double Z[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    CHECK_EQ_INT(math3d_eig_sym3(Z, w, V), 0);               /* zero matrix: identity basis */
    CHECK(w[0] == 0.0 && w[1] == 0.0 && w[2] == 0.0);
    CHECK_NEAR(V[0][0], 1.0, 0.0);
    CHECK_NEAR(V[1][1], 1.0, 0.0);
    CHECK_NEAR(V[2][2], 1.0, 0.0);

    double N[3][3] = {{1, NAN, 0}, {NAN, 1, 0}, {0, 0, 1}};
    CHECK_EQ_INT(math3d_eig_sym3(N, w, V), -1);              /* NaN is refused, not iterated */
    double I[3][3] = {{INFINITY, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    CHECK_EQ_INT(math3d_eig_sym3(I, w, V), -1);

    /* A is read only, and a slightly asymmetric A is treated as its symmetric part. */
    double S[3][3] = {{2, 1, 0}, {1.0 + 1e-14, 2, 0}, {0, 0, 5}};
    double keep = S[1][0];
    CHECK_EQ_INT(math3d_eig_sym3(S, w, V), 0);
    CHECK(S[1][0] == keep);
    CHECK_NEAR(w[0], 1.0, 1e-12);                            /* 2 -+ 1, and 5 */
    CHECK_NEAR(w[1], 3.0, 1e-12);
    CHECK_NEAR(w[2], 5.0, 1e-12);
}

int main(void) {
    test_cases();
    test_special();
    return UT_DONE();
}
