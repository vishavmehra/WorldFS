/* tools/plant_probe.c -- guest-side client for the plant link (technical-doc 6.4), for the QEMU bring-up.
 *
 * Speaks what wfs-armdrv's simulated back end will speak, with the same records (qnx/common/ipc.h,
 * byte for byte the datagrams of host/plant/bridges.py: '<HHIII9d' 88 bytes out, '<HHIII22d' 192
 * bytes in, '<IHHHHIQII4f7d' 104-byte frame header):
 *   - UDP: binds the state port, sends ArmCmd "hold at the park pose" to HOST:cmd port with
 *     req_id = 1, 2, 3 ..., and receives ArmState replies. The plant echoes req_id, so the round trip of
 *     command k is the time to the first state carrying req_id k.
 *   - TCP: connects to HOST:frame port and reads one wfs_frame_hdr_t.
 *
 *   plant_probe HOST [-n COUNT] [-r HZ] [-c CMDPORT] [-s STATEPORT] [-f FRAMEPORT]
 *     -n  commands to send (default 1000)
 *     -r  send rate in Hz. 0 (default) = ping-pong: the next command goes out after the reply, which
 *         is the right shape for the plant's --lockstep mode (one tick per command)
 *     -c, -s, -f  ports; defaults 47001, 47002, 47003 (docs/env.template.md). -f 0 skips the frame link.
 *
 * Output is plain text for results/qnx/qemu_bringup.md. All times come from CLOCK_MONOTONIC in the guest.
 *
 * Build (flags verified with qcc in SDP 8.0, see tools/qnx_smoke.c):
 *   qcc -Vgcc_ntox86_64 -std=gnu11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 \
 *       -Iqnx/common -o plant_probe tools/plant_probe.c -lsocket
 * Exit 0 when every command was answered (and the frame header, if asked for, was valid), else 1.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "ipc.h"

#define REPLY_TIMEOUT_S 0.5    /* a reply later than this counts as lost */

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static int cmp_d(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static struct {
    int fd;
    int n;
    double *t_send;        /* indexed by req_id */
    double *rtt;           /* seconds, one per answered command */
    unsigned char *got;
    int n_answered, n_rx, n_other, n_late;
    long gap_missing;      /* plant ticks that never reached us, from tick numbers */
    long n_dup;
    uint32_t tick_first, tick_prev;
    double t_first, t_last;   /* arrival time of the first and the latest state */
    int have_tick;
    double q_dev_max;
} S;

static void on_state(const wfs_arm_state_t *s, double t) {
    S.n_rx++;
    if (!S.have_tick) {
        S.have_tick = 1;
        S.tick_first = S.tick_prev = s->tick;
        S.t_first = t;
    } else if (s->tick > S.tick_prev) {
        S.gap_missing += (long)(s->tick - S.tick_prev - 1);
        S.tick_prev = s->tick;
    } else {
        S.n_dup++;
    }
    S.t_last = t;
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        double d = s->q[i] - WFS_ARM_PARK_Q[i];
        if (d < 0) d = -d;
        if (d > S.q_dev_max) S.q_dev_max = d;
    }
    uint32_t id = s->hdr.req_id;
    if (id == 0) return;    /* a tick without a command in it (realtime mode) */
    if (id > (uint32_t)S.n) { S.n_other++; return; }
    if (S.got[id]) { S.n_dup++; return; }
    double r = t - S.t_send[id];
    S.got[id] = 1;
    if (r > REPLY_TIMEOUT_S) S.n_late++;
    S.rtt[S.n_answered++] = r;
}

/* Receive until time `until` (seconds) or, when want > 0, until command `want` is answered. */
static void pump(double until, int want) {
    for (;;) {
        double t = now_s();
        if ((want > 0 && S.got[want]) || t >= until) return;
        struct pollfd p = { .fd = S.fd, .events = POLLIN };
        int ms = (int)((until - t) * 1000.0) + 1;
        if (poll(&p, 1, ms) <= 0) continue;
        wfs_arm_state_t st;
        ssize_t n = recv(S.fd, &st, sizeof st, 0);
        t = now_s();
        if (n == (ssize_t)sizeof st && wfs_hdr_ok(&st.hdr, WFS_MSG_ARM_STATE)) on_state(&st, t);
    }
}

