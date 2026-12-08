// SOURCES: qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c
/* tests/unit/test_ik_roundtrip.c -- the IK exit test (technical-doc 5.11 guard).
 *
 * 1000 random joint vectors inside the limits (fixed seed, LCG in this file). For each: the tool
 * pose from kin_compute_tool is the target, ik_solve_pose runs from ONE fixed seed (the mid-range
 * configuration), and kin_compute_tool of the answer must land within WFS_IK_POS_TOL_M and
 * WFS_IK_ROT_TOL_RAD of the target, with every joint inside its limits. The tolerances are
 * checked here by a separate calculation (distance and math3d_angle_quat), not by the solver's
 * own error. Prints the success count and the iteration statistics. */
#include <stdint.h>

#include "../../qnx/plan/ik.h"
#include "../../qnx/plan/kin.h"
#include "math3d.h"
#include "ut.h"

#define NCASES 1000

static uint64_t g_lcg = 20261208u;
static double rnd01(void) {
    g_lcg = g_lcg * 6364136223846793005ull + 1442695040888963407ull;
    return (double)(g_lcg >> 11) * (1.0 / 9007199254740992.0);
}

int main(void) {
    double seed[WFS_ARM_NJOINTS];
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        seed[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
    }

    int ok = 0, first_try = 0, fails_shown = 0;
    long iters_sum = 0;
    int iters_max = 0, attempts_max = 0;
    double pos_worst = 0.0, rot_worst = 0.0;

    for (int n = 0; n < NCASES; n++) {
        double q[WFS_ARM_NJOINTS];
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
            q[i] = WFS_ARM_Q_MIN[i] + (WFS_ARM_Q_MAX[i] - WFS_ARM_Q_MIN[i]) * rnd01();
        }
        wfs_pose_t target, got;
        kin_compute_tool(q, &target);

        double q_out[WFS_ARM_NJOINTS];
        wfs_ik_result_t res;
        int rc = ik_solve_pose(&target, seed, q_out, &res);

        int in_limits = 1;
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
            in_limits = in_limits && q_out[i] >= WFS_ARM_Q_MIN[i] && q_out[i] <= WFS_ARM_Q_MAX[i];
        }
        kin_compute_tool(q_out, &got);
        double pos = math3d_dist_v3(got.p, target.p);
        double rot = math3d_angle_quat(got.q, target.q);
        int good = (rc == 0) && pos <= WFS_IK_POS_TOL_M && rot <= WFS_IK_ROT_TOL_RAD && in_limits;

        CHECK_EQ_INT(rc, 0);
        CHECK(pos <= WFS_IK_POS_TOL_M);
        CHECK(rot <= WFS_IK_ROT_TOL_RAD);
        CHECK(in_limits);
        if (good) {
            ok++;
        } else if (fails_shown < 5) {
            fails_shown++;
            fprintf(stderr, "case %d failed: rc %d pos %.6g rot %.6g attempts %d; q =", n, rc, pos,
                    rot, res.attempts);
            for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
                fprintf(stderr, " %.6f", q[i]);
            }
            fprintf(stderr, "\n");
        }
        first_try += (res.attempts == 1);
        iters_sum += res.iters;
        if (res.iters > iters_max) { iters_max = res.iters; }
        if (res.attempts > attempts_max) { attempts_max = res.attempts; }
        if (pos > pos_worst) { pos_worst = pos; }
        if (rot > rot_worst) { rot_worst = rot; }
    }

    printf("ik roundtrip: %d of %d reached the target; %d on the first attempt\n", ok, NCASES,
           first_try);
    printf("ik roundtrip: iterations mean %.1f max %d; most attempts %d; worst error %.3g m, "
           "%.3g rad\n", (double)iters_sum / NCASES, iters_max, attempts_max, pos_worst,
           rot_worst);
    return UT_DONE();
}
