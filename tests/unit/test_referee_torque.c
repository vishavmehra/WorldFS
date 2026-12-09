// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_referee_torque.c -- technical-doc 5.10: the arm's own gravity torque and the
 * payload the joints can hold. The reference here shares no formula with payload.c: the torque
 * is the numerical derivative of the potential energy V(q) = sum m_k g z_com_k(q), and the
 * Jacobian row is the numerical derivative of the tool height. */
#include <math.h>
#include <stdint.h>

#include "../../qnx/plan/arm_model.gen.h"
#include "../../qnx/plan/kin.h"
#include "../../qnx/referee/payload.h"
#include "arm_limits.gen.h"
#include "config.h"
#include "math3d.h"
#include "ut.h"

#define NJ  WFS_ARM_NJOINTS
#define H   1e-6      /* central-difference step, rad */
#define G   (-WFS_ARM_GRAVITY[2])   /* gravity magnitude, m/s^2, from the arm model */

/* Potential energy of the seven links and the hand, J. */
static double potential(const double q[NJ]) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    double c[3], v = 0.0;
    kin_compute_frames(q, f);
    for (int k = 0; k < NJ; k++) {
        math3d_apply_pose(&f[k + 1], WFS_ARM_LINK_COM[k], c);
        v += WFS_ARM_LINK_MASS_KG[k] * G * c[2];
    }
    math3d_apply_pose(&f[NJ], WFS_ARM_HAND_COM, c);
    return v + WFS_ARM_HAND_MASS_KG * G * c[2];
}

static double tool_z(const double q[NJ]) {
    wfs_pose_t t;
    kin_compute_tool(q, &t);
    return t.p[2];
}

static double central(double (*f)(const double[NJ]), const double q[NJ], int i) {
    double a[NJ], b[NJ];
    for (int k = 0; k < NJ; k++) {
        a[k] = b[k] = q[k];
    }
    a[i] += H;
    b[i] -= H;
    return (f(a) - f(b)) / (2.0 * H);
}

/* Reference limit from the numerical derivatives, with the binding joint. */
static double ref_limit(const double q[NJ], int *joint) {
    double lim = HUGE_VAL;
    *joint = -1;
    for (int i = 0; i < NJ; i++) {
        double tau = central(potential, q, i);
        double jz = fabs(central(tool_z, q, i));
        double l = (WFS_ARM_TAU_MAX[i] - fabs(tau)) / (G * jz);
        if (l < lim) {
            lim = l;
            *joint = i;
        }
    }
    return lim;
}

static void configs(double q[][NJ], int n) {
    uint32_t s = 20261208u;
    for (int c = 0; c < n; c++) {
        for (int i = 0; i < NJ; i++) {
            s = s * 1664525u + 1013904223u;
            double u = (double)(s >> 8) / 16777216.0;
            q[c][i] = WFS_ARM_Q_MIN[i] + u * (WFS_ARM_Q_MAX[i] - WFS_ARM_Q_MIN[i]);
        }
    }
}

static void test_arm_torque_is_the_energy_gradient(void) {
    static double q[40][NJ];
    configs(q, 40);
    for (int c = 0; c < 40; c++) {
        double tau[NJ];
        payload_arm_torque(q[c], tau);
        CHECK_NEAR(tau[0], 0.0, 1e-9);           /* joint 1 turns about the vertical */
        for (int i = 0; i < NJ; i++) {
            CHECK_NEAR(tau[i], central(potential, q[c], i), 1e-6);
        }
    }
    /* Fixed poses: all zero, a bent arm, and a stretched one. */
    static const double fixed[3][NJ] = {
        {0, 0, 0, 0, 0, 0, 0},
        {0, 0, 0, -1.5708, 0, 1.5708, 0},
        {0.3, 1.2, 0.2, -0.5, 0.1, 1.9, 0.4}};
    for (int c = 0; c < 3; c++) {
        double tau[NJ];
        payload_arm_torque(fixed[c], tau);
        for (int i = 0; i < NJ; i++) {
            CHECK_NEAR(tau[i], central(potential, fixed[c], i), 1e-6);
        }
    }
}

