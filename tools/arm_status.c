/* tools/arm_status.c -- print the status record of /dev/arm0, for the QEMU bring-up.
 *
 * Asks wfs-armdrv for WFS_ARM_DCMD_STATUS (qnx/armdrv/arm_dcmd.h) and prints the fields: enabled,
 * braked, link_ok, fault, how many commands limits.c has rejected and why, and the age of the
 * newest plant state. Opens the device read-only; the status command changes nothing.
 *
 *   arm_status            one line per field
 *
 * Reasons are the armdrv_lim_e values of qnx/armdrv/limits.h, printed as numbers and as names.
 *
 * Built by tools/mkimage.sh when the tree has qnx/armdrv/arm_dcmd.h (the draft branch). This tool
 * is not a product process: it only reads what wfs-armdrv already publishes.
 *
 * Verification against the SDK: devctl() signature as in the header comment of arm_dcmd.h
 * (the SDP 8.0 devctl page); the call itself is checked by running it in QEMU.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <devctl.h>

#include "arm_dcmd.h"

static const char *const REASON[] = { "ok", "bad message", "not finite", "position",
                                      "velocity", "torque", "rate (change per tick)", "gripper" };

int main(void) {
    int fd = open(WFS_ARM_DEV_PATH, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "arm_status: open %s: %s\n", WFS_ARM_DEV_PATH, strerror(errno));
        return 1;
    }
    wfs_arm_status_t s;
    memset(&s, 0, sizeof s);
    int rc = devctl(fd, WFS_ARM_DCMD_STATUS, &s, sizeof s, NULL);
    if (rc != 0) {
        fprintf(stderr, "arm_status: devctl STATUS: %s\n", strerror(rc));
        close(fd);
        return 1;
    }
    printf("enabled %u braked %u link_ok %u fault %u\n", s.enabled, s.braked, s.link_ok, s.fault);
    printf("rejected %u last_reason %u (%s) link_age_ms %u\n", s.rejected, s.last_reason,
           s.last_reason < sizeof REASON / sizeof REASON[0] ? REASON[s.last_reason] : "?",
           s.link_age_ms);
    close(fd);
    return 0;
}
