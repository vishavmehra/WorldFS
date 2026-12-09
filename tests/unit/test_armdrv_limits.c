// SOURCES: qnx/armdrv/limits.c
/* tests/unit/test_armdrv_limits.c -- command validation of wfs-armdrv (invariant I-5: the driver
 * rejects any out-of-limit command, whoever sent it). Every rejection reason is tried exactly at
 * its boundary (accepted) and a hair past it (refused), on both ends where there are two, and
 * its errno is checked: ERANGE for a limit, EINVAL for a malformed message (technical-doc 6.2). */
#include <errno.h>
#include <string.h>

#include "../../qnx/armdrv/limits.h"
#include "ut.h"

#define NJ    WFS_ARM_NJOINTS
#define PAST  1e-6            /* a hair past a limit: far above the driver's own 1e-9 slack */
#define DT_S  (WFS_CTRL_PERIOD_US * 1e-6)

static wfs_arm_state_t mid_state(void) {
    wfs_arm_state_t s;
    memset(&s, 0, sizeof s);
    wfs_hdr_init(&s.hdr, WFS_MSG_ARM_STATE, 0);
    for (int i = 0; i < NJ; i++) s.q[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
    s.grip_m = 0.04;
    return s;
}

static wfs_arm_cmd_t pos_cmd(const wfs_arm_state_t *s, uint32_t tick) {
    wfs_arm_cmd_t c;
    memset(&c, 0, sizeof c);
    wfs_hdr_init(&c.hdr, WFS_MSG_ARM_CMD, tick);
    c.tick = tick;
    c.mode = WFS_ARM_MODE_POSITION;
    for (int i = 0; i < NJ; i++) c.val[i] = s->q[i];
    c.grip_target_m = 0.04;
    c.grip_force_n = 10.0;
    return c;
}

static wfs_arm_cmd_t tau_cmd(uint32_t tick) {
    wfs_arm_cmd_t c;
    memset(&c, 0, sizeof c);
    wfs_hdr_init(&c.hdr, WFS_MSG_ARM_CMD, tick);
    c.tick = tick;
    c.mode = WFS_ARM_MODE_TORQUE;
    c.grip_target_m = 0.04;
    c.grip_force_n = 10.0;
    return c;
}

/* One command against a fresh driver (no baseline: the state is the comparison). */
static armdrv_lim_e judge(const wfs_arm_cmd_t *c, const wfs_arm_state_t *s) {
    armdrv_limits_t l;
    armdrv_limits_init(&l);
    return armdrv_limits_check(&l, c, s);
}

static void test_position_range(void) {
    for (int i = 0; i < NJ; i++) {
        for (int hi = 0; hi < 2; hi++) {
            double lim = hi ? WFS_ARM_Q_MAX[i] : WFS_ARM_Q_MIN[i];
            double out = lim + (hi ? PAST : -PAST);
            wfs_arm_state_t s = mid_state();
            s.q[i] = lim;                               /* standing on the limit: no speed issue */
            wfs_arm_cmd_t c = pos_cmd(&s, 1);
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_OK);          /* exactly on it */
            c.val[i] = out;
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_POSITION);    /* a hair outside */
        }
    }
}

