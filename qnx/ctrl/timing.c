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
