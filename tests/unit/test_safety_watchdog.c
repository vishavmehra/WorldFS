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

/* A controller stuck re-sending one tick value does not keep a live watchdog quiet. */
static void test_repeated_tick_is_not_fresh(void) {
    watchdog_t w = armed_at(77, T0);

    for (uint64_t k = 1; k <= N; k++) {
        watchdog_heartbeat(&w, 77, T0 + k * P - 1);                /* every period, same value */
    }
    CHECK_EQ_INT((long long)w.last_ns, (long long)T0);             /* last_ns never moved */
    CHECK_EQ_INT(watchdog_expired(&w, T0 + N * P), 1);
    watchdog_heartbeat(&w, 78, T0 + N * P);                        /* a new value is fresh */
    CHECK_EQ_INT(watchdog_expired(&w, T0 + N * P), 0);
    CHECK_EQ_INT((long long)w.last_ns, (long long)(T0 + N * P));
}

/* Counter wrap: the tick must move FORWARD, and a wrap counts as forward. */
static void test_tick_wrap_is_forward(void) {
    watchdog_t w = armed_at(UINT32_MAX - 1, T0);
    uint64_t t = T0;

    watchdog_heartbeat(&w, UINT32_MAX, t += P);
    CHECK_EQ_INT((long long)w.last_ns, (long long)t);
    watchdog_heartbeat(&w, 0, t += P);                              /* 0xFFFFFFFF -> 0 */
    CHECK_EQ_INT((long long)w.last_ns, (long long)t);
    CHECK_EQ_INT(w.last_tick, 0);
    watchdog_heartbeat(&w, 1, t += P);
    CHECK_EQ_INT((long long)w.last_ns, (long long)t);
    CHECK_EQ_INT(w.last_tick, 1);
    CHECK_EQ_INT(watchdog_expired(&w, t + N * P - 1), 0);
    CHECK_EQ_INT(watchdog_expired(&w, t + N * P), 1);
    /* a wrap that skips values is still forward */
    watchdog_t v = armed_at(UINT32_MAX, T0);
    watchdog_heartbeat(&v, 2, T0 + P);
    CHECK_EQ_INT((long long)v.last_ns, (long long)(T0 + P));
    CHECK_EQ_INT(v.last_tick, 2);
    watchdog_t u = armed_at(UINT32_MAX - 5, T0);
    watchdog_heartbeat(&u, 5, T0 + P);                              /* a step of 11 */
    CHECK_EQ_INT(u.last_tick, 5);
    /* the very first heartbeat counts whatever its tick is, 0 (the zeroed struct) included */
    watchdog_t z = armed_at(0, T0);
    CHECK_EQ_INT(z.armed, 1);
    CHECK_EQ_INT((long long)z.last_ns, (long long)T0);
    watchdog_t h = armed_at(0x80000000u, T0);
    CHECK_EQ_INT(h.armed, 1);
    CHECK_EQ_INT(h.last_tick, 0x80000000u);
}

/* A backwards jump, an old value replayed, and a stutter do not feed the watchdog while it is
 * live (d); all of these are at T0 + P, with N periods needed to expire. */
static void test_backwards_is_ignored(void) {
    watchdog_t w = armed_at(1000, T0);

    watchdog_heartbeat(&w, 3, T0 + P);                              /* a restart: back to 3 */
    watchdog_heartbeat(&w, 999, T0 + P);                            /* one step back */
    watchdog_heartbeat(&w, 1000, T0 + P);                           /* a repeat */
    watchdog_heartbeat(&w, 0, T0 + P);
    watchdog_heartbeat(&w, 1000u + 0x80000000u, T0 + P);            /* 2^31 away: not forward */
    CHECK_EQ_INT((long long)w.last_ns, (long long)T0);
    CHECK_EQ_INT(w.last_tick, 1000);
    CHECK_EQ_INT(watchdog_expired(&w, T0 + N * P), 1);
    watchdog_heartbeat(&w, 1001, T0 + N * P);                       /* forward again: fresh */
    CHECK_EQ_INT(watchdog_expired(&w, T0 + N * P), 0);
    CHECK_EQ_INT(w.last_tick, 1001);
    /* the edge of the forward half: 2^31 - 1 is forward, 2^31 is not */
    watchdog_t e = armed_at(10, T0);
    watchdog_heartbeat(&e, 10 + 0x80000000u, T0 + 1);
    CHECK_EQ_INT((long long)e.last_ns, (long long)T0);
    watchdog_heartbeat(&e, 10 + 0x7FFFFFFFu, T0 + 2);
    CHECK_EQ_INT((long long)e.last_ns, (long long)(T0 + 2));
}

/* A stuck controller alternating A,B,A,B, whichever of the two is first, feeds the watchdog at
 * most once (A -> B is one forward step), then lets it expire. The beat that lands on the
 * expired watchdog starts a new run (a lapse), and the watchdog is expired at that instant.
 * With beats every P or every P/2 that instant is a beat instant itself, so a poll just before
 * or just after it sees a live watchdog: the lapse has to be recorded by the caller (core.c).
 * Lapses come at least N periods and at most N + 1 periods apart: in every window of N + 1
 * periods the watchdog is expired at some instant. */