static int frame_probe(const char *host, int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { perror("socket"); return 1; }
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1) { fprintf(stderr, "bad address %s\n", host); return 1; }
    double t0 = now_s();
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
        printf("frame tcp %s:%d FAILED to connect: %s\n", host, port, strerror(errno));
        close(fd);
        return 1;
    }
    double t_conn = now_s() - t0;
    wfs_frame_hdr_t h;
    size_t got = 0;
    while (got < sizeof h) {
        struct pollfd p = { .fd = fd, .events = POLLIN };
        if (poll(&p, 1, 10000) <= 0) break;
        ssize_t n = recv(fd, (char *)&h + got, sizeof h - got, 0);
        if (n <= 0) break;
        got += (size_t)n;
    }
    double t_hdr = now_s() - t0;
    close(fd);
    if (got < sizeof h) {
        printf("frame tcp %s:%d connected in %.1f ms but the header did not arrive (%zu of %zu bytes)\n",
               host, port, t_conn * 1e3, got, sizeof h);
        return 1;
    }
    int ok = h.magic == WFS_FRAME_MAGIC && h.version == 1;
    printf("frame tcp %s:%d connected in %.1f ms, header (%zu bytes) after %.0f ms: magic %s, version %u, "
           "enc 0x%x, %ux%u, seq %u, t_ns %llu, jpeg %u B, depth %u B, fx %.1f\n",
           host, port, t_conn * 1e3, sizeof h, t_hdr * 1e3, ok ? "ok" : "BAD", (unsigned)h.version,
           (unsigned)h.encoding, (unsigned)h.width, (unsigned)h.height, (unsigned)h.seq,
           (unsigned long long)h.t_ns, (unsigned)h.color_len, (unsigned)h.depth_len, (double)h.fx);
    return ok ? 0 : 1;
}

