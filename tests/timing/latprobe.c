/* tests/timing/latprobe.c -- the measuring probe of the timing tests TT-5 to TT-8 (docs/testing.md 9).
 *
 * One small C11 + POSIX program, because a shell cannot time a call to better than a process
 * start and QNX has no python. The shell scripts around it (tt5_*.sh ... tt8_*.sh) decide what to
 * measure and write the results; this program only times and counts. It makes no pass/fail
 * decision: the numbers are printed as measured (docs/testing.md 9: "never passes by assertion").
 *
 *   latprobe stat PATH N [RAW]               N times stat(PATH); TT-6
 *   latprobe refuse SRC DST ENAME N [RAW]    N times rename(SRC, DST), each must fail with ENAME,
 *                                            never succeed; TT-7 (a permission refusal)
 *   latprobe stop ESTOP N SETTLE_MS TIMEOUT_MS [RAW]
 *                                            N times: re-arm, wait SETTLE_MS, write 1 to ESTOP,
 *                                            poll the arm driver until it reports braked; TT-5.
 *                                            QNX only (devctl on /dev/arm0)
 *   latprobe summarize FILE [COLUMN]         statistics of one column (1-based) of numbers in ns
 *   latprobe clock                           the clock's resolution and the cost of reading it
 *   latprobe now                             OK ms=<monotonic milliseconds>, to time a shell loop
 *   latprobe armstatus                       OK enabled=.. braked=.. link_ok=.. fault=..; QNX only
 *   latprobe killbrake PID TIMEOUT_MS        SIGKILL to PID, poll the driver until braked; TR-ctrl and
 *                                            TR-safety (docs/testing.md 8). QNX only
 *
 * RAW, when given, is appended to: one line per sample, nanoseconds (stop: three columns,
 * brake_ns write_ns devctl_rtt_ns). Delete it first for a new run. Lines starting with # are
 * ignored by summarize, so a raw file may carry a comment header.
 *
 * Output is one line, the form of tests/fs/fsprobe.c:
 *   OK samples=<n> min_us=<x> median_us=<x> p99_us=<x> p999_us=<x> max_us=<x> clock_ns=<n> ...
 *   ERR <ENAME> [text]      a sample could not be taken (exit 1)
 *   ERR USAGE <text>        wrong arguments (exit 2)
 * Values are microseconds with three decimals. Percentiles use the nearest-rank method with the
 * exact rank ceil(p * n / 100) (see nearest_rank); tests/timing_summary.py differs from it by one
 * rank at p99.9 for some n, because it rounds in floating point.
 *
 * Build for the host:   gcc -std=c11 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -o latprobe latprobe.c
 * Build for the target: qcc -Vgcc_ntox86_64 (or gcc_ntoaarch64le) -std=c11 -Wall -Wextra -Werror
 *                       -o latprobe latprobe.c        (QNX SDP 8.0 on x86_64 and aarch64le)
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __QNX__
#include <devctl.h>
#include <sys/dcmd_misc.h>
#endif

#define MAX_SAMPLES 2000000UL   /* tool bound, 16 MB of samples; the timing tests ask for 100,000 */
#define ARM_DEV "/dev/arm0"     /* VERIFY IN QNX 8.0: wfs-armdrv serves /dev/arm0 (CLAUDE.md 3) */

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

#define E(x) { x, #x }
static const struct { int no; const char *name; } enames[] = {
    E(EACCES), E(EPERM), E(ENOENT), E(EEXIST), E(EBUSY), E(EIO), E(EINVAL), E(ERANGE),
    E(EROFS), E(ENOTDIR), E(EISDIR), E(ENOTEMPTY), E(EXDEV), E(EMLINK), E(ENOSPC), E(EFBIG),
    E(EAGAIN), E(ETIMEDOUT), E(ENOSYS), E(EINTR), E(ENOMEM),
#ifdef ESTALE
    E(ESTALE),
#endif
#ifdef ECANCELED
    E(ECANCELED),
#endif
};

static const char *ename(int e) {
    for (size_t i = 0; i < sizeof enames / sizeof enames[0]; i++)
        if (enames[i].no == e) return enames[i].name;
    return "EOTHER";
}

static int errno_of(const char *name) {
    for (size_t i = 0; i < sizeof enames / sizeof enames[0]; i++)
        if (strcmp(enames[i].name, name) == 0) return enames[i].no;
    return 0;
}

