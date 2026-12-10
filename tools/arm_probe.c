/* tools/arm_probe.c -- guest-side client of the arm device, for the QEMU run of wfs-armdrv --hw.
 *
 * It does what wfs-ctrl and wfs-safety do to the device and nothing else: enable it, read the
 * arm's state, send position commands, ask its status. Nothing here knows whether the driver talks
 * to the plant or to the serial servos; the run on the emulated servo board (tools/hw_qemu.sh) uses
 * it to show sync, a goal and the fault latch through the real driver.
 *
 *   arm_probe state             one state record: tick, flags, joints, gripper
 *   arm_probe status            the driver's own status (enabled, braked, link, fault, rejections)
 *   arm_probe enable            WFS_ARM_DCMD_ENABLE (clears the brake; starts the servos again if
 *                               the arm shows it needs it)
 *   arm_probe brake             WFS_ARM_DCMD_BRAKE
 *   arm_probe goal J RAD [S]    ramp joint J to RAD (radians) over S seconds (default 1), holding
 *                               every other joint where it is, then print where it ended
 *   arm_probe nudge J DRAD [S]  the same, to DRAD radians from where joint J is now
 *   arm_probe watch S           for S seconds ask the status every ~2 ms; print how old the state
 *                               was, how often the link was ok, and when the fault flag first showed
 *
 * Device path: WFS_ARM_DEV_PATH, or the environment variable WFS_ARM_DEV when set.
 * Exit 0 when the operation did what it says, 1 when it did not, 2 on a usage error.
 *
 * Build (flags as for tools/plant_probe.c; the device header is included by relative path because
 * qnx/armdrv has a limits.h that would shadow the system one under -I):
 *   qcc -Vgcc_ntox86_64 -std=gnu11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 \
 *       -Iqnx/common -o arm_probe tools/arm_probe.c -lm
 */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "ipc.h"
#include "../qnx/armdrv/arm_dcmd.h"

#define GOAL_STEP_MS     10      /* one command every 10 ms: the same tick unit as the command's tick */
#define GOAL_SETTLE_S    0.6     /* seconds to let the servos arrive after the last command */
#define WATCH_PERIOD_US  2000
#define WATCH_MAX        100000

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void sleep_ms(long ms) {
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static const char *dev_path(void) {
    const char *p = getenv("WFS_ARM_DEV");
    return (p != NULL && p[0] != '\0') ? p : WFS_ARM_DEV_PATH;
}

static int read_state(int fd, wfs_arm_state_t *st) {
    ssize_t n = read(fd, st, sizeof *st);
    if (n != (ssize_t)sizeof *st) {
        fprintf(stderr, "arm_probe: read of the state failed (%zd, errno %d)\n", n, errno);
        return -1;
    }
    return 0;
}

static int read_status(int fd, wfs_arm_status_t *s) {
    int rc = devctl(fd, WFS_ARM_DCMD_STATUS, s, sizeof *s, NULL);
    if (rc != 0) {
        fprintf(stderr, "arm_probe: status failed (errno %d)\n", rc);
        return -1;
    }
    return 0;
}

static void print_flags(uint32_t f) {
    printf("0x%x", f);
    if (f & WFS_ARM_F_ENABLED) printf(" ENABLED");
    if (f & WFS_ARM_F_BRAKED) printf(" BRAKED");
    if (f & WFS_ARM_F_FAULT) printf(" FAULT");
    if (f & WFS_ARM_F_GRIP_CONTACT) printf(" GRIP_CONTACT");
    if (f & WFS_ARM_F_REJECTED) printf(" REJECTED");
}

static void print_state(const wfs_arm_state_t *st) {
    printf("state tick=%u flags=", st->tick);
    print_flags(st->flags);
    printf("\n  q[rad]   =");
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) printf(" %8.4f", st->q[i]);
    printf("\n  grip[m]  = %.4f\n", st->grip_m);
}

static void print_status(const wfs_arm_status_t *s) {
    printf("status enabled=%u braked=%u link_ok=%u fault=%u rejected=%u last_reason=%u "
           "link_age_ms=%u\n", s->enabled, s->braked, s->link_ok, s->fault, s->rejected,
           s->last_reason, s->link_age_ms);
}

static int cmd_state(int fd) {
    wfs_arm_state_t st;
    if (read_state(fd, &st) != 0) return 1;
    print_state(&st);
    return 0;
}

static int cmd_status(int fd) {
    wfs_arm_status_t s;
    if (read_status(fd, &s) != 0) return 1;
    print_status(&s);
    return 0;
}

static int cmd_dcmd(int fd, int dcmd, const char *name) {
    int rc = devctl(fd, dcmd, NULL, 0, NULL);
    if (rc != 0) {
        fprintf(stderr, "arm_probe: %s failed (errno %d)\n", name, rc);
        return 1;
    }
    printf("%s done\n", name);
    return 0;
}

/* One position command: every joint at q except joint j at pos. tick counts GOAL_STEP_MS. */
static int send_pos(int fd, const wfs_arm_state_t *hold, int j, double pos, uint32_t tick,
                    uint32_t req) {
    wfs_arm_cmd_t c;
    memset(&c, 0, sizeof c);
    wfs_hdr_init(&c.hdr, WFS_MSG_ARM_CMD, req);
    c.tick = tick;
    c.mode = WFS_ARM_MODE_POSITION;
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) c.val[i] = hold->q[i];
    c.val[j] = pos;
    c.grip_target_m = hold->grip_m;
    c.grip_force_n = 5.0;
    ssize_t n = write(fd, &c, sizeof c);
    if (n != (ssize_t)sizeof c) {
        fprintf(stderr, "arm_probe: command at tick %u refused (errno %d: %s)\n", tick, errno,
                strerror(errno));
        return -1;
    }
    return 0;
}