int main(int argc, char **argv) {
    const char *host = NULL;
    int n = 1000, cmd_port = 47001, state_port = 47002, frame_port = 47003;
    double rate = 0.0;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] != '-') { host = argv[i]; continue; }
        if (i + 1 >= argc) { fprintf(stderr, "option %s needs a value\n", argv[i]); return 2; }
        double v = atof(argv[++i]);
        switch (argv[i - 1][1]) {
        case 'n': n = (int)v; break;
        case 'r': rate = v; break;
        case 'c': cmd_port = (int)v; break;
        case 's': state_port = (int)v; break;
        case 'f': frame_port = (int)v; break;
        default: fprintf(stderr, "unknown option %s\n", argv[i - 1]); return 2;
        }
    }
    if (host == NULL || n < 1 || n > 1000000) {
        fprintf(stderr, "usage: plant_probe HOST [-n COUNT] [-r HZ] [-c CMDPORT] [-s STATEPORT] [-f FRAMEPORT]\n");
        return 2;
    }

    S.n = n;
    S.t_send = calloc((size_t)n + 1, sizeof(double));
    S.rtt = calloc((size_t)n, sizeof(double));
    S.got = calloc((size_t)n + 1, 1);
    if (!S.t_send || !S.rtt || !S.got) { fprintf(stderr, "out of memory\n"); return 2; }

    S.fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (S.fd < 0) { perror("socket"); return 2; }
    struct sockaddr_in me = { .sin_family = AF_INET, .sin_port = htons((uint16_t)state_port) };
    me.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(S.fd, (struct sockaddr *)&me, sizeof me) != 0) { perror("bind state port"); return 2; }
    struct sockaddr_in plant = { .sin_family = AF_INET, .sin_port = htons((uint16_t)cmd_port) };
    if (inet_pton(AF_INET, host, &plant.sin_addr) != 1) { fprintf(stderr, "bad address %s\n", host); return 2; }

    /* clock_getres() may report the 1 ms scheduler tick; what counts is the smallest step between
     * two different readings, so measure that too. */
    struct timespec res;
    clock_getres(CLOCK_MONOTONIC, &res);
    double step = 1.0, prev = now_s();
    for (int i = 0; i < 20000; i++) {
        double t = now_s();
        if (t > prev && t - prev < step) step = t - prev;
        prev = t;
    }
    printf("plant_probe: udp cmd %s:%d, state port %d (bound here), %d commands, %s\n"
           "clock: clock_getres reports %ld ns; smallest step seen between two readings %.0f ns\n",
           host, cmd_port, state_port, n, rate > 0 ? "paced" : "ping-pong", (long)res.tv_nsec,
           step * 1e9);

    wfs_arm_cmd_t cmd;
    memset(&cmd, 0, sizeof cmd);
    cmd.mode = WFS_ARM_MODE_POSITION;
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) cmd.val[i] = WFS_ARM_PARK_Q[i];   /* hold at HOME */
    cmd.grip_target_m = WFS_ARM_GRIP_MAX_M;
    cmd.grip_force_n = WFS_ARM_GRIP_FORCE_N;

    int send_fail = 0;
    double t_start = now_s();
    for (int k = 1; k <= n; k++) {
        double due = rate > 0 ? t_start + (double)(k - 1) / rate : 0.0;
        if (rate > 0) pump(due, 0);
        wfs_hdr_init(&cmd.hdr, WFS_MSG_ARM_CMD, (uint32_t)k);
        cmd.tick = (uint32_t)k;
        S.t_send[k] = now_s();
        if (sendto(S.fd, &cmd, sizeof cmd, 0, (struct sockaddr *)&plant, sizeof plant) != (ssize_t)sizeof cmd)
            send_fail++;
        if (rate <= 0) pump(S.t_send[k] + REPLY_TIMEOUT_S, k);
    }
    double t_end_send = now_s();
    pump(t_end_send + REPLY_TIMEOUT_S, n);      /* stragglers */
    double wall = now_s() - t_start;

    qsort(S.rtt, (size_t)S.n_answered, sizeof(double), cmp_d);
    int m = S.n_answered;
    printf("sent %d, answered %d, lost %d (no state with that req_id within %.1f s), late %d, send errors %d\n",
           n, m, n - m, REPLY_TIMEOUT_S, S.n_late, send_fail);
    if (m > 0) {
        double sum = 0;
        for (int i = 0; i < m; i++) sum += S.rtt[i];
        printf("round trip us: min %.0f  median %.0f  mean %.0f  p99 %.0f  max %.0f   (n=%d)\n",
               S.rtt[0] * 1e6, S.rtt[m / 2] * 1e6, sum / m * 1e6, S.rtt[(m * 99 + 99) / 100 - 1] * 1e6,
               S.rtt[m - 1] * 1e6, m);
    }
    printf("states received %d in %.2f s; plant tick %u..%u; ticks missing from the stream %ld; "
           "duplicates or reordered %ld; replies for an unknown req_id %d\n",
           S.n_rx, wall, S.tick_first, S.tick_prev, S.gap_missing, S.n_dup, S.n_other);
    if (S.n_rx > 1 && S.t_last > S.t_first)
        printf("plant tick rate seen at this end: %.0f ticks/s (plant ticks %u over %.2f s)\n",
               (double)(S.tick_prev - S.tick_first) / (S.t_last - S.t_first),
               S.tick_prev - S.tick_first, S.t_last - S.t_first);
    printf("hold at park pose: largest |q - WFS_ARM_PARK_Q| seen in any state = %.4f rad\n", S.q_dev_max);

    int rc = (m == n) ? 0 : 1;
    if (frame_port > 0 && frame_probe(host, frame_port) != 0) rc = 1;
    return rc;
}
