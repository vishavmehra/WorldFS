// SOURCES: qnx/safety/watchdog.c
/* tests/unit/test_safety_watchdog.c -- heartbeat supervision of wfs-ctrl (invariant I-8). N is
 * WFS_SAFE_MISSED_HEARTBEATS, P the heartbeat period. The watchdog is expired when
 * now - last >= N * P: on exactly that nanosecond, not one period later. */
#include <stdint.h>

#include "../../qnx/safety/watchdog.h"
#include "ut.h"

#define P ((uint64_t)WFS_CTRL_HEARTBEAT_TICKS * WFS_CTRL_PERIOD_US * 1000ULL)
#define N ((uint64_t)WFS_SAFE_MISSED_HEARTBEATS)
#define T0 5000000ULL

static watchdog_t armed_at(uint32_t tick, uint64_t t) {
    watchdog_t w;
    watchdog_init(&w);
    watchdog_heartbeat(&w, tick, t);
    return w;
}

static void test_init_and_unarmed(void) {
    watchdog_t w;

    memset(&w, 0xAA, sizeof w);
    watchdog_init(&w);
    CHECK_EQ_INT((long long)w.period_ns, (long long)P);
    CHECK_EQ_INT(w.armed, 0);
    CHECK(P > 0);
    /* No heartbeat yet: nothing is expected, at any time. The latch starts set anyway. */
    CHECK_EQ_INT(watchdog_missed(&w, 0), 0);
    CHECK_EQ_INT(watchdog_missed(&w, UINT64_MAX), 0);
    CHECK_EQ_INT(watchdog_expired(&w, UINT64_MAX), 0);
}

/* The boundary, for every period count around N: one nanosecond before the k-th period passes
 * k - 1 are missed, on it k are missed, and the watchdog trips at k == N, not at N + 1. */
static void test_boundary_is_exact(void) {
    watchdog_t w = armed_at(1, T0);

    for (uint64_t k = 1; k <= N + 3; k++) {
        CHECK_EQ_INT(watchdog_missed(&w, T0 + k * P - 1), k - 1);
        CHECK_EQ_INT(watchdog_missed(&w, T0 + k * P), k);
        CHECK_EQ_INT(watchdog_missed(&w, T0 + k * P + 1), k);
        CHECK_EQ_INT(watchdog_expired(&w, T0 + k * P - 1), k - 1 >= N);
        CHECK_EQ_INT(watchdog_expired(&w, T0 + k * P), k >= N);
    }
    CHECK_EQ_INT(watchdog_expired(&w, T0 + N * P - 1), 0);         /* last good nanosecond */
    CHECK_EQ_INT(watchdog_expired(&w, T0 + N * P), 1);             /* first late one */
    CHECK_EQ_INT(watchdog_expired(&w, T0), 0);
    CHECK_EQ_INT(watchdog_expired(&w, T0 + 1), 0);
}

/* A fresh heartbeat moves the boundary with it. */
static void test_fresh_heartbeat_moves_the_boundary(void) {
    watchdog_t w = armed_at(1, T0);

    watchdog_heartbeat(&w, 2, T0 + P);
    CHECK_EQ_INT(watchdog_expired(&w, T0 + P + N * P - 1), 0);
    CHECK_EQ_INT(watchdog_expired(&w, T0 + P + N * P), 1);
    watchdog_heartbeat(&w, 3, T0 + P + N * P - 1);                 /* just in time */
    CHECK_EQ_INT(watchdog_expired(&w, T0 + P + N * P), 0);
    CHECK_EQ_INT(watchdog_missed(&w, T0 + P + N * P), 0);
}

/* A controller stuck re-sending one tick value does not keep the monitor quiet. */
static void test_repeated_tick_is_not_fresh(void) {
    watchdog_t w = armed_at(77, T0);

    for (uint64_t k = 1; k <= N + 2; k++) {
        watchdog_heartbeat(&w, 77, T0 + k * P - 1);                /* every period, same value */
    }
    CHECK_EQ_INT((long long)w.last_ns, (long long)T0);             /* last_ns never moved */
    CHECK_EQ_INT(watchdog_expired(&w, T0 + N * P), 1);
    watchdog_heartbeat(&w, 78, T0 + N * P);                        /* a new value is fresh */
    CHECK_EQ_INT(watchdog_expired(&w, T0 + N * P), 0);
}