static int cmd_goal(int fd, int j, double target, double seconds, int relative) {
    wfs_arm_state_t st0, st1;
    if (j < 0 || j >= WFS_ARM_NJOINTS || !isfinite(target) || !(seconds > 0.0) || seconds > 30.0) {
        fprintf(stderr, "arm_probe: goal needs a joint 0..%d, a finite angle and 0 < S <= 30\n",
                WFS_ARM_NJOINTS - 1);
        return 2;
    }
    if (read_state(fd, &st0) != 0) return 1;
    if (relative) target += st0.q[j];
    printf("goal: joint %d from %.4f to %.4f rad over %.2f s\n", j, st0.q[j], target, seconds);
    uint32_t req = 1, tick = 0;
    if (send_pos(fd, &st0, j, st0.q[j], tick, req++) != 0) return 1;     /* the baseline: hold */
    int steps = (int)ceil(seconds * 1000.0 / GOAL_STEP_MS);
    for (int k = 1; k <= steps; k++) {
        double f = (double)k / (double)steps;
        sleep_ms(GOAL_STEP_MS);
        tick += GOAL_STEP_MS;
        if (send_pos(fd, &st0, j, st0.q[j] + (target - st0.q[j]) * f, tick, req++) != 0) return 1;
    }
    sleep_ms((long)(GOAL_SETTLE_S * 1000.0));
    if (read_state(fd, &st1) != 0) return 1;
    print_state(&st1);
    double err = st1.q[j] - target;
    printf("goal: joint %d ended %.4f rad, target %.4f, error %+.4f rad (%s)\n", j, st1.q[j], target,
           err, (st1.flags & WFS_ARM_F_FAULT) ? "FAULT flag set" : "no fault flag");
    return (fabs(err) < 0.01 && !(st1.flags & WFS_ARM_F_FAULT)) ? 0 : 1;
}

static int cmd_watch(int fd, double seconds) {
    static uint32_t age[WATCH_MAX];
    int n = 0, not_ok = 0, fault_n = 0, fault_fresh = 0;
    double t_fault = -1.0, t0 = now_s();
    uint32_t fault_mask_seen = 0;
    wfs_arm_state_t st;
    if (!(seconds > 0.0) || seconds > 600.0) {
        fprintf(stderr, "arm_probe: watch needs 0 < S <= 600\n");
        return 2;
    }
    while (now_s() - t0 < seconds && n < WATCH_MAX) {
        wfs_arm_status_t s;
        if (read_status(fd, &s) != 0) return 1;
        if (read_state(fd, &st) != 0) return 1;
        age[n++] = s.link_age_ms;
        if (!s.link_ok) not_ok++;
        if (st.flags & WFS_ARM_F_FAULT) {
            fault_n++;
            /* a FAULT flag on a state that is fresh is the servos' (or the bus's), not a late reply */
            if (s.link_age_ms <= WFS_ARM_LINK_TIMEOUT_MS) fault_fresh++;
            if (t_fault < 0.0) t_fault = now_s() - t0;
        }
        fault_mask_seen |= st.flags;
        struct timespec gap = { 0, WATCH_PERIOD_US * 1000L };
        nanosleep(&gap, NULL);
    }
    double el = now_s() - t0;
    qsort(age, (size_t)n, sizeof age[0], cmp_u32);
    printf("watch: %d samples in %.2f s (one per %.2f ms)\n", n, el, el * 1000.0 / n);
    printf("watch: state age ms: min %u  p50 %u  p95 %u  max %u   (the driver's limit is %d ms)\n",
           age[0], age[n / 2], age[(n * 95) / 100], age[n - 1], WFS_ARM_LINK_TIMEOUT_MS);
    printf("watch: link not ok in %d of %d samples\n", not_ok, n);
    printf("watch: flags seen ");
    print_flags(fault_mask_seen);
    if (t_fault >= 0.0) printf("; the FAULT flag first showed at %.3f s\n", t_fault);
    else printf("; the FAULT flag never showed\n");
    printf("watch: FAULT flag in %d of %d samples, %d of them with a state younger than %d ms\n",
           fault_n, n, fault_fresh, WFS_ARM_LINK_TIMEOUT_MS);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: arm_probe state | status | enable | brake | goal J RAD [S] | nudge J DRAD [S] | watch S\n");
        return 2;
    }
    int fd = open(dev_path(), O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "arm_probe: cannot open %s (errno %d: %s)\n", dev_path(), errno,
                strerror(errno));
        return 1;
    }
    const char *c = argv[1];
    int rc = 2;
    if (strcmp(c, "state") == 0) rc = cmd_state(fd);
    else if (strcmp(c, "status") == 0) rc = cmd_status(fd);
    else if (strcmp(c, "enable") == 0) rc = cmd_dcmd(fd, WFS_ARM_DCMD_ENABLE, "enable");
    else if (strcmp(c, "brake") == 0) rc = cmd_dcmd(fd, WFS_ARM_DCMD_BRAKE, "brake");
    else if ((strcmp(c, "goal") == 0 || strcmp(c, "nudge") == 0) && argc >= 4)
        rc = cmd_goal(fd, atoi(argv[2]), atof(argv[3]), argc >= 5 ? atof(argv[4]) : 1.0,
                      c[0] == 'n');
    else if (strcmp(c, "watch") == 0 && argc >= 3) rc = cmd_watch(fd, atof(argv[2]));
    else fprintf(stderr, "arm_probe: unknown or incomplete command %s\n", c);
    close(fd);
    return rc;
}
