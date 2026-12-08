// SOURCES: qnx/ctrl/timing.c
/* tests/unit/test_ctrl_timing.c -- lateness ring of wfs-ctrl (performance.md 2.4): the
 * statistics are pure and are checked against a plain reference sort. */
#include <string.h>

#include "../../qnx/ctrl/timing.h"
#include "ut.h"

static wfs_timing_t ring;
static uint32_t scratch[WFS_CTRL_TIMING_RING];

static void test_empty(void) {
    wfs_timing_stats_t st;
    timing_init(&ring, WFS_CTRL_PERIOD_US);
    timing_summarise(&ring, scratch, &st);
    CHECK_EQ_INT(st.samples, 0);
    CHECK_EQ_INT(st.window, 0);
    CHECK_EQ_INT(st.late_max_us, 0);
    CHECK_EQ_INT(ring.version, WFS_TIMING_VERSION);
    CHECK_EQ_INT(ring.period_us, WFS_CTRL_PERIOD_US);
}

static void test_percentiles(void) {
    wfs_timing_stats_t st;
    timing_init(&ring, WFS_CTRL_PERIOD_US);
    for (int i = 1; i <= 1000; i++) {                  /* lateness 1..1000 us, work 2x that */
        timing_record(&ring, (uint64_t)i * 1000u, (uint64_t)i * 2000u);
    }
    timing_summarise(&ring, scratch, &st);
    CHECK_EQ_INT(st.samples, 1000);
    CHECK_EQ_INT(st.window, 1000);
    CHECK_EQ_INT(st.late_med_us, 500);
    CHECK_EQ_INT(st.late_p99_us, 990);
    CHECK_EQ_INT(st.late_p999_us, 999);
    CHECK_EQ_INT(st.late_max_us, 1000);
    CHECK_EQ_INT(st.work_med_us, 1000);
    CHECK_EQ_INT(st.work_max_us, 2000);
}

static void test_overruns(void) {
    wfs_timing_stats_t st;
    timing_init(&ring, WFS_CTRL_PERIOD_US);
    timing_record(&ring, (uint64_t)WFS_CTRL_OVERRUN_US * 1000u, 1);        /* exactly one period */
    CHECK_EQ_INT(ring.overruns, 0);
    timing_record(&ring, (uint64_t)WFS_CTRL_OVERRUN_US * 1000u + 1, 1);    /* one ns over */
    timing_record(&ring, 9000000000ULL, 1);                                /* saturates */
    timing_summarise(&ring, scratch, &st);
    CHECK_EQ_INT(st.overruns, 2);
    CHECK_EQ_INT(ring.late_ns[2], UINT32_MAX);
}

static void test_wrap(void) {
    wfs_timing_stats_t st;
    timing_init(&ring, WFS_CTRL_PERIOD_US);
    for (uint32_t i = 0; i < WFS_CTRL_TIMING_RING; i++) timing_record(&ring, 5000, 1000);
    for (uint32_t i = 0; i < 10; i++) timing_record(&ring, 7000, 1000);    /* overwrite oldest 10 */
    timing_summarise(&ring, scratch, &st);
    CHECK_EQ_INT(st.samples, WFS_CTRL_TIMING_RING + 10);
    CHECK_EQ_INT(st.window, WFS_CTRL_TIMING_RING);
    CHECK_EQ_INT(st.late_max_us, 7);
    CHECK_EQ_INT(st.late_med_us, 5);
}

/* The in-place sort inside timing_summarise against a reference: random, ascending, descending,
 * all equal, and a ring that has wrapped. Both the median and the tail must agree. */
static uint64_t lcg = 20261208u;
static uint32_t rnd(void) {
    lcg = lcg * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(lcg >> 33);
}

static uint32_t ref_pick_us(uint32_t *v, uint32_t n, uint32_t num, uint32_t den) {
    for (uint32_t i = 1; i < n; i++) {                 /* insertion sort: nothing shared */
        uint32_t x = v[i], j = i;
        while (j > 0 && v[j - 1] > x) { v[j] = v[j - 1]; j--; }
        v[j] = x;
    }
    return v[((uint64_t)(n - 1) * num) / den] / 1000u;
}

static void check_against_reference(uint32_t n, int shape) {
    static uint32_t late[WFS_CTRL_TIMING_RING], work[WFS_CTRL_TIMING_RING];
    wfs_timing_stats_t st;
    timing_init(&ring, WFS_CTRL_PERIOD_US);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t a = shape == 0 ? rnd() % 4000000u : shape == 1 ? i * 1000u
                   : shape == 2 ? (n - i) * 1000u : 123456u;
        uint32_t b = shape == 3 ? 7000u : (rnd() % 900000u) + 1u;
        late[i] = a;
        work[i] = b;
        timing_record(&ring, a, b);
    }
    timing_summarise(&ring, scratch, &st);
    CHECK_EQ_INT(st.window, n);
    CHECK_EQ_INT(st.late_med_us, ref_pick_us(late, n, 1, 2));
    CHECK_EQ_INT(st.late_p99_us, ref_pick_us(late, n, 99, 100));
    CHECK_EQ_INT(st.late_p999_us, ref_pick_us(late, n, 999, 1000));
    CHECK_EQ_INT(st.late_max_us, late[n - 1] / 1000u);          /* late[] is sorted now */
    CHECK_EQ_INT(st.work_med_us, ref_pick_us(work, n, 1, 2));
    CHECK_EQ_INT(st.work_max_us, work[n - 1] / 1000u);
}

static void test_sort_against_reference(void) {
    for (int shape = 0; shape < 4; shape++) {
        check_against_reference(1, shape);
        check_against_reference(2, shape);
        check_against_reference(1000, shape);
        check_against_reference(3001, shape);
    }
}

/* One tick of recording does no more than a few stores: it can be called at the same position
 * of the ring again and again without growing anything. */
static void test_record_is_bounded(void) {
    timing_init(&ring, WFS_CTRL_PERIOD_US);
    for (uint64_t i = 0; i < 3ULL * WFS_CTRL_TIMING_RING; i++) timing_record(&ring, i, i);
    CHECK_EQ_INT(ring.head, 3ULL * WFS_CTRL_TIMING_RING);
    CHECK_EQ_INT(ring.late_ns[0], 2u * WFS_CTRL_TIMING_RING);   /* the third lap wrote it last */
    CHECK_EQ_INT(ring.late_ns[WFS_CTRL_TIMING_RING - 1], 3u * WFS_CTRL_TIMING_RING - 1u);
}

int main(void) {
    test_sort_against_reference();
    test_record_is_bounded();
    test_empty();
    test_percentiles();
    test_overruns();
    test_wrap();
    return UT_DONE();
}
