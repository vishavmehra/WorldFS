/* qnx/plan/ik.c -- inverse kinematics of the 7-joint arm by damped least squares (pure).
 *
 * One attempt iterates
 *     dq = J^T (J J^T + lambda^2 I)^-1 e  +  (I - J^+ J) k (q_mid - q) / mu
 * with e = [position error; orientation error as a rotation vector], both in the bench frame.
 * Joints that sit on a limit and would move out are frozen for that step; the step is scaled
 * to a largest joint change; q is clamped to the limits every iteration.
 *
 * A step is kept only if it makes the error smaller (Levenberg-Marquardt). Otherwise it is
 * thrown away and the damping is multiplied by WFS_IK_MU_UP, which shortens the next step and
 * turns it toward the gradient; every kept step lets it fall back toward 1. Near a singular
 * pose the linear model is wrong in the weak direction, and without this the iteration
 * overshoots and wanders (BUG-001). A failed attempt is followed by a restart from a fixed
 * seed. No allocation, no globals: the same inputs always give the same answer.
 */
#include "ik.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "kin.h"
#include "math3d.h"
#include "matn.h"

#define IK_LCG_SEED 20261208u     /* any constant: it only has to be the same on every call */

typedef struct {
    double q[WFS_ARM_NJOINTS];
    double pos_err_m;
    double rot_err_rad;
    int    iters;
} ik_attempt_t;

static double mid_range(int i) {
    return 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
}

static void clamp_to_limits(double q[WFS_ARM_NJOINTS]) {
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        if (!(q[i] >= WFS_ARM_Q_MIN[i])) {            /* also catches NaN */
            q[i] = isnan(q[i]) ? mid_range(i) : WFS_ARM_Q_MIN[i];
        } else if (q[i] > WFS_ARM_Q_MAX[i]) {
            q[i] = WFS_ARM_Q_MAX[i];
        }
    }
}

/* 32-bit LCG; the top 24 bits make a number in [0, 1). */
static double lcg_unit(uint32_t *state) {
    *state = *state * 1664525u + 1013904223u;
    return (double)(*state >> 8) * (1.0 / 16777216.0);
}

/* How far a result is from converged: <= 1 means inside both tolerances. */
static double score(double pos_err_m, double rot_err_rad) {
    return fmax(pos_err_m / WFS_IK_POS_TOL_M, rot_err_rad / WFS_IK_ROT_TOL_RAD);
}

static double norm6(const double e[6]) {
    double s = 0.0;
    for (int i = 0; i < 6; i++) {
        s += e[i] * e[i];
    }
    return sqrt(s);
}

/* e = [target - tool position; rotation vector of the turn that takes tool to target]. */
static void pose_error(const wfs_pose_t *target, const wfs_pose_t *tool, double e[6]) {
    double qc[4], d[4];
    math3d_sub_v3(target->p, tool->p, e);
    math3d_conj_quat(tool->q, qc);
    math3d_mul_quat(target->q, qc, d);
    math3d_rotvec_quat(d, &e[3]);
}

/* One damped least squares step for the joints not frozen (a frozen joint has a zero column, so
 * it gets no step), plus the null-space pull toward mid-range. The task part is damped (stable
 * near singularities). The pull is projected with the much lighter damping WFS_IK_DAMP_MIN, so
 * that it stays in the null space of J. */
