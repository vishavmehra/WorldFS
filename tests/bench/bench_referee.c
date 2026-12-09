// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/payload.c qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/plan/kin.c qnx/plan/ik.c qnx/common/math3d.c qnx/common/matn.c
// SOURCES: qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c
/* tests/bench/bench_referee.c -- how long does referee_judge() take over the 200-entry move set.
 *
 * Not a test and not part of host-test: run it with `make bench-referee`. It builds the same
 * scene for every entry as tests/unit/test_moveset_referee.c (that file is included, its own
 * main renamed) and lets the tree's front end decide whether the entry reaches the referee.
 * Entries the tree answers alone (relabels, ENOENT, EACCES from the permission check) never
 * reach it and are not timed. Then it goes round the entries that do, one timed call per entry
 * per pass, until BENCH_CALLS calls are timed (default 10000, so every entry weighs the same
 * in the pooled figures). Pass 0 is an untimed warm-up. BENCH_CALLS can be set in the
 * environment, for example BENCH_CALLS=1770000 for 10000 passes over the 177 entries.
 *
 * What the numbers are: wall-clock time of one pure C function call on this host, single
 * thread, other processes running. They are NOT QNX numbers and say nothing about the 1 kHz
 * loop; the referee does not run in it. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

#ifndef BENCH_CALLS
#define BENCH_CALLS 10000
#endif

#define main moveset_main
#include "../unit/test_moveset_referee.c"
#undef main

static uint64_t tick_ns(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    LARGE_INTEGER t;
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    QueryPerformanceCounter(&t);
    return (uint64_t)((double)t.QuadPart * 1e9 / (double)freq.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
#endif
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

/* Nearest-rank percentile of a sorted array: the smallest value with at least p of the samples
 * at or below it. */
static double pct_us(const uint32_t *sorted, size_t n, double p) {
    size_t k = (size_t)((p * (double)n) + 0.999999999);
    if (k < 1) {
        k = 1;
    }
    if (k > n) {
        k = n;
    }
    return sorted[k - 1] / 1000.0;
}

int main(void) {
    size_t want = BENCH_CALLS;
    const char *env = getenv("BENCH_CALLS");
    if (env != NULL && strtoull(env, NULL, 10) > 0) {
        want = (size_t)strtoull(env, NULL, 10);
    }
    uint32_t *all = malloc(want * sizeof *all);
    static double entry_sum_us[N_ENTRIES];
    static unsigned entry_n[N_ENTRIES];
    size_t n_all = 0, passes = 0, zero_ticks = 0;
    int judged_entries = 0;
    if (all == NULL) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    for (size_t pass = 0; n_all < want; pass++) {
        int reached = 0;
        for (int i = 0; i < N_ENTRIES && n_all < want; i++) {
            const mv_entry_t *e = &MV_ENTRIES[i];
            const mv_scene_t *sc = NULL;
            mv_result_t r;
            referee_verdict_t v;
            for (size_t k = 0; k < sizeof MV_SCENES / sizeof MV_SCENES[0]; k++) {
                if (strcmp(MV_SCENES[k].name, e->scene) == 0) {
                    sc = &MV_SCENES[k];
                }
            }
            if (sc == NULL) {
                fprintf(stderr, "entry %s: unknown scene %s\n", e->id, e->scene);
                return 1;
            }
            build_scene(sc);
            apply_setup(e);
            run_entry(e, &r);              /* leaves g_sc, g_rq, g_rules, g_grid as judged */
            if (!r.asked_referee) {
                continue;
            }
            reached++;
            if (pass == 0) {
                continue;                  /* the warm-up pass: this call was the untimed one */
            }
            uint64_t t0 = tick_ns();
            referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &v);
            uint64_t dt = tick_ns() - t0;
            all[n_all++] = dt > 0xffffffffULL ? 0xffffffffU : (uint32_t)dt;
            zero_ticks += (dt == 0);
            entry_sum_us[i] += (double)dt / 1000.0;
            entry_n[i]++;
        }
        if (pass == 0) {
            judged_entries = reached;
        } else {
            passes++;
        }
    }
    const mv_entry_t *slow = NULL;
    double slow_mean = 0.0;
    int over_1ms = 0;
    for (int i = 0; i < N_ENTRIES; i++) {
        if (entry_n[i] == 0) {
            continue;
        }
        double mean = entry_sum_us[i] / entry_n[i];
        over_1ms += mean > 1000.0;
        if (mean > slow_mean) {
            slow_mean = mean;
            slow = &MV_ENTRIES[i];
        }
    }
    qsort(all, n_all, sizeof *all, cmp_u32);
#ifdef _WIN32
    const char *where = "measured on host (Windows, mingw gcc -O2), not QNX";
#else
    const char *where = "measured on host (not Windows), not QNX";
#endif
    printf("referee_judge over the %d-entry move set: %d entries reach the referee\n", N_ENTRIES,
           judged_entries);
    printf("%s\n", where);
    printf("%zu timed calls, round robin over %d entries (%zu passes after 1 warm-up),\n"
           "one call per entry per pass\n", n_all, judged_entries, passes);
    printf("per call, all entries pooled:  median %.2f us   p99 %.2f us   max %.2f us\n",
           pct_us(all, n_all, 0.50), pct_us(all, n_all, 0.99), all[n_all - 1] / 1000.0);
    printf("entries whose mean call takes over 1 ms: %d; slowest entry on average: %s, %s, "
           "%.2f us\n", over_1ms, slow != NULL ? slow->id : "-", slow != NULL ? slow->group : "-",
           slow_mean);
    printf("calls that read 0 ns (below the timer tick): %zu of %zu\n", zero_ticks, n_all);
    free(all);
    return 0;
}
