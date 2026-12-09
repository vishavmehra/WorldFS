/* tests/contracts/target/armpoke.c -- a test process that writes bad commands to /dev/arm0.
 * Used only by c_driver_limits.sh (I-5). It is built for the target with qcc; it is NOT part of
 * the host build (<devctl.h> is a QNX header), so `make host-test` never compiles it.
 *
 *   armpoke send CLASS    writes one wfs_arm_cmd_t that breaks exactly one rule; prints
 *                         "OK" if the driver took it or "ERR <ENAME>" with the errno
 *   armpoke status        prints "OK rejected=<n> enabled=<0|1> braked=<0|1> fault=<0|1>"
 *
 * CLASS: pos tau grip_open grip_force nan badtype badversion badmode short
 * The expected errno is the driver's own rule (qnx/armdrv/limits.h): ERANGE for a limit or a
 * value that is not finite, EINVAL for a malformed message. The calling script checks it.
 *
 * VERIFY IN QNX 8.0: the device path, and that a plain write() of one wfs_arm_cmd_t is how the
 * driver takes a command (technical-doc 6.2). VERIFY IN QNX 8.0: the status devctl below equals
 * WFS_ARM_DCMD_STATUS and wfs_arm_status_t of qnx/armdrv/arm_dcmd.h (draft branch), which is not
 * on main; keep the two in step. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "arm_limits.gen.h"
#include "ipc.h"

typedef struct {                   /* must equal wfs_arm_status_t of qnx/armdrv/arm_dcmd.h */
    uint32_t enabled, braked, link_ok, fault, rejected, last_reason, link_age_ms, _pad0;
} status_t;
#define DCMD_STATUS __DIOF(_DCMD_MISC, 0xA4, status_t)      /* VERIFY IN QNX 8.0: 0xA4 is free */

static const char *ename(int e) {
    switch (e) {
    case ERANGE: return "ERANGE";
    case EINVAL: return "EINVAL";
    case EBUSY: return "EBUSY";
    case EACCES: return "EACCES";
    case EPERM: return "EPERM";
    case EIO: return "EIO";
    default: return "EOTHER";
    }
}

static int build(const char *cls, wfs_arm_cmd_t *c, size_t *len) {
    memset(c, 0, sizeof *c);
    c->hdr.type = WFS_MSG_ARM_CMD;
    c->hdr.version = WFS_IPC_VERSION;
    c->mode = WFS_ARM_MODE_POSITION;
    c->grip_target_m = 0.04;
    c->grip_force_n = 10.0;
    *len = sizeof *c;
    if (strcmp(cls, "pos") == 0) c->val[0] = WFS_ARM_Q_MAX[0] + 1.0;
    else if (strcmp(cls, "tau") == 0) { c->mode = WFS_ARM_MODE_TORQUE; c->val[0] = WFS_ARM_TAU_MAX[0] + 50.0; }
    else if (strcmp(cls, "grip_open") == 0) c->grip_target_m = WFS_ARM_GRIP_MAX_M + 0.05;
    else if (strcmp(cls, "grip_force") == 0) c->grip_force_n = WFS_ARM_GRIP_FORCE_N + 50.0;
    else if (strcmp(cls, "nan") == 0) c->val[1] = 0.0 / 0.0;
    else if (strcmp(cls, "badtype") == 0) c->hdr.type = (uint16_t)(WFS_MSG_ARM_CMD + 1);
    else if (strcmp(cls, "badversion") == 0) c->hdr.version = (uint16_t)(WFS_IPC_VERSION + 1);
    else if (strcmp(cls, "badmode") == 0) c->mode = WFS_ARM_MODE_POSITION + 1;
    else if (strcmp(cls, "short") == 0) *len = sizeof *c - 8;
    else return -1;
    return 0;
}

int main(int argc, char **argv) {
    int fd = open("/dev/arm0", O_RDWR);
    if (fd < 0) { printf("ERR %s open\n", ename(errno)); return 1; }
    if (argc == 2 && strcmp(argv[1], "status") == 0) {
        status_t s;
        int rc = devctl(fd, DCMD_STATUS, &s, sizeof s, NULL);
        if (rc != 0) { printf("ERR %s devctl\n", ename(rc)); return 1; }
        printf("OK rejected=%u enabled=%u braked=%u fault=%u\n", (unsigned)s.rejected,
               (unsigned)s.enabled, (unsigned)s.braked, (unsigned)s.fault);
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "send") == 0) {
        wfs_arm_cmd_t c;
        size_t len;
        if (build(argv[2], &c, &len) != 0) { printf("ERR USAGE class\n"); return 2; }
        if (write(fd, &c, len) < 0) { printf("ERR %s\n", ename(errno)); return 1; }
        printf("OK\n");
        return 0;
    }
    printf("ERR USAGE armpoke send CLASS | status\n");
    return 2;
}