static int dls_masked(const double J[6][WFS_ARM_NJOINTS], const int frozen[WFS_ARM_NJOINTS],
                      const double e[6], const double q[WFS_ARM_NJOINTS], double mu,
                      double dq[WFS_ARM_NJOINTS]) {
    double Jm[6][WFS_ARM_NJOINTS], JJt[6][6], M[6][6], L[6][6], y[6];
    /* Damping falls in proportion to the error once the error is below 1 (m and rad together),
     * so the last millimetres converge fast even where J is nearly singular; far from the
     * target it is the full WFS_IK_LAMBDA. It never drops below WFS_IK_DAMP_MIN. mu >= 1 is the
     * extra damping of the caller after a rejected step. */
    double lam = mu * fmax(WFS_IK_LAMBDA * fmin(1.0, norm6(e)), WFS_IK_DAMP_MIN);
    for (int i = 0; i < 6; i++) {
        for (int k = 0; k < WFS_ARM_NJOINTS; k++) {
            Jm[i][k] = frozen[k] ? 0.0 : J[i][k];
        }
    }
    matn_aat_6x7(Jm, JJt);
    for (int i = 0; i < 6; i++) {
        for (int j = 0; j < 6; j++) {
            M[i][j] = JJt[i][j];
        }
        M[i][i] += lam * lam;
    }
    if (matn_chol_6(M, L) != 0) {
        return -1;
    }
    matn_chol_solve_6(L, e, y);
    matn_mulv_t_6x7(Jm, y, dq);                       /* J^T (J J^T + lambda^2 I)^-1 e */

    for (int i = 0; i < 6; i++) {
        JJt[i][i] += WFS_IK_DAMP_MIN * WFS_IK_DAMP_MIN;
    }
    if (matn_chol_6(JJt, L) != 0) {
        return 0;                                     /* no pull this time; the task step stands */
    }
    /* (I - J^+ J) v: the part of the pull that does not move the tool. */
    double v[WFS_ARM_NJOINTS], w[6], z[6], jz[WFS_ARM_NJOINTS];
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        v[i] = frozen[i] ? 0.0 : WFS_IK_NULL_GAIN * (mid_range(i) - q[i]) / mu;
    }
    matn_mulv_6x7(Jm, v, w);
    matn_chol_solve_6(L, w, z);
    matn_mulv_t_6x7(Jm, z, jz);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        dq[i] += v[i] - jz[i];
    }
    return 0;
}

/* The step with joint limits respected: a joint that sits on a limit and would move further
 * out is frozen and the step is solved again without it, so the other joints take over its
 * share. (Clamping alone leaves the tool pulled toward a pose the arm cannot reach.) */
static int dls_step(const double J[6][WFS_ARM_NJOINTS], const double e[6],
                    const double q[WFS_ARM_NJOINTS], double mu, double dq[WFS_ARM_NJOINTS]) {
    int frozen[WFS_ARM_NJOINTS] = {0};
    for (int pass = 0; pass < WFS_ARM_NJOINTS; pass++) {
        if (dls_masked(J, frozen, e, q, mu, dq) != 0) {
            return -1;
        }
        int again = 0;
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
            int out = (q[i] <= WFS_ARM_Q_MIN[i] && dq[i] < 0.0) ||
                      (q[i] >= WFS_ARM_Q_MAX[i] && dq[i] > 0.0);
            if (out && !frozen[i]) {
                frozen[i] = 1;
                again = 1;
            }
        }
        if (!again) {
            break;
        }
    }
    return 0;
}

/* Iterates from q (updated in place). Returns 1 if the tool pose reached both tolerances.
 * Every trial step counts against WFS_IK_MAX_ITERS, kept or thrown away, so the work per
 * attempt stays bounded. */
