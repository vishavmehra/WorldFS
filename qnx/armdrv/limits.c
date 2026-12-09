/* qnx/armdrv/limits.c -- command validation for /dev/arm0 (pure, PROTECTED).
 *
 * Rate check: WFS_ARM_CMD_RATE_FRAC is "a fraction of the limit per tick" (config-thresholds
 * section 3). The limit is TAU_MAX in torque mode and the joint range in position mode. In
 * position mode the check that really protects the arm is the implied-speed check against
 * QD_MAX, which runs first and is far tighter: with the model's limits a step that passes it
 * can never fail the range-based rate check, so that one is a second line that no test can
 * reach. It is kept as defence in depth (Opus 2026-12-09); unreachable with the model's limits.
 *
 * Every number comes from config.h and the generated limits, except WFS_ARMDRV_TICK_GAP_MAX.
 * No allocation, no lock, no clock, no OS call.
 */
#include "limits.h"

#include <errno.h>
#include <math.h>
#include <string.h>

#define WFS_ARMDRV_LIM_DT_S   (WFS_CTRL_PERIOD_US * 1e-6)   /* derived: tick length, seconds */
/* pure numeric guard, not a tunable: a value exactly on a limit is not rejected by rounding */
#define WFS_ARMDRV_LIM_EPS    1e-9

void armdrv_limits_init(armdrv_limits_t *l) {
    memset(l, 0, sizeof *l);
}

static int finite_all(const wfs_arm_cmd_t *c) {
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        if (!isfinite(c->val[i])) return 0;
    }
    return isfinite(c->grip_target_m) && isfinite(c->grip_force_n);
}

/* Ticks between the baseline and this command, or 0 when there is no usable baseline. */
static uint32_t gap_ticks(const armdrv_limits_t *l, const wfs_arm_cmd_t *c) {
    if (!l->have_last || l->last.mode != c->mode) return 0;
    uint32_t k = c->tick - l->last.tick;     /* unsigned: safe across wrap */
    if (k == 0) k = 1;
    return k > WFS_ARMDRV_TICK_GAP_MAX ? 0 : k;
}

/* A measured state with a NaN or an infinity cannot be compared with: every comparison against
 * it is false, so the speed and rate checks would pass. The state is part of what is checked. */
static int state_finite(const wfs_arm_state_t *s) {
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        if (!isfinite(s->q[i]) || !isfinite(s->qd[i]) || !isfinite(s->tau[i])) return 0;
    }
    return isfinite(s->grip_m);
}

static armdrv_lim_e check_position(const armdrv_limits_t *l, const wfs_arm_cmd_t *c,
                                   const wfs_arm_state_t *s) {
    uint32_t k = gap_ticks(l, c);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        double v = c->val[i];
        if (v < WFS_ARM_Q_MIN[i] - WFS_ARMDRV_LIM_EPS ||
            v > WFS_ARM_Q_MAX[i] + WFS_ARMDRV_LIM_EPS) {
            return ARMDRV_LIM_POSITION;
        }
        if (k == 0 && s == NULL) continue;           /* nothing to compare with */
        double base = k ? l->last.val[i] : s->q[i];
        double span = k ? (double)k : 1.0;
        double step = fabs(v - base);
        if (step > WFS_ARM_QD_MAX[i] * WFS_ARMDRV_LIM_DT_S * span + WFS_ARMDRV_LIM_EPS) {
            return ARMDRV_LIM_VELOCITY;
        }
        double range = WFS_ARM_Q_MAX[i] - WFS_ARM_Q_MIN[i];
        if (step > WFS_ARM_CMD_RATE_FRAC * range * span + WFS_ARMDRV_LIM_EPS) {
            return ARMDRV_LIM_RATE;
        }
    }
    return ARMDRV_LIM_OK;
}

static armdrv_lim_e check_torque(const armdrv_limits_t *l, const wfs_arm_cmd_t *c,
                                 const wfs_arm_state_t *s) {
    uint32_t k = gap_ticks(l, c);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        double v = c->val[i];
        if (fabs(v) > WFS_ARM_TAU_MAX[i] + WFS_ARMDRV_LIM_EPS) return ARMDRV_LIM_TORQUE;
        /* Do not push a joint that is already past its speed limit further the same way. */
        if (s != NULL && fabs(s->qd[i]) > WFS_ARM_QD_MAX[i] && v * s->qd[i] > 0.0) {
            return ARMDRV_LIM_VELOCITY;
        }
        if (k == 0 && s == NULL) continue;
        double base = k ? l->last.val[i] : s->tau[i];
        double span = k ? (double)k : 1.0;
        if (fabs(v - base) >
            WFS_ARM_CMD_RATE_FRAC * WFS_ARM_TAU_MAX[i] * span + WFS_ARMDRV_LIM_EPS) {
            return ARMDRV_LIM_RATE;
        }
    }
    return ARMDRV_LIM_OK;
}

