/* tools/evidence/tick_probe.c -- what rate can a periodic timer pulse really be delivered at, here?
 *
 * Runs ON the QNX target. It does what wfs-ctrl does to get its 1 kHz (qnx/ctrl/main.c start_timer
 * and qnx/ctrl/loop.c): a CLOCK_MONOTONIC timer with a pulse event, SCHED_FIFO at a high priority,
 * a thread blocked in MsgReceivePulse(). For each requested period it counts the pulses for a few
 * seconds and writes down when each one arrived (the cycle counter, the clock the loop uses for
 * its lateness) and prints
 *
 *   TICK period_req_us=1000 pulses=N seconds=S rate_hz=R mean_us min_us p50_us p99_us max_us
 *
 * so the loop's rate can be told apart from the loop's own work. It also prints what the kernel
 * says about its tick (clock_getres, ClockPeriod) and, as a second path, the same count made with
 * clock_nanosleep(TIMER_ABSTIME) from an absolute schedule (SLEEP lines).
 *
 *   tick_probe [seconds_per_period] [prio] [all|stall|pulse1000]   defaults 3 s, 58 (WFS_PRIO_CTRL), all
 *
 * "stall" spins on the cycle counter and counts the jumps (the CPU being taken away); "pulse1000"
 * runs only the 1000 us pulse timer, for a long run.
 *
 * It starts no WorldFS process and writes nothing. Built with the project flags:
 *   qcc -Vgcc_ntox86_64 -std=c11 -D_QNX_SOURCE -Wall -Wextra -Werror -O2 -o tick_probe tick_probe.c
 * Every call here is one wfs-ctrl already makes, except ClockPeriod (a read, flags 0) and
 * clock_nanosleep, both checked in the 8.0 headers. */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/netmgr.h>
#include <sys/siginfo.h>
#include <sys/syspage.h>
#include <time.h>

#define MAXP 200000

static double ns_per_cycle;
static uint64_t stamp[MAXP];

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : (x > y);
}

static void report(const char *tag, uint32_t req_us, size_t n, const uint64_t *t) {
    if (n < 3) {
        printf("%s period_req_us=%u pulses=%zu (too few)\n", tag, req_us, n);
        return;
    }
    static uint64_t gap[MAXP];
    for (size_t i = 1; i < n; i++) gap[i - 1] = (uint64_t)((double)(t[i] - t[i - 1]) * ns_per_cycle);
    size_t m = n - 1;
    double total = (double)(t[n - 1] - t[0]) * ns_per_cycle;
    qsort(gap, m, sizeof gap[0], cmp_u64);
    printf("%s period_req_us=%u pulses=%zu seconds=%.3f rate_hz=%.1f mean_us=%.1f min_us=%.1f "
           "p50_us=%.1f p99_us=%.1f max_us=%.1f\n", tag, req_us, n, total / 1e9,
           (double)m / (total / 1e9), total / 1e3 / (double)m, (double)gap[0] / 1e3,
           (double)gap[m / 2] / 1e3, (double)gap[(m * 99) / 100] / 1e3, (double)gap[m - 1] / 1e3);
    /* how many gaps fell in each band, in microseconds: the shape of the lost ticks */
    static const double edge_us[] = { 1100, 1500, 2000, 3000, 5000, 10000 };
    size_t cnt[7] = { 0 };
    for (size_t i = 0; i < m; i++) {
        size_t b = 0;
        while (b < 6 && (double)gap[i] / 1e3 >= edge_us[b]) b++;
        cnt[b]++;
    }
    printf("%sGAPS period_req_us=%u lt1100=%zu lt1500=%zu lt2000=%zu lt3000=%zu lt5000=%zu lt10000=%zu ge10000=%zu\n",
           tag, req_us, cnt[0], cnt[1], cnt[2], cnt[3], cnt[4], cnt[5], cnt[6]);
}

static void raise_prio(int prio) {
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) {
        fprintf(stderr, "tick_probe: cannot set SCHED_FIFO %d\n", prio);
        exit(1);
    }
}

static void one_pulse_period(int chid, uint32_t period_us, int secs) {
    int coid = ConnectAttach(ND_LOCAL_NODE, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, 58, 1, 0);
    timer_t tid;
    if (coid == -1 || timer_create(CLOCK_MONOTONIC, &ev, &tid) != 0) {
        printf("TICK period_req_us=%u timer_create failed: %s\n", period_us, strerror(errno));
        return;
    }
    struct itimerspec its;
    memset(&its, 0, sizeof its);
    its.it_value.tv_sec = period_us / 1000000;
    its.it_value.tv_nsec = (long)(period_us % 1000000) * 1000L;
    its.it_interval = its.it_value;
    size_t n = 0;
    struct _pulse pulse;
    uint64_t end = 0;
    timer_settime(tid, 0, &its, NULL);
    for (;;) {
        if (MsgReceivePulse(chid, &pulse, sizeof pulse, NULL) == -1) continue;
        uint64_t now = ClockCycles();
        if (end == 0) end = now + (uint64_t)((double)secs * 1e9 / ns_per_cycle);
        if (n < MAXP) stamp[n++] = now;
        if (now >= end || n >= MAXP) break;
    }
    memset(&its, 0, sizeof its);
    timer_settime(tid, 0, &its, NULL);
    timer_delete(tid);
    ConnectDetach(coid);
    report("TICK", period_us, n, stamp);
}

