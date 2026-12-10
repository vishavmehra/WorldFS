// SOURCES: qnx/plan/weigh.c qnx/plan/kin.c qnx/common/math3d.c
/* tests/unit/test_plan_weigh.c -- P1-10, weigh by lifting.
 *
 * The torques here come from kin_compute_gravity() with the payload in the gripper, which is the
 * same model weigh.c inverts. So these tests prove the inversion (exact recovery, the noise
 * statistics, every refusal). That the model itself matches MuJoCo is tests/py/test_weigh_mujoco.py,
 * which feeds the estimator torques MuJoCo computed with its own dynamics. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/weigh.h"
#include "../../qnx/plan/kin.h"

#define NJ WFS_ARM_NJOINTS

static uint32_t g_rng = 12345u;
static double unit(void) {                 /* uniform in [0,1) */
    g_rng = g_rng * 1664525u + 1013904223u;
    return (g_rng >> 8) / 16777216.0;
}
static double gauss(void) {                /* sum of 12 uniforms, mean 0, sd 1 */
    double s = 0.0;
    for (int i = 0; i < 12; i++) s += unit();
    return s - 6.0;
}

/* Reach poses, all with the arm well away from straight up. */
static const double POSE[5][NJ] = {
    {0.0, 0.5, 0.0, -1.5, 0.0, 1.5, 0.0},
    {0.3, 0.8, 0.0, -1.0, 0.1, 1.8, 0.2},
    {-0.4, 0.3, 0.2, -2.0, 0.0, 1.6, -0.3},
    {0.1, -0.5, 0.0, -2.0, 0.0, 1.5, 0.0},
    {0.0, 0.0, 0.0, -1.57079, 0.0, 1.57079, -0.7853},
};

/* n samples, the payload m_kg held at com (NULL = tool point), torque noise sd_nm, cycling over
 * the poses. */
static void make(weigh_sample_t *s, int n, double m_kg, const double com[3], double sd_nm) {
    for (int k = 0; k < n; k++) {
        const double *q = POSE[k % 5];
        double tau[NJ];
        kin_compute_gravity(q, m_kg, com, tau);
        for (int i = 0; i < NJ; i++) {
            s[k].q[i] = q[i];
            s[k].qd[i] = 0.0;
            s[k].tau[i] = tau[i] + sd_nm * gauss();
        }
    }
}

static void test_exact_recovery(void) {
    static const double masses[] = {0.05, 0.31, 1.0, 2.5, 3.0};
    weigh_sample_t s[10];
    for (size_t i = 0; i < sizeof masses / sizeof masses[0]; i++) {
        weigh_result_t r;
        make(s, 10, masses[i], NULL, 0.0);
        CHECK_EQ_INT(weigh_estimate(s, 10, NULL, &r), WEIGH_OK);
        CHECK_NEAR(r.mass_kg, masses[i], 1e-9);
        CHECK_NEAR(r.raw_kg, masses[i], 1e-9);
        CHECK(r.sigma_kg < 1e-9);
        CHECK(r.rms_nm < 1e-9);
        CHECK_EQ_INT(r.n_used, 10);
        CHECK_EQ_INT(r.n_skipped, 0);
    }
}

static void test_payload_off_the_tool_point(void) {
    const double com[3] = {0.004, -0.002, 0.03};       /* the held object's centre, tool frame */
    weigh_sample_t s[10];
    weigh_result_t r;
    make(s, 10, 0.8, com, 0.0);
    CHECK_EQ_INT(weigh_estimate(s, 10, com, &r), WEIGH_OK);
    CHECK_NEAR(r.mass_kg, 0.8, 1e-9);
    /* Wrong centre: the estimate moves a little and the residual no longer vanishes. */
    CHECK_EQ_INT(weigh_estimate(s, 10, NULL, &r), WEIGH_OK);
    CHECK(fabs(r.mass_kg - 0.8) > 1e-6);
    CHECK(r.rms_nm > 1e-6);
}

