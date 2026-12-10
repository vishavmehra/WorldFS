// SOURCES: qnx/ctrl/timing.c
/* tests/unit/test_ctrl_timing_hist.c -- the run-wide lateness histogram of wfs-ctrl (R2 timing
 * evidence). docs/testing.md 9 asks for percentiles over 600,000 loop ticks; the ring keeps only
 * 65,536, so timing_record() also counts every tick in one bucket per whole microsecond.
 *
 * Guards: the percentiles from the histogram are the nearest-rank percentiles of a sorted list
 * of the same ticks, exactly, for 600,000 ticks of two different shapes; a percentile that falls
 * in the overflow bucket is reported as the limit and flagged; bucket edges; one bucket per tick
 * (the cost does not depend on the data); the ring and the overrun count are untouched.
 */
#include <stdlib.h>
#include <string.h>

#include "../../qnx/ctrl/timing.h"
#include "ut.h"

#define N_RUN 600000u

static wfs_timing_t t;                    /* 540 KB: static, not on the stack */
static uint64_t late[N_RUN];

static uint64_t rng_state = 0x2545F4914F6CDD1DULL;
static uint64_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* The sample of 1-based rank ceil(n * num / den) in a sorted list, in whole microseconds. */
static uint64_t ref_us(const uint64_t *sorted, uint64_t n, uint64_t num, uint64_t den) {
    uint64_t rank = (n * num + den - 1) / den;
    if (rank < 1) rank = 1;
    return sorted[rank - 1] / 1000u;
}

static uint64_t sum_buckets(void) {
    uint64_t n = 0;
    for (uint32_t b = 0; b < WFS_TIMING_HIST_BUCKETS; b++) n += t.hist.count[b];
    return n;
}

static void test_empty_and_single(void) {
    wfs_timing_hist_stats_t st;
    timing_init(&t, WFS_CTRL_PERIOD_US);
    CHECK_EQ_INT(t.version, WFS_TIMING_VERSION);
    timing_hist_summarise(&t, &st);
    CHECK_EQ_INT(st.samples, 0);
    CHECK_EQ_INT(st.p50_us, 0);
    CHECK_EQ_INT(st.p999_us, 0);
    CHECK_EQ_INT(st.capped, 0);

    timing_record(&t, 1500, 700);                       /* 1.5 us late: whole microsecond 1 */
    timing_hist_summarise(&t, &st);
    CHECK_EQ_INT(st.samples, 1);
    CHECK_EQ_INT(st.p50_us, 1);
    CHECK_EQ_INT(st.p99_us, 1);
    CHECK_EQ_INT(st.p999_us, 1);
    CHECK_EQ_INT(st.max_us, 1);
    CHECK_EQ_INT(st.over, 0);
}

static void test_bucket_edges(void) {
    const uint64_t limit_ns = (uint64_t)WFS_CTRL_HIST_MAX_US * 1000u;
    timing_init(&t, WFS_CTRL_PERIOD_US);
    timing_record(&t, 0, 0);
    timing_record(&t, 999, 0);                          /* still microsecond 0 */
    timing_record(&t, 1000, 0);                         /* microsecond 1 */
    timing_record(&t, limit_ns - 1, 0);                 /* the last bucket below the limit */
    timing_record(&t, limit_ns, 0);                     /* overflow starts here */
    timing_record(&t, limit_ns + 999999u, 0);
    CHECK_EQ_INT(t.hist.count[0], 2);
    CHECK_EQ_INT(t.hist.count[1], 1);
    CHECK_EQ_INT(t.hist.count[WFS_CTRL_HIST_MAX_US - 1], 1);
    CHECK_EQ_INT(t.hist.count[WFS_CTRL_HIST_MAX_US], 2);
    CHECK_EQ_INT(sum_buckets(), 6);
    CHECK_EQ_INT(t.hist.late_max_ns, limit_ns + 999999u);   /* exact, not capped */
}

static void test_one_bucket_per_tick(void) {
    timing_init(&t, WFS_CTRL_PERIOD_US);
    for (uint32_t i = 0; i < 10000; i++) {
        uint64_t before = sum_buckets();
        timing_record(&t, rng() % (5u * 1000u * 1000u), rng() % 100000u);
        CHECK_EQ_INT(sum_buckets(), before + 1);
    }
    CHECK_EQ_INT(t.head, 10000);                        /* the ring still records every tick */
}

