// SOURCES: qnx/safety/watchdog.c
/* tests/unit/test_watchdog_heartbeat.c -- heartbeat supervision of wfs-ctrl. */
#include "../../qnx/safety/watchdog.h"
#include "ut.h"

#define PERIOD_NS ((uint64_t)WFS_CTRL_HEARTBEAT_TICKS * WFS_CTRL_PERIOD_US * 1000ULL)

static void test_not_armed(void) {
    watchdog_t w;
    watchdog_init(&w);
    CHECK_EQ_INT(w.period_ns, PERIOD_NS);
    CHECK_EQ_INT(watchdog_missed(&w, 100 * PERIOD_NS), 0);          /* nothing expected yet */
    CHECK_EQ_INT(watchdog_expired(&w, 100 * PERIOD_NS), 0);
}

static void test_missed_count(void) {
    watchdog_t w;
    watchdog_init(&w);
    uint64_t t0 = 5 * PERIOD_NS;
    watchdog_heartbeat(&w, 1, t0);
    CHECK_EQ_INT(watchdog_missed(&w, t0), 0);
    CHECK_EQ_INT(watchdog_missed(&w, t0 + PERIOD_NS - 1), 0);
    CHECK_EQ_INT(watchdog_missed(&w, t0 + PERIOD_NS), 1);
    CHECK_EQ_INT(watchdog_expired(&w, t0 + PERIOD_NS), WFS_SAFE_MISSED_HEARTBEATS <= 1);
    CHECK_EQ_INT(watchdog_expired(&w, t0 + (WFS_SAFE_MISSED_HEARTBEATS - 1) * PERIOD_NS), 0);
    CHECK_EQ_INT(watchdog_expired(&w, t0 + WFS_SAFE_MISSED_HEARTBEATS * PERIOD_NS), 1);
}

static void test_fresh_beat_clears(void) {
    watchdog_t w;
    watchdog_init(&w);
    watchdog_heartbeat(&w, 1, 0);
    uint64_t late = ((uint64_t)WFS_SAFE_MISSED_HEARTBEATS + 50) * PERIOD_NS;   /* well past the expiry */
    CHECK_EQ_INT(watchdog_expired(&w, late), 1);
    watchdog_heartbeat(&w, 2, late);
    CHECK_EQ_INT(watchdog_expired(&w, late), 0);
    CHECK_EQ_INT(watchdog_missed(&w, late + PERIOD_NS), 1);
}

static void test_repeat_tick_is_not_fresh(void) {
    watchdog_t w;
    watchdog_init(&w);
    watchdog_heartbeat(&w, 7, 0);
    /* A stuck sender repeats while the watchdog is live: ignored. (On main an expired watchdog
     * starts a new run with any tick, so the repeat must come before the expiry.) */
    watchdog_heartbeat(&w, 7, PERIOD_NS / 2);
    CHECK_EQ_INT(watchdog_expired(&w, WFS_SAFE_MISSED_HEARTBEATS * PERIOD_NS), 1);
    watchdog_heartbeat(&w, 0, 11 * PERIOD_NS);                      /* a new run, any tick */
    CHECK_EQ_INT(watchdog_expired(&w, 11 * PERIOD_NS), 0);
}

/* watchdog_reset is gone on main (L6): a restarted wfs-ctrl is a new run once the watchdog has
 * expired, which test_safety_watchdog.c covers. */

static void test_clock_never_runs_backwards(void) {
    watchdog_t w;
    watchdog_init(&w);
    watchdog_heartbeat(&w, 1, 100 * PERIOD_NS);
    CHECK_EQ_INT(watchdog_missed(&w, 50 * PERIOD_NS), 0);           /* no wrap into a huge count */
}

int main(void) {
    test_not_armed();
    test_missed_count();
    test_fresh_beat_clears();
    test_repeat_tick_is_not_fresh();
    test_clock_never_runs_backwards();
    return UT_DONE();
}