static void test_limit_matches_the_reference(void) {
    static double q[40][NJ];
    configs(q, 40);
    for (int c = 0; c < 40; c++) {
        int j, rj;
        double l = payload_torque_limit_at_q(q[c], &j);
        double r = ref_limit(q[c], &rj);
        CHECK_NEAR(l, r, 1e-5 * r);
        CHECK_EQ_INT(j, rj);
        double cap = payload_limit_at_q(q[c], &j);        /* capped at the flat limit */
        CHECK_NEAR(cap, fmin(WFS_ARM_PAYLOAD_KG, r), 1e-5 * r);
    }
}

static void test_the_torque_bound_binds(void) {
    /* Reaching out with the shoulder bent: joint 2 carries most of the arm and the load. With
     * no flat cap it would hold 3.76 kg, so a synthetic 5 kg payload is beyond it, and the joint
     * that gives way is joint 2 (index 1). */
    static const double q[NJ] = {0.3, 1.2, 0.2, -0.5, 0.1, 1.9, 0.4};
    int j, rj;
    double ref = ref_limit(q, &rj);
    double l = payload_torque_limit_at_q(q, &j);
    CHECK_NEAR(l, ref, 1e-5 * ref);
    CHECK_EQ_INT(j, 1);
    CHECK_EQ_INT(rj, 1);
    CHECK(5.0 > l);                                       /* 5 kg: the torque bound refuses */
    CHECK(3.0 < l);                                       /* 3 kg: it does not           */
    /* The pieces of the bound, from the reference: TAU_MAX - |tau_arm| over g * |J_z|. */
    double room = WFS_ARM_TAU_MAX[1] - fabs(central(potential, q, 1));
    CHECK_NEAR(l, room / (G * fabs(central(tool_z, q, 1))), 1e-5 * l);
    /* With the cap on, the flat 3.0 kg wins here and no joint is named. */
    double cap = payload_limit_at_q(q, &j);
    CHECK_NEAR(cap, WFS_ARM_PAYLOAD_KG, 0.0);
    CHECK_EQ_INT(j, -1);
}

static void test_limit_at_a_point(void) {
    double l;
    int j;
    /* A bench-height point in front of the arm is reachable with the tool pointing down, and
     * with this arm's torque limits the cap, not a joint, is what limits it. */
    CHECK_EQ_INT(payload_limit_at_point((const double[3]){0.40, 0.0, 0.30}, &l, &j), 0);
    CHECK_NEAR(l, 3.0, 0.0);
    CHECK_EQ_INT(j, -1);
    CHECK_EQ_INT(payload_limit_at_point((const double[3]){0.30, 0.20, 0.42}, &l, &j), 0);
    CHECK_NEAR(l, 3.0, 0.0);
    /* Out of reach (beyond 0.855 m, or on the base itself): no solution, no number. */
    CHECK_EQ_INT(payload_limit_at_point((const double[3]){0.85, 0.0, 0.30}, &l, &j), -1);
    CHECK_EQ_INT(payload_limit_at_point((const double[3]){0.0, 0.0, 0.30}, &l, &j), -1);
    CHECK_EQ_INT(payload_limit_at_point((const double[3]){2.0, 0.0, 0.30}, &l, &j), -1);
}

