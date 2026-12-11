/* qnx/ctrl/exec.c -- sequencer of one trajectory execution (pure). See exec.h. */
#include "exec.h"

#include <errno.h>
#include <math.h>
#include <string.h>

#include "law.h"

/* derived from config.h, not a tunable of its own */
#define WFS_CTRL_SETTLE_TICKS ((WFS_CTRL_SETTLE_MS * 1000u) / WFS_CTRL_PERIOD_US)

void exec_init(exec_t *e) {
    memset(e, 0, sizeof *e);
}

int exec_begin(exec_t *e, const wfs_traj_slot_t *slot, uint32_t object_id) {
    if (e->phase != EXEC_IDLE) return EBUSY;
    if (law_traj_sample(slot, 0) == NULL) return EINVAL;
    e->phase = EXEC_RUNNING;
    e->slot = slot;
    e->k = 0;
    e->object_id = object_id;
    e->held = 0;
    return 0;
}

/* Hold where the arm is now, gripper as it is. A state with a NaN or an infinity is not a place
 * to hold: the previous hold stays, or none yet, and the next sound state captures one. */
static void capture_hold(exec_t *e, const wfs_arm_state_t *s) {
    if (!law_state_finite(s)) return;
    memset(&e->hold, 0, sizeof e->hold);
    memcpy(e->hold.q, s->q, sizeof e->hold.q);
    e->hold.grip_m = s->grip_m;
    e->have_hold = 1;
}

static const wfs_traj_sample_t *finish(exec_t *e, const wfs_arm_state_t *s, exec_event_t *ev,
                                       uint32_t result) {
    ev->finished = 1;
    ev->result = result;
    e->have_hold = 0;                    /* the hold below must be where the arm is NOW */
    ev->object_id = e->object_id;
    if (e->held) {                       /* the move ended while carrying: tell the scene */
        ev->hold_changed = 1;
        ev->hold_value = e->object_id;
        e->held = 0;
    }
    e->phase = EXEC_IDLE;
    capture_hold(e, s);
    return &e->hold;
}

static double track_error(const wfs_arm_state_t *s, const wfs_traj_sample_t *want) {
    double worst = 0.0;
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        double d = fabs(s->q[i] - want->q[i]);
        if (!isfinite(d)) return HUGE_VAL;             /* a NaN gap is the worst gap */
        if (d > worst) worst = d;
    }
    return worst;
}

static void note_contact(exec_t *e, const wfs_arm_state_t *s, exec_event_t *ev) {
    int contact = (s->flags & WFS_ARM_F_GRIP_CONTACT) != 0;
    if (contact == e->held) return;
    e->held = contact;
    ev->hold_changed = 1;
    ev->hold_value = contact ? (WFS_HOLD_HELD_BIT | (e->object_id & WFS_HOLD_ID_MASK))
                             : (e->object_id & WFS_HOLD_ID_MASK);
}

static const wfs_traj_sample_t *step_raw(exec_t *e, const wfs_arm_state_t *s, exec_event_t *ev) {
    memset(ev, 0, sizeof *ev);
    /* A hold taken while the arm was braked, or while its record was the driver's empty one (no
     * plant state yet), is not where the arm will be when that ends: the driver compares the first
     * command after a break in the stream with the measured state (armdrv/limits.c), and a hold
     * the arm has sagged away from during a brake is refused for ever. So while idle and unfit the
     * hold follows the state, and the first fit state takes it afresh: that first command is
     * where the arm is. */
    if (e->phase == EXEC_IDLE) {
        int unfit = (s->flags & (WFS_ARM_F_BRAKED | WFS_ARM_F_FAULT | WFS_ARM_F_REJECTED)) != 0;
        if (unfit) {
            capture_hold(e, s);
            e->hold_unfit = 1;
        } else if (e->hold_unfit) {
            e->have_hold = 0;
            e->hold_unfit = 0;
        }
    }
    if (!e->have_hold) capture_hold(e, s);       /* first tick after start-up */
    if (e->phase == EXEC_IDLE) return &e->hold;

    if (s->flags & WFS_ARM_F_BRAKED) return finish(e, s, ev, WFS_EXEC_ESTOP);
    if (s->flags & WFS_ARM_F_FAULT) return finish(e, s, ev, WFS_EXEC_FAULT);
    if (!law_state_finite(s)) return finish(e, s, ev, WFS_EXEC_FAULT);

    note_contact(e, s, ev);
    const wfs_traj_sample_t *want = law_traj_sample(e->slot, e->k);
    if (want == NULL) return finish(e, s, ev, WFS_EXEC_FAULT);
    if (track_error(s, want) > WFS_CTRL_TRACK_ERR_RAD) {
        return finish(e, s, ev, WFS_EXEC_TRACK_ERR);
    }

    if (e->phase == EXEC_RUNNING) {
        e->k++;
        if (e->k >= e->slot->n_samples) {
            e->phase = EXEC_SETTLING;
            e->settle_left = WFS_CTRL_SETTLE_TICKS;
        }
        return want;
    }
    if (e->settle_left > 0) e->settle_left--;
    if (e->settle_left == 0) return finish(e, s, ev, WFS_EXEC_OK);
    return want;
}

/* The driver refuses a position command that is further from the last one than the joint may
 * move in one tick (armdrv/limits.c). A trajectory starts where the planner thinks the arm is
 * (the park pose), the hold is where the arm really was: a few milliradians apart, and every
 * sample was then refused, the arm drifted off and the move ended in a tracking error (QEMU on
 * the laptop, 2026-12-10). So while running or settling, no joint moves further from what the
 * last tick commanded than WFS_CTRL_SLEW_MARGIN of the driver's limit; the first samples close
 * the gap in a few ticks and later ones, which the planner keeps inside the limit, pass as
 * they are. An idle hold is not slewed: it is the state, and the driver compares the first command
 * after a refused stretch with the state. */
const wfs_traj_sample_t *exec_step(exec_t *e, const wfs_arm_state_t *s, exec_event_t *ev) {
    const wfs_traj_sample_t *want = step_raw(e, s, ev);
    if (want == NULL || !law_sample_finite(want)) return want;   /* law_compute refuses it */
    if (e->phase == EXEC_IDLE || want == &e->hold || !e->have_prev) {
        memcpy(e->prev_q, want->q, sizeof e->prev_q);
        e->have_prev = 1;
        return want;
    }
    e->out = *want;
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        double lim = WFS_CTRL_SLEW_MARGIN * WFS_ARM_QD_MAX[i] * (WFS_CTRL_PERIOD_US * 1e-6);
        double d = want->q[i] - e->prev_q[i];
        e->out.q[i] = e->prev_q[i] + (d > lim ? lim : (d < -lim ? -lim : d));
    }
    memcpy(e->prev_q, e->out.q, sizeof e->prev_q);
    return &e->out;
}
