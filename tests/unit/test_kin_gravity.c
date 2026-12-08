// SOURCES: qnx/plan/kin.c qnx/common/math3d.c
/* tests/unit/test_kin_gravity.c -- kin_compute_gravity against MuJoCo, against the potential
 * energy, and against itself.
 *
 * kin_gravity.gen.h (tests/gen_kin.py) holds 1000 random joint vectors inside the limits, each
 * with a payload and MuJoCo's qfrc_bias at zero velocity without and with that payload (the
 * payload goes into the hand body of a copy of the model). Every joint of every case must match
 * within 1e-9 N*m. Two checks need no MuJoCo: the torque is the slope of the potential energy
 * U = -sum(m g . c) taken from kin_compute_frames, which fixes the sign convention; and at
 * q = 0 the joints whose axis is vertical carry no gravity torque. The test prints the largest
 * error per joint and the host time of one call (not a QNX number). */
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "../../qnx/plan/kin.h"
#include "../../qnx/plan/arm_model.gen.h"
#include "kin_gravity.gen.h"
#include "math3d.h"
#include "ut.h"

#define TAU_TOL 1e-9
#define FD_H    1e-6
#define FD_TOL  1e-6
#define NFD     50
#define NTIME   200000

static double g_max0[WFS_ARM_NJOINTS], g_max1[WFS_ARM_NJOINTS];

static void track(double *mx, const double *got, const double *want) {
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        double e = fabs(got[i] - want[i]);
        if (e > mx[i]) mx[i] = e;
        CHECK_NEAR(got[i], want[i], TAU_TOL);
    }
}

static void test_against_mujoco(void) {
    for (int n = 0; n < KIN_G_NCASES; n++) {
        double tau[WFS_ARM_NJOINTS], bare[WFS_ARM_NJOINTS];
        kin_compute_gravity(KIN_G_Q[n], 0.0, NULL, bare);
        track(g_max0, bare, KIN_G_TAU0[n]);
        kin_compute_gravity(KIN_G_Q[n], KIN_G_MASS[n], KIN_G_COM[n], tau);
        track(g_max1, tau, KIN_G_TAU1[n]);
        /* A payload at the tool point is what NULL means. */
        if (KIN_G_COM[n][0] == 0.0 && KIN_G_COM[n][1] == 0.0 && KIN_G_COM[n][2] == 0.0) {
            double tau_null[WFS_ARM_NJOINTS];
            kin_compute_gravity(KIN_G_Q[n], KIN_G_MASS[n], NULL, tau_null);
            for (int i = 0; i < WFS_ARM_NJOINTS; i++) CHECK_NEAR(tau_null[i], tau[i], 0.0);
        }
        /* No payload mass: the payload point makes no difference. */
        if (KIN_G_MASS[n] == 0.0) {
            for (int i = 0; i < WFS_ARM_NJOINTS; i++) CHECK_NEAR(tau[i], bare[i], 0.0);
        }
    }
    printf("max |tau_C - tau_MuJoCo| over %d cases, N*m, joint 1..7\n  no payload:", KIN_G_NCASES);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) printf(" %.2e", g_max0[i]);
    printf("\n  payload:   ");
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) printf(" %.2e", g_max1[i]);
    printf("\n");
}

/* Potential energy of the arm and a point payload, J, from the frames kin.c gives. */
static double potential(const double q[WFS_ARM_NJOINTS], double mass, const double com_tool[3]) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(q, f);
    double u = 0.0, c[3];
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        math3d_apply_pose(&f[i + 1], WFS_ARM_LINK_COM[i], c);
        u -= WFS_ARM_LINK_MASS_KG[i] * math3d_dot_v3(WFS_ARM_GRAVITY, c);
    }
    math3d_apply_pose(&f[WFS_ARM_NJOINTS], WFS_ARM_HAND_COM, c);
    u -= WFS_ARM_HAND_MASS_KG * math3d_dot_v3(WFS_ARM_GRAVITY, c);
    math3d_apply_pose(&f[WFS_ARM_NJOINTS + 1], com_tool, c);
    u -= mass * math3d_dot_v3(WFS_ARM_GRAVITY, c);
    return u;
}

static void test_is_slope_of_potential(void) {
    for (int n = 0; n < NFD; n++) {
        const double *q0 = KIN_G_Q[n * 7];
        double tau[WFS_ARM_NJOINTS];
        kin_compute_gravity(q0, KIN_G_MASS[n], KIN_G_COM[n], tau);
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
            double qp[WFS_ARM_NJOINTS], qm[WFS_ARM_NJOINTS];
            for (int k = 0; k < WFS_ARM_NJOINTS; k++) qp[k] = qm[k] = q0[k];
            qp[i] += FD_H;
            qm[i] -= FD_H;
            double slope = (potential(qp, KIN_G_MASS[n], KIN_G_COM[n]) -
                            potential(qm, KIN_G_MASS[n], KIN_G_COM[n])) / (2.0 * FD_H);
            CHECK_NEAR(tau[i], slope, FD_TOL);
        }
    }
}

static void test_home_and_linearity(void) {
    double q[WFS_ARM_NJOINTS] = {0}, tau[WFS_ARM_NJOINTS];
    kin_compute_gravity(q, 0.0, NULL, tau);
    /* Arm straight up: joints 1, 3, 5, 7 turn about a vertical axis, gravity cannot turn them. */
    for (int i = 0; i < WFS_ARM_NJOINTS; i += 2) CHECK_NEAR(tau[i], 0.0, 1e-12);
    CHECK(fabs(tau[1]) > 1.0);                      /* the shoulder does carry the arm's lean */

    /* The torque is linear in the payload mass: tau(m) = tau(0) + m * (tau(1) - tau(0)). */
    const double com[3] = {0.01, -0.02, -0.03};
    for (int n = 0; n < 20; n++) {
        double t0[WFS_ARM_NJOINTS], t1[WFS_ARM_NJOINTS], tm[WFS_ARM_NJOINTS];
        kin_compute_gravity(KIN_G_Q[n], 0.0, com, t0);
        kin_compute_gravity(KIN_G_Q[n], 1.0, com, t1);
        kin_compute_gravity(KIN_G_Q[n], 0.37, com, tm);
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
            CHECK_NEAR(tm[i], t0[i] + 0.37 * (t1[i] - t0[i]), 1e-12);
        }
    }
}

static void report_time(void) {
    double tau[WFS_ARM_NJOINTS], sink = 0.0;
    clock_t t0 = clock();
    for (int n = 0; n < NTIME; n++) {
        kin_compute_gravity(KIN_G_Q[n % KIN_G_NCASES], 0.5, KIN_G_COM[n % KIN_G_NCASES], tau);
        sink += tau[n % WFS_ARM_NJOINTS];
    }
    double ns = 1e9 * (double)(clock() - t0) / CLOCKS_PER_SEC / NTIME;
    printf("kin_compute_gravity: %.0f ns per call (host build, -O2; not a QNX number) [%g]\n",
           ns, sink);
}

int main(void) {
    test_against_mujoco();
    test_is_slope_of_potential();
    test_home_and_linearity();
    report_time();
    return UT_DONE();
}
