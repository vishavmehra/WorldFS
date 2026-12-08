// SOURCES: qnx/ctrl/law.c qnx/plan/kin.c qnx/common/math3d.c
/* tests/unit/test_ctrl_law.c -- the control law of wfs-ctrl (technical-doc 5.15, testing.md
 * 'law'): tau = Kp (q_des - q) + Kd (qd_des - qd) + g(q), g from kin_compute_gravity with the
 * payload in the gripper. Covers zero error, the sign of each term, joint independence, the
 * payload, the clamps and the slew, and a state, sample or payload with a NaN. */
#include <string.h>

#include "../../qnx/ctrl/law.h"
#include "../../qnx/plan/kin.h"
#include "ut.h"

#define NJ WFS_ARM_NJOINTS

static void mid_q(double q[NJ]) {
    for (int i = 0; i < NJ; i++) q[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
}

static wfs_arm_state_t state_at(double offset) {
    wfs_arm_state_t s;
    memset(&s, 0, sizeof s);
    wfs_hdr_init(&s.hdr, WFS_MSG_ARM_STATE, 0);
    mid_q(s.q);
    for (int i = 0; i < NJ; i++) s.q[i] += offset;
    return s;
}

static wfs_traj_sample_t sample_at(double offset) {
    wfs_traj_sample_t t;
    memset(&t, 0, sizeof t);
    mid_q(t.q);
    for (int i = 0; i < NJ; i++) t.q[i] += offset;
    t.grip_m = 0.04;
    return t;
}

static const law_payload_t ONE_KG = {1.0, {0.01, -0.02, -0.03}};

/* law_compute with the normal closing force; the tests of the force call law_compute itself. */
static int lc(const wfs_arm_state_t *s, const wfs_traj_sample_t *t, uint32_t mode, uint32_t tick,
              const wfs_arm_cmd_t *prev, const law_payload_t *held, wfs_arm_cmd_t *out) {
    return law_compute(s, t, mode, tick, prev, held, WFS_ARM_GRIP_FORCE_N, out);
}

static int finite_cmd(const wfs_arm_cmd_t *c) {
    for (int i = 0; i < NJ; i++) {
        if (!isfinite(c->val[i])) return 0;
    }
    return isfinite(c->grip_target_m) && isfinite(c->grip_force_n);
}

/* What a result of 2 leaves in out: LAW_MODE_NONE (no WFS_ARM_MODE_*; note that mode 0 IS
 * torque), a header that fails wfs_hdr_ok, no joint value, no gripper opening or force. Nothing
 * that could be sent. */
#define CHECK_NOT_SENDABLE(c)  \
    do {  \
        CHECK(!wfs_hdr_ok(&(c).hdr, WFS_MSG_ARM_CMD)); \
        CHECK((c).mode != WFS_ARM_MODE_TORQUE && (c).mode != WFS_ARM_MODE_POSITION); \
        CHECK_EQ_INT((c).mode, LAW_MODE_NONE); \
        for (int i_ = 0; i_ < NJ; i_++) CHECK_NEAR((c).val[i_], 0.0, 0.0); \
        CHECK_NEAR((c).grip_target_m, 0.0, 0.0); \
        CHECK_NEAR((c).grip_force_n, 0.0, 0.0); \
        CHECK(finite_cmd(&(c))); \
    } while (0)

/* Zero error and zero velocity: the command is gravity alone, with and without a payload. */
static void test_zero_error_is_gravity(void) {
    wfs_arm_state_t s = state_at(0.0);
    wfs_traj_sample_t t = sample_at(0.0);
    double g0[NJ], g1[NJ];
    wfs_arm_cmd_t c;
    kin_compute_gravity(s.q, 0.0, NULL, g0);
    kin_compute_gravity(s.q, ONE_KG.mass_kg, ONE_KG.com_tool, g1);

    CHECK_EQ_INT(lc(&s, &t, WFS_ARM_MODE_TORQUE, 7, NULL, NULL, &c), 0);
    CHECK(wfs_hdr_ok(&c.hdr, WFS_MSG_ARM_CMD));
    CHECK_EQ_INT(c.tick, 7);
    CHECK_EQ_INT(c.mode, WFS_ARM_MODE_TORQUE);
    for (int i = 0; i < NJ; i++) {
        CHECK_NEAR(c.val[i], g0[i], 1e-12);
        CHECK(fabs(g0[i]) < WFS_ARM_TAU_MAX[i]);            /* not clamped: the motors hold it */
        CHECK(fabs(g1[i]) < WFS_ARM_TAU_MAX[i]);
    }
    CHECK(fabs(g0[1]) > 1.0);                                /* the shoulder carries the arm */

    lc(&s, &t, WFS_ARM_MODE_TORQUE, 8, NULL, &ONE_KG, &c);
    for (int i = 0; i < NJ; i++) CHECK_NEAR(c.val[i], g1[i], 1e-12);
    /* The payload loads the shoulder: more torque than the bare arm on the leaning joints. */
    CHECK(fabs(g1[1] - g0[1]) > 0.1);

    /* A zero-mass payload is no payload. */
    const law_payload_t none = {0.0, {0.1, 0.1, 0.1}};
    lc(&s, &t, WFS_ARM_MODE_TORQUE, 9, NULL, &none, &c);
    for (int i = 0; i < NJ; i++) CHECK_NEAR(c.val[i], g0[i], 1e-12);
}

/* Each term has the sign of its error and acts on its own joint only. */
static void test_sign_of_each_term(void) {
    double g[NJ];
    wfs_arm_state_t s = state_at(0.0);
    kin_compute_gravity(s.q, 0.0, NULL, g);
    for (int j = 0; j < NJ; j++) {
        for (int sgn = -1; sgn <= 1; sgn += 2) {
            wfs_arm_cmd_t c;
            /* position error: sample ahead of (sgn > 0) or behind the arm */
            wfs_traj_sample_t t = sample_at(0.0);
            t.q[j] += sgn * 0.01;
            lc(&s, &t, WFS_ARM_MODE_TORQUE, 1, NULL, NULL, &c);
            for (int i = 0; i < NJ; i++) {
                double want = g[i] + (i == j ? sgn * WFS_CTRL_KP[j] * 0.01 : 0.0);
                CHECK(fabs(want) < WFS_ARM_TAU_MAX[i]);
                CHECK_NEAR(c.val[i], want, 1e-9);
            }
            CHECK(sgn * (c.val[j] - g[j]) > 0.0);
            /* desired speed above the measured one: speed up */
            t = sample_at(0.0);
            t.qd[j] = sgn * 0.1;
            lc(&s, &t, WFS_ARM_MODE_TORQUE, 2, NULL, NULL, &c);
            for (int i = 0; i < NJ; i++) {
                double want = g[i] + (i == j ? sgn * WFS_CTRL_KD[j] * 0.1 : 0.0);
                CHECK(fabs(want) < WFS_ARM_TAU_MAX[i]);          /* so the clamp is not in play */
                CHECK_NEAR(c.val[i], want, 1e-9);
            }
            /* measured speed above the desired one: damp it */
            t = sample_at(0.0);
            wfs_arm_state_t moving = s;
            moving.qd[j] = sgn * 0.1;
            lc(&moving, &t, WFS_ARM_MODE_TORQUE, 3, NULL, NULL, &c);
            for (int i = 0; i < NJ; i++) {
                double want = g[i] + (i == j ? -sgn * WFS_CTRL_KD[j] * 0.1 : 0.0);
                CHECK(fabs(want) < WFS_ARM_TAU_MAX[i]);
                CHECK_NEAR(c.val[i], want, 1e-9);
            }
            CHECK(sgn * (c.val[j] - g[j]) < 0.0);
        }
    }
}

/* Gravity follows the measured pose, not the sample's. */
static void test_gravity_uses_the_measured_pose(void) {
    wfs_arm_state_t s = state_at(0.0);
    wfs_traj_sample_t t = sample_at(0.0);
    s.q[1] += 0.3;
    t.q[1] = s.q[1];                       /* no error at the measured pose */
    double g[NJ];
    wfs_arm_cmd_t c;
    kin_compute_gravity(s.q, 0.0, NULL, g);
    lc(&s, &t, WFS_ARM_MODE_TORQUE, 1, NULL, NULL, &c);
    CHECK_NEAR(c.val[1], g[1], 1e-12);
}

static void test_clamps(void) {
    wfs_arm_state_t s = state_at(0.0);
    wfs_arm_cmd_t c;
    wfs_traj_sample_t t = sample_at(2.0);                  /* far ahead: saturates high */
    lc(&s, &t, WFS_ARM_MODE_TORQUE, 1, NULL, NULL, &c);
    for (int i = 0; i < NJ; i++) CHECK_NEAR(c.val[i], WFS_ARM_TAU_MAX[i], 0.0);
    t = sample_at(-2.0);                                   /* far behind: saturates low */
    lc(&s, &t, WFS_ARM_MODE_TORQUE, 2, NULL, NULL, &c);
    for (int i = 0; i < NJ; i++) CHECK_NEAR(c.val[i], -WFS_ARM_TAU_MAX[i], 0.0);

    t = sample_at(10.0);                                   /* position mode: into the range */
    lc(&s, &t, WFS_ARM_MODE_POSITION, 3, NULL, NULL, &c);
    CHECK_EQ_INT(c.mode, WFS_ARM_MODE_POSITION);
    for (int i = 0; i < NJ; i++) CHECK_NEAR(c.val[i], WFS_ARM_Q_MAX[i], 0.0);
    t = sample_at(-10.0);
    lc(&s, &t, WFS_ARM_MODE_POSITION, 4, NULL, NULL, &c);
    for (int i = 0; i < NJ; i++) CHECK_NEAR(c.val[i], WFS_ARM_Q_MIN[i], 0.0);
    t = sample_at(0.2);                                    /* inside: passed through */
    lc(&s, &t, WFS_ARM_MODE_POSITION, 5, NULL, NULL, &c);
    for (int i = 0; i < NJ; i++) CHECK_NEAR(c.val[i], t.q[i], 0.0);

    t.grip_m = 1.0;
    lc(&s, &t, WFS_ARM_MODE_POSITION, 6, NULL, NULL, &c);
    CHECK_NEAR(c.grip_target_m, WFS_ARM_GRIP_MAX_M, 0.0);
    t.grip_m = -1.0;
    lc(&s, &t, WFS_ARM_MODE_POSITION, 7, NULL, NULL, &c);
    CHECK_NEAR(c.grip_target_m, WFS_ARM_GRIP_MIN_M, 0.0);
    t.grip_m = 0.04;
    lc(&s, &t, WFS_ARM_MODE_POSITION, 8, NULL, NULL, &c);
    CHECK_NEAR(c.grip_target_m, 0.04, 0.0);
    CHECK_NEAR(c.grip_force_n, WFS_ARM_GRIP_FORCE_N, 0.0);
}

static void test_slew(void) {
    wfs_arm_state_t s = state_at(0.0);
    wfs_arm_cmd_t prev, c;
    memset(&prev, 0, sizeof prev);
    prev.mode = WFS_ARM_MODE_TORQUE;
    wfs_traj_sample_t t = sample_at(2.0);
    lc(&s, &t, WFS_ARM_MODE_TORQUE, 5, &prev, NULL, &c);
    for (int i = 0; i < NJ; i++) {
        double step = WFS_CTRL_SLEW_MARGIN * WFS_ARM_CMD_RATE_FRAC * WFS_ARM_TAU_MAX[i];
        CHECK_NEAR(c.val[i], step, 1e-12);
        CHECK(c.val[i] < WFS_ARM_CMD_RATE_FRAC * WFS_ARM_TAU_MAX[i]);   /* the driver accepts it */
    }
    t = sample_at(-2.0);                                   /* and downwards */
    lc(&s, &t, WFS_ARM_MODE_TORQUE, 6, &prev, NULL, &c);
    for (int i = 0; i < NJ; i++) {
        double step = WFS_CTRL_SLEW_MARGIN * WFS_ARM_CMD_RATE_FRAC * WFS_ARM_TAU_MAX[i];
        CHECK_NEAR(c.val[i], -step, 1e-12);
    }
    /* a previous position command is no baseline for torque */
    prev.mode = WFS_ARM_MODE_POSITION;
    lc(&s, &t, WFS_ARM_MODE_TORQUE, 7, &prev, NULL, &c);
    CHECK_NEAR(c.val[0], -WFS_ARM_TAU_MAX[0], 0.0);
}

/* Anything that is not a finite number in the state, the sample or the payload gives the hold
 * command (1): prev unchanged but for the tick. With no usable prev it gives 2, no safe command:
 * all zero, LAW_MODE_NONE, which nothing can send. Never a NaN, never a pose, never an open
 * gripper. */
static void test_bad_input_holds(void) {
    wfs_arm_cmd_t prev, c;
    memset(&prev, 0, sizeof prev);
    wfs_hdr_init(&prev.hdr, WFS_MSG_ARM_CMD, 10);
    prev.tick = 10;
    prev.mode = WFS_ARM_MODE_TORQUE;
    for (int i = 0; i < NJ; i++) prev.val[i] = 0.1 * (i + 1);
    prev.grip_target_m = 0.03;
    prev.grip_force_n = 12.0;

    for (int what = 0; what < 12; what++) {
        wfs_arm_state_t s = state_at(0.0);
        wfs_traj_sample_t t = sample_at(0.0);
        law_payload_t p = ONE_KG;
        switch (what) {
        case 0:  s.q[3] = NAN; break;
        case 1:  s.q[0] = INFINITY; break;
        case 2:  s.qd[6] = NAN; break;
        case 3:  s.qd[2] = -INFINITY; break;
        case 4:  s.grip_m = NAN; break;
        case 5:  t.q[5] = NAN; break;
        case 6:  t.qd[1] = INFINITY; break;
        case 7:  t.grip_m = NAN; break;
        case 8:  p.mass_kg = NAN; break;
        case 9:  p.mass_kg = -1.0; break;
        case 10: p.com_tool[2] = INFINITY; break;
        default: t.q[0] = 1e308; s.q[0] = -1e308; t.qd[0] = -1e308; s.qd[0] = 1e308; break;
        }
        /* Case 11 overflows only in the torque law; position mode clamps a huge angle. */
        for (uint32_t mode = 0; mode < (what == 11 ? 1u : 2u); mode++) {
            int r = lc(&s, &t, mode, 11, &prev, &p, &c);
            CHECK_EQ_INT(r, 1);
            CHECK(finite_cmd(&c));
            CHECK_EQ_INT(c.tick, 11);
            CHECK(wfs_hdr_ok(&c.hdr, WFS_MSG_ARM_CMD));
            CHECK_EQ_INT(c.mode, WFS_ARM_MODE_TORQUE);          /* prev's mode, repeated */
            for (int i = 0; i < NJ; i++) CHECK_NEAR(c.val[i], prev.val[i], 0.0);
            CHECK_NEAR(c.grip_target_m, 0.03, 0.0);
            CHECK_NEAR(c.grip_force_n, 12.0, 0.0);

            /* The first tick, no prev: nothing safe to say. All zero with LAW_MODE_NONE, so that no
             * pose and no open gripper can be sent, and the driver would refuse it anyway. */
            memset(&c, 0x5a, sizeof c);
            r = lc(&s, &t, mode, 1, NULL, &p, &c);
            CHECK_EQ_INT(r, 2);
            CHECK_NOT_SENDABLE(c);
        }
    }
    /* A prev that is itself bad is not repeated: no safe command either. */
    wfs_arm_state_t s = state_at(0.0);
    wfs_traj_sample_t t = sample_at(0.0);
    wfs_arm_cmd_t c2;
    s.q[0] = NAN;
    prev.val[2] = NAN;
    CHECK_EQ_INT(lc(&s, &t, WFS_ARM_MODE_TORQUE, 12, &prev, NULL, &c2), 2);
    CHECK_NOT_SENDABLE(c2);
    prev.val[2] = 0.3;
    prev.mode = LAW_MODE_NONE;                       /* a prev with no valid mode (a result of 2) */
    CHECK_EQ_INT(lc(&s, &t, WFS_ARM_MODE_TORQUE, 12, &prev, NULL, &c2), 2);
    CHECK_NOT_SENDABLE(c2);
    prev.mode = WFS_ARM_MODE_POSITION;               /* a position prev is repeated as it is */
    CHECK_EQ_INT(lc(&s, &t, WFS_ARM_MODE_TORQUE, 12, &prev, NULL, &c2), 1);
    CHECK_EQ_INT(c2.mode, WFS_ARM_MODE_POSITION);
    /* ... and does not slew a good command either. */
    prev.mode = WFS_ARM_MODE_TORQUE;
    prev.val[2] = NAN;
    s = state_at(0.0);
    t = sample_at(2.0);
    CHECK_EQ_INT(lc(&s, &t, WFS_ARM_MODE_TORQUE, 13, &prev, NULL, &c2), 0);
    for (int i = 0; i < NJ; i++) CHECK_NEAR(c2.val[i], WFS_ARM_TAU_MAX[i], 0.0);
}

/* The last word on torque: even if prev was out of range (a corrupt baseline), the slew never
 * carries it into the command. */
static void test_final_clamp_after_slew(void) {
    wfs_arm_state_t s = state_at(0.0);
    wfs_arm_cmd_t prev, c;
    memset(&prev, 0, sizeof prev);
    prev.mode = WFS_ARM_MODE_TORQUE;
    for (int sgn = -1; sgn <= 1; sgn += 2) {
        for (int i = 0; i < NJ; i++) prev.val[i] = sgn * 2.0 * WFS_ARM_TAU_MAX[i];
        for (int ahead = -1; ahead <= 1; ahead += 2) {          /* wanting more or less */
            wfs_traj_sample_t t = sample_at(ahead * 0.5);
            CHECK_EQ_INT(lc(&s, &t, WFS_ARM_MODE_TORQUE, 3, &prev, NULL, &c), 0);
            for (int i = 0; i < NJ; i++) {
                CHECK(fabs(c.val[i]) <= WFS_ARM_TAU_MAX[i]);
                if (ahead == sgn) CHECK_NEAR(c.val[i], sgn * WFS_ARM_TAU_MAX[i], 0.0);
            }
        }
        /* with the slew alone the result would be out of range: prev - step still is */
        double step = WFS_CTRL_SLEW_MARGIN * WFS_ARM_CMD_RATE_FRAC * WFS_ARM_TAU_MAX[0];
        CHECK(2.0 * WFS_ARM_TAU_MAX[0] - step > WFS_ARM_TAU_MAX[0]);
    }
}

/* The closing force comes from the caller (normal or fragile), clamped into [0, normal]. */
static void test_grip_force(void) {
    wfs_arm_state_t s = state_at(0.0);
    wfs_traj_sample_t t = sample_at(0.0);
    wfs_arm_cmd_t c, prev;
    memset(&prev, 0, sizeof prev);
    prev.mode = WFS_ARM_MODE_POSITION;
    prev.grip_force_n = 12.0;
    for (uint32_t mode = 0; mode < 2; mode++) {
        CHECK_EQ_INT(law_compute(&s, &t, mode, 1, NULL, NULL, WFS_ARM_GRIP_FORCE_N, &c), 0);
        CHECK_NEAR(c.grip_force_n, WFS_ARM_GRIP_FORCE_N, 0.0);
        CHECK_EQ_INT(law_compute(&s, &t, mode, 1, NULL, NULL, WFS_ARM_GRIP_FORCE_FRAGILE_N, &c),
                     0);
        CHECK_NEAR(c.grip_force_n, WFS_ARM_GRIP_FORCE_FRAGILE_N, 0.0);
        CHECK(WFS_ARM_GRIP_FORCE_FRAGILE_N < WFS_ARM_GRIP_FORCE_N);      /* they really differ */
        law_compute(&s, &t, mode, 1, NULL, NULL, 1e6, &c);               /* too hard: the limit */
        CHECK_NEAR(c.grip_force_n, WFS_ARM_GRIP_FORCE_N, 0.0);
        /* A negative force is a caller bug, not "no force": clamped to 0 the gripper would let go
         * of what it holds. Bad input like a NaN: hold with a prev, nothing safe without. */
        CHECK_EQ_INT(law_compute(&s, &t, mode, 5, &prev, NULL, -3.0, &c), 1);
        CHECK_NEAR(c.grip_force_n, 12.0, 0.0);
        CHECK_EQ_INT(law_compute(&s, &t, mode, 5, NULL, NULL, -3.0, &c), 2);
        CHECK_NOT_SENDABLE(c);
        CHECK_EQ_INT(law_compute(&s, &t, mode, 5, NULL, NULL, -1e-12, &c), 2);   /* just below 0 */
        CHECK_EQ_INT(law_compute(&s, &t, mode, 5, NULL, NULL, 0.0, &c), 0);      /* 0 is a value */
        CHECK_NEAR(c.grip_force_n, 0.0, 0.0);
        /* a NaN force is bad input: hold with a prev, nothing safe without */
        CHECK_EQ_INT(law_compute(&s, &t, mode, 5, &prev, NULL, NAN, &c), 1);
        CHECK_NEAR(c.grip_force_n, 12.0, 0.0);
        CHECK_EQ_INT(law_compute(&s, &t, mode, 5, NULL, NULL, NAN, &c), 2);
        CHECK_NOT_SENDABLE(c);
        CHECK_EQ_INT(law_compute(&s, &t, mode, 5, NULL, NULL, -INFINITY, &c), 2);
        CHECK_EQ_INT(law_compute(&s, &t, mode, 5, &prev, NULL, INFINITY, &c), 1);
    }
}

static wfs_traj_slot_t slot_store;

static void test_traj_sample(void) {
    memset(&slot_store, 0, sizeof slot_store);
    CHECK(law_traj_sample(&slot_store, 0) == NULL);           /* empty slot */
    slot_store.n_samples = 3;
    for (int k = 0; k < 3; k++) slot_store.s[k].q[0] = 0.1 * (k + 1);
    CHECK_NEAR(law_traj_sample(&slot_store, 0)->q[0], 0.1, 1e-12);
    CHECK_NEAR(law_traj_sample(&slot_store, 2)->q[0], 0.3, 1e-12);
    CHECK_NEAR(law_traj_sample(&slot_store, 99)->q[0], 0.3, 1e-12);   /* held at the end */
    CHECK_NEAR(law_traj_sample(&slot_store, 0xFFFFFFFFu)->q[0], 0.3, 1e-12);
    slot_store.n_samples = WFS_TRAJ_MAX_SAMPLES;              /* the largest legal count */
    CHECK(law_traj_sample(&slot_store, WFS_TRAJ_MAX_SAMPLES - 1) != NULL);
    slot_store.n_samples = WFS_TRAJ_MAX_SAMPLES + 1;          /* corrupt count */
    CHECK(law_traj_sample(&slot_store, 0) == NULL);
}

int main(void) {
    test_zero_error_is_gravity();
    test_sign_of_each_term();
    test_gravity_uses_the_measured_pose();
    test_clamps();
    test_slew();
    test_bad_input_holds();
    test_final_clamp_after_slew();
    test_grip_force();
    test_traj_sample();
    return UT_DONE();
}
