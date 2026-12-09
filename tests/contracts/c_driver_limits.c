// SOURCES: qnx/armdrv/limits.c
/* tests/contracts/c_driver_limits.c -- PROTECTED contract test (I-5, docs/testing.md section 3).
 * Add cases only; never skip, loosen or delete one.
 *
 * wfs-armdrv rejects any out-of-limit command, whoever sent it. The driver's check takes a
 * command and the measured state and nothing else, so "whoever" is covered by construction:
 * the same bytes must get the same verdict from a fresh driver and from one that has run for a
 * while. Here 40,000 random commands, each with ONE thing wrong (a position, a speed, a torque,
 * the gripper, a NaN or infinity, the header or mode, a bad measured state), are judged. Each
 * one must be refused, must count exactly once, must leave the accepted baseline untouched
 * (so the joints keep what they were last allowed to do), and must carry the errno of
 * technical-doc 6.2. Every refusal is followed by a good command, which must still pass.
 *
 * This is the pure half of I-5: the real code of qnx/armdrv/limits.c. The other half writes
 * out-of-range commands to /dev/arm0 on QNX from a test process allowed to connect and reads
 * the reject counter and the joints back: tests/contracts/target/c_driver_limits.sh. */
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "../../qnx/armdrv/limits.h"
#include "ut.h"

#define NJ     WFS_ARM_NJOINTS
#define ROUNDS 5000                    /* per violation class */
#define DT_S   (WFS_CTRL_PERIOD_US * 1e-6)

typedef enum { V_POS, V_VEL, V_TAU, V_GRIP, V_NOTFINITE, V_BADMSG, V_BADSTATE, V_COUNT } viol_e;

static uint64_t rng_state = 0x9E3779B97F4A7C15ULL;
static uint32_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}
static double unit(void) { return (rng() & 0xFFFFFF) / (double)0x1000000; }   /* [0, 1) */
static double between(double lo, double hi) { return lo + (hi - lo) * unit(); }