static void test_position_speed(void) {
    for (int i = 0; i < NJ; i++) {
        for (int sgn = -1; sgn <= 1; sgn += 2) {
            wfs_arm_state_t s = mid_state();
            wfs_arm_cmd_t c = pos_cmd(&s, 1);
            c.val[i] += sgn * WFS_ARM_QD_MAX[i] * DT_S;          /* exactly the speed limit */
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_OK);
            c.val[i] += sgn * PAST;
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_VELOCITY);
        }
    }
    /* Against the last accepted command: two ticks later, twice the travel is allowed. */
    armdrv_limits_t l;
    wfs_arm_state_t s = mid_state();
    armdrv_limits_init(&l);
    wfs_arm_cmd_t c = pos_cmd(&s, 10);
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
    c = pos_cmd(&s, 12);
    c.val[2] += 2.0 * WFS_ARM_QD_MAX[2] * DT_S;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
    c = pos_cmd(&s, 14);                                     /* from the new baseline, 2 ticks */
    c.val[2] += 2.0 * WFS_ARM_QD_MAX[2] * DT_S + 2.0 * WFS_ARM_QD_MAX[2] * DT_S + PAST;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_VELOCITY);
    /* A gap past the stream limit falls back on the measured state, one tick of travel. */
    armdrv_limits_init(&l);
    c = pos_cmd(&s, 10);
    armdrv_limits_check(&l, &c, &s);
    c = pos_cmd(&s, 10 + WFS_ARMDRV_TICK_GAP_MAX + 1);
    c.val[2] += 2.0 * WFS_ARM_QD_MAX[2] * DT_S;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_VELOCITY);
    c = pos_cmd(&s, 10 + WFS_ARMDRV_TICK_GAP_MAX);            /* exactly at the stream limit */
    c.val[2] += 2.0 * WFS_ARM_QD_MAX[2] * DT_S;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
    /* The tick counter wraps: 0xFFFFFFFF then 0 is one tick apart. */
    armdrv_limits_init(&l);
    c = pos_cmd(&s, 0xFFFFFFFFu);
    armdrv_limits_check(&l, &c, &s);
    c = pos_cmd(&s, 0);
    c.val[0] += WFS_ARM_QD_MAX[0] * DT_S;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
    c = pos_cmd(&s, 1);                              /* from the new baseline, one tick */
    c.val[0] += 2.0 * WFS_ARM_QD_MAX[0] * DT_S + PAST;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_VELOCITY);
}

/* The range-based rate check of position mode can never fire after the speed check passes: the
 * speed limit per tick is far below the rate limit per tick, joint by joint. If a limit change
 * ever breaks this, the check becomes reachable and needs its own boundary test. */
static void test_position_rate_is_shadowed(void) {
    for (int i = 0; i < NJ; i++) {
        CHECK(WFS_ARM_QD_MAX[i] * DT_S <
              WFS_ARM_CMD_RATE_FRAC * (WFS_ARM_Q_MAX[i] - WFS_ARM_Q_MIN[i]));
    }
}

static void test_torque_range(void) {
    for (int i = 0; i < NJ; i++) {
        for (int sgn = -1; sgn <= 1; sgn += 2) {
            wfs_arm_state_t s = mid_state();
            s.tau[i] = sgn * WFS_ARM_TAU_MAX[i];         /* at the limit: no rate step either */
            wfs_arm_cmd_t c = tau_cmd(1);
            c.val[i] = sgn * WFS_ARM_TAU_MAX[i];
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_OK);
            c.val[i] = sgn * (WFS_ARM_TAU_MAX[i] + PAST);
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_TORQUE);
        }
    }
}

static void test_torque_rate(void) {
    for (int i = 0; i < NJ; i++) {
        for (int sgn = -1; sgn <= 1; sgn += 2) {
            double step = WFS_ARM_CMD_RATE_FRAC * WFS_ARM_TAU_MAX[i];
            wfs_arm_state_t s = mid_state();             /* measured torque 0 */
            wfs_arm_cmd_t c = tau_cmd(1);
            c.val[i] = sgn * step;                       /* exactly the allowed step */
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_OK);
            c.val[i] = sgn * (step + PAST);
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_RATE);
        }
    }
    /* Against the last accepted command, one tick on: from -0.4 of the limit the next command
     * may go exactly one allowed step up, and not a hair further. */
    armdrv_limits_t l;
    wfs_arm_state_t s = mid_state();
    double step = WFS_ARM_CMD_RATE_FRAC * WFS_ARM_TAU_MAX[0];
    armdrv_limits_init(&l);
    wfs_arm_cmd_t c = tau_cmd(1);
    c.val[0] = -0.4 * WFS_ARM_TAU_MAX[0];
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
    c = tau_cmd(2);
    c.val[0] = -0.4 * WFS_ARM_TAU_MAX[0] + step + PAST;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_RATE);
    c.val[0] = -0.4 * WFS_ARM_TAU_MAX[0] + step;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
    c = tau_cmd(4);                  /* two ticks on: 1.5 steps is fine, one tick's worth is not */
    c.val[0] = -0.4 * WFS_ARM_TAU_MAX[0] + 2.5 * step;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
    c = tau_cmd(5);                                  /* and downwards: one step is the most */
    c.val[0] = -0.4 * WFS_ARM_TAU_MAX[0] + 1.5 * step;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
    c = tau_cmd(6);
    c.val[0] = -0.4 * WFS_ARM_TAU_MAX[0] + 0.5 * step - PAST;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_RATE);
}

