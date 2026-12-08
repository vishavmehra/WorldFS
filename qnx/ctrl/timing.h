/* qnx/ctrl/timing.h -- lateness ring of the control loop, kept in shared memory (pure).
 *
 * wfs-ctrl writes one entry per tick, with no lock and no I/O; wfs-tree maps the block read-only
 * and renders /world/.wfs/timing from it (architecture 5.1: "shared read-only block").
 * The block name and layout are not in shm.h yet: Opus decides whether they move there.
 * Definition of lateness: performance.md 2.4.
 */
#ifndef WFS_CTRL_TIMING_H
#define WFS_CTRL_TIMING_H

#include <stdatomic.h>
#include <stdint.h>

#include "config.h"

#define WFS_TIMING_VERSION   1
// VERIFY IN QNX 8.0: shm_open() name rules, as for WFS_SCENE_SHM_NAME
/* Belongs in shm.h with the other shared-memory names (Opus 2026-12-09); L4 moves it the next
 * time it edits shm.h. It stays here until then. */
#define WFS_TIMING_SHM_NAME  "/wfs_timing"   /* CONFIG-REQUEST: move to shm.h */

typedef struct {
    uint32_t version;
    uint32_t period_us;
    _Atomic uint64_t head;               /* ticks recorded in all; entry i is head % ring */
    _Atomic uint32_t overruns;           /* ticks whose lateness exceeded WFS_CTRL_OVERRUN_US */
    uint32_t _pad0;
    uint32_t late_ns[WFS_CTRL_TIMING_RING];
    uint32_t work_ns[WFS_CTRL_TIMING_RING];
} wfs_timing_t;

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

#endif /* WFS_CTRL_TIMING_H */