static armdrv_lim_e check_gripper(const wfs_arm_cmd_t *c) {
    if (c->grip_target_m < WFS_ARM_GRIP_MIN_M - WFS_ARMDRV_LIM_EPS ||
        c->grip_target_m > WFS_ARM_GRIP_MAX_M + WFS_ARMDRV_LIM_EPS) {
        return ARMDRV_LIM_GRIPPER;
    }
    if (c->grip_force_n < 0.0 || c->grip_force_n > WFS_ARM_GRIP_FORCE_N + WFS_ARMDRV_LIM_EPS) {
        return ARMDRV_LIM_GRIPPER;
    }
    return ARMDRV_LIM_OK;
}

static armdrv_lim_e validate(const armdrv_limits_t *l, const wfs_arm_cmd_t *c,
                             const wfs_arm_state_t *s) {
    if (!wfs_hdr_ok(&c->hdr, WFS_MSG_ARM_CMD)) return ARMDRV_LIM_BAD_MSG;
    if (c->mode != WFS_ARM_MODE_TORQUE && c->mode != WFS_ARM_MODE_POSITION) {
        return ARMDRV_LIM_BAD_MSG;
    }
    if (!finite_all(c) || (s != NULL && !state_finite(s))) return ARMDRV_LIM_NOT_FINITE;
    armdrv_lim_e r = (c->mode == WFS_ARM_MODE_POSITION) ? check_position(l, c, s)
                                                        : check_torque(l, c, s);
    if (r != ARMDRV_LIM_OK) return r;
    return check_gripper(c);
}

armdrv_lim_e armdrv_limits_check(armdrv_limits_t *l, const wfs_arm_cmd_t *cmd,
                                 const wfs_arm_state_t *state) {
    armdrv_lim_e r = validate(l, cmd, state);
    if (r == ARMDRV_LIM_OK) {
        l->last = *cmd;
        l->have_last = 1;
        l->last_was_rejected = 0;
    } else {
        l->rejected++;
        l->last_was_rejected = 1;
        l->last_reason = r;
    }
    return r;
}

int armdrv_limits_errno(armdrv_lim_e reason) {
    if (reason == ARMDRV_LIM_OK) return 0;
    return reason == ARMDRV_LIM_BAD_MSG ? EINVAL : ERANGE;
}

void armdrv_limits_note_sent(armdrv_limits_t *l, const wfs_arm_cmd_t *cmd) {
    /* A NaN baseline would make every later step compare false, so the speed and rate checks
     * would pass. A command that is not finite is no baseline: forget it, so the next command is
     * compared with the measured state. */
    if (!finite_all(cmd)) {
        l->have_last = 0;
        return;
    }
    l->last = *cmd;
    l->have_last = 1;
}

uint32_t armdrv_limits_state_flags(const armdrv_limits_t *l) {
    return l->last_was_rejected ? WFS_ARM_F_REJECTED : 0u;
}

static double clamp(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

int armdrv_limits_hold_cmd(const wfs_arm_state_t *state, wfs_arm_cmd_t *out) {
    memset(out, 0, sizeof *out);   /* all zero: no valid header, mode 0: the driver refuses it */
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        if (!isfinite(state->q[i])) return -1;   /* clamp() passes a NaN through to the motors */
    }
    if (!isfinite(state->grip_m)) return -1;
    wfs_hdr_init(&out->hdr, WFS_MSG_ARM_CMD, state->hdr.req_id);
    out->tick = state->tick;
    out->mode = WFS_ARM_MODE_POSITION;
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        out->val[i] = clamp(state->q[i], WFS_ARM_Q_MIN[i], WFS_ARM_Q_MAX[i]);
    }
    out->grip_target_m = clamp(state->grip_m, WFS_ARM_GRIP_MIN_M, WFS_ARM_GRIP_MAX_M);
    out->grip_force_n = WFS_ARM_GRIP_FORCE_N;
    return 0;
}
