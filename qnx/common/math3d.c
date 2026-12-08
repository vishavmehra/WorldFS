/* qnx/common/math3d.c -- the non-inline parts of math3d.h (pure: no OS calls).
 *
 * Added by lane L1: symmetric 3x3 eigen solver and rotation-matrix to quaternion.
 */
#include "math3d.h"

#include <float.h>

/* Cyclic Jacobi on a 3x3 converges quadratically: 5 to 8 sweeps reach rounding level. 50 is a
 * safety stop that only a NaN-free but pathological input could ever reach. */
#define EIG_MAX_SWEEPS 50

/* One Jacobi rotation in the (p, q) plane that zeroes a[p][q]; accumulates it into v. */
static void eig_rotate(double a[3][3], double v[3][3], int p, int q) {
    double apq = a[p][q];
    double h = a[q][q] - a[p][p];
    double t;
    if (fabs(h) + 100.0 * fabs(apq) == fabs(h)) {
        t = apq / h;                      /* rotation angle so small that theta would overflow */
    } else {
        double theta = 0.5 * h / apq;
        t = 1.0 / (fabs(theta) + sqrt(1.0 + theta * theta));
        if (theta < 0.0) {
            t = -t;
        }
    }
    double c = 1.0 / sqrt(t * t + 1.0);
    double s = t * c;
    int r = 3 - p - q;

    a[p][p] -= t * apq;
    a[q][q] += t * apq;
    a[p][q] = 0.0;
    a[q][p] = 0.0;
    double arp = a[r][p];
    double arq = a[r][q];
    a[r][p] = c * arp - s * arq;
    a[p][r] = a[r][p];
    a[r][q] = s * arp + c * arq;
    a[q][r] = a[r][q];
    for (int i = 0; i < 3; i++) {
        double vip = v[i][p];
        double viq = v[i][q];
        v[i][p] = c * vip - s * viq;
        v[i][q] = s * vip + c * viq;
    }
}

int math3d_eig_sym3(double A[3][3], double evals[3], double evecs[3][3]) {
    double a[3][3], v[3][3];
    double scale2 = 0.0;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            a[i][j] = 0.5 * (A[i][j] + A[j][i]);
            v[i][j] = (i == j) ? 1.0 : 0.0;
            scale2 += a[i][j] * a[i][j];
        }
    }
    if (!isfinite(scale2)) {
        return -1;
    }
    /* An off-diagonal entry below this is rounding noise relative to the whole matrix. */
    double tol = 0.25 * DBL_EPSILON * sqrt(scale2);

    int converged = 0;
    for (int sweep = 0; sweep < EIG_MAX_SWEEPS && !converged; sweep++) {
        converged = 1;
        for (int p = 0; p < 2; p++) {
            for (int q = p + 1; q < 3; q++) {
                if (fabs(a[p][q]) > tol) {
                    eig_rotate(a, v, p, q);
                    converged = 0;
                } else {
                    a[p][q] = 0.0;
                    a[q][p] = 0.0;
                }
            }
        }
    }
    if (!converged) {
        return -1;
    }

    /* Sort ascending (3 elements: insertion sort), carrying the eigenvector columns along. */
    int idx[3] = {0, 1, 2};
    for (int i = 1; i < 3; i++) {
        int k = idx[i];
        int j = i - 1;
        while (j >= 0 && a[idx[j]][idx[j]] > a[k][k]) {
            idx[j + 1] = idx[j];
            j--;
        }
        idx[j + 1] = k;
    }
    for (int c = 0; c < 3; c++) {
        evals[c] = a[idx[c]][idx[c]];
        for (int r = 0; r < 3; r++) {
            evecs[r][c] = v[r][idx[c]];
        }
    }

    /* Right-handed: flip the third column if col0 x col1 points against it. */
    double c0[3] = {evecs[0][0], evecs[1][0], evecs[2][0]};
    double c1[3] = {evecs[0][1], evecs[1][1], evecs[2][1]};
    double c2[3] = {evecs[0][2], evecs[1][2], evecs[2][2]};
    double x[3];
    math3d_cross_v3(c0, c1, x);
    if (math3d_dot_v3(x, c2) < 0.0) {
        for (int r = 0; r < 3; r++) {
            evecs[r][2] = -evecs[r][2];
        }
    }
    return 0;
}

void math3d_quat_from_mat3(double R[3][3], double q[4]) {
    double tr = R[0][0] + R[1][1] + R[2][2];
    double best = tr;
    int k = 3;                            /* 3: w is largest; 0, 1, 2: x, y, z is largest */
    for (int i = 0; i < 3; i++) {
        if (R[i][i] > best) {
            best = R[i][i];
            k = i;
        }
    }
    double o[4];
    if (k == 3) {
        double s = 2.0 * sqrt(1.0 + tr);                  /* s = 4w */
        o[0] = 0.25 * s;
        o[1] = (R[2][1] - R[1][2]) / s;
        o[2] = (R[0][2] - R[2][0]) / s;
        o[3] = (R[1][0] - R[0][1]) / s;
    } else {
        int i = k, j = (k + 1) % 3, l = (k + 2) % 3;      /* cyclic, so i, j, l is right-handed */
        double s = 2.0 * sqrt(1.0 + 2.0 * R[i][i] - tr);  /* s = 4 * (vector part along i) */
        o[1 + i] = 0.25 * s;
        o[1 + j] = (R[j][i] + R[i][j]) / s;
        o[1 + l] = (R[l][i] + R[i][l]) / s;
        o[0] = (R[l][j] - R[j][l]) / s;
    }
    math3d_normalize_quat(o);
    if (o[0] < 0.0) {
        o[0] = -o[0]; o[1] = -o[1]; o[2] = -o[2]; o[3] = -o[3];
    }
    math3d_copy_quat(o, q);
}
