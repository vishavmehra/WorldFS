/* ports/mujoco-qnx/plant/armprobe.c -- a client of /dev/arm0 for the plant-and-driver image.
 *
 * C11. It stands where wfs-ctrl would stand: it opens the driver's device, enables it, and hands
 * it N position commands that hold the park pose, one at a time. Each command goes
 * wfs-armdrv (write) -> UDP -> wfs-plant (one tick) -> UDP -> wfs-armdrv, and the state comes
 * back through read(). The probe waits for each tick's state before it writes the next command,
 * so a run proves the whole chain once per tick, and prints what it saw.
 *
 *   armprobe [N]        N commands, default 200
 *
 * Prints lines starting "armprobe:". Exit 0 when every command was accepted and the state read
 * back after the last one has tick N; 1 otherwise. It also reports, from the clock of the machine
 * it runs on, the round trip of each command (write until its state is read) as minimum, median
 * and maximum, and how many of the states it read carried the driver's FAULT flag. It reads only
 * the two headers it shares with the driver (qnx/armdrv/arm_dcmd.h, qnx/common/ipc.h), and writes
 * nothing but the device.
 */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "arm_dcmd.h"
#include "config.h"
#include "ipc.h"

#define PROBE_DEFAULT_N     200
#define PROBE_OPEN_TRIES    100     /* x 100 ms: the driver may still be starting */
#define PROBE_READ_TRIES    2000    /* x 1 ms per command: the plant answers within a few ms */

static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static void pause_ms(long ms) {
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static int open_device(void) {
    for (int i = 0; i < PROBE_OPEN_TRIES; i++) {
        int fd = open(WFS_ARM_DEV_PATH, O_RDWR);
        if (fd >= 0) {
            return fd;
        }
        pause_ms(100);
    }
    fprintf(stderr, "armprobe: cannot open %s: %s\n", WFS_ARM_DEV_PATH, strerror(errno));
    return -1;
}

static void make_hold(wfs_arm_cmd_t *c, uint32_t n) {
    memset(c, 0, sizeof *c);
    wfs_hdr_init(&c->hdr, WFS_MSG_ARM_CMD, n);
    c->tick = n;
    c->mode = WFS_ARM_MODE_POSITION;
    memcpy(c->val, WFS_ARM_PARK_Q, sizeof c->val);
    c->grip_target_m = WFS_ARM_GRIP_MAX_M;
    c->grip_force_n = WFS_ARM_GRIP_FORCE_N;
}

/* Reads until the state carries tick n, or the tries run out. 0 on success. */
static int wait_state(int fd, uint32_t n, wfs_arm_state_t *st) {
    for (int i = 0; i < PROBE_READ_TRIES; i++) {
        if (read(fd, st, sizeof *st) != (ssize_t)sizeof *st) {
            return -1;
        }
        if (st->tick == n) {
            return 0;
        }
        pause_ms(1);
    }
    return -1;
}

int main(int argc, char **argv) {
    uint32_t n_cmds = argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 10) : PROBE_DEFAULT_N;
    int fd = open_device();
    if (fd < 0) {
        return 1;
    }
    if (devctl(fd, WFS_ARM_DCMD_ENABLE, NULL, 0, NULL) != EOK) {
        fprintf(stderr, "armprobe: enable failed\n");
        return 1;
    }
    wfs_arm_status_t s;
    memset(&s, 0, sizeof s);
    if (devctl(fd, WFS_ARM_DCMD_STATUS, &s, sizeof s, NULL) != EOK) {
        fprintf(stderr, "armprobe: status failed\n");
        return 1;
    }
    printf("armprobe: opened %s, enabled %u, braked %u, link_ok %u, fault %u\n", WFS_ARM_DEV_PATH,
           s.enabled, s.braked, s.link_ok, s.fault);

    wfs_arm_state_t st;
    memset(&st, 0, sizeof st);
    uint32_t accepted = 0, rejected = 0, unanswered = 0, faulted = 0;
    uint32_t *rtt_us = calloc(n_cmds + 1u, sizeof *rtt_us);    /* a test tool: allocation is fine */
    uint32_t n_rtt = 0;
    for (uint32_t i = 1; i <= n_cmds; i++) {
        wfs_arm_cmd_t c;
        make_hold(&c, i);
        uint64_t t0 = now_us();
        if (write(fd, &c, sizeof c) != (ssize_t)sizeof c) {
            if (rejected++ == 0) {
                printf("armprobe: command %u refused: %s\n", i, strerror(errno));
            }
            continue;
        }
        accepted++;
        if (wait_state(fd, i, &st) != 0) {
            unanswered++;
            continue;
        }
        if (rtt_us != NULL) {
            rtt_us[n_rtt++] = (uint32_t)(now_us() - t0);
        }
        faulted += (st.flags & WFS_ARM_F_FAULT) != 0;
    }
    double worst = 0.0;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        worst = fmax(worst, fabs(st.q[j] - WFS_ARM_PARK_Q[j]));
    }
    printf("armprobe: %u commands accepted, %u refused, %u without a state; last state tick %u, "
           "flags 0x%x, worst |q - park| %.3e rad\n", accepted, rejected, unanswered, st.tick,
           st.flags, worst);
    if (rtt_us != NULL && n_rtt > 0) {
        qsort(rtt_us, n_rtt, sizeof *rtt_us, cmp_u32);
        printf("armprobe: round trip over %u commands (this machine's clock): min %u us, median "
               "%u us, max %u us; %u of the states carried FAULT\n", n_rtt, rtt_us[0],
               rtt_us[n_rtt / 2], rtt_us[n_rtt - 1], faulted);
    }
    free(rtt_us);
    if (devctl(fd, WFS_ARM_DCMD_STATUS, &s, sizeof s, NULL) == EOK) {
        printf("armprobe: status at the end: enabled %u, braked %u, link_ok %u, fault %u, "
               "rejected %u, link_age_ms %u\n", s.enabled, s.braked, s.link_ok, s.fault,
               s.rejected, s.link_age_ms);
    }
    close(fd);
    return rejected == 0 && unanswered == 0 && st.tick == n_cmds ? 0 : 1;
}
