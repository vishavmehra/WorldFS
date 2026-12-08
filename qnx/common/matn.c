/* qnx/common/matn.c -- see matn.h. Pure: no OS calls, no allocation. */
#include "matn.h"

#include <math.h>

void matn_aat_6x7(const double A[MATN_ROWS][MATN_COLS], double C[MATN_ROWS][MATN_ROWS]) {
    for (int i = 0; i < MATN_ROWS; i++) {
        for (int j = 0; j <= i; j++) {
            double s = 0.0;
            for (int k = 0; k < MATN_COLS; k++) {
                s += A[i][k] * A[j][k];
            }
            C[i][j] = s;
            C[j][i] = s;
        }
    }
}

void matn_mulv_6x7(const double A[MATN_ROWS][MATN_COLS], const double x[MATN_COLS],
                   double y[MATN_ROWS]) {
    for (int i = 0; i < MATN_ROWS; i++) {
        double s = 0.0;
        for (int k = 0; k < MATN_COLS; k++) {
            s += A[i][k] * x[k];
        }
        y[i] = s;
    }
}

void matn_mulv_t_6x7(const double A[MATN_ROWS][MATN_COLS], const double y[MATN_ROWS],
                     double x[MATN_COLS]) {
    for (int k = 0; k < MATN_COLS; k++) {
        double s = 0.0;
        for (int i = 0; i < MATN_ROWS; i++) {
            s += A[i][k] * y[i];
        }
        x[k] = s;
    }
}

int matn_chol_6(const double A[MATN_ROWS][MATN_ROWS], double L[MATN_ROWS][MATN_ROWS]) {
    for (int i = 0; i < MATN_ROWS; i++) {
        for (int j = i + 1; j < MATN_ROWS; j++) {
            L[i][j] = 0.0;
        }
        for (int j = 0; j <= i; j++) {
            double s = A[i][j];
            for (int k = 0; k < j; k++) {
                s -= L[i][k] * L[j][k];
            }
            if (i == j) {
                if (!(s > 0.0)) {                 /* also false for NaN */
                    return -1;
                }
                L[i][i] = sqrt(s);
            } else {
                L[i][j] = s / L[j][j];
            }
        }
    }
    return 0;
}

void matn_chol_solve_6(const double L[MATN_ROWS][MATN_ROWS], const double b[MATN_ROWS],
                       double x[MATN_ROWS]) {
    double y[MATN_ROWS];
    for (int i = 0; i < MATN_ROWS; i++) {          /* forward: L y = b */
        double s = b[i];
        for (int k = 0; k < i; k++) {
            s -= L[i][k] * y[k];
        }
        y[i] = s / L[i][i];
    }
    for (int i = MATN_ROWS - 1; i >= 0; i--) {     /* back: L^T x = y */
        double s = y[i];
        for (int k = i + 1; k < MATN_ROWS; k++) {
            s -= L[k][i] * x[k];
        }
        x[i] = s / L[i][i];
    }
}
