/* qnx/safety/core.h -- the decisions of wfs-safety, with time and inputs passed in (pure,
 * PROTECTED).
 *
 * main.c (glue, not on this branch) only moves bytes: it reads the arm, receives pulses and
 * messages, calls the functions below, and does what they say (brake, enable, publish). No QNX
 * header, no OS call, no allocation, no clock read: every time is an argument, so every branch
 * of the stop logic runs in a host test.
 *
 * Rules (invariant I-8, filesystem-spec FS-81, FS-85):
 *   - the latch starts set; anyone may set it; only the operator group may clear it;
 *   - it clears only on an explicit safety_rearm, never by itself, and only while the arm is
 *     healthy, the driver is up and wfs-ctrl is beating, judged by a fresh check made inside
 *     that call (not by the last poll);
 *   - the first reason since the last re-arm is the one kept.
 */
#ifndef WFS_SAFETY_CORE_H
#define WFS_SAFETY_CORE_H

#include <stdint.h>

#include "estop.h"
#include "monitor.h"
#include "watchdog.h"

typedef struct {
    estop_t      estop;
    watchdog_t   wd;
    mon_result_t last_mon;      /* checks of the latest poll or re-arm */
    int          have_state;    /* that check had a state record */
    int          driver_fault;  /* that record carried WFS_ARM_F_FAULT */
    uint32_t     polls;         /* wraps; a reader only checks that it changes */
    int          lapse;         /* a heartbeat landed on an expired watchdog; the next poll stops */
    uint64_t     last_poll_ns;  /* when safety_note_poll last ran; 0 = never */
} safety_core_t;

typedef struct {
    uint32_t latched;
    uint32_t reason;            /* estop_reason_e */
    uint32_t sets;              /* stops since start */
    uint32_t verdict;           /* mon_verdict_e of the latest poll */
    uint32_t joint;             /* offending joint of the latest poll, UINT32_MAX = none */
    uint32_t hb_missed;         /* whole heartbeat periods missed right now */
    uint32_t polls;
} safety_snapshot_t;

/* Latched, reason ESTOP_STARTUP, no heartbeat expected yet. The caller brakes the driver once. */
void safety_init(safety_core_t *c);

/* A WFS_PULSE_HEARTBEAT arrived. One that finds the watchdog already expired is accepted (a
 * restarted wfs-ctrl starts a new run) but is remembered as a lapse: the next safety_poll sets
 * the latch for it, and safety_rearm refuses until that poll has run. Without this a stuck
 * controller beating exactly at the expiry instant would never be seen expired by a poll. */
void safety_heartbeat(safety_core_t *c, uint32_t tick, uint64_t now_ns);

/* One monitor tick. st is the latest state record, or NULL when the read failed. Checks, in
 * order: no state or driver fault, joint position and speed, workspace box, heartbeat.
 * Returns 1 when this call set the latch (the caller brakes the driver), else 0. */
int safety_poll(safety_core_t *c, const wfs_arm_state_t *st, uint64_t now_ns);

/* Called by main.c on every poll, just before safety_poll. When this poll comes WFS_SAFE_STALL_MS
 * or more after the previous one, the monitor (or the whole machine) was not running, and the
 * controller's silence in that time is not evidence against it: the heartbeat window moves
 * forward by the stall (the gap less one poll period) and a pending lapse is dropped if the
 * window is then live. Returns 1 when it did that. Only the time the monitor ran counts towards
 * the expiry, so a controller that is really dead is still stopped (one window of running time
 * later), even when the stalls come every few polls. Not part of safety_poll so that its callers
 * that jump the clock (the tests of the stop logic) see no change. */
int safety_note_poll(safety_core_t *c, uint64_t now_ns);

/* Someone wrote 1 to .wfs/estop. Returns 1 when this call set the latch. */
int safety_user_stop(safety_core_t *c, uint64_t now_ns);

/* Someone wrote 0. st is the state record read now, or NULL when the read failed; it is checked
 * afresh here, exactly as safety_poll checks it (and c->last_mon is updated from it). Returns 0
 * on success or when nothing was latched, EPERM when the caller is not an operator, EBUSY when a
 * check fails: no state, driver fault, a limit, a silent wfs-ctrl or a lapse the next poll has
 * not stopped on yet. EPERM comes first. *enable is 1 only when the latch went from set to
 * clear (the caller then enables the driver). */
int safety_rearm(safety_core_t *c, const wfs_arm_state_t *st, uint32_t uid, uint32_t gid,
                 const uint32_t *groups, uint32_t ngroups, uint64_t now_ns, int *enable);

void safety_snapshot(const safety_core_t *c, uint64_t now_ns, safety_snapshot_t *out);

#endif /* WFS_SAFETY_CORE_H */