/* Past its speed limit a joint may be braked but not driven on, and exactly at the limit it is
 * not "past". A zero torque pushes nowhere. */
static void test_torque_speed(void) {
    for (int i = 0; i < NJ; i++) {
        for (int sgn = -1; sgn <= 1; sgn += 2) {
            wfs_arm_state_t s = mid_state();
            wfs_arm_cmd_t c = tau_cmd(1);
            c.val[i] = sgn * 1.0;                                /* pushes the way it moves */
            s.qd[i] = sgn * WFS_ARM_QD_MAX[i];
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_OK);          /* exactly at the limit */
            s.qd[i] = sgn * (WFS_ARM_QD_MAX[i] + PAST);
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_VELOCITY);    /* a hair past it */
            c.val[i] = -sgn * 1.0;                               /* braking */
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_OK);
            c.val[i] = 0.0;
            CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_OK);
        }
    }
}

static void test_gripper(void) {
    wfs_arm_state_t s = mid_state();
    for (int mode = 0; mode < 2; mode++) {
        wfs_arm_cmd_t c = mode ? pos_cmd(&s, 1) : tau_cmd(1);
        c.grip_target_m = WFS_ARM_GRIP_MIN_M;
        CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_OK);
        c.grip_target_m = WFS_ARM_GRIP_MIN_M - PAST;
        CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_GRIPPER);
        c.grip_target_m = WFS_ARM_GRIP_MAX_M;
        CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_OK);
        c.grip_target_m = WFS_ARM_GRIP_MAX_M + PAST;
        CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_GRIPPER);
        c.grip_target_m = 0.04;
        c.grip_force_n = 0.0;
        CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_OK);
        c.grip_force_n = -PAST;
        CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_GRIPPER);
        c.grip_force_n = WFS_ARM_GRIP_FORCE_N;
        CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_OK);
        c.grip_force_n = WFS_ARM_GRIP_FORCE_N + PAST;
        CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_GRIPPER);
    }
}

static void test_malformed_and_not_finite(void) {
    wfs_arm_state_t s = mid_state();
    wfs_arm_cmd_t c = pos_cmd(&s, 1);
    c.hdr.type = WFS_MSG_ARM_STATE;
    CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_BAD_MSG);
    c = pos_cmd(&s, 1);
    c.hdr.version = WFS_IPC_VERSION + 1;
    CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_BAD_MSG);
    c = pos_cmd(&s, 1);
    c.mode = 7;
    CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_BAD_MSG);
    /* What wfs-ctrl's "no safe command" looks like (law.h): all zero, or mode no-such-mode. */
    c = pos_cmd(&s, 1);
    c.mode = 0xFFFFFFFFu;
    CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_BAD_MSG);
    memset(&c, 0, sizeof c);
    CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_BAD_MSG);
    CHECK_EQ_INT(armdrv_limits_errno(ARMDRV_LIM_BAD_MSG), EINVAL);

    for (int i = 0; i < NJ; i++) {
        c = pos_cmd(&s, 1);
        c.val[i] = NAN;
        CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_NOT_FINITE);
        c.val[i] = -INFINITY;
        CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_NOT_FINITE);
    }
    c = pos_cmd(&s, 1);
    c.grip_target_m = NAN;
    CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_NOT_FINITE);
    c = pos_cmd(&s, 1);
    c.grip_force_n = INFINITY;
    CHECK_EQ_INT(judge(&c, &s), ARMDRV_LIM_NOT_FINITE);

    /* A measured state with a NaN is refused too: against it every comparison is false and the
     * speed and rate checks would pass. */
    for (int what = 0; what < 4; what++) {
        wfs_arm_state_t bad = mid_state();
        if (what == 0) bad.q[3] = NAN;
        if (what == 1) bad.qd[5] = INFINITY;
        if (what == 2) bad.tau[0] = NAN;
        if (what == 3) bad.grip_m = NAN;
        wfs_arm_cmd_t p = pos_cmd(&s, 1), t = tau_cmd(1);
        CHECK_EQ_INT(judge(&p, &bad), ARMDRV_LIM_NOT_FINITE);
        CHECK_EQ_INT(judge(&t, &bad), ARMDRV_LIM_NOT_FINITE);
    }
    /* With no state at all, only what needs no state is checked. */
    c = pos_cmd(&s, 1);
    CHECK_EQ_INT(judge(&c, NULL), ARMDRV_LIM_OK);
    c.val[0] = WFS_ARM_Q_MAX[0] + PAST;
    CHECK_EQ_INT(judge(&c, NULL), ARMDRV_LIM_POSITION);
}