/* Ten known ticks: hand-worked ranks. n = 10: rank 5 (p50), ceil(9.9) = 10 (p99), 10 (p99.9). */
static void test_hand_ranks(void) {
    wfs_timing_hist_stats_t st;
    timing_init(&t, WFS_CTRL_PERIOD_US);
    for (uint64_t us = 1; us <= 10; us++) timing_record(&t, us * 1000u + 7u, 0);
    timing_hist_summarise(&t, &st);
    CHECK_EQ_INT(st.p50_us, 5);
    CHECK_EQ_INT(st.p99_us, 10);
    CHECK_EQ_INT(st.p999_us, 10);

    /* n = 1000 ticks of 0 .. 999 us: ranks 500, 990, 999 are the values 499, 989, 998. */
    timing_init(&t, WFS_CTRL_PERIOD_US);
    for (uint64_t us = 0; us < 1000; us++) timing_record(&t, us * 1000u, 0);
    timing_hist_summarise(&t, &st);
    CHECK_EQ_INT(st.p50_us, 499);
    CHECK_EQ_INT(st.p99_us, 989);
    CHECK_EQ_INT(st.p999_us, 998);
    CHECK_EQ_INT(st.max_us, 999);
}

/* 600,000 ticks against a sorted list. `tail_per_mille` of the ticks are drawn from the tail
 * (up to `tail_max_us`), the rest from 5 to 60 us. */
static void run_against_sorted(uint32_t tail_per_mille, uint32_t tail_max_us, uint32_t want_cap) {
    wfs_timing_hist_stats_t st;
    timing_init(&t, WFS_CTRL_PERIOD_US);
    uint64_t over = 0, overruns = 0;
    for (uint32_t i = 0; i < N_RUN; i++) {
        uint64_t ns = 5000u + rng() % 55000u;
        if (rng() % 1000u < tail_per_mille) ns = rng() % ((uint64_t)tail_max_us * 1000u);
        late[i] = ns;
        timing_record(&t, ns, 800);
        if (ns >= (uint64_t)WFS_CTRL_HIST_MAX_US * 1000u) over++;
        if (ns > (uint64_t)WFS_CTRL_OVERRUN_US * 1000u) overruns++;
    }
    timing_hist_summarise(&t, &st);
    CHECK_EQ_INT(st.samples, N_RUN);
    CHECK_EQ_INT(st.over, over);
    CHECK_EQ_INT(t.head, N_RUN);
    CHECK_EQ_INT(t.overruns, overruns);                 /* the ring's own counter is unchanged */

    qsort(late, N_RUN, sizeof late[0], cmp_u64);
    CHECK_EQ_INT(st.max_us, late[N_RUN - 1] / 1000u);
    CHECK_EQ_INT(t.hist.late_max_ns, late[N_RUN - 1]);

    const uint32_t lim = WFS_CTRL_HIST_MAX_US;
    const uint64_t r50 = ref_us(late, N_RUN, 1, 2);
    const uint64_t r99 = ref_us(late, N_RUN, 99, 100);
    const uint64_t r999 = ref_us(late, N_RUN, 999, 1000);
    uint32_t capped = (r50 >= lim ? WFS_TIMING_CAPPED_P50 : 0u) |
                      (r99 >= lim ? WFS_TIMING_CAPPED_P99 : 0u) |
                      (r999 >= lim ? WFS_TIMING_CAPPED_P999 : 0u);
    CHECK_EQ_INT(st.capped, capped);
    CHECK_EQ_INT(st.capped, want_cap);                  /* the shape is what the case intends */
    CHECK_EQ_INT(st.p50_us, r50 >= lim ? lim : r50);
    CHECK_EQ_INT(st.p99_us, r99 >= lim ? lim : r99);
    CHECK_EQ_INT(st.p999_us, r999 >= lim ? lim : r999);
}

int main(void) {
    test_empty_and_single();
    test_bucket_edges();
    test_one_bucket_per_tick();
    test_hand_ranks();
    /* Idle-like: 0.2 % of ticks reach 1.5 ms (some are overruns); no percentile is capped. */
    run_against_sorted(2, 1500, 0);
    /* Heavy tail: 2 % of ticks reach 6 ms, so p99 and p99.9 lie in the overflow bucket. */
    run_against_sorted(20, 6000, WFS_TIMING_CAPPED_P99 | WFS_TIMING_CAPPED_P999);
    /* No tail at all: every tick is 5 to 60 us. */
    run_against_sorted(0, 1500, 0);
    return UT_DONE();
}
