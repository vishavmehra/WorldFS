/* tools/ser_rtt.c -- round trip of a servo ping over a serial port, measured in the guest.
 *
 * For the QEMU run of wfs-armdrv --hw (tools/hw_qemu.sh) and for hardware day: it answers "how
 * long after the last byte of a request does the first byte of the reply arrive, here?", which is
 * what WFS_HW_REPLY_TIMEOUT_US (qnx/armdrv/hw_bus.h) has to be longer than. It sends the ping of
 * the servo class host/hwemu emulates (FF FF id 02 01 checksum) and times the answer with
 * CLOCK_MONOTONIC. The port is opened as the driver opens it (O_RDWR | O_NOCTTY | O_NONBLOCK) and
 * must already be raw (tools/wfs-start.sh does that: stty +raw -echo baud=...).
 *
 *   ser_rtt DEVICE [-n COUNT] [-i SERVO_ID] [-w WAIT_MS]
 *     -n  pings to send (default 200), 10 ms apart
 *     -i  servo id to ping (default 1)
 *     -w  how long to wait for a reply before counting it lost (default 50)
 *
 * Prints, in milliseconds: first reply byte and the whole 6-byte reply, as min / p50 / p95 / max,
 * and how many replies came later than 2 ms (the driver's WFS_HW_REPLY_TIMEOUT_US) or not at all.
 * Exit 0 when at least one reply came back, else 1.
 *
 * Build (as tools/plant_probe.c):
 *   qcc -Vgcc_ntox86_64 -std=gnu11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 \
 *       -o ser_rtt tools/ser_rtt.c
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define REPLY_LEN 6          /* FF FF id 02 error checksum */
#define DRIVER_TIMEOUT_MS 2.0
#define COUNT_MAX 100000

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

static int cmp_d(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void print_dist(const char *name, double *v, int n) {
    if (n == 0) {
        printf("%-22s no sample\n", name);
        return;
    }
    qsort(v, (size_t)n, sizeof v[0], cmp_d);
    printf("%-22s min %.3f  p50 %.3f  p95 %.3f  max %.3f ms  (%d samples)\n", name, v[0],
           v[n / 2], v[(n * 95) / 100], v[n - 1], n);
}

static void drain(int fd) {
    unsigned char junk[64];
    struct pollfd p = { fd, POLLIN, 0 };
    while (poll(&p, 1, 0) > 0 && (p.revents & POLLIN) && read(fd, junk, sizeof junk) > 0) {}
}

int main(int argc, char **argv) {
    static double t_first[COUNT_MAX], t_full[COUNT_MAX];
    int n = 200, id = 1, nfirst = 0, nfull = 0, late = 0, lost = 0;
    double wait_ms = 50.0;
    if (argc < 2) {
        fprintf(stderr, "usage: ser_rtt DEVICE [-n COUNT] [-i SERVO_ID] [-w WAIT_MS]\n");
        return 2;
    }
    for (int i = 2; i + 1 < argc; i += 2) {
        if (strcmp(argv[i], "-n") == 0) n = atoi(argv[i + 1]);
        else if (strcmp(argv[i], "-i") == 0) id = atoi(argv[i + 1]);
        else if (strcmp(argv[i], "-w") == 0) wait_ms = atof(argv[i + 1]);
        else { fprintf(stderr, "ser_rtt: unknown option %s\n", argv[i]); return 2; }
    }
    if (n < 1 || n > COUNT_MAX || id < 0 || id > 253 || !(wait_ms > 0.0)) {
        fprintf(stderr, "ser_rtt: -n 1..%d, -i 0..253, -w > 0\n", COUNT_MAX);
        return 2;
    }
    int fd = open(argv[1], O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        fprintf(stderr, "ser_rtt: cannot open %s (errno %d: %s)\n", argv[1], errno, strerror(errno));
        return 1;
    }
    unsigned char req[6] = { 0xFF, 0xFF, (unsigned char)id, 2, 1, 0 };
    req[5] = (unsigned char)~(req[2] + req[3] + req[4]);

    for (int k = 0; k < n; k++) {
        drain(fd);
        if (write(fd, req, sizeof req) != (ssize_t)sizeof req) {
            fprintf(stderr, "ser_rtt: write failed (errno %d)\n", errno);
            close(fd);
            return 1;
        }
        double t_done_tx = now_ms();          /* the request is handed over; the clock starts here */
        int got = 0;
        double tf = -1.0;
        unsigned char b[16];
        while (got < REPLY_LEN && now_ms() - t_done_tx < wait_ms) {
            struct pollfd p = { fd, POLLIN, 0 };
            if (poll(&p, 1, 0) > 0 && (p.revents & POLLIN)) {
                ssize_t r = read(fd, b, sizeof b);
                if (r > 0) {
                    if (tf < 0.0) tf = now_ms() - t_done_tx;
                    got += (int)r;
                }
            }
        }
        if (tf >= 0.0) {
            t_first[nfirst++] = tf;
            if (tf > DRIVER_TIMEOUT_MS) late++;
        } else {
            lost++;
        }
        if (got >= REPLY_LEN) t_full[nfull++] = now_ms() - t_done_tx;
        struct timespec gap = { 0, 10 * 1000000L };
        nanosleep(&gap, NULL);
    }
    close(fd);
    printf("ser_rtt: %s, ping servo %d, %d requests; clock starts when write() returns\n", argv[1],
           id, n);
    print_dist("first reply byte", t_first, nfirst);
    print_dist("whole 6-byte reply", t_full, nfull);
    printf("replies later than %.0f ms (the driver's reply timeout): %d; no reply within %.0f ms: %d\n",
           DRIVER_TIMEOUT_MS, late, wait_ms, lost);
    return nfirst > 0 ? 0 : 1;
}