static void test_noise_statistics(void) {
    /* 400 trials of 20 samples at sd 0.05 N*m: the error must be inside 3 sigma_kg almost
     * always, and the reported sigma_kg must match the spread of the errors. */
    const double sd = 0.05, m = 1.0;
    enum { TRIALS = 400, N = 20 };
    weigh_sample_t s[N];
    double sum = 0.0, sum2 = 0.0, sig = 0.0;
    int outside = 0;
    for (int t = 0; t < TRIALS; t++) {
        weigh_result_t r;
        make(s, N, m, NULL, sd);
        CHECK_EQ_INT(weigh_estimate(s, N, NULL, &r), WEIGH_OK);
        double e = r.raw_kg - m;
        sum += e;
        sum2 += e * e;
        sig += r.sigma_kg;
        if (fabs(e) > 3.0 * r.sigma_kg) outside++;
    }
    double mean = sum / TRIALS, sd_err = sqrt(sum2 / TRIALS - mean * mean), sig_mean = sig / TRIALS;
    CHECK(fabs(mean) < 4.0 * sd_err / sqrt((double)TRIALS));          /* unbiased */
    CHECK(sig_mean > 0.8 * sd_err && sig_mean < 1.2 * sd_err);        /* honest error bar */
    CHECK(outside <= 6);                                              /* 3 sigma: about 0.3% */
    CHECK(sig_mean < 0.01);                                           /* and it is tight */
}

static void test_skips_and_refusals(void) {
    weigh_sample_t s[12];
    weigh_result_t r;
    make(s, 12, 0.5, NULL, 0.0);
    /* A moving sample, a NaN sample and an infinite one are skipped and counted. */
    s[2].qd[3] = WFS_WEIGH_QD_MAX_RAD_S * 2.0;
    s[5].tau[1] = NAN;
    s[7].q[0] = INFINITY;
    CHECK_EQ_INT(weigh_estimate(s, 12, NULL, &r), WEIGH_OK);
    CHECK_EQ_INT(r.n_used, 9);
    CHECK_EQ_INT(r.n_skipped, 3);
    CHECK_NEAR(r.mass_kg, 0.5, 1e-9);
    /* Right at the speed limit still counts. */
    s[2].qd[3] = WFS_WEIGH_QD_MAX_RAD_S;
    CHECK_EQ_INT(weigh_estimate(s, 12, NULL, &r), WEIGH_OK);
    CHECK_EQ_INT(r.n_used, 10);
    /* Too few. */
    CHECK_EQ_INT(weigh_estimate(s, WFS_WEIGH_MIN_SAMPLES - 1, NULL, &r), WEIGH_FEW);
    CHECK_EQ_INT(r.n_used, WFS_WEIGH_MIN_SAMPLES - 1);
    CHECK_EQ_INT(weigh_estimate(s, WFS_WEIGH_MIN_SAMPLES, NULL, &r), WEIGH_OK);
    CHECK_EQ_INT(weigh_estimate(s, 0, NULL, &r), WEIGH_FEW);
    CHECK_EQ_INT(weigh_estimate(NULL, 0, NULL, &r), WEIGH_FEW);
    /* Arguments. */
    CHECK_EQ_INT(weigh_estimate(NULL, 5, NULL, &r), WEIGH_ARGS);
    CHECK_EQ_INT(weigh_estimate(s, 12, NULL, NULL), WEIGH_ARGS);
    const double bad[3] = {0.0, NAN, 0.0};
    CHECK_EQ_INT(weigh_estimate(s, 12, bad, &r), WEIGH_ARGS);
    /* Every sample moving: nothing to weigh. */
    for (int k = 0; k < 12; k++) s[k].qd[0] = 1.0;
    CHECK_EQ_INT(weigh_estimate(s, 12, NULL, &r), WEIGH_FEW);
    CHECK_EQ_INT(r.n_skipped, 12);
}

