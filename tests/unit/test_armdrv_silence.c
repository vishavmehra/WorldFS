// SOURCES:
/* tests/unit/test_armdrv_silence.c -- a late watchdog tick of the driver is its own stall, not the
 * monitor's silence (qnx/armdrv/silence.h). The braking itself is armdrv_watchdog_tick in io.c,
 * which needs the OS; this tests the one decision it takes from here. */
#include <stdint.h>

#include "../../qnx/armdrv/silence.h"
#include "ut.h"

#define MS 1000000ULL
#define WINDOW ((uint64_t)WFS_SAFE_DRV_SILENCE_MS * MS)
#define TICK (WINDOW / 4)                  /* armdrv/main.c: the check runs four times a window */
#define T0 (5000 * MS)

typedef struct { uint64_t last_check, last_ping; int braked; } drv_t;

/* One watchdog tick as armdrv_watchdog_tick makes it. */
static void tick(drv_t *d, uint64_t now) {
    if (d->last_ping != 0) {
        d->last_ping = armdrv_silence_base(now, d->last_check, d->last_ping);
        d->last_check = now;
        if (now - d->last_ping > WINDOW) d->braked = 1;
    }
}

static void test_monitor_not_heard_yet_is_not_enforced(void) {
    drv_t d = { T0, 0, 0 };
    tick(&d, T0 + 10 * WINDOW);
    CHECK_EQ_INT(d.braked, 0);
    CHECK_EQ_INT(armdrv_silence_base(T0 + 10 * WINDOW, T0, 0), 0);
}

static void test_ticks_on_time_see_the_real_silence(void) {
    drv_t d = { T0, T0, 0 };
    uint64_t now = T0;
    for (int i = 0; i < 12 && !d.braked; i++) {
        now += TICK;
        tick(&d, now);
    }
    CHECK(d.braked);
    CHECK(now - T0 > WINDOW);
    CHECK(now - T0 <= WINDOW + TICK);
}

/* A tick that ran only after several windows: the keep-alives were waiting in the queue. */
static void test_a_late_tick_does_not_brake(void) {
    drv_t d = { T0 + TICK, T0, 0 };
    tick(&d, T0 + 5 * WINDOW);
    CHECK_EQ_INT(d.braked, 0);
    CHECK(T0 + 5 * WINDOW - d.last_ping <= 2 * TICK);   /* what ran before the stall, plus the tick due */
    /* the monitor stays silent from here: braked one window of running time later */
    uint64_t now = T0 + 5 * WINDOW;
    int n = 0;
    while (!d.braked && n < 20) {
        now += TICK;
        tick(&d, now);
        n++;
    }
    CHECK(d.braked);
    CHECK(n >= 3 && n <= 5);
}

/* Stalls that come every few ticks are credited each time, but only for the time not running. */
static void test_frequent_stalls_do_not_hide_a_dead_monitor(void) {
    drv_t d = { T0, T0, 0 };
    d.last_ping = T0;
    uint64_t now = T0;
    uint64_t gap = WINDOW / 2;                          /* every tick is a stall, by a hair */
    int n = 0;
    while (!d.braked && n < 100) {
        now += gap;
        tick(&d, now);
        n++;
    }
    CHECK(d.braked);
    /* each tick counts one TICK of silence: braked after about four to five of them */
    CHECK(n >= 4 && n <= 6);
}

static void test_the_boundary_is_half_a_window(void) {
    uint64_t ping = T0;
    uint64_t last = T0;
    CHECK_EQ_INT(armdrv_silence_base(last + WINDOW / 2 - 1, last, ping), ping);
    CHECK(armdrv_silence_base(last + WINDOW / 2, last, ping) > ping);
}

static void test_first_check_and_time_going_back(void) {
    CHECK_EQ_INT(armdrv_silence_base(T0 + 9 * WINDOW, 0, T0), T0);   /* no earlier check */
    CHECK_EQ_INT(armdrv_silence_base(T0, T0 + WINDOW, T0 - 1), T0 - 1);
    CHECK_EQ_INT(armdrv_silence_base(T0, T0 - 1, T0 + 1), T0 + 1);  /* a keep-alive from "later" */
}

int main(void) {
    test_monitor_not_heard_yet_is_not_enforced();
    test_ticks_on_time_see_the_real_silence();
    test_a_late_tick_does_not_brake();
    test_frequent_stalls_do_not_hide_a_dead_monitor();
    test_the_boundary_is_half_a_window();
    test_first_check_and_time_going_back();
    return UT_DONE();
}
