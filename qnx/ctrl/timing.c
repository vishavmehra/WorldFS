/* qnx/ctrl/timing.c -- lateness ring (pure). See timing.h. */
#include "timing.h"

#include <string.h>

void timing_init(wfs_timing_t *t, uint32_t period_us) {
    memset(t, 0, sizeof *t);
    t->version = WFS_TIMING_VERSION;
    t->period_us = period_us;
}

static uint32_t sat32(uint64_t v) {
    return v > UINT32_MAX ? UINT32_MAX : (uint32_t)v;
}

void timing_record(wfs_timing_t *t, uint64_t late_ns, uint64_t work_ns) {
    /* Histogram first, then the ring: one bucket (an array index) and one maximum, so the cost
     * does not depend on the data. The loop thread is the only writer, so a load and a store do
     * what a locked add would, without the lock prefix. */
    uint64_t us = late_ns / 1000u;
    uint32_t b = us < (uint64_t)WFS_CTRL_HIST_MAX_US ? (uint32_t)us : WFS_CTRL_HIST_MAX_US;
    _Atomic uint64_t *c = &t->hist.count[b];
    atomic_store_explicit(c, atomic_load_explicit(c, memory_order_relaxed) + 1u,
                          memory_order_relaxed);
    if (late_ns > atomic_load_explicit(&t->hist.late_max_ns, memory_order_relaxed)) {
        atomic_store_explicit(&t->hist.late_max_ns, late_ns, memory_order_relaxed);
    }

    uint64_t h = atomic_load_explicit(&t->head, memory_order_relaxed);
    uint32_t i = (uint32_t)(h % WFS_CTRL_TIMING_RING);
    t->late_ns[i] = sat32(late_ns);
    t->work_ns[i] = sat32(work_ns);
    if (late_ns > (uint64_t)WFS_CTRL_OVERRUN_US * 1000ULL) {
        atomic_fetch_add_explicit(&t->overruns, 1, memory_order_relaxed);
    }
    atomic_store_explicit(&t->head, h + 1, memory_order_release);
}

/* In-place heap sort of a[0..n-1]: no allocation, no recursion, O(n log n) whatever the data.
 * Not for the loop. Written out, not the C library's, so nothing here can reach the heap. */
static void sift_down(uint32_t *a, uint32_t root, uint32_t n) {
    for (;;) {
        uint32_t child = 2 * root + 1;
        if (child >= n) return;
        if (child + 1 < n && a[child + 1] > a[child]) child++;
        if (a[root] >= a[child]) return;
        uint32_t t = a[root];
        a[root] = a[child];
        a[child] = t;
        root = child;
    }
}

static void sort_u32(uint32_t *a, uint32_t n) {
    for (uint32_t i = n / 2; i > 0; i--) sift_down(a, i - 1, n);
    for (uint32_t end = n; end > 1; end--) {
        uint32_t t = a[0];
        a[0] = a[end - 1];
        a[end - 1] = t;
        sift_down(a, 0, end - 1);
    }
}

/* Value at fraction num/den of the sorted window, in whole microseconds. */
static uint32_t pick_us(const uint32_t *sorted, uint32_t n, uint32_t num, uint32_t den) {
    uint64_t idx = ((uint64_t)(n - 1) * num) / den;
    return sorted[idx] / 1000u;
}

void timing_summarise(const wfs_timing_t *t, uint32_t *scratch, wfs_timing_stats_t *out) {
    memset(out, 0, sizeof *out);
    uint64_t head = atomic_load_explicit(&t->head, memory_order_acquire);
    out->samples = head;
    out->overruns = atomic_load_explicit(&t->overruns, memory_order_relaxed);
    uint32_t n = head < WFS_CTRL_TIMING_RING ? (uint32_t)head : WFS_CTRL_TIMING_RING;
    out->window = n;
    if (n == 0) return;

    memcpy(scratch, t->late_ns, n * sizeof *scratch);
    sort_u32(scratch, n);
    out->late_med_us = pick_us(scratch, n, 1, 2);
    out->late_p99_us = pick_us(scratch, n, 99, 100);
    out->late_p999_us = pick_us(scratch, n, 999, 1000);
    out->late_max_us = scratch[n - 1] / 1000u;

    memcpy(scratch, t->work_ns, n * sizeof *scratch);
    sort_u32(scratch, n);
    out->work_med_us = pick_us(scratch, n, 1, 2);
    out->work_max_us = scratch[n - 1] / 1000u;
}

/* ceil(n * num / den), at least 1 and at most n: the 1-based rank of the num/den quantile. */
static uint64_t nearest_rank(uint64_t n, uint32_t num, uint32_t den) {
    uint64_t r = (n * num + den - 1u) / den;
    return r < 1u ? 1u : (r > n ? n : r);
}

void timing_hist_summarise(const wfs_timing_t *t, wfs_timing_hist_stats_t *out) {
    memset(out, 0, sizeof *out);
    uint64_t n = 0;
    for (uint32_t b = 0; b < WFS_TIMING_HIST_BUCKETS; b++) {
        n += atomic_load_explicit(&t->hist.count[b], memory_order_relaxed);
    }
    out->samples = n;
    out->over = atomic_load_explicit(&t->hist.count[WFS_CTRL_HIST_MAX_US], memory_order_relaxed);
    out->max_us = sat32(atomic_load_explicit(&t->hist.late_max_ns, memory_order_relaxed) / 1000u);
    if (n == 0) return;

    const uint64_t want[3] = { nearest_rank(n, 1, 2), nearest_rank(n, 99, 100),
                               nearest_rank(n, 999, 1000) };
    uint32_t *const val[3] = { &out->p50_us, &out->p99_us, &out->p999_us };
    const uint32_t cap[3] = { WFS_TIMING_CAPPED_P50, WFS_TIMING_CAPPED_P99,
                              WFS_TIMING_CAPPED_P999 };
    uint64_t seen = 0;
    uint32_t k = 0;                           /* the percentile being looked for */
    for (uint32_t b = 0; b < WFS_TIMING_HIST_BUCKETS && k < 3; b++) {
        seen += atomic_load_explicit(&t->hist.count[b], memory_order_relaxed);
        for (; k < 3 && seen >= want[k]; k++) {
            *val[k] = b;
            if (b == WFS_CTRL_HIST_MAX_US) out->capped |= cap[k];
        }
    }
}
