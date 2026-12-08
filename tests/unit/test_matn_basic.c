// SOURCES: qnx/common/matn.c
/* tests/unit/test_matn_basic.c -- the fixed-size 6x7 products and the 6x6 Cholesky solve.
 * Hand-computed cases, then random symmetric positive definite systems with a known answer,
 * then the refusals (not positive definite, NaN) and aliasing. */
#include <stdint.h>

#include "matn.h"
#include "ut.h"

static uint64_t g_lcg = 987654321u;
static double rnd(double lo, double hi) {
    g_lcg = g_lcg * 6364136223846793005ull + 1442695040888963407ull;
    return lo + (hi - lo) * ((double)(g_lcg >> 11) * (1.0 / 9007199254740992.0));
}

static void test_products(void) {
    /* A = [I6 | c] with c = (1..6): A A^T = I + c c^T; A x; A^T y. */
    double A[6][7] = {{0}};
    for (int i = 0; i < 6; i++) {
        A[i][i] = 1.0;
        A[i][6] = i + 1.0;
    }
    double C[6][6];
    matn_aat_6x7(A, C);
    for (int i = 0; i < 6; i++) {
        for (int j = 0; j < 6; j++) {
            CHECK_NEAR(C[i][j], (i == j ? 1.0 : 0.0) + (i + 1.0) * (j + 1.0), 1e-14);
        }
    }

    double x[7] = {1, 2, 3, 4, 5, 6, 7}, y[6];
    matn_mulv_6x7(A, x, y);                                /* x[i] + 7 (i+1) */
    for (int i = 0; i < 6; i++) {
        CHECK_NEAR(y[i], x[i] + 7.0 * (i + 1.0), 1e-14);
    }
    double yv[6] = {1, 0, 0, 0, 0, -1}, xo[7];
    matn_mulv_t_6x7(A, yv, xo);                            /* e0 - e5, and 1 - 6 in col 6 */
    CHECK_NEAR(xo[0], 1.0, 1e-14);
    CHECK_NEAR(xo[5], -1.0, 1e-14);
    CHECK_NEAR(xo[6], -5.0, 1e-14);
    CHECK_NEAR(xo[1] + xo[2] + xo[3] + xo[4], 0.0, 1e-14);

    /* Random: A A^T agrees with the dot products of the rows, and y^T (A x) = (A^T y)^T x. */
    for (int n = 0; n < 50; n++) {
        for (int i = 0; i < 6; i++) {
            for (int k = 0; k < 7; k++) {
                A[i][k] = rnd(-2, 2);
            }
        }
        matn_aat_6x7(A, C);
        for (int i = 0; i < 6; i++) {
            for (int j = 0; j < 6; j++) {
                double s = 0.0;
                for (int k = 0; k < 7; k++) {
                    s += A[i][k] * A[j][k];
                }
                CHECK_NEAR(C[i][j], s, 1e-13);
                CHECK(C[i][j] == C[j][i]);
            }
        }
        double xr[7], yr[6], ax[6], aty[7];
        for (int k = 0; k < 7; k++) { xr[k] = rnd(-1, 1); }
        for (int i = 0; i < 6; i++) { yr[i] = rnd(-1, 1); }
        matn_mulv_6x7(A, xr, ax);
        matn_mulv_t_6x7(A, yr, aty);
        double l = 0.0, r = 0.0;
        for (int i = 0; i < 6; i++) { l += yr[i] * ax[i]; }
        for (int k = 0; k < 7; k++) { r += aty[k] * xr[k]; }
        CHECK_NEAR(l, r, 1e-13);
    }
}

static void test_cholesky_known(void) {
    /* The 6x6 second-difference matrix: tridiagonal 2, -1. Its inverse is
     * (A^-1)[i][j] = min(i+1, j+1) * (7 - max(i+1, j+1)) / 7. */
    double A[6][6] = {{0}}, L[6][6];
    for (int i = 0; i < 6; i++) {
        A[i][i] = 2.0;
        if (i > 0) {
            A[i][i - 1] = A[i - 1][i] = -1.0;
        }
    }
    CHECK_EQ_INT(matn_chol_6(A, L), 0);
    for (int i = 0; i < 6; i++) {
        for (int j = 0; j < 6; j++) {
            double s = 0.0;                                /* L L^T */
            for (int k = 0; k < 6; k++) {
                s += L[i][k] * L[j][k];
            }
            CHECK_NEAR(s, A[i][j], 1e-14);
            if (j > i) {
                CHECK(L[i][j] == 0.0);
            }
        }
    }
    for (int col = 0; col < 6; col++) {                    /* solve for each unit vector */
        double b[6] = {0}, x[6];
        b[col] = 1.0;
        matn_chol_solve_6(L, b, x);
        for (int i = 0; i < 6; i++) {
            int lo = (i < col ? i : col) + 1, hi = (i > col ? i : col) + 1;
            CHECK_NEAR(x[i], lo * (7.0 - hi) / 7.0, 1e-14);
        }
    }
}

static void test_cholesky_random(void) {
    for (int n = 0; n < 200; n++) {
        double B[6][6], A[6][6], L[6][6], xt[6], b[6], x[6];
        for (int i = 0; i < 6; i++) {
            for (int j = 0; j < 6; j++) {
                B[i][j] = rnd(-1, 1);
            }
            xt[i] = rnd(-3, 3);
        }
        for (int i = 0; i < 6; i++) {                      /* A = B B^T + 0.1 I: SPD */
            for (int j = 0; j < 6; j++) {
                double s = (i == j) ? 0.1 : 0.0;
                for (int k = 0; k < 6; k++) {
                    s += B[i][k] * B[j][k];
                }
                A[i][j] = s;
            }
        }
        for (int i = 0; i < 6; i++) {
            b[i] = 0.0;
            for (int j = 0; j < 6; j++) {
                b[i] += A[i][j] * xt[j];
            }
        }
        CHECK_EQ_INT(matn_chol_6(A, L), 0);
        matn_chol_solve_6(L, b, x);
        for (int i = 0; i < 6; i++) {
            CHECK_NEAR(x[i], xt[i], 1e-9);
        }
        double xa[6];                                      /* aliasing: x is b */
        for (int i = 0; i < 6; i++) { xa[i] = b[i]; }
        matn_chol_solve_6(L, xa, xa);
        for (int i = 0; i < 6; i++) {
            CHECK_NEAR(xa[i], x[i], 1e-14);
        }
    }
}

static void test_refusals(void) {
    double A[6][6] = {{0}}, L[6][6];
    for (int i = 0; i < 6; i++) { A[i][i] = 1.0; }
    CHECK_EQ_INT(matn_chol_6(A, L), 0);                    /* identity is fine */

    A[3][3] = 0.0;                                         /* singular */
    CHECK_EQ_INT(matn_chol_6(A, L), -1);
    A[3][3] = -2.0;                                        /* negative definite direction */
    CHECK_EQ_INT(matn_chol_6(A, L), -1);
    A[3][3] = 1.0;
    A[1][0] = A[0][1] = 1.0;                               /* [[1,1],[1,1]] block: singular */
    CHECK_EQ_INT(matn_chol_6(A, L), -1);
    A[1][0] = A[0][1] = 0.0;
    A[2][2] = NAN;
    CHECK_EQ_INT(matn_chol_6(A, L), -1);                   /* NaN is refused, not propagated */
}

int main(void) {
    test_products();
    test_cholesky_known();
    test_cholesky_random();
    test_refusals();
    return UT_DONE();
}