static void sleep_period(uint32_t period_us, int secs) {
    struct timespec next, now;
    clock_gettime(CLOCK_MONOTONIC, &next);
    size_t n = 0;
    uint64_t end = ClockCycles() + (uint64_t)((double)secs * 1e9 / ns_per_cycle);
    while (n < MAXP) {
        next.tv_nsec += (long)period_us * 1000L;
        while (next.tv_nsec >= 1000000000L) { next.tv_nsec -= 1000000000L; next.tv_sec++; }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        stamp[n++] = ClockCycles();
        if (stamp[n - 1] >= end) break;
    }
    (void)now;
    report("SLEEP", period_us, n, stamp);
}

/* Spin on the cycle counter and write down every time it jumps. The pulse count says how many
 * ticks were lost; this says whether the CPU itself was taken away (the host scheduling the vCPU
 * thread elsewhere shows up here as a jump no kernel timer can explain). Nothing sleeps here. */
static void stall_probe(int secs) {
    uint64_t t0 = ClockCycles(), prev = t0, end = t0 + (uint64_t)((double)secs * 1e9 / ns_per_cycle);
    size_t n_gt5 = 0, n_gt50 = 0, n_gt500 = 0, n_gt1000 = 0, n_gt4000 = 0;
    uint64_t worst = 0, total_stall = 0;
    for (;;) {
        uint64_t now = ClockCycles();
        uint64_t d = now - prev;
        prev = now;
        double us = (double)d * ns_per_cycle / 1e3;
        if (us > 5) { n_gt5++; if (us < 100000) total_stall += d; }
        if (us > 50) n_gt50++;
        if (us > 500) n_gt500++;
        if (us > 1000) n_gt1000++;
        if (us > 4000) n_gt4000++;
        if (d > worst) worst = d;
        if (now >= end) break;
    }
    printf("STALL seconds=%.3f jumps_gt5us=%zu gt50us=%zu gt500us=%zu gt1ms=%zu gt4ms=%zu worst_us=%.1f "
           "stalled_share_pct=%.3f\n", (double)(prev - t0) * ns_per_cycle / 1e9, n_gt5, n_gt50, n_gt500,
           n_gt1000, n_gt4000, (double)worst * ns_per_cycle / 1e3,
           100.0 * (double)total_stall / (double)(prev - t0));
}

int main(int argc, char **argv) {
    int secs = argc > 1 ? atoi(argv[1]) : 3;
    int prio = argc > 2 ? atoi(argv[2]) : 58;
    if (secs < 1 || secs > 120) secs = 3;
    ns_per_cycle = 1e9 / (double)SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    struct timespec res;
    clock_getres(CLOCK_MONOTONIC, &res);
    struct _clockperiod cp;
    int rc = ClockPeriod(CLOCK_REALTIME, NULL, &cp, 0);
    printf("INFO cycles_per_sec=%llu clock_getres_ns=%ld clockperiod_rc=%d clockperiod_nsec=%u fract=%d\n",
           (unsigned long long)SYSPAGE_ENTRY(qtime)->cycles_per_sec, res.tv_nsec, rc,
           rc == 0 ? (unsigned)cp.nsec : 0u, rc == 0 ? (int)cp.fract : 0);
    raise_prio(prio);
    int chid = ChannelCreate(0);
    if (chid == -1) {
        fprintf(stderr, "tick_probe: ChannelCreate failed\n");
        return 1;
    }
    const char *only = argc > 3 ? argv[3] : "all";
    if (strcmp(only, "stall") == 0) { stall_probe(secs); puts("DONE"); return 0; }
    if (strcmp(only, "pulse1000") == 0) { one_pulse_period(chid, 1000, secs); puts("DONE"); return 0; }
    const uint32_t periods[] = { 5000, 2000, 1500, 1000, 500, 250 };
    for (size_t i = 0; i < sizeof periods / sizeof periods[0]; i++) one_pulse_period(chid, periods[i], secs);
    const uint32_t sp[] = { 2000, 1000, 500 };
    for (size_t i = 0; i < sizeof sp / sizeof sp[0]; i++) sleep_period(sp[i], secs);
    printf("DONE\n");
    return 0;
}