static void test_errno_and_counters(void) {
    CHECK_EQ_INT(armdrv_limits_errno(ARMDRV_LIM_OK), 0);
    CHECK_EQ_INT(armdrv_limits_errno(ARMDRV_LIM_BAD_MSG), EINVAL);
    CHECK_EQ_INT(armdrv_limits_errno(ARMDRV_LIM_NOT_FINITE), ERANGE);
    CHECK_EQ_INT(armdrv_limits_errno(ARMDRV_LIM_POSITION), ERANGE);
    CHECK_EQ_INT(armdrv_limits_errno(ARMDRV_LIM_VELOCITY), ERANGE);
    CHECK_EQ_INT(armdrv_limits_errno(ARMDRV_LIM_TORQUE), ERANGE);
    CHECK_EQ_INT(armdrv_limits_errno(ARMDRV_LIM_RATE), ERANGE);
    CHECK_EQ_INT(armdrv_limits_errno(ARMDRV_LIM_GRIPPER), ERANGE);

    /* A rejection is counted, flagged and leaves the baseline alone; the next good command
     * clears the flag. */
    armdrv_limits_t l;
    wfs_arm_state_t s = mid_state();
    armdrv_limits_init(&l);
    CHECK_EQ_INT(armdrv_limits_state_flags(&l), 0);
    wfs_arm_cmd_t c = pos_cmd(&s, 1);
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
    c = pos_cmd(&s, 2);
    c.val[1] += 10.0 * WFS_ARM_QD_MAX[1] * DT_S;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_VELOCITY);
    CHECK_EQ_INT(l.rejected, 1);
    CHECK_EQ_INT(l.last_reason, ARMDRV_LIM_VELOCITY);
    CHECK_EQ_INT(armdrv_limits_state_flags(&l), WFS_ARM_F_REJECTED);
    CHECK_EQ_INT(l.last.tick, 1);                               /* baseline did not move */
    c = pos_cmd(&s, 2);
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
    CHECK_EQ_INT(armdrv_limits_state_flags(&l), 0);
    CHECK_EQ_INT(l.rejected, 1);                                /* the count stays */
    CHECK_EQ_INT(l.last.tick, 2);
}

static void test_hold_cmd(void) {
    armdrv_limits_t l;
    wfs_arm_state_t s = mid_state();
    wfs_arm_cmd_t c;
    armdrv_limits_init(&l);
    s.hdr.req_id = 77;
    s.tick = 123;
    s.q[0] = WFS_ARM_Q_MAX[0] + 0.2;      /* measured slightly outside: clamped, not copied */
    s.q[1] = WFS_ARM_Q_MIN[1] - 0.2;
    s.grip_m = 0.5;                       /* nonsense reading: clamped into the gripper range */
    armdrv_limits_hold_cmd(&s, &c);
    CHECK(wfs_hdr_ok(&c.hdr, WFS_MSG_ARM_CMD));
    CHECK_EQ_INT(c.hdr.req_id, 77);
    CHECK_EQ_INT(c.tick, 123);
    CHECK_EQ_INT(c.mode, WFS_ARM_MODE_POSITION);
    CHECK_NEAR(c.val[0], WFS_ARM_Q_MAX[0], 0.0);
    CHECK_NEAR(c.val[1], WFS_ARM_Q_MIN[1], 0.0);
    CHECK_NEAR(c.val[2], s.q[2], 0.0);
    CHECK_NEAR(c.grip_target_m, WFS_ARM_GRIP_MAX_M, 0.0);
    CHECK_NEAR(c.grip_force_n, WFS_ARM_GRIP_FORCE_N, 0.0);
    wfs_arm_state_t sane = mid_state();   /* a hold built from a sane state validates */
    armdrv_limits_hold_cmd(&sane, &c);
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &sane), ARMDRV_LIM_OK);
    CHECK_NEAR(c.grip_target_m, 0.04, 0.0);
}