/* Counter wrap: any different value is fresh, so a wrap or a restarted controller is no stall. */
static void test_tick_wrap_and_restart(void) {
    watchdog_t w = armed_at(UINT32_MAX - 1, T0);
    uint64_t t = T0;

    watchdog_heartbeat(&w, UINT32_MAX, t += P);
    CHECK_EQ_INT((long long)w.last_ns, (long long)t);
    watchdog_heartbeat(&w, 0, t += P);                              /* 0xFFFFFFFF -> 0 */
    CHECK_EQ_INT((long long)w.last_ns, (long long)t);
    CHECK_EQ_INT(w.last_tick, 0);
    watchdog_heartbeat(&w, 1, t += P);
    CHECK_EQ_INT((long long)w.last_ns, (long long)t);
    watchdog_heartbeat(&w, 1000, t += P);
    watchdog_heartbeat(&w, 3, t += P);                              /* restart: goes back */
    CHECK_EQ_INT((long long)w.last_ns, (long long)t);
    CHECK_EQ_INT(watchdog_expired(&w, t + N * P - 1), 0);
    CHECK_EQ_INT(watchdog_expired(&w, t + N * P), 1);
    /* the very first heartbeat counts even when its tick is 0, the zeroed struct's value */
    watchdog_t z = armed_at(0, T0);
    CHECK_EQ_INT(z.armed, 1);
    CHECK_EQ_INT((long long)z.last_ns, (long long)T0);
}

/* The period count is a uint32 that saturates; time near the top of uint64 is safe. */
static void test_saturation_and_extremes(void) {
    watchdog_t w = armed_at(1, 1);
    const uint64_t edge = (uint64_t)UINT32_MAX * P;                 /* exactly UINT32_MAX periods */

    CHECK_EQ_INT((long long)watchdog_missed(&w, 1 + edge), (long long)UINT32_MAX);
    CHECK_EQ_INT((long long)watchdog_missed(&w, 1 + edge + P), (long long)UINT32_MAX);   /* 2^32 */
    CHECK_EQ_INT((long long)watchdog_missed(&w, 1 + edge - 1), (long long)UINT32_MAX - 1);
    CHECK_EQ_INT((long long)watchdog_missed(&w, UINT64_MAX), (long long)UINT32_MAX);
    CHECK_EQ_INT(watchdog_expired(&w, UINT64_MAX), 1);
    watchdog_t v = armed_at(1, UINT64_MAX - 5);
    CHECK_EQ_INT(watchdog_missed(&v, UINT64_MAX), 0);
    CHECK_EQ_INT(watchdog_expired(&v, UINT64_MAX), 0);
}

/* A clock reading not after the last heartbeat (the heartbeat landed after the reading) is no
 * lateness. */
static void test_time_not_after_last(void) {
    watchdog_t w = armed_at(1, T0);

    CHECK_EQ_INT(watchdog_missed(&w, T0), 0);
    CHECK_EQ_INT(watchdog_missed(&w, T0 - 1), 0);
    CHECK_EQ_INT(watchdog_missed(&w, 0), 0);
    CHECK_EQ_INT(watchdog_expired(&w, 0), 0);
}

/* A zeroed period can only come from a corrupt struct; it must read as stopped, not divide. */
static void test_corrupt_period_fails_safe(void) {
    watchdog_t w = armed_at(1, T0);

    w.period_ns = 0;
    CHECK_EQ_INT((long long)watchdog_missed(&w, T0 + 1), (long long)UINT32_MAX);
    CHECK_EQ_INT(watchdog_expired(&w, T0 + 1), 1);
    CHECK_EQ_INT(watchdog_expired(&w, T0), 0);                      /* not after: no lateness */
}

/* 50000 random steps against floor((now - last) / P), saturated. */
static void test_against_a_model(void) {
    watchdog_t w;
    uint64_t s = 99, t = 1000, last = 0;
    int armed = 0;
    uint32_t last_tick = 0;

    watchdog_init(&w);
    for (int i = 0; i < 50000; i++) {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        unsigned r = (unsigned)(s >> 33);
        t += (r % 7 == 0) ? (uint64_t)(r % 5) * P + (r % 3) : (r % 4) * (P / 3);
        if ((r >> 4) % 3 == 0) {
            uint32_t tick = (r >> 8) % 4 == 0 ? last_tick : last_tick + 1 + (r >> 12) % 3;
            watchdog_heartbeat(&w, tick, t);
            if (!armed || tick != last_tick) {
                armed = 1;
                last = t;
                last_tick = tick;
            }
        }
        uint64_t n = (armed && t > last) ? (t - last) / P : 0;
        CHECK_EQ_INT((long long)watchdog_missed(&w, t), (long long)n);
        CHECK_EQ_INT(watchdog_expired(&w, t), n >= N);
    }
}

int main(void) {
    test_init_and_unarmed();
    test_boundary_is_exact();
    test_fresh_heartbeat_moves_the_boundary();
    test_repeated_tick_is_not_fresh();
    test_tick_wrap_and_restart();
    test_saturation_and_extremes();
    test_time_not_after_last();
    test_corrupt_period_fails_safe();
    test_against_a_model();
    return UT_DONE();
}