static void test_weak_pose(void) {
    /* Arm straight up: the tool is over the base and a payload hardly loads a joint. */
    weigh_sample_t s[10];
    weigh_result_t r;
    const double up[NJ] = {0, 0, 0, 0, 0, 0, 0};
    double a[NJ], b[NJ], n2 = 0.0;
    kin_compute_gravity(up, 0.0, NULL, a);
    kin_compute_gravity(up, 1.0, NULL, b);
    for (int i = 0; i < NJ; i++) n2 += (b[i] - a[i]) * (b[i] - a[i]);
    CHECK(sqrt(n2) < WFS_WEIGH_SENS_MIN_NM_KG);              /* the premise: 1.2 < 2.0 */
    for (int k = 0; k < 10; k++) {
        double tau[NJ];
        kin_compute_gravity(up, 1.0, NULL, tau);
        memcpy(s[k].q, up, sizeof up);
        memset(s[k].qd, 0, sizeof s[k].qd);
        memcpy(s[k].tau, tau, sizeof tau);
    }
    CHECK_EQ_INT(weigh_estimate(s, 10, NULL, &r), WEIGH_WEAK);
    CHECK_EQ_INT(r.n_used, 10);
    /* A normal reach is far above the limit. */
    make(s, 10, 1.0, NULL, 0.0);
    kin_compute_gravity(POSE[0], 0.0, NULL, a);
    kin_compute_gravity(POSE[0], 1.0, NULL, b);
    n2 = 0.0;
    for (int i = 0; i < NJ; i++) n2 += (b[i] - a[i]) * (b[i] - a[i]);
    CHECK(sqrt(n2) > 3.0 * WFS_WEIGH_SENS_MIN_NM_KG);
}

static void test_empty_hand_and_negative(void) {
    weigh_sample_t s[10];
    weigh_result_t r;
    make(s, 10, 0.0, NULL, 0.0);
    CHECK_EQ_INT(weigh_estimate(s, 10, NULL, &r), WEIGH_OK);
    CHECK_NEAR(r.mass_kg, 0.0, 1e-9);
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    o.mass_kg = 0.3;
    o.mass_src = MASS_PRIOR;
    CHECK_EQ_INT(weigh_accept(&r, &o), 0);                   /* an empty hand measures nothing */
    CHECK_NEAR(o.mass_kg, 0.3, 0.0);
    /* Torques lighter than the bare arm give a negative raw value, clamped to 0. */
    make(s, 10, -0.4, NULL, 0.0);
    CHECK_EQ_INT(weigh_estimate(s, 10, NULL, &r), WEIGH_OK);
    CHECK_NEAR(r.raw_kg, -0.4, 1e-9);
    CHECK_NEAR(r.mass_kg, 0.0, 0.0);
    CHECK_EQ_INT(weigh_accept(&r, &o), 0);
}

static void test_accept(void) {
    weigh_sample_t s[20];
    weigh_result_t r;
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    o.mass_kg = 0.9;
    o.mass_src = MASS_PRIOR;
    make(s, 20, 0.42, NULL, 0.02);
    CHECK_EQ_INT(weigh_estimate(s, 20, NULL, &r), WEIGH_OK);
    CHECK_EQ_INT(weigh_accept(&r, &o), 1);
    CHECK_NEAR(o.mass_kg, 0.42, 0.02);
    CHECK_EQ_INT((int)o.mass_src, MASS_MEASURED);
    /* An error that does not follow the payload, here 20 N*m up and down on joint 2, makes the
     * scatter large, so the result is not called measured. */
    make(s, 20, 0.42, NULL, 0.0);
    for (int k = 0; k < 20; k++) s[k].tau[1] += (k % 2) ? 20.0 : -20.0;
    o.mass_kg = 0.9;
    o.mass_src = MASS_VLM;
    CHECK_EQ_INT(weigh_estimate(s, 20, NULL, &r), WEIGH_OK);
    CHECK(r.sigma_kg > WFS_WEIGH_SIGMA_MAX_KG);
    CHECK_EQ_INT(weigh_accept(&r, &o), 0);
    CHECK_NEAR(o.mass_kg, 0.9, 0.0);
    CHECK_EQ_INT((int)o.mass_src, MASS_VLM);
    /* Not OK, NULLs. */
    weigh_result_t few;
    CHECK_EQ_INT(weigh_estimate(s, 2, NULL, &few), WEIGH_FEW);
    CHECK_EQ_INT(weigh_accept(&few, &o), 0);
    CHECK_EQ_INT(weigh_accept(NULL, &o), 0);
    CHECK_EQ_INT(weigh_accept(&r, NULL), 0);
}

int main(void) {
    test_exact_recovery();
    test_payload_off_the_tool_point();
    test_noise_statistics();
    test_skips_and_refusals();
    test_weak_pose();
    test_empty_hand_and_negative();
    test_accept();
    return UT_DONE();
}
