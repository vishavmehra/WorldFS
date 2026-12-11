// SOURCES: qnx/safety/core.c qnx/safety/estop.c qnx/safety/watchdog.c qnx/safety/monitor.c qnx/plan/kin.c qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_safety_stall.c -- a monitor poll that comes late is not the controller's silence
 * (core.h safety_note_poll, watchdog.h watchdog_forgive). In QEMU on the laptop the whole machine
 * stalls for 50 to 900 ms when the host is at full load; without this the stop latched every few
 * seconds on a controller that was only waiting in the same queue. The stop logic proper is
 * tested in test_safety_core.c and does not change. */
#include <stdint.h>

#include "../../qnx/safety/core.h"
#include "ut.h"

#define MS 1000000ULL
#define STALL ((uint64_t)WFS_SAFE_STALL_MS * MS)
#define P ((uint64_t)WFS_CTRL_HEARTBEAT_TICKS * WFS_CTRL_PERIOD_US * 1000ULL)
#define WINDOW ((uint64_t)WFS_SAFE_MISSED_HEARTBEATS * P)
#define T0 (1000 * MS)

static const double HOME[WFS_ARM_NJOINTS] = { 0, -0.785398, 0, -2.356194, 0, 1.570796, 0.785398 };

static int poll_good(safety_core_t *c, uint64_t t) {
    wfs_arm_state_t st;
    memset(&st, 0, sizeof st);
    memcpy(st.q, HOME, sizeof HOME);
    return safety_poll(c, &st, t);
}

/* A core that has been polled every millisecond with a controller beating, as in service. */
static void running(safety_core_t *c, uint64_t t) {
    safety_init(c);
    c->estop.latched = 0;                       /* as after a re-arm; the latch is not under test */
    for (uint64_t t1 = t - 5 * MS; t1 <= t; t1 += MS) {
        safety_heartbeat(c, (uint32_t)(t1 / MS), t1);
        CHECK_EQ_INT(safety_note_poll(c, t1), 0);
        CHECK_EQ_INT(poll_good(c, t1), 0);
    }
}

static void test_first_and_regular_polls_forgive_nothing(void) {
    safety_core_t c;
    safety_init(&c);
    CHECK_EQ_INT(safety_note_poll(&c, T0), 0);                  /* nothing before it to compare */
    CHECK_EQ_INT(safety_note_poll(&c, T0 + MS), 0);
    CHECK_EQ_INT(safety_note_poll(&c, T0 + MS + STALL - 1), 0);   /* one ns short of a stall */
    CHECK_EQ_INT(safety_note_poll(&c, T0 + MS + STALL - 1), 0);   /* no time passed */
    CHECK_EQ_INT(safety_note_poll(&c, T0), 0);                  /* a clock that went back */
}

/* Without a stall the silence is the controller's, as before. */
static void test_silent_controller_is_still_stopped(void) {
    safety_core_t c;
    running(&c, T0);
    uint64_t t = T0;
    int stopped = 0;
    for (int i = 0; i < 4 * (int)WINDOW / (int)MS + 10 && !stopped; i++) {
        t += MS;                                               /* polls on time, no heartbeat */
        CHECK_EQ_INT(safety_note_poll(&c, t), 0);
        stopped = poll_good(&c, t);
    }
    CHECK(stopped);
    CHECK(t - T0 >= WINDOW);
    CHECK(t - T0 <= WINDOW + 2 * MS);
    CHECK_EQ_INT(c.estop.reason, ESTOP_HEARTBEAT);
}

/* A stall longer than the window: the beat is missing because nobody ran, not because the
 * controller is dead. No stop; the stall (less one poll period) comes out of the silence. */
static void test_a_stall_is_forgiven(void) {
    safety_core_t c;
    running(&c, T0);
    uint64_t late = T0 + 3 * WINDOW;                            /* three windows of nothing */
    CHECK_EQ_INT(safety_note_poll(&c, late), 1);
    CHECK_EQ_INT(poll_good(&c, late), 0);
    CHECK_EQ_INT(c.estop.latched, 0);
    CHECK(watchdog_missed(&c.wd, late) <= 1);                   /* one poll period of silence */
    /* the controller wakes with the same queue and beats: still fine */
    safety_heartbeat(&c, (uint32_t)(late / MS), late + MS);
    CHECK_EQ_INT(safety_note_poll(&c, late + MS), 0);
    CHECK_EQ_INT(poll_good(&c, late + MS), 0);
}

/* The heartbeat that arrives on the expired window just before the late poll is a lapse; the
 * stall that made it is forgiven with it. */
