// SOURCES: qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c
/* tests/unit/test_ik_edge.c -- what ik_solve_pose does when it cannot or should not succeed.
 * "Unreachable poses return failure, not garbage" (technical-doc 5.11): -1, q_out inside the
 * limits and finite, the best attempt's errors reported. Plus: determinism, a NULL result, a
 * seed outside the limits or NaN, an unnormalised target quaternion, a seed that is already
 * the answer. */
#include <string.h>

#include "../../qnx/plan/ik.h"
#include "../../qnx/plan/kin.h"
#include "math3d.h"
#include "ut.h"

#define NJ WFS_ARM_NJOINTS

static int in_limits(const double q[NJ]) {
    for (int i = 0; i < NJ; i++) {
        if (!(q[i] >= WFS_ARM_Q_MIN[i] && q[i] <= WFS_ARM_Q_MAX[i])) {
            return 0;
        }
    }
    return 1;
}

static void mid(double q[NJ]) {
    for (int i = 0; i < NJ; i++) {
        q[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
    }
}

/* A fixed reachable pose: tool pose at a comfortable joint vector. */
static void sample_target(double q[NJ], wfs_pose_t *t) {
    double s[NJ] = {0.4, -0.5, 0.3, -1.5, 0.2, 1.8, -0.4};
    memcpy(q, s, sizeof s);
    kin_compute_tool(q, t);
}

static void test_unreachable(void) {
    double seed[NJ], out[NJ];
    mid(seed);
    wfs_pose_t t;
    math3d_set_v3(t.p, 3.0, 0.0, 0.5);                       /* far beyond the arm's reach */
    math3d_identity_quat(t.q);
    wfs_ik_result_t res;
    CHECK_EQ_INT(ik_solve_pose(&t, seed, out, &res), -1);
    CHECK(in_limits(out));
    CHECK_EQ_INT(res.attempts, WFS_IK_RESTARTS);             /* tried every seed before giving up */
    CHECK(res.iters > 0 && res.iters <= WFS_IK_RESTARTS * WFS_IK_MAX_ITERS);
    CHECK(res.pos_err_m > 1.0 && res.pos_err_m < 3.0);       /* it got as close as the arm can */
    wfs_pose_t got;
    kin_compute_tool(out, &got);                             /* the numbers describe q_out */
    CHECK_NEAR(math3d_dist_v3(got.p, t.p), res.pos_err_m, 1e-9);
    CHECK_NEAR(math3d_angle_quat(got.q, t.q), res.rot_err_rad, 1e-9);

    math3d_set_v3(t.p, 0.0, 0.0, -2.0);                      /* far below the bench */
    CHECK_EQ_INT(ik_solve_pose(&t, seed, out, NULL), -1);
    CHECK(in_limits(out));
}

static void test_bad_target(void) {
    double seed[NJ], out[NJ];
    mid(seed);
    wfs_pose_t t;
    wfs_ik_result_t res;
    math3d_set_v3(t.p, 0.4, 0.0, 0.4);
    math3d_identity_quat(t.q);
    t.p[1] = NAN;
    CHECK_EQ_INT(ik_solve_pose(&t, seed, out, &res), -1);
    CHECK(in_limits(out));
    CHECK_EQ_INT(res.attempts, 0);
    t.p[1] = 0.0;
    t.q[0] = INFINITY;
    CHECK_EQ_INT(ik_solve_pose(&t, seed, out, &res), -1);
    CHECK(in_limits(out));
    t.q[0] = t.q[1] = t.q[2] = t.q[3] = 0.0;                 /* zero quaternion: no orientation */
    CHECK_EQ_INT(ik_solve_pose(&t, seed, out, &res), -1);
    CHECK(in_limits(out));
}

static void test_seeds(void) {
    double q[NJ], out[NJ];
    wfs_pose_t t;
    sample_target(q, &t);
    wfs_ik_result_t res;

    /* Seed outside the limits, and seed with NaN: still inside the limits, still solved. */
    double wild[NJ] = {10, -10, 10, 10, -10, 10, -10};
    CHECK_EQ_INT(ik_solve_pose(&t, wild, out, &res), 0);
    CHECK(in_limits(out));
    double nanseed[NJ] = {NAN, 0, 0, 0, 0, 0, NAN};
    CHECK_EQ_INT(ik_solve_pose(&t, nanseed, out, &res), 0);
    CHECK(in_limits(out));

    /* The seed is already the answer: no iteration, one attempt. */
    CHECK_EQ_INT(ik_solve_pose(&t, q, out, &res), 0);
    CHECK_EQ_INT(res.iters, 0);
    CHECK_EQ_INT(res.attempts, 1);
    for (int i = 0; i < NJ; i++) {
        CHECK_NEAR(out[i], q[i], 1e-12);
    }

    /* A seed near the answer needs few iterations. */
    double near[NJ];
    for (int i = 0; i < NJ; i++) {
        near[i] = q[i] + 0.05;
    }
    CHECK_EQ_INT(ik_solve_pose(&t, near, out, &res), 0);
    CHECK_EQ_INT(res.attempts, 1);
    CHECK(res.iters >= 1 && res.iters <= 10);
}

static void test_target_quat_scale(void) {
    double q[NJ], seed[NJ], out[NJ];
    wfs_pose_t t;
    sample_target(q, &t);
    mid(seed);
    for (int i = 0; i < 4; i++) {
        t.q[i] *= 2.0;                                       /* not unit length */
    }
    wfs_ik_result_t res;
    CHECK_EQ_INT(ik_solve_pose(&t, seed, out, &res), 0);
    CHECK(res.rot_err_rad <= WFS_IK_ROT_TOL_RAD);
    CHECK(in_limits(out));
}

static void test_determinism(void) {
    double q[NJ], seed[NJ], a[NJ], b[NJ];
    wfs_pose_t t;
    sample_target(q, &t);
    mid(seed);
    t.p[0] += 0.9;                                           /* make it need restarts or fail */
    wfs_ik_result_t ra, rb;
    int rca = ik_solve_pose(&t, seed, a, &ra);
    int rcb = ik_solve_pose(&t, seed, b, &rb);
    CHECK_EQ_INT(rca, rcb);
    CHECK(memcmp(a, b, sizeof a) == 0);
    CHECK(memcmp(&ra, &rb, sizeof ra) == 0);
}

int main(void) {
    test_unreachable();
    test_bad_target();
    test_seeds();
    test_target_quat_scale();
    test_determinism();
    return UT_DONE();
}
