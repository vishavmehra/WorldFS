/* qnx/ctrl/timing.h -- lateness ring of the control loop, kept in shared memory (pure).
 *
 * wfs-ctrl writes one entry per tick, with no lock and no I/O; wfs-tree maps the block read-only
 * and renders /world/.wfs/timing from it (architecture 5.1: "shared read-only block").
 * The block's name is WFS_TIMING_SHM_NAME in shm.h; its layout is here.
 * Definition of lateness: performance.md 2.4.
 *
 * Two records of the same ticks:
 *   - the ring keeps the last WFS_CTRL_TIMING_RING ticks (65.5 s at 1 kHz), sample by sample;
 *   - the histogram keeps EVERY tick since the loop started as a count per whole microsecond of
 *     lateness, so p50, p99 and p99.9 are exact over a run of any length (docs/testing.md 9 asks
 *     for 600,000 samples; the ring alone cannot give percentiles over that).
 * The loop thread is the only writer of both. Readers (wfs-tree, tests) read with relaxed loads
 * and never write; they do not reset anything.
 */
#ifndef WFS_CTRL_TIMING_H
#define WFS_CTRL_TIMING_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "shm.h"   /* WFS_TIMING_SHM_NAME */

#define WFS_TIMING_VERSION   2           /* 2: the run-wide lateness histogram was appended */

/* Lateness above this many whole microseconds goes into the one overflow bucket.
 * PLACEHOLDER: 2 x the overrun limit (WFS_CTRL_OVERRUN_US, 1 ms). 16 KB of counters.
 * CONFIG-REQUEST: move to config.h next to WFS_CTRL_TIMING_RING. */
#ifndef WFS_CTRL_HIST_MAX_US
#define WFS_CTRL_HIST_MAX_US   2000
#endif
/* Buckets 0 .. WFS_CTRL_HIST_MAX_US - 1 hold lateness of exactly that many whole microseconds
 * (late_ns / 1000, rounded down); the last bucket holds every tick at or above the limit. */
#define WFS_TIMING_HIST_BUCKETS   (WFS_CTRL_HIST_MAX_US + 1)

typedef struct {
    _Atomic uint64_t late_max_ns;        /* exact largest lateness seen, also above the limit */
    _Atomic uint64_t count[WFS_TIMING_HIST_BUCKETS];
} wfs_timing_hist_t;

typedef struct {
    uint32_t version;
    uint32_t period_us;
    _Atomic uint64_t head;               /* ticks recorded in all; entry i is head % ring */
    _Atomic uint32_t overruns;           /* ticks whose lateness exceeded WFS_CTRL_OVERRUN_US */
    uint32_t _pad0;
    uint32_t late_ns[WFS_CTRL_TIMING_RING];
    uint32_t work_ns[WFS_CTRL_TIMING_RING];
    wfs_timing_hist_t hist;              /* version 2; every tick since start */
} wfs_timing_t;

/* Same bytes on x86_64 and aarch64le (checklist C3/C4): fixed-width fields, offsets pinned. */
_Static_assert(offsetof(wfs_timing_t, head) == 8, "wfs_timing_t head offset");
_Static_assert(offsetof(wfs_timing_t, late_ns) == 24, "wfs_timing_t late_ns offset");
_Static_assert(offsetof(wfs_timing_t, hist) == 24 + 8u * WFS_CTRL_TIMING_RING,
               "wfs_timing_t hist offset");
_Static_assert(sizeof(wfs_timing_hist_t) == 8u + 8u * WFS_TIMING_HIST_BUCKETS,
               "wfs_timing_hist_t size");
_Static_assert(sizeof(wfs_timing_t) == 24 + 8u * WFS_CTRL_TIMING_RING + sizeof(wfs_timing_hist_t),
               "wfs_timing_t size");

typedef struct {
    uint64_t samples;                    /* all ticks since start */
    uint32_t window;                     /* entries the percentiles are taken over */
    uint32_t late_med_us, late_p99_us, late_p999_us, late_max_us;
    uint32_t work_med_us, work_max_us;
    uint32_t overruns;
} wfs_timing_stats_t;

void timing_init(wfs_timing_t *t, uint32_t period_us);

/* O(1), no allocation. Values above 4.29 s saturate. */
void timing_record(wfs_timing_t *t, uint64_t late_ns, uint64_t work_ns);

/* Percentiles over the last min(head, ring) ticks. scratch holds WFS_CTRL_TIMING_RING words;
 * the caller provides it. Not for the loop: it sorts (in place, no allocation). */
void timing_summarise(const wfs_timing_t *t, uint32_t *scratch, wfs_timing_stats_t *out);

/* Run-wide percentiles from the histogram. Nearest rank: the p-th percentile of n samples is the
 * sample of rank ceil(n * p) in sorted order (rank 1 is the smallest), in whole microseconds
 * rounded down. A percentile whose rank lies in the overflow bucket is only known to be at least
 * WFS_CTRL_HIST_MAX_US: its value is that limit and its bit in capped is set. */
#define WFS_TIMING_CAPPED_P50    1u
#define WFS_TIMING_CAPPED_P99    2u
#define WFS_TIMING_CAPPED_P999   4u

typedef struct {
    uint64_t samples;                    /* ticks counted (the sum of all buckets) */
    uint64_t over;                       /* ticks at or above WFS_CTRL_HIST_MAX_US */
    uint32_t p50_us, p99_us, p999_us;
    uint32_t max_us;                     /* exact largest lateness, whole microseconds, down */
    uint32_t capped;                     /* WFS_TIMING_CAPPED_* bits */
} wfs_timing_hist_stats_t;

/* Not for the loop: it walks all buckets once. Run while the loop runs, the call may miss the
 * few ticks that arrive during it; `samples` and the ranks come from the same pass. */
void timing_hist_summarise(const wfs_timing_t *t, wfs_timing_hist_stats_t *out);

#endif /* WFS_CTRL_TIMING_H */