static void test_a_lapse_from_the_stall_is_dropped(void) {
    safety_core_t c;
    running(&c, T0);
    uint64_t late = T0 + 2 * WINDOW;
    safety_heartbeat(&c, (uint32_t)(late / MS), late - 1);      /* lands on the expired window */
    CHECK_EQ_INT(c.lapse, 1);
    CHECK_EQ_INT(safety_note_poll(&c, late), 1);
    CHECK_EQ_INT(c.lapse, 0);
    CHECK_EQ_INT(poll_good(&c, late), 0);
    CHECK_EQ_INT(c.estop.latched, 0);
}

/* A controller that dies during or after a stall is stopped one window of running time later,
 * not never. */
static void test_a_dead_controller_after_a_stall_is_stopped(void) {
    safety_core_t c;
    running(&c, T0);
    uint64_t t = T0 + 2 * WINDOW;
    CHECK_EQ_INT(safety_note_poll(&c, t), 1);
    CHECK_EQ_INT(poll_good(&c, t), 0);
    uint64_t from = t;
    int stopped = 0;
    for (int i = 0; i < 4 * (int)WINDOW / (int)MS + 10 && !stopped; i++) {
        t += MS;
        (void)safety_note_poll(&c, t);
        stopped = poll_good(&c, t);
    }
    CHECK(stopped);
    CHECK(t - from >= WINDOW - 2 * MS);
    CHECK(t - from <= WINDOW + 2 * MS);
}

/* Stalls that come every few polls are credited each time, but only for the time the monitor was
 * not running: a controller that is dead is still stopped, after a window of RUNNING time. */
static void test_frequent_stalls_do_not_hide_a_dead_controller(void) {
    safety_core_t c;
    running(&c, T0);
    uint64_t t = T0;
    uint64_t gap = STALL + MS;                         /* every poll is a stall, by one ms */
    int polls = 0, stopped = 0;
    while (polls < 10 * (int)(WINDOW / MS) && !stopped) {
        t += gap;
        CHECK_EQ_INT(safety_note_poll(&c, t), 1);
        stopped = poll_good(&c, t);
        polls++;
    }
    CHECK(stopped);
    /* each poll counts one period (1 ms) of silence, so about WINDOW / 1 ms polls, never fewer */
    CHECK(polls >= (int)(WINDOW / MS) - 2);
    CHECK(polls <= (int)(WINDOW / MS) + 3);
}

/* One stall, then timely polls and no heartbeat: stopped. */
static void test_a_stall_then_timely_polls_still_stops(void) {
    safety_core_t c;
    running(&c, T0);
    uint64_t t = T0 + 2 * WINDOW;
    (void)safety_note_poll(&c, t);                              /* one stall, forgiven */
    int stopped = 0;
    for (int i = 0; i < 3 * (int)WINDOW / (int)MS && !stopped; i++) {
        t += MS;
        (void)safety_note_poll(&c, t);
        stopped = poll_good(&c, t);
    }
    CHECK(stopped);
}

static void test_credit_needs_an_armed_watchdog_and_never_passes_now(void) {
    watchdog_t w;
    watchdog_init(&w);
    watchdog_credit(&w, 5 * MS, T0);
    CHECK_EQ_INT(w.armed, 0);
    CHECK_EQ_INT(w.last_ns, 0);
    watchdog_heartbeat(&w, 5, T0);
    watchdog_credit(&w, 5 * MS, T0 - 1);                        /* now is not after the last beat */
    CHECK_EQ_INT(w.last_ns, T0);
    watchdog_credit(&w, 3 * MS, T0 + 7 * MS);
    CHECK_EQ_INT(w.last_ns, T0 + 3 * MS);
    watchdog_credit(&w, 100 * MS, T0 + 7 * MS);                 /* more than there is: up to now */
    CHECK_EQ_INT(w.last_ns, T0 + 7 * MS);
    CHECK_EQ_INT(w.last_tick, 5);                               /* the tick is kept */
}

int main(void) {
    test_first_and_regular_polls_forgive_nothing();
    test_silent_controller_is_still_stopped();
    test_a_stall_is_forgiven();
    test_a_lapse_from_the_stall_is_dropped();
    test_a_dead_controller_after_a_stall_is_stopped();
    test_frequent_stalls_do_not_hide_a_dead_controller();
    test_a_stall_then_timely_polls_still_stops();
    test_credit_needs_an_armed_watchdog_and_never_passes_now();
    return UT_DONE();
}
