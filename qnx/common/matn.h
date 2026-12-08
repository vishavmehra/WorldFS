/* qnx/common/matn.h -- small fixed-size dense matrix routines for the planner (pure).
 *
 * Sizes are fixed on purpose: 6 task-space rows (3 linear, 3 angular) by 7 joints, so every
 * routine runs on the stack with no allocation and a bounded, input-independent cost.
 * Matrices are A[row][col]. Outputs never alias inputs unless a function says so.
 */
#ifndef WFS_MATN_H
#define WFS_MATN_H

#define MATN_ROWS 6   /* task-space dimension */
#define MATN_COLS 7   /* joints */

/* C = A A^T (6x6, symmetric positive semi-definite). */
void matn_aat_6x7(const double A[MATN_ROWS][MATN_COLS], double C[MATN_ROWS][MATN_ROWS]);

/* y = A x */
void matn_mulv_6x7(const double A[MATN_ROWS][MATN_COLS], const double x[MATN_COLS],
                   double y[MATN_ROWS]);

/* x = A^T y */
void matn_mulv_t_6x7(const double A[MATN_ROWS][MATN_COLS], const double y[MATN_ROWS],
                     double x[MATN_COLS]);

/* Cholesky factor of the symmetric positive definite matrix A: A = L L^T with L lower
 * triangular (the upper triangle of L is set to zero). Only the lower triangle of A is read.
 * Returns 0, or -1 if A is not positive definite (a pivot is <= 0 or NaN); L is then undefined. */
int matn_chol_6(const double A[MATN_ROWS][MATN_ROWS], double L[MATN_ROWS][MATN_ROWS]);

/* Solves A x = b given the factor L from matn_chol_6. x may be the same array as b. */
void matn_chol_solve_6(const double L[MATN_ROWS][MATN_ROWS], const double b[MATN_ROWS],
                       double x[MATN_ROWS]);

#endif /* WFS_MATN_H */
