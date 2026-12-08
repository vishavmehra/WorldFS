// SOURCES: qnx/plan/kin.c qnx/common/math3d.c
/* tests/unit/test_kin_jacobian.c -- the geometric Jacobian against central finite differences
 * of kin_compute_tool (step 1e-6) on 100 random joint vectors inside the limits.
 * Linear rows: difference of the tool position. Angular rows: rotation vector of
 * q(+h) * conj(q(-h)), the turn that carries the tool orientation from -h to +h, in the bench
 * frame, divided by 2h. Both must agree within 1e-6. */
#include <stdint.h>

#include "../../qnx/plan/kin.h"
#include "math3d.h"
#include "ut.h"

#define H       1e-6
#define FD_TOL  1e-6
#define NCASES  100

static uint64_t g_lcg = 20261208u;
static double rnd01(void) {
    g_lcg = g_lcg * 6364136223846793005ull + 1442695040888963407ull;
    return (double)(g_lcg >> 11) * (1.0 / 9007199254740992.0);
}

static void check_case(const double q[WFS_ARM_NJOINTS]) {
    double J[6][WFS_ARM_NJOINTS];
    kin_compute_jacobian(q, J);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        double qp[WFS_ARM_NJOINTS], qm[WFS_ARM_NJOINTS];
        for (int k = 0; k < WFS_ARM_NJOINTS; k++) {
            qp[k] = qm[k] = q[k];
        }
        qp[i] += H;
        qm[i] -= H;
        wfs_pose_t tp, tm;
        kin_compute_tool(qp, &tp);
        kin_compute_tool(qm, &tm);

        double lin[3];
        math3d_sub_v3(tp.p, tm.p, lin);
        math3d_scale_v3(lin, 1.0 / (2.0 * H), lin);

        double qc[4], d[4], ang[3];
        math3d_conj_quat(tm.q, qc);
        math3d_mul_quat(tp.q, qc, d);
        math3d_rotvec_quat(d, ang);
        math3d_scale_v3(ang, 1.0 / (2.0 * H), ang);

        for (int k = 0; k < 3; k++) {
            CHECK_NEAR(J[k][i], lin[k], FD_TOL);
            CHECK_NEAR(J[3 + k][i], ang[k], FD_TOL);
        }
    }
}

int main(void) {
    for (int n = 0; n < NCASES; n++) {
        double q[WFS_ARM_NJOINTS];
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
            q[i] = WFS_ARM_Q_MIN[i] + (WFS_ARM_Q_MAX[i] - WFS_ARM_Q_MIN[i]) * rnd01();
        }
        check_case(q);
    }
    /* Joint 1 turns about the bench z axis through the base: its column is (z x tool, z). */
    double q0[WFS_ARM_NJOINTS] = {0}, J[6][WFS_ARM_NJOINTS];
    wfs_pose_t t;
    kin_compute_tool(q0, &t);
    kin_compute_jacobian(q0, J);
    CHECK_NEAR(J[0][0], -t.p[1], 1e-12);
    CHECK_NEAR(J[1][0], t.p[0], 1e-12);
    CHECK_NEAR(J[2][0], 0.0, 1e-12);
    CHECK_NEAR(J[5][0], 1.0, 1e-12);
    return UT_DONE();
}