static int usage(const char *text) { printf("ERR USAGE %s\n", text); return 2; }
static int fail(int e, const char *text) { printf("ERR %s %s\n", ename(e), text); return 1; }

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

/* Nearest rank: the smallest sample such that p percent of the samples are at or below it.
 * p is in tenths of a percent (500, 990, 999) and the rank is whole-number arithmetic,
 * rank = ceil(p * n / 1000), so there is no rounding error in it. tests/timing_summary.py computes
 * ceil(p / 100.0 * n) in floating point, which is one rank high at p99.9 for n = 1,000, 10,000 and
 * 100,000 (it gives 1000, 9991, 99901 where the exact ranks are 999, 9990, 99900). */
static uint64_t nearest_rank(const uint64_t *sorted, size_t n, unsigned tenths) {
    uint64_t rank = ((uint64_t)tenths * (uint64_t)n + 999U) / 1000U;
    if (rank < 1) rank = 1;
    if (rank > n) rank = n;
    return sorted[rank - 1];
}

static double us(uint64_t ns) { return (double)ns / 1000.0; }

/* The cost of reading the clock, so a reader can judge the smallest numbers: the median of 1,001
 * back-to-back pairs of reads. It is part of every sample of the other commands. */
static uint64_t clock_cost_ns(void) {
    uint64_t d[1001];
    for (int i = 0; i < 1001; i++) {
        uint64_t a = now_ns();
        uint64_t b = now_ns();
        d[i] = b - a;
    }
    qsort(d, 1001, sizeof d[0], cmp_u64);
    return d[500];
}

/* Print the statistics line for n samples. The array is sorted in place. */
static void report(const char *extra, uint64_t *v, size_t n) {
    qsort(v, n, sizeof v[0], cmp_u64);
    printf("OK samples=%zu min_us=%.3f median_us=%.3f p99_us=%.3f p999_us=%.3f max_us=%.3f clock_ns=%llu%s%s\n",
           n, us(v[0]), us(nearest_rank(v, n, 500)), us(nearest_rank(v, n, 990)),
           us(nearest_rank(v, n, 999)), us(v[n - 1]), (unsigned long long)clock_cost_ns(),
           extra[0] ? " " : "", extra);
}

static int parse_n(const char *s, size_t *out) {
    char *end;
    unsigned long v = strtoul(s, &end, 10);
    if (*s == '\0' || *end != '\0' || v < 1 || v > MAX_SAMPLES) return -1;
    *out = (size_t)v;
    return 0;
}

static FILE *open_raw(const char *path) {
    FILE *f = fopen(path, "a");
    if (!f) printf("ERR %s cannot append to %s\n", ename(errno), path);
    return f;
}

/* ---- stat: TT-6 ---------------------------------------------------------------------------- */
static int cmd_stat(int ac, char **av) {
    size_t n;
    struct stat st;
    if (ac < 2 || ac > 3 || parse_n(av[1], &n) != 0) return usage("stat PATH N [RAW]   (N 1 to 2000000)");
    uint64_t *v = malloc(n * sizeof *v);
    if (!v) return fail(ENOMEM, "samples");
    FILE *raw = ac == 3 ? open_raw(av[2]) : NULL;
    if (ac == 3 && !raw) { free(v); return 1; }
    for (size_t i = 0; i < n; i++) {
        uint64_t a = now_ns();
        int rc = stat(av[0], &st);
        uint64_t b = now_ns();
        if (rc != 0) {
            int e = errno;
            if (raw) fclose(raw);
            free(v);
            printf("ERR %s sample=%zu\n", ename(e), i);
            return 1;
        }
        v[i] = b - a;
    }
    if (raw) {
        for (size_t i = 0; i < n; i++) fprintf(raw, "%llu\n", (unsigned long long)v[i]);
        fclose(raw);
    }
    report("", v, n);
    free(v);
    return 0;
}