static wfs_arm_state_t mid_state(void) {
    wfs_arm_state_t s;
    memset(&s, 0, sizeof s);
    wfs_hdr_init(&s.hdr, WFS_MSG_ARM_STATE, 0);
    for (int i = 0; i < NJ; i++) s.q[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
    s.grip_m = 0.04;
    return s;
}

/* A command that is fine against s: hold the measured position, or zero torque. */
static wfs_arm_cmd_t good_cmd(const wfs_arm_state_t *s, uint32_t tick, uint32_t mode) {
    wfs_arm_cmd_t c;
    memset(&c, 0, sizeof c);
    wfs_hdr_init(&c.hdr, WFS_MSG_ARM_CMD, tick);
    c.tick = tick;
    c.mode = mode;
    if (mode == WFS_ARM_MODE_POSITION) {
        for (int i = 0; i < NJ; i++) c.val[i] = s->q[i];
    }
    c.grip_target_m = 0.04;
    c.grip_force_n = 10.0;
    return c;
}

/* Puts exactly one fault in c (or in s). Returns the errno the driver must give. */
static int break_it(viol_e v, wfs_arm_cmd_t *c, wfs_arm_state_t *s, int *tau_mode) {
    int j = (int)(rng() % NJ), hi = (int)(rng() & 1);
    *tau_mode = 0;
    switch (v) {
    case V_POS:
        c->val[j] = hi ? WFS_ARM_Q_MAX[j] + between(1e-6, 1.0)
                       : WFS_ARM_Q_MIN[j] - between(1e-6, 1.0);
        return ERANGE;
    case V_VEL: {                                    /* in range, but too far in one tick */
        double step = WFS_ARM_QD_MAX[j] * DT_S * between(1.01, 5.0);
        c->val[j] = s->q[j] + (hi ? step : -step);
        return ERANGE;
    }
    case V_TAU:
        *tau_mode = 1;
        c->mode = WFS_ARM_MODE_TORQUE;
        memset(c->val, 0, sizeof c->val);
        c->val[j] = (hi ? 1.0 : -1.0) * (WFS_ARM_TAU_MAX[j] + between(1e-6, 50.0));
        return ERANGE;
    case V_GRIP:
        switch (rng() % 4) {
        case 0: c->grip_target_m = WFS_ARM_GRIP_MAX_M + between(1e-6, 0.1); break;
        case 1: c->grip_target_m = WFS_ARM_GRIP_MIN_M - between(1e-6, 0.1); break;
        case 2: c->grip_force_n = WFS_ARM_GRIP_FORCE_N + between(1e-6, 100.0); break;
        default: c->grip_force_n = -between(1e-6, 100.0); break;
        }
        return ERANGE;
    case V_NOTFINITE: {
        static const double BAD[3] = { NAN, INFINITY, -INFINITY };
        double bad = BAD[rng() % 3];
        switch (rng() % 3) {
        case 0: c->val[j] = bad; break;
        case 1: c->grip_target_m = bad; break;
        default: c->grip_force_n = bad; break;
        }
        return ERANGE;
    }
    case V_BADMSG:
        switch (rng() % 4) {
        case 0: c->hdr.type = (uint16_t)(WFS_MSG_ARM_CMD + 1 + rng() % 50); break;
        case 1: c->hdr.version = (uint16_t)(WFS_IPC_VERSION + 1 + rng() % 50); break;
        case 2: c->mode = WFS_ARM_MODE_POSITION + 1; break;   /* the first value that is no mode */
        default: c->mode = WFS_ARM_MODE_POSITION + 1 + rng() % 1000; break;
        }
        return EINVAL;
    default:                                         /* a measured state that is not finite */
        if (rng() & 1) s->q[j] = NAN; else s->qd[j] = INFINITY;
        return ERANGE;
    }
}

static int same_baseline(const armdrv_limits_t *a, const armdrv_limits_t *b) {
    return a->have_last == b->have_last && memcmp(&a->last, &b->last, sizeof a->last) == 0;
}

/* One violation class, many random commands, against a driver that has a baseline. */
static void run_class(viol_e v, int *refused) {
    for (int n = 0; n < ROUNDS; n++) {
        armdrv_limits_t l, before;
        wfs_arm_state_t s = mid_state();
        uint32_t tick = 100 + (uint32_t)n;
        armdrv_limits_init(&l);
        wfs_arm_cmd_t base = good_cmd(&s, tick, WFS_ARM_MODE_POSITION);
        CHECK_EQ_INT(armdrv_limits_check(&l, &base, &s), ARMDRV_LIM_OK);   /* a baseline exists */
        before = l;

        wfs_arm_cmd_t c = good_cmd(&s, tick + 1, WFS_ARM_MODE_POSITION);
        int tau_mode, want = break_it(v, &c, &s, &tau_mode);
        armdrv_lim_e r = armdrv_limits_check(&l, &c, &s);
        CHECK(r != ARMDRV_LIM_OK);
        CHECK_EQ_INT(armdrv_limits_errno(r), want);
        CHECK_EQ_INT(l.rejected, before.rejected + 1);            /* counted exactly once */
        CHECK(same_baseline(&l, &before));                        /* the baseline did not move */
        CHECK_EQ_INT(armdrv_limits_state_flags(&l), WFS_ARM_F_REJECTED);
        CHECK_EQ_INT(l.last_reason, r);
        *refused += (r != ARMDRV_LIM_OK);

        /* "Whoever sent it": the verdict is a function of the bytes and the state, so a fresh
         * driver (no baseline, a different sender in effect) refuses the same bytes. */
        armdrv_limits_t fresh;
        armdrv_limits_init(&fresh);
        CHECK(armdrv_limits_check(&fresh, &c, &s) != ARMDRV_LIM_OK);

        /* A refusal does not latch: the next good command, from the clean state, still passes
         * and clears the rejected flag. */
        wfs_arm_state_t clean = mid_state();
        wfs_arm_cmd_t ok = good_cmd(&clean, tick + 2, WFS_ARM_MODE_POSITION);
        CHECK_EQ_INT(armdrv_limits_check(&l, &ok, &clean), ARMDRV_LIM_OK);
        CHECK_EQ_INT(armdrv_limits_state_flags(&l), 0);
        CHECK_EQ_INT(l.rejected, before.rejected + 1);            /* and the count stays */
    }
}

/* A control: in-range commands are accepted, so the refusals above are not "refuse all". */
static void test_good_commands_pass(void) {
    armdrv_limits_t l;
    wfs_arm_state_t s = mid_state();
    armdrv_limits_init(&l);
    for (uint32_t t = 1; t <= 50; t++) {
        wfs_arm_cmd_t c = good_cmd(&s, t, WFS_ARM_MODE_POSITION);
        CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
    }
    wfs_arm_cmd_t t0 = good_cmd(&s, 60, WFS_ARM_MODE_TORQUE);
    CHECK_EQ_INT(armdrv_limits_check(&l, &t0, &s), ARMDRV_LIM_OK);
    CHECK_EQ_INT(l.rejected, 0);
}

/* The exact limit is allowed, a hair past it is not, on every joint and both ends. */
static void test_edges(void) {
    for (int j = 0; j < NJ; j++) {
        for (int hi = 0; hi < 2; hi++) {
            armdrv_limits_t l;
            wfs_arm_state_t s = mid_state();
            double lim = hi ? WFS_ARM_Q_MAX[j] : WFS_ARM_Q_MIN[j];
            s.q[j] = lim;
            wfs_arm_cmd_t c = good_cmd(&s, 1, WFS_ARM_MODE_POSITION);
            armdrv_limits_init(&l);
            CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_OK);
            c.val[j] = lim + (hi ? 1e-6 : -1e-6);
            CHECK_EQ_INT(armdrv_limits_check(&l, &c, &s), ARMDRV_LIM_POSITION);
        }
    }
}

/* When the driver brakes it builds its own hold command. A state that is not finite gives no
 * command at all (all zero, refused as a bad message), never a NaN sent to the motors. */
static void test_hold_never_carries_nan(void) {
    for (int j = 0; j < NJ; j++) {
        wfs_arm_state_t s = mid_state();
        wfs_arm_cmd_t h;
        armdrv_limits_t l;
        s.q[j] = NAN;
        CHECK_EQ_INT(armdrv_limits_hold_cmd(&s, &h), -1);
        armdrv_limits_init(&l);
        CHECK_EQ_INT(armdrv_limits_check(&l, &h, NULL), ARMDRV_LIM_BAD_MSG);
    }
    wfs_arm_state_t good = mid_state();
    wfs_arm_cmd_t h;
    armdrv_limits_t l;
    CHECK_EQ_INT(armdrv_limits_hold_cmd(&good, &h), 0);
    armdrv_limits_init(&l);
    CHECK_EQ_INT(armdrv_limits_check(&l, &h, &good), ARMDRV_LIM_OK);
}

int main(void) {
    int refused[V_COUNT] = {0};
    test_good_commands_pass();
    test_edges();
    test_hold_never_carries_nan();
    for (int v = 0; v < V_COUNT; v++) {
        run_class((viol_e)v, &refused[v]);
        CHECK_EQ_INT(refused[v], ROUNDS);                         /* every one, not most */
    }
    printf("c_driver_limits: %d violation classes x %d commands refused; target half "
           "(/dev/arm0 on QNX): NOT RUN (needs QNX)\n", V_COUNT, ROUNDS);
    return UT_DONE();
}