/* The driver's own hold command is the baseline once the driver has sent it. */
static void test_note_sent(void) {
    armdrv_limits_t l;
    wfs_arm_state_t s = mid_state();
    wfs_arm_cmd_t hold, c;
    s.tick = 40;
    armdrv_limits_hold_cmd(&s, &hold);                        /* position mode, tick 40 */

    /* Hold, then a torque command: the mode changed, so the comparison is with the measured
     * torque, not with the hold's joint angles. Joint 0 carries -0.9 TAU_MAX and the command
     * repeats it: no step from the state, but 0.9 TAU_MAX from the angle the hold holds. */
    armdrv_limits_init(&l);
    armdrv_limits_note_sent(&l, &hold);
    wfs_arm_state_t loaded = mid_state();
    loaded.tau[0] = -0.9 * WFS_ARM_TAU_MAX[0];
    c = tau_cmd(41);
    c.val[0] = -0.9 * WFS_ARM_TAU_MAX[0];
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &loaded), ARMDRV_LIM_OK);
    CHECK(fabs(c.val[0] - hold.val[0]) > WFS_ARM_CMD_RATE_FRAC * WFS_ARM_TAU_MAX[0]);
    /* Same stream, same mode: the baseline is the command, and that same step is a rate error. */
    armdrv_limits_init(&l);
    wfs_arm_cmd_t zero_tau = tau_cmd(40);
    armdrv_limits_note_sent(&l, &zero_tau);
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &loaded), ARMDRV_LIM_RATE);

    /* Hold, then position: one tick later the baseline is the hold, not the measured state
     * (which may have moved on): a step of one tick's speed from the hold passes even though it
     * is far from the state; the same step from the state would not. */
    armdrv_limits_init(&l);
    armdrv_limits_note_sent(&l, &hold);
    wfs_arm_state_t away = mid_state();
    away.q[0] += 0.5;
    c = pos_cmd(&s, 41);
    c.val[0] += WFS_ARM_QD_MAX[0] * DT_S;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &away), ARMDRV_LIM_OK);
    armdrv_limits_init(&l);
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &away), ARMDRV_LIM_VELOCITY);   /* no baseline */

    /* After a stall (gap past WFS_ARMDRV_TICK_GAP_MAX) the command is compared with the MEASURED
     * q: resuming from the old position is refused, resuming from where the arm is is accepted. */
    armdrv_limits_init(&l);
    armdrv_limits_note_sent(&l, &hold);
    uint32_t late = hold.tick + WFS_ARMDRV_TICK_GAP_MAX + 1;
    c = pos_cmd(&s, late);                                    /* the hold's pose */
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &away), ARMDRV_LIM_VELOCITY);
    c = pos_cmd(&away, late);                                 /* the measured pose */
    c.val[0] += WFS_ARM_QD_MAX[0] * DT_S;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &away), ARMDRV_LIM_OK);
    /* ... one tick before the gap closes, the old baseline still counts */
    armdrv_limits_init(&l);
    armdrv_limits_note_sent(&l, &hold);
    c = pos_cmd(&s, hold.tick + WFS_ARMDRV_TICK_GAP_MAX);
    c.val[0] += WFS_ARMDRV_TICK_GAP_MAX * WFS_ARM_QD_MAX[0] * DT_S;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &away), ARMDRV_LIM_OK);

    /* It records, it does not judge: no count, no rejection flag raised or cleared. */
    armdrv_limits_init(&l);
    c = pos_cmd(&s, 1);
    c.val[0] = WFS_ARM_Q_MAX[0] + PAST;
    CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_POSITION);
    armdrv_limits_note_sent(&l, &hold);
    CHECK_EQ_INT(l.rejected, 1);
    CHECK_EQ_INT(armdrv_limits_state_flags(&l), WFS_ARM_F_REJECTED);
    CHECK_EQ_INT(l.last_reason, ARMDRV_LIM_POSITION);
}