/* ---- refuse: TT-7 -------------------------------------------------------------------------- */
static int cmd_refuse(int ac, char **av) {
    size_t n;
    if (ac < 4 || ac > 5 || parse_n(av[3], &n) != 0)
        return usage("refuse SRC DST ENAME N [RAW]   (N 1 to 2000000)");
    int want = errno_of(av[2]);
    if (want == 0) return usage("refuse: ENAME is not one of the names this probe knows");
    uint64_t *v = malloc(n * sizeof *v);
    if (!v) return fail(ENOMEM, "samples");
    FILE *raw = ac == 5 ? open_raw(av[4]) : NULL;
    if (ac == 5 && !raw) { free(v); return 1; }
    for (size_t i = 0; i < n; i++) {
        uint64_t a = now_ns();
        int rc = rename(av[0], av[1]);
        uint64_t b = now_ns();
        int e = errno;
        if (rc == 0 || e != want) {
            /* A success moved something: put it back if we can, and say so. Either way the run
             * is void: the operation was not refused with the expected errno. */
            char back[64] = "";
            if (rc == 0) snprintf(back, sizeof back, " moved=1 put_back=%s", rename(av[1], av[0]) == 0 ? "yes" : "no");
            if (raw) fclose(raw);
            free(v);
            printf("ERR UNEXPECTED sample=%zu got=%s want=%s%s\n", i, rc == 0 ? "OK" : ename(e), av[2], back);
            return 1;
        }
        v[i] = b - a;
    }
    if (raw) {
        for (size_t i = 0; i < n; i++) fprintf(raw, "%llu\n", (unsigned long long)v[i]);
        fclose(raw);
    }
    report("", v, n);
    free(v);
    return 0;
}

/* ---- stop: TT-5 (QNX only) ----------------------------------------------------------------- */
#ifdef __QNX__
typedef struct {            /* must equal wfs_arm_status_t of qnx/armdrv/arm_dcmd.h (draft branch) */
    uint32_t enabled, braked, link_ok, fault, rejected, last_reason, link_age_ms, _pad0;
} arm_status_t;
/* VERIFY IN QNX 8.0: 0xA4 is the status devctl of the draft driver (tests/contracts/target/armpoke.c
 * carries the same copy; keep the two in step with qnx/armdrv/arm_dcmd.h once it is on main). */
#define DCMD_ARM_STATUS __DIOF(_DCMD_MISC, 0xA4, arm_status_t)

static int arm_status(int fd, arm_status_t *s) {
    int rc = devctl(fd, DCMD_ARM_STATUS, s, sizeof *s, NULL);
    return rc == 0 ? 0 : rc;
}

static int write_estop(const char *path, const char *text) {
    int fd = open(path, O_WRONLY | O_TRUNC);
    if (fd < 0) return errno;
    ssize_t w = write(fd, text, strlen(text));
    int e = w == (ssize_t)strlen(text) ? 0 : (errno ? errno : EIO);
    close(fd);
    return e;
}

static void pause_ms(unsigned ms) {
    struct timespec ts = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L };
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) { }
}

