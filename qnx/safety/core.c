/* qnx/safety/core.c -- decisions of wfs-safety (pure, PROTECTED). See core.h. */
#include "core.h"

#include <string.h>

#include "../plan/kin.h"
#include "math3d.h"

void safety_init(safety_core_t *c) {
    memset(c, 0, sizeof *c);
    estop_init(&c->estop);
    watchdog_init(&c->wd);
    c->last_mon.verdict = MON_OK;
    c->last_mon.joint = -1;
}

void safety_heartbeat(safety_core_t *c, uint32_t tick, uint64_t now_ns) {
    if (c->wd.armed && watchdog_expired(&c->wd, now_ns)) {
        c->lapse = 1;
    }
    watchdog_heartbeat(&c->wd, tick, now_ns);
}

/* The arm-side checks. Reading the state record is the monitor's own job (architecture AQ-4:
 * it does not take a copy from the driver or from wfs-ctrl). */
static estop_reason_e check_arm(safety_core_t *c, const wfs_arm_state_t *st) {
    c->have_state = st != NULL;
    c->driver_fault = st != NULL && (st->flags & WFS_ARM_F_FAULT) != 0;
    c->last_mon.verdict = MON_OK;
    c->last_mon.joint = -1;
    if (st == NULL || c->driver_fault) {
        return ESTOP_DRIVER;
    }

    c->last_mon = monitor_check_state(st);
    if (c->last_mon.verdict == MON_OK) {
        wfs_pose_t tool;
        kin_compute_tool(st->q, &tool);
        c->last_mon = monitor_check_workspace(tool.p);
    }
    return c->last_mon.verdict == MON_OK ? ESTOP_NONE : ESTOP_LIMIT;
}

int safety_poll(safety_core_t *c, const wfs_arm_state_t *st, uint64_t now_ns) {
    c->polls++;
    estop_reason_e why = check_arm(c, st);
    if (why == ESTOP_NONE && (c->lapse || watchdog_expired(&c->wd, now_ns))) {
        why = ESTOP_HEARTBEAT;
    }
    /* The driver braked itself (no keep-alive in time) while no stop is set: nothing would ever
     * release that brake, and wfs-ctrl's moves would end with a stop that is not recorded. Set
     * the stop, so it is seen and one wfs clear releases the brake again. Not in check_arm: a
     * re-arm happens while the driver is braked. */
    if (why == ESTOP_NONE && st != NULL && (st->flags & WFS_ARM_F_BRAKED) != 0) {
        why = ESTOP_DRIVER;
    }
    c->lapse = 0;                       /* this poll has seen it: a stop, or one already set */
    if (why == ESTOP_NONE) {
        return 0;
    }
    return estop_set(&c->estop, why, now_ns);
}

int safety_note_poll(safety_core_t *c, uint64_t now_ns) {
    uint64_t prev = c->last_poll_ns;
    c->last_poll_ns = now_ns;
    if (prev == 0 || now_ns <= prev ||
        now_ns - prev < (uint64_t)WFS_SAFE_STALL_MS * 1000000ULL) {
        return 0;
    }
    uint64_t nominal = (uint64_t)WFS_CTRL_PERIOD_US * 1000ULL;
    watchdog_credit(&c->wd, now_ns - prev - nominal, now_ns);
    if (!watchdog_expired(&c->wd, now_ns)) {
        c->lapse = 0;
    }
    return 1;
}

int safety_user_stop(safety_core_t *c, uint64_t now_ns) {
    return estop_set(&c->estop, ESTOP_USER, now_ns);
}

int safety_rearm(safety_core_t *c, const wfs_arm_state_t *st, uint32_t uid, uint32_t gid,
                 const uint32_t *groups, uint32_t ngroups, uint64_t now_ns, int *enable) {
    int was_latched = c->estop.latched;
    /* A fresh check, made now: the last poll may be a tick old, and a clean poll says nothing
     * about the arm at this moment. A NULL state, a faulted driver and an out-of-limit arm all
     * refuse here, whatever the last poll found. */
    int arm_ok = check_arm(c, st) == ESTOP_NONE;
    int ok = arm_ok && c->wd.armed && !c->lapse && !watchdog_expired(&c->wd, now_ns);
    int err = estop_rearm(&c->estop, estop_may_rearm(uid, gid, groups, ngroups), ok);
    *enable = err == 0 && was_latched && !c->estop.latched;
    return err;
}

void safety_snapshot(const safety_core_t *c, uint64_t now_ns, safety_snapshot_t *out) {
    out->latched = (uint32_t)c->estop.latched;
    out->reason = (uint32_t)c->estop.reason;
    out->sets = c->estop.sets;
    out->verdict = (uint32_t)c->last_mon.verdict;
    out->joint = c->last_mon.joint < 0 ? UINT32_MAX : (uint32_t)c->last_mon.joint;
    out->hb_missed = watchdog_missed(&c->wd, now_ns);
    out->polls = c->polls;
}