static int run_attempt(const wfs_pose_t *target, double q[WFS_ARM_NJOINTS], ik_attempt_t *out) {
    wfs_pose_t tool;
    double e[6], J[6][WFS_ARM_NJOINTS];
    double mu = 1.0;
    int converged = 0, have_j = 0, it;

    kin_compute_tool(q, &tool);
    pose_error(target, &tool, e);
    for (it = 0;; it++) {
        out->pos_err_m = math3d_norm_v3(e);
        out->rot_err_rad = math3d_norm_v3(&e[3]);
        if (score(out->pos_err_m, out->rot_err_rad) <= 1.0) {
            converged = 1;
            break;
        }
        if (it >= WFS_IK_MAX_ITERS) {
            break;
        }

        double dq[WFS_ARM_NJOINTS], qn[WFS_ARM_NJOINTS], en[6];
        if (!have_j) {                                /* J only changes when a step is kept */
            kin_compute_jacobian(q, J);
            have_j = 1;
        }
        if (dls_step(J, e, q, mu, dq) != 0) {
            break;
        }
        double biggest = 0.0;
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
            biggest = fmax(biggest, fabs(dq[i]));
        }
        double scale = (biggest > WFS_IK_STEP_MAX_RAD) ? WFS_IK_STEP_MAX_RAD / biggest : 1.0;
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
            qn[i] = q[i] + scale * dq[i];
        }
        clamp_to_limits(qn);
        kin_compute_tool(qn, &tool);
        pose_error(target, &tool, en);

        if (norm6(en) < norm6(e)) {                   /* kept */
            for (int i = 0; i < WFS_ARM_NJOINTS; i++) { q[i] = qn[i]; }
            for (int i = 0; i < 6; i++) { e[i] = en[i]; }
            have_j = 0;
            mu = fmax(1.0, mu * WFS_IK_MU_DOWN);
        } else {                                      /* thrown away: damp harder, same q */
            mu *= WFS_IK_MU_UP;
            if (mu > WFS_IK_MU_MAX) {
                break;                                /* nothing improves it: a local minimum */
            }
        }
    }
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        out->q[i] = q[i];
    }
    out->iters = it;
    return converged;
}

int ik_solve_pose(const wfs_pose_t *target, const double q_seed[WFS_ARM_NJOINTS],
                  double q_out[WFS_ARM_NJOINTS], wfs_ik_result_t *res) {
    double start[WFS_ARM_NJOINTS];
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        start[i] = q_seed[i];
    }
    clamp_to_limits(start);

    wfs_pose_t goal = *target;
    int target_ok = isfinite(goal.p[0] + goal.p[1] + goal.p[2] + goal.q[0] + goal.q[1] +
                             goal.q[2] + goal.q[3]) && math3d_normalize_quat(goal.q) == 0;
    if (!target_ok) {                                 /* nothing to aim at: fail, stay in limits */
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
            q_out[i] = start[i];
        }
        if (res != NULL) {
            res->iters = 0;
            res->attempts = 0;
            res->pos_err_m = INFINITY;
            res->rot_err_rad = INFINITY;
        }
        return -1;
    }

    int seed_is_mid = 1;
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        seed_is_mid = seed_is_mid && (start[i] == mid_range(i));
    }

    ik_attempt_t best = {{0}, INFINITY, INFINITY, 0};
    double best_score = INFINITY;
    uint32_t rng = IK_LCG_SEED;
    int total_iters = 0, attempts = 0, ok = 0;

    while (attempts < WFS_IK_RESTARTS && !ok) {
        double q[WFS_ARM_NJOINTS];
        if (attempts == 0) {
            for (int i = 0; i < WFS_ARM_NJOINTS; i++) { q[i] = start[i]; }
        } else if (attempts == 1 && !seed_is_mid) {
            for (int i = 0; i < WFS_ARM_NJOINTS; i++) { q[i] = mid_range(i); }
        } else {
            for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
                q[i] = WFS_ARM_Q_MIN[i] + (WFS_ARM_Q_MAX[i] - WFS_ARM_Q_MIN[i]) * lcg_unit(&rng);
            }
        }
        ik_attempt_t a;
        ok = run_attempt(&goal, q, &a);
        attempts++;
        total_iters += a.iters;
        double s = score(a.pos_err_m, a.rot_err_rad);
        if (s < best_score) {
            best_score = s;
            best = a;
        }
    }

    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        q_out[i] = best.q[i];
    }
    if (res != NULL) {
        res->iters = total_iters;
        res->attempts = attempts;
        res->pos_err_m = best.pos_err_m;
        res->rot_err_rad = best.rot_err_rad;
    }
    return ok ? 0 : -1;
}