static int cmd_stop(int ac, char **av) {
    size_t n;
    char *end;
    if (ac < 4 || ac > 5 || parse_n(av[1], &n) != 0)
        return usage("stop ESTOP N SETTLE_MS TIMEOUT_MS [RAW]");
    unsigned long settle = strtoul(av[2], &end, 10);
    if (*end != '\0') return usage("stop: SETTLE_MS is not a number");
    unsigned long tmo = strtoul(av[3], &end, 10);
    if (*end != '\0' || tmo < 1) return usage("stop: TIMEOUT_MS is not a number above 0");
    int afd = open(ARM_DEV, O_RDWR);
    if (afd < 0) return fail(errno, "open " ARM_DEV);
    uint64_t *brake = malloc(n * sizeof *brake), *wr = malloc(n * sizeof *wr), *rtt = malloc(n * sizeof *rtt);
    if (!brake || !wr || !rtt) return fail(ENOMEM, "samples");
    for (size_t i = 0; i < n; i++) {
        arm_status_t s;
        int e = write_estop(av[0], "0\n");            /* re-arm: the caller must be an operator */
        if (e) { printf("ERR %s rearm sample=%zu\n", ename(e), i); return 1; }
        uint64_t t_arm = now_ns();
        for (;;) {                                    /* the driver must report released */
            if (arm_status(afd, &s) != 0) { printf("ERR EIO devctl sample=%zu\n", i); return 1; }
            if (!s.braked) break;
            if (now_ns() - t_arm > tmo * 1000000ULL) {
                printf("ERR ETIMEDOUT still_braked_after_rearm sample=%zu\n", i);
                return 1;
            }
        }
        pause_ms((unsigned)settle);                   /* pacing between samples, not measured */
        uint64_t r0 = now_ns();
        if (arm_status(afd, &s) != 0) { printf("ERR EIO devctl sample=%zu\n", i); return 1; }
        rtt[i] = now_ns() - r0;                       /* one status call on a released arm */
        int fd = open(av[0], O_WRONLY | O_TRUNC);
        if (fd < 0) { printf("ERR %s open_estop sample=%zu\n", ename(errno), i); return 1; }
        uint64_t t0 = now_ns();                       /* the request */
        ssize_t w = write(fd, "1\n", 2);
        uint64_t t_w = now_ns();
        close(fd);
        if (w != 2) { printf("ERR %s write_estop sample=%zu\n", ename(errno ? errno : EIO), i); return 1; }
        for (;;) {
            if (arm_status(afd, &s) != 0) { printf("ERR EIO devctl sample=%zu\n", i); return 1; }
            uint64_t t = now_ns();
            if (s.braked) { brake[i] = t - t0; break; }
            if (t - t0 > tmo * 1000000ULL) {
                printf("ERR ETIMEDOUT not_braked_after_stop sample=%zu\n", i);
                return 1;
            }
        }
        wr[i] = t_w - t0;
    }
    if (ac == 5) {
        FILE *raw = open_raw(av[4]);
        if (!raw) return 1;
        for (size_t i = 0; i < n; i++)
            fprintf(raw, "%llu %llu %llu\n", (unsigned long long)brake[i], (unsigned long long)wr[i],
                    (unsigned long long)rtt[i]);
        fclose(raw);
    }
    qsort(rtt, n, sizeof rtt[0], cmp_u64);
    qsort(wr, n, sizeof wr[0], cmp_u64);
    char extra[160];
    snprintf(extra, sizeof extra, "write_median_us=%.3f write_max_us=%.3f devctl_rtt_median_us=%.3f",
             us(nearest_rank(wr, n, 500)), us(wr[n - 1]), us(nearest_rank(rtt, n, 500)));
    report(extra, brake, n);
    return 0;
}

/* ---- armstatus, killbrake: the kill tests TR-ctrl and TR-safety (QNX only) ------------------ */
static int cmd_armstatus(int ac, char **av) {
    arm_status_t s;
    (void)av;
    if (ac != 0) return usage("armstatus");
    int fd = open(ARM_DEV, O_RDWR);
    if (fd < 0) return fail(errno, "open " ARM_DEV);
    if (arm_status(fd, &s) != 0) { close(fd); return fail(EIO, "devctl status"); }
    close(fd);
    printf("OK enabled=%u braked=%u link_ok=%u fault=%u rejected=%u\n", (unsigned)s.enabled,
           (unsigned)s.braked, (unsigned)s.link_ok, (unsigned)s.fault, (unsigned)s.rejected);
    return 0;
}

/* Send SIGKILL to PID, then poll the driver until it reports braked. The time starts just
 * before kill(); it ends at the first status read that says braked, so it includes one status
 * round trip (the same bound as TT-5). The arm must not be braked before. */
static int cmd_killbrake(int ac, char **av) {
    arm_status_t s;
    char *end;
    if (ac != 2) return usage("killbrake PID TIMEOUT_MS");
    long pid = strtol(av[0], &end, 10);
    if (*end != '\0' || pid < 2) return usage("killbrake: PID is not a process id");
    unsigned long tmo = strtoul(av[1], &end, 10);
    if (*end != '\0' || tmo < 1) return usage("killbrake: TIMEOUT_MS is not a number above 0");
    int fd = open(ARM_DEV, O_RDWR);
    if (fd < 0) return fail(errno, "open " ARM_DEV);
    if (arm_status(fd, &s) != 0) { close(fd); return fail(EIO, "devctl status"); }
    if (s.braked) { close(fd); return fail(EBUSY, "the arm is braked before the kill; re-arm first"); }
    uint64_t t0 = now_ns();
    if (kill((pid_t)pid, SIGKILL) != 0) { int e = errno; close(fd); return fail(e, "kill"); }
    for (;;) {
        if (arm_status(fd, &s) != 0) { close(fd); return fail(EIO, "devctl status"); }
        uint64_t t = now_ns();
        if (s.braked) { printf("OK brake_us=%.3f\n", us(t - t0)); close(fd); return 0; }
        if (t - t0 > tmo * 1000000ULL) { close(fd); return fail(ETIMEDOUT, "not_braked_after_kill"); }
    }
}
#else
static int cmd_stop(int ac, char **av) {
    (void)ac; (void)av;
    return fail(ENOSYS, "stop needs QNX: it reads the driver state with devctl on " ARM_DEV);
}
static int cmd_armstatus(int ac, char **av) {
    (void)ac; (void)av;
    return fail(ENOSYS, "armstatus needs QNX: it reads the driver state with devctl on " ARM_DEV);
}
static int cmd_killbrake(int ac, char **av) {
    (void)ac; (void)av;
    return fail(ENOSYS, "killbrake needs QNX: it reads the driver state with devctl on " ARM_DEV);
}
#endif

