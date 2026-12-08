/* qnx/ctrl/law.c -- control law (pure, PROTECTED). See law.h. */
#include "law.h"

#include <math.h>
#include <stddef.h>

#include "../plan/kin.h"

static double clamp(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int all_finite(const double *v, int n) {
    for (int i = 0; i < n; i++) {
        if (!isfinite(v[i])) return 0;
    }
    return 1;
}

int law_state_finite(const wfs_arm_state_t *s) {
    return all_finite(s->q, WFS_ARM_NJOINTS) && all_finite(s->qd, WFS_ARM_NJOINTS) &&
           isfinite(s->grip_m);
}

int law_sample_finite(const wfs_traj_sample_t *t) {
    return all_finite(t->q, WFS_ARM_NJOINTS) && all_finite(t->qd, WFS_ARM_NJOINTS) &&
           isfinite(t->grip_m);
}

static int payload_ok(const law_payload_t *p) {
    return p == NULL || (isfinite(p->mass_kg) && p->mass_kg >= 0.0 &&
                         all_finite(p->com_tool, 3));
}

static int cmd_finite(const wfs_arm_cmd_t *c) {
    return all_finite(c->val, WFS_ARM_NJOINTS) && isfinite(c->grip_target_m) &&
           isfinite(c->grip_force_n);
}

static void hold_command(uint32_t mode, const wfs_arm_cmd_t *prev, wfs_arm_cmd_t *out) {
    if (prev != NULL && cmd_finite(prev)) {
        out->mode = prev->mode;
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) out->val[i] = prev->val[i];
        out->grip_target_m = prev->grip_target_m;
        out->grip_force_n = prev->grip_force_n;
        return;
    }
    out->mode = mode;
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        out->val[i] = mode == WFS_ARM_MODE_TORQUE ? 0.0
                                                  : clamp(0.0, WFS_ARM_Q_MIN[i], WFS_ARM_Q_MAX[i]);
    }
    out->grip_target_m = WFS_ARM_GRIP_MAX_M;
    out->grip_force_n = WFS_ARM_GRIP_FORCE_N;
}

static void position_law(const wfs_traj_sample_t *t, wfs_arm_cmd_t *out) {
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        out->val[i] = clamp(t->q[i], WFS_ARM_Q_MIN[i], WFS_ARM_Q_MAX[i]);
    }
}

static void torque_law(const wfs_arm_state_t *s, const wfs_traj_sample_t *t,
                       const wfs_arm_cmd_t *prev, const law_payload_t *held,
                       wfs_arm_cmd_t *out) {
    double g[WFS_ARM_NJOINTS];
    if (held != NULL) {
        kin_compute_gravity(s->q, held->mass_kg, held->com_tool, g);
    } else {
        kin_compute_gravity(s->q, 0.0, NULL, g);
    }
    int slew = prev != NULL && prev->mode == WFS_ARM_MODE_TORQUE && cmd_finite(prev);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        double tau = WFS_CTRL_KP[i] * (t->q[i] - s->q[i]) +
                     WFS_CTRL_KD[i] * (t->qd[i] - s->qd[i]) + g[i];
        tau = clamp(tau, -WFS_ARM_TAU_MAX[i], WFS_ARM_TAU_MAX[i]);
        if (slew) {
            double step = WFS_CTRL_SLEW_MARGIN * WFS_ARM_CMD_RATE_FRAC * WFS_ARM_TAU_MAX[i];
            tau = clamp(tau, prev->val[i] - step, prev->val[i] + step);
        }
        out->val[i] = tau;
    }
}

int law_compute(const wfs_arm_state_t *s, const wfs_traj_sample_t *t, uint32_t mode,
                uint32_t tick, const wfs_arm_cmd_t *prev, const law_payload_t *held,
                wfs_arm_cmd_t *out) {
    wfs_hdr_init(&out->hdr, WFS_MSG_ARM_CMD, tick);
    out->tick = tick;
    out->mode = mode;
    int bad = !law_state_finite(s) || !law_sample_finite(t) || !payload_ok(held);
    if (bad) {
        hold_command(mode, prev, out);
        return 1;
    }
    if (mode == WFS_ARM_MODE_TORQUE) {
        torque_law(s, t, prev, held, out);
    } else {
        position_law(t, out);
    }
    out->grip_target_m = clamp(t->grip_m, WFS_ARM_GRIP_MIN_M, WFS_ARM_GRIP_MAX_M);
    /* The trajectory carries no force. Fragile objects (WFS_ARM_GRIP_FORCE_FRAGILE_N) are not
     * routed to the controller yet: a gap to close before the demo. */
    out->grip_force_n = WFS_ARM_GRIP_FORCE_N;
    if (!cmd_finite(out)) {              /* finite inputs can still overflow: inf - inf is NaN */
        hold_command(mode, prev, out);
        return 1;
    }
    return 0;
}

const wfs_traj_sample_t *law_traj_sample(const wfs_traj_slot_t *slot, uint32_t k) {
    if (slot->n_samples == 0 || slot->n_samples > WFS_TRAJ_MAX_SAMPLES) return NULL;
    if (k >= slot->n_samples) k = slot->n_samples - 1;
    return &slot->s[k];
}