static void test_judge(void) {
    const double near_a[3] = {0.30, 0.20, 0.42}, near_b[3] = {0.20, -0.30, 0.30};
    const double far_a[3] = {0.85, 0.0, 0.30}, far_b[3] = {2.0, 0.0, 0.30};
    payload_result_t r;
    /* Both points solved: 2.4 kg is allowed, the limit is the flat 3.0. */
    CHECK_EQ_INT(payload_judge(2.4, near_a, near_b, &r), 0);
    CHECK_EQ_INT(r.points, 2);
    CHECK_NEAR(r.limit_kg, 3.0, 0.0);
    CHECK_EQ_INT(r.joint, -1);
    CHECK_EQ_INT(payload_judge(3.0, near_a, near_b, &r), 0);          /* exactly the limit */
    CHECK_EQ_INT(payload_judge(3.0 + 1e-12, near_a, near_b, &r), 0);  /* float noise */
    /* The flat test comes first and needs no solution: nothing is solved when it refuses. */
    CHECK_EQ_INT(payload_judge(4.65, near_a, near_b, &r), 1);
    CHECK_EQ_INT(r.points, 0);
    CHECK_NEAR(r.limit_kg, 3.0, 0.0);
    CHECK_EQ_INT(r.joint, -1);
    CHECK_EQ_INT(payload_judge(3.01, near_a, near_b, &r), 1);
    /* A point that cannot be reached is skipped (reach is check 14's), the other still counts. */
    CHECK_EQ_INT(payload_judge(2.4, far_a, near_b, &r), 0);
    CHECK_EQ_INT(r.points, 1);
    CHECK_EQ_INT(payload_judge(2.4, near_a, far_b, &r), 0);
    CHECK_EQ_INT(r.points, 1);
    CHECK_EQ_INT(payload_judge(2.4, far_a, far_b, &r), 0);
    CHECK_EQ_INT(r.points, 0);
    CHECK_NEAR(r.limit_kg, 3.0, 0.0);
}

/* Fail closed (L5 finding): every limit test is "above the limit", false for a NaN, so a NaN
 * mass or a NaN torque used to pass for "fits". Each of these is refused or gives no room. */
static void test_non_finite_refuses(void) {
    const double a[3] = {0.30, 0.20, 0.42}, b[3] = {0.20, -0.30, 0.30};
    const double bad[4] = {NAN, INFINITY, -INFINITY, -1.0};
    payload_result_t r;
    CHECK_EQ_INT(payload_judge(2.4, a, b, &r), 0);                    /* the control: it fits */
    for (int k = 0; k < 4; k++) {
        CHECK_EQ_INT(payload_judge(bad[k], a, b, &r), 1);             /* the mass */
        CHECK_EQ_INT(r.points, 0);                                    /* nothing was solved */
        CHECK_NEAR(r.limit_kg, WFS_ARM_PAYLOAD_KG, 0.0);
        CHECK_EQ_INT(r.joint, -1);
    }
    for (int k = 0; k < 3; k++) {                                     /* a point: NaN, +-inf */
        for (int c = 0; c < 3; c++) {
            double pa[3] = {a[0], a[1], a[2]}, pb[3] = {b[0], b[1], b[2]};
            pa[c] = bad[k];
            pb[c] = bad[k];
            CHECK_EQ_INT(payload_judge(2.4, pa, b, &r), 1);
            CHECK_EQ_INT(payload_judge(2.4, a, pb, &r), 1);
        }
    }
    CHECK_EQ_INT(payload_judge(2.4, NULL, b, &r), 1);
    CHECK_EQ_INT(payload_judge(2.4, a, NULL, &r), 1);
    /* A mass sum that overflowed to inf or NaN (the referee adds masses) is the same case. */
    CHECK_EQ_INT(payload_judge(INFINITY - INFINITY, a, b, &r), 1);

    /* The torque bound: a q with a NaN or an infinity has no torque, so no room (0 kg), and the
     * joint that has none is named. It used to be skipped, so the cap alone (3 kg) answered. */
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < NJ; i++) {
            double q[NJ] = {0.3, 1.2, 0.2, -0.5, 0.1, 1.9, 0.4};
            int j = -2;
            q[i] = bad[k];
            CHECK_NEAR(payload_torque_limit_at_q(q, &j), 0.0, 0.0);
            CHECK(j >= 0 && j < NJ);
            CHECK_NEAR(payload_limit_at_q(q, &j), 0.0, 0.0);
            CHECK(j >= 0 && j < NJ);
        }
    }
    double l = -1.0;
    int j;
    for (int k = 0; k < 3; k++) {
        for (int c = 0; c < 3; c++) {
            double p[3] = {0.40, 0.0, 0.30};
            p[c] = bad[k];
            CHECK_EQ_INT(payload_limit_at_point(p, &l, &j), -1);      /* no number, no solution */
        }
    }
}

int main(void) {
    test_arm_torque_is_the_energy_gradient();
    test_limit_matches_the_reference();
    test_the_torque_bound_binds();
    test_limit_at_a_point();
    test_judge();
    test_non_finite_refuses();
    return UT_DONE();
}