/* now: one monotonic reading in milliseconds, for the shell to time a loop of probes. */
static int cmd_now(int ac, char **av) {
    (void)av;
    if (ac != 0) return usage("now");
    printf("OK ms=%llu\n", (unsigned long long)(now_ns() / 1000000ULL));
    return 0;
}

/* ---- summarize, clock ---------------------------------------------------------------------- */
static int cmd_summarize(int ac, char **av) {
    long col = 1;
    if (ac < 1 || ac > 2) return usage("summarize FILE [COLUMN]");
    if (ac == 2) {
        char *end;
        col = strtol(av[1], &end, 10);
        if (*end != '\0' || col < 1) return usage("summarize: COLUMN counts from 1");
    }
    FILE *f = fopen(av[0], "r");
    if (!f) return fail(errno, av[0]);
    size_t cap = 1024, n = 0;
    uint64_t *v = malloc(cap * sizeof *v);
    char line[512];
    if (!v) { fclose(f); return fail(ENOMEM, "samples"); }
    while (fgets(line, sizeof line, f)) {
        char *p = line, *end;
        if (*p == '#' || *p == '\n') continue;
        for (long c = 1; c < col; c++) {
            while (*p == ' ' || *p == '\t') p++;
            while (*p && *p != ' ' && *p != '\t' && *p != '\n') p++;
        }
        unsigned long long x = strtoull(p, &end, 10);
        if (end == p) { fclose(f); free(v); printf("ERR EINVAL line_not_a_number\n"); return 1; }
        if (n == cap) {
            cap *= 2;
            uint64_t *g = realloc(v, cap * sizeof *v);
            if (!g) { fclose(f); free(v); return fail(ENOMEM, "samples"); }
            v = g;
        }
        v[n++] = x;
    }
    fclose(f);
    if (n == 0) { free(v); printf("ERR EINVAL no_samples\n"); return 1; }
    report("", v, n);
    free(v);
    return 0;
}

static int cmd_clock(int ac, char **av) {
    struct timespec res;
    (void)av;
    if (ac != 0) return usage("clock");
    if (clock_getres(CLOCK_MONOTONIC, &res) != 0) return fail(errno, "clock_getres");
    printf("OK clock_res_ns=%lld clock_cost_ns=%llu\n", (long long)res.tv_sec * 1000000000LL + res.tv_nsec,
           (unsigned long long)clock_cost_ns());
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) return usage("latprobe stat|refuse|stop|summarize|clock|now|armstatus|killbrake ... (see the header of latprobe.c)");
    const char *c = argv[1];
    int ac = argc - 2;
    char **av = argv + 2;
    if (strcmp(c, "stat") == 0) return cmd_stat(ac, av);
    if (strcmp(c, "refuse") == 0) return cmd_refuse(ac, av);
    if (strcmp(c, "stop") == 0) return cmd_stop(ac, av);
    if (strcmp(c, "summarize") == 0) return cmd_summarize(ac, av);
    if (strcmp(c, "clock") == 0) return cmd_clock(ac, av);
    if (strcmp(c, "now") == 0) return cmd_now(ac, av);
    if (strcmp(c, "armstatus") == 0) return cmd_armstatus(ac, av);
    if (strcmp(c, "killbrake") == 0) return cmd_killbrake(ac, av);
    return usage("unknown command");
}
