/* qnx/safety/watchdog.h -- heartbeat supervision of wfs-ctrl (pure, PROTECTED).
 *
 * wfs-ctrl sends a WFS_PULSE_HEARTBEAT every WFS_CTRL_HEARTBEAT_TICKS ticks, with its tick
 * counter as the value. The monitor stops the arm when WFS_SAFE_MISSED_HEARTBEATS periods have
 * passed with no fresh one. Time is passed in, so the logic runs on the host.
 *
 * Boundary: with N = WFS_SAFE_MISSED_HEARTBEATS and period P, the watchdog is expired when
 * now - last >= N * P, and not one nanosecond sooner. A heartbeat due at that very instant
 * counts as late (the safe side).
 */
#ifndef WFS_SAFETY_WATCHDOG_H
#define WFS_SAFETY_WATCHDOG_H

#include <stdint.h>

#include "config.h"

typedef struct {
    uint64_t period_ns;      /* expected time between heartbeats */
    uint64_t last_ns;        /* when the last fresh heartbeat arrived */
    uint32_t last_tick;      /* its tick value */
    int      armed;          /* 0 until the first heartbeat after init */
} watchdog_t;

void watchdog_init(watchdog_t *w);

/* A heartbeat pulse arrived. While the watchdog is live it is fresh only when its tick moved
 * FORWARD from the last fresh one, wrap-safe: (int32_t)(tick - last_tick) > 0, so UINT32_MAX ->
 * 0 is forward. A repeat, a backwards jump and a stuck controller alternating A,B,A,B are
 * ignored: they cannot keep the monitor quiet. The first heartbeat after init arms the
 * watchdog whatever its tick is.
 *
 * Once the watchdog has EXPIRED, the next heartbeat starts a new run with any tick (a restarted
 * wfs-ctrl counts from 0 again; it self-heals within one expiry window and can then be
 * re-armed). That beat is a lapse: the watchdog was expired at that instant. A stuck controller
 * therefore gets one beat accepted per N periods, and the watchdog reads expired only AT that
 * instant, so a poll between beats never sees it. The caller must record the lapse and stop on
 * it: safety_heartbeat / safety_poll do (core.c).
 * Limit: a jump of 2^31 or more counts as backwards while the watchdog is live. */
void watchdog_heartbeat(watchdog_t *w, uint32_t tick, uint64_t now_ns);

/* Whole heartbeat periods that have passed since the last fresh one; saturates at UINT32_MAX.
 * 0 while not armed, and 0 when now_ns is not after the last heartbeat (a heartbeat that landed
 * between the caller reading the clock and calling this). A zero period, which only a corrupt
 * struct has, reads as UINT32_MAX: stopped. */
uint32_t watchdog_missed(const watchdog_t *w, uint64_t now_ns);

/* 1 when WFS_SAFE_MISSED_HEARTBEATS or more are missing. */
int watchdog_expired(const watchdog_t *w, uint64_t now_ns);

/* Take stalled_ns out of the silence: the window start moves forward by that, never past now_ns
 * (the tick value is kept). For the time the monitor itself was not running and so could not
 * have seen a beat (core.h, safety_note_poll). Only the time the monitor ran counts towards
 * the expiry. Does nothing while not armed or when now_ns is not after the last beat. */
void watchdog_credit(watchdog_t *w, uint64_t stalled_ns, uint64_t now_ns);

#endif /* WFS_SAFETY_WATCHDOG_H */