/* Fail closed (L5 finding, same class): a NaN baseline makes every later step compare false, so
 * the speed and rate checks would pass. A non-finite command is no baseline, and a hold is not
 * built from a state that is not finite. */
static void test_non_finite_baseline_and_hold(void) {
    const double bad[3] = {NAN, INFINITY, -INFINITY};
    armdrv_limits_t l;
    wfs_arm_state_t s = mid_state();
    wfs_arm_state_t away = mid_state();
    away.q[0] += 0.5;                                  /* the arm is half a radian from cmd */
    for (int k = 0; k < 3; k++) {
        /* position mode: a hold with a non-finite joint is no baseline */
        for (int field = 0; field < NJ + 2; field++) {
            wfs_arm_cmd_t good = pos_cmd(&s, 40), nanned = pos_cmd(&s, 40), c;
            if (field < NJ) nanned.val[field] = bad[k];
            else if (field == NJ) nanned.grip_target_m = bad[k];
            else nanned.grip_force_n = bad[k];
            armdrv_limits_init(&l);
            armdrv_limits_note_sent(&l, &good);        /* a good baseline ... */
            CHECK_EQ_INT(l.have_last, 1);
            armdrv_limits_note_sent(&l, &nanned);      /* ... replaced by a bad one */
            CHECK_EQ_INT(l.have_last, 0);              /* gone, not kept stale and not NaN */
            c = pos_cmd(&s, 41);
            c.val[0] += WFS_ARM_QD_MAX[0] * DT_S;
            /* With a NaN baseline both steps would be NaN and pass. With none, the measured
             * state is the comparison, and the arm is 0.5 rad from the command: too fast. */
            CHECK_EQ_INT(armdrv_limits_check(&l, &c, &away), ARMDRV_LIM_VELOCITY);
        }
        /* torque mode */
        wfs_arm_cmd_t tgood = tau_cmd(40), tbad = tau_cmd(40), tc = tau_cmd(41);
        tbad.val[2] = bad[k];
        armdrv_limits_init(&l);
        armdrv_limits_note_sent(&l, &tgood);
        armdrv_limits_note_sent(&l, &tbad);
        CHECK_EQ_INT(l.have_last, 0);
        tc.val[0] = 0.9 * WFS_ARM_TAU_MAX[0];          /* from a measured tau of 0: a jump */
        CHECK_EQ_INT(armdrv_limits_check(&l, &tc, &s), ARMDRV_LIM_RATE);
    }

    /* The hold: a NaN or an infinity in q or in the gripper opening refuses, writes nothing the
     * driver would accept, and the control with a sane state builds one. */
    wfs_arm_cmd_t h, zero;
    memset(&zero, 0, sizeof zero);
    CHECK_EQ_INT(armdrv_limits_hold_cmd(&s, &h), 0);
    CHECK_EQ_INT(h.mode, WFS_ARM_MODE_POSITION);
    for (int k = 0; k < 3; k++) {
        for (int field = 0; field < NJ + 1; field++) {
            wfs_arm_state_t st = mid_state();
            if (field < NJ) st.q[field] = bad[k];
            else st.grip_m = bad[k];
            memset(&h, 0xA5, sizeof h);                /* so "left untouched" would show */
            CHECK_EQ_INT(armdrv_limits_hold_cmd(&st, &h), -1);
            CHECK(memcmp(&h, &zero, sizeof h) == 0);   /* all zero: mode 0, no valid header */
            armdrv_limits_init(&l);
            CHECK_EQ_INT(armdrv_limits_check(&l, &h, &s), ARMDRV_LIM_BAD_MSG);
        }
    }
}

int main(void) {
    test_position_range();
    test_position_speed();
    test_position_rate_is_shadowed();
    test_torque_range();
    test_torque_rate();
    test_torque_speed();
    test_gripper();
    test_malformed_and_not_finite();
    test_errno_and_counters();
    test_hold_cmd();
    test_note_sent();
    test_non_finite_baseline_and_hold();
    return UT_DONE();
}
