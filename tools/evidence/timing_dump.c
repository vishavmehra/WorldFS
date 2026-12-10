/* tools/evidence/timing_dump.c -- print the control loop's lateness record, raw, as text.
 *
 * Runs ON the QNX target (or any machine that has the block). It maps the shared-memory block
 * that wfs-ctrl writes (qnx/ctrl/timing.h, name WFS_TIMING_SHM_NAME) read-only and prints
 *
 *   header      version, period, ticks recorded, overruns, the guest's monotonic clock now
 *   H lines     the run-wide histogram: "H <lateness whole us> <ticks>", non-zero buckets only
 *   S lines     what qnx/ctrl/timing.c itself computes from it (so the host report can check
 *               that against its own arithmetic): the ring window and the run-wide percentiles
 *   R lines     with --ring: the ring, oldest first, "R <late_ns> <work_ns>" per tick
 *
 * It never writes to the block and never resets anything. Reading it costs the guest a map and
 * a copy of about 0.5 MB, which is why a snapshot is taken at the end of a phase, not during it.
 *
 *   wfs_timing_dump [--ring] [--name /wfs_timing]
 *
 * Exit status 0 when it printed a snapshot, 1 when the block is missing or has another size
 * (another layout version: the reader refuses it rather than guess).
 *
 * Built by tools/evidence/build_image.sh with qcc, against qnx/ctrl/timing.c (pure). */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "timing.h"

#ifdef __QNXNTO__
#include <sys/neutrino.h>
#include <sys/syspage.h>
#endif

static uint32_t scratch[WFS_CTRL_TIMING_RING];

static uint64_t mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

/* The same clock the loop measures lateness with: the cycle counter (ClockCycles) in nanoseconds.
 * CLOCK_MONOTONIC is driven by the system tick, so when the tick runs slow it falls behind this
 * one; printing both lets the host see which of the two clocks the loop's period follows. */
static uint64_t cycles_ns(void) {
#ifdef __QNXNTO__
    double cps = (double)SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    return (uint64_t)((double)ClockCycles() / cps * 1e9);
#else
    return 0;
#endif
}

static const wfs_timing_t *map_block(const char *name) {
    int fd = shm_open(name, O_RDONLY, 0);
    if (fd == -1) {
        fprintf(stderr, "wfs_timing_dump: cannot open %s: is wfs-ctrl running?\n", name);
        return NULL;
    }
    struct stat st;
    long long size = -1;
    if (fstat(fd, &st) == 0) size = (long long)st.st_size;
    if (size != (long long)sizeof(wfs_timing_t)) {
        fprintf(stderr, "wfs_timing_dump: %s is %lld bytes, this build reads %zu (another layout)\n",
                name, size, sizeof(wfs_timing_t));
        close(fd);
        return NULL;
    }
    void *p = mmap(NULL, sizeof(wfs_timing_t), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) {
        fprintf(stderr, "wfs_timing_dump: mmap of %s failed\n", name);
        return NULL;
    }
    return p;
}

int main(int argc, char **argv) {
    const char *name = WFS_TIMING_SHM_NAME;
    int ring = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--ring") == 0) {
            ring = 1;
        } else if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) {
            name = argv[++i];
        } else {
            fprintf(stderr, "usage: wfs_timing_dump [--ring] [--name /shm-name]\n");
            return 2;
        }
    }
    const wfs_timing_t *t = map_block(name);
    if (t == NULL) return 1;

    uint64_t head = atomic_load_explicit(&t->head, memory_order_acquire);
    printf("# wfs_timing_dump 1\n");
    printf("mono_ns %llu\n", (unsigned long long)mono_ns());
    printf("cycles_ns %llu\n", (unsigned long long)cycles_ns());
    printf("version %u\n", (unsigned)t->version);
    printf("period_us %u\n", (unsigned)t->period_us);
    printf("head %llu\n", (unsigned long long)head);
    printf("overruns %u\n", (unsigned)atomic_load_explicit(&t->overruns, memory_order_relaxed));
    printf("ring %u\n", (unsigned)WFS_CTRL_TIMING_RING);
    printf("hist_max_us %u\n", (unsigned)WFS_CTRL_HIST_MAX_US);
    printf("overrun_limit_us %u\n", (unsigned)WFS_CTRL_OVERRUN_US);
    printf("late_max_ns %llu\n",
           (unsigned long long)atomic_load_explicit(&t->hist.late_max_ns, memory_order_relaxed));

    for (uint32_t b = 0; b < WFS_TIMING_HIST_BUCKETS; b++) {
        uint64_t c = atomic_load_explicit(&t->hist.count[b], memory_order_relaxed);
        if (c != 0) printf("H %u %llu\n", (unsigned)b, (unsigned long long)c);
    }

    wfs_timing_hist_stats_t hs;
    timing_hist_summarise(t, &hs);
    printf("S hist_samples %llu\n", (unsigned long long)hs.samples);
    printf("S hist_over %llu\n", (unsigned long long)hs.over);
    printf("S hist_p50_us %u\n", (unsigned)hs.p50_us);
    printf("S hist_p99_us %u\n", (unsigned)hs.p99_us);
    printf("S hist_p999_us %u\n", (unsigned)hs.p999_us);
    printf("S hist_max_us %u\n", (unsigned)hs.max_us);
    printf("S hist_capped %u\n", (unsigned)hs.capped);

    wfs_timing_stats_t ws;
    timing_summarise(t, scratch, &ws);
    printf("S ring_window %u\n", (unsigned)ws.window);
    printf("S ring_med_us %u\n", (unsigned)ws.late_med_us);
    printf("S ring_p99_us %u\n", (unsigned)ws.late_p99_us);
    printf("S ring_p999_us %u\n", (unsigned)ws.late_p999_us);
    printf("S ring_max_us %u\n", (unsigned)ws.late_max_us);
    printf("S work_med_us %u\n", (unsigned)ws.work_med_us);
    printf("S work_max_us %u\n", (unsigned)ws.work_max_us);

    if (ring) {
        /* Oldest first. The loop may add ticks while this runs; the head read above bounds the
         * window, and an entry the loop overwrote meanwhile is at worst one newer tick. */
        uint32_t n = head < WFS_CTRL_TIMING_RING ? (uint32_t)head : WFS_CTRL_TIMING_RING;
        uint64_t first = head - n;
        printf("ring_first_tick %llu\n", (unsigned long long)first);
        printf("ring_entries %u\n", (unsigned)n);
        for (uint64_t k = first; k < head; k++) {
            uint32_t i = (uint32_t)(k % WFS_CTRL_TIMING_RING);
            printf("R %u %u\n", (unsigned)t->late_ns[i], (unsigned)t->work_ns[i]);
        }
    }
    printf("# end\n");
    return 0;
}