static void test_alternating_ticks_expire(void) {
    for (int a_low = 0; a_low < 2; a_low++) {
        for (int half = 0; half < 2; half++) {
            uint64_t step = half ? P / 2 : P;
            uint32_t lo = 4000, hi = 4001;
            watchdog_t w = armed_at(a_low ? lo : hi, T0);
            uint64_t last_lapse = 0;
            int lapses = 0;

            for (uint64_t k = 1; k <= 40 * N; k++) {
                uint64_t t = T0 + k * step;
                uint32_t tick = ((k + (uint64_t)a_low) & 1) ? hi : lo;
                uint64_t before = w.last_ns;
                int lapse = watchdog_expired(&w, t);

                CHECK_EQ_INT(watchdog_expired(&w, t - 1), 0);       /* a poll just before: live */
                watchdog_heartbeat(&w, tick, t);
                CHECK_EQ_INT(watchdog_expired(&w, t + 1), 0);       /* and just after: live */
                if (lapse) {
                    CHECK_EQ_INT((long long)(t - before), (long long)(N * P));
                    CHECK_EQ_INT((long long)w.last_ns, (long long)t);
                    if (lapses > 0) {
                        CHECK(t - last_lapse >= N * P);
                        CHECK(t - last_lapse <= (N + 1) * P);
                    }
                    last_lapse = t;
                    lapses++;
                }
            }
            CHECK(lapses >= 10);
        }
    }
}

/* A restart after expiry (a): wfs-ctrl ran for an hour at 1 kHz, died, and comes back counting
 * from 0. Its first beat on the expired watchdog starts a new run; every tick after it is fresh. */
static void test_restart_after_expiry(void) {
    watchdog_t w = armed_at(3600000u, T0);
    uint64_t t = T0 + N * P;

    CHECK_EQ_INT(watchdog_expired(&w, t), 1);
    CHECK_EQ_INT(watchdog_expired(&w, t - 1), 0);
    for (uint32_t tick = 0; tick < 50; tick++, t += P) {
        watchdog_heartbeat(&w, tick, t);
        CHECK_EQ_INT((long long)w.last_ns, (long long)t);           /* each one fresh */
        CHECK_EQ_INT(w.last_tick, tick);
        CHECK_EQ_INT(watchdog_expired(&w, t), 0);
        CHECK_EQ_INT(watchdog_expired(&w, t + N * P - 1), 0);
    }
    /* a much later restart, from a counter that had wrapped, is the same */
    watchdog_t v = armed_at(UINT32_MAX - 3, T0);
    watchdog_heartbeat(&v, 5, T0 + 1000 * N * P);
    CHECK_EQ_INT((long long)v.last_ns, (long long)(T0 + 1000 * N * P));
    CHECK_EQ_INT(v.last_tick, 5);
}

/* A restart before expiry (b): the new low ticks are ignored while the watchdog is live, and
 * the first one on the expired watchdog starts the new run. It heals within one expiry window. */
static void test_restart_before_expiry(void) {
    watchdog_t w = armed_at(3600000u, T0);
    uint64_t t;
    uint32_t tick = 0;

    for (t = T0 + P / 2; t < T0 + N * P; t += P / 2, tick++) {
        watchdog_heartbeat(&w, tick, t);                            /* 0, 1, 2, ...: ignored */
        CHECK_EQ_INT((long long)w.last_ns, (long long)T0);
        CHECK_EQ_INT(w.last_tick, 3600000u);
    }
    CHECK_EQ_INT((long long)t, (long long)(T0 + N * P));
    CHECK_EQ_INT(watchdog_expired(&w, t), 1);
    watchdog_heartbeat(&w, tick, t);                                /* expired: a new run */
    CHECK_EQ_INT((long long)w.last_ns, (long long)t);
    CHECK_EQ_INT(w.last_tick, tick);
    CHECK_EQ_INT(watchdog_expired(&w, t), 0);
    tick++;
    t += P / 2;
    watchdog_heartbeat(&w, tick, t);                                /* and the run goes on */
    CHECK_EQ_INT((long long)w.last_ns, (long long)t);
    CHECK_EQ_INT(w.last_tick, tick);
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

/* 50000 random steps against floor((now - last) / P), saturated, with the forward-only rule
 * (and the new run after expiry) written out in 64-bit arithmetic, no signed cast, as the
 * reference. */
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
            uint32_t tick;
            switch ((r >> 8) % 5) {
            case 0:  tick = last_tick; break;                           /* repeat */
            case 1:  tick = last_tick - 1 - (r >> 12) % 3; break;       /* back, may wrap */
            case 2:  tick = last_tick + 0x80000000u; break;             /* half a turn away */
            default: tick = last_tick + 1 + (r >> 12) % 3; break;       /* forward, may wrap */
            }
            int was_expired = armed && t > last && (t - last) / P >= N;
            watchdog_heartbeat(&w, tick, t);
            uint64_t ahead = (uint64_t)(uint32_t)(tick - last_tick);    /* 0 .. 2^32 - 1 */
            if (!armed || was_expired || (ahead >= 1 && ahead <= 0x7FFFFFFFu)) {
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
    test_tick_wrap_is_forward();
    test_backwards_is_ignored();
    test_alternating_ticks_expire();
    test_restart_after_expiry();
    test_restart_before_expiry();
    test_saturation_and_extremes();
    test_time_not_after_last();
    test_corrupt_period_fails_safe();
    test_against_a_model();
    return UT_DONE();
}
