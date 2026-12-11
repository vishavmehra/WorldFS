/* qnx/safety/watchdog.c -- heartbeat supervision (pure, PROTECTED). See watchdog.h. */
#include "watchdog.h"

#include <string.h>

/* With 0 the watchdog would be expired before it is armed, and with a zero period the divide
 * below would fault: both are build errors, not run-time surprises. */
_Static_assert(WFS_SAFE_MISSED_HEARTBEATS >= 1, "the watchdog needs at least one missed period");
_Static_assert(WFS_CTRL_HEARTBEAT_TICKS >= 1 && WFS_CTRL_PERIOD_US >= 1,
               "heartbeat period is zero");

void watchdog_init(watchdog_t *w) {
    memset(w, 0, sizeof *w);
    w->period_ns = (uint64_t)WFS_CTRL_HEARTBEAT_TICKS * WFS_CTRL_PERIOD_US * 1000ULL;
}

void watchdog_heartbeat(watchdog_t *w, uint32_t tick, uint64_t now_ns) {
    /* Fresh only when the tick moved forward. The signed difference makes a counter wrap count
     * as forward; a repeat, a replayed old value and an A,B,A,B stutter do not feed it.
     * Once the watchdog has expired the next heartbeat starts a new run with any tick: a
     * restarted wfs-ctrl counts from 0 again, and must not wait for its counter to pass the
     * old one. That beat is a lapse; safety_heartbeat records it (core.c). */
    if (w->armed && !watchdog_expired(w, now_ns) && (int32_t)(tick - w->last_tick) <= 0) {
        return;
    }
    w->armed = 1;
    w->last_tick = tick;
    w->last_ns = now_ns;
}

uint32_t watchdog_missed(const watchdog_t *w, uint64_t now_ns) {
    if (!w->armed || now_ns <= w->last_ns) {
        return 0;
    }
    if (w->period_ns == 0) {
        return UINT32_MAX;
    }
    uint64_t n = (now_ns - w->last_ns) / w->period_ns;
    return n > UINT32_MAX ? UINT32_MAX : (uint32_t)n;
}

int watchdog_expired(const watchdog_t *w, uint64_t now_ns) {
    return watchdog_missed(w, now_ns) >= WFS_SAFE_MISSED_HEARTBEATS;
}

void watchdog_credit(watchdog_t *w, uint64_t stalled_ns, uint64_t now_ns) {
    if (!w->armed || now_ns <= w->last_ns) {
        return;
    }
    uint64_t room = now_ns - w->last_ns;
    w->last_ns += stalled_ns < room ? stalled_ns : room;
}
