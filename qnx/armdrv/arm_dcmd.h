/* qnx/armdrv/arm_dcmd.h -- the device commands of /dev/arm0 (technical-doc 6.2).
 *
 * UNVERIFIED DRAFT. Included by wfs-armdrv, wfs-ctrl and wfs-safety only (invariant I-4: the
 * path below appears in no other process; c_single_door greps for it). The command codes are
 * built with the __DIO* macros of <devctl.h> (on the include allowlist since lane L9), so they
 * carry their data direction and size.
 *
 * Docs, SDP 8.0 devctl page (https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/d/devctl.html):
 *   headers <sys/types.h> <unistd.h> <devctl.h>;
 *   int devctl(int filedes, int dcmd, void *dev_data_ptr, size_t n_bytes, int *dev_info_ptr);
 *   __DIOF(class, cmd, data) "Get information from the device." (data comes back to the caller)
 *   __DION(class, cmd)       "Send a command with no associated data."
 *   __DIOT(class, cmd, data) "Pass information to the device."
 *   __DIOTF(class, cmd, data) both ways;  _DCMD_MISC "Miscellaneous commands."
 *   "The size of the structure that's passed as the last field ... must be less than 2^14".
 * The page does not say which command numbers a user may choose or whether a number collides
 * with a standard _DCMD_MISC command; that is the VERIFY below.
 */
#ifndef WFS_ARM_DCMD_H
#define WFS_ARM_DCMD_H

#include <devctl.h>
#include <stddef.h>
#include <stdint.h>

#define WFS_ARM_DEV_PATH "/dev/arm0"

/* Reply body of WFS_ARM_DCMD_STATUS. Fixed width, no padding surprises. Defined first: __DIOF
 * takes its size. */
typedef struct {
    uint32_t enabled;
    uint32_t braked;
    uint32_t link_ok;        /* 1 when the plant answered within WFS_ARM_LINK_TIMEOUT_MS */
    uint32_t fault;
    uint32_t rejected;       /* commands rejected by limits.c since start */
    uint32_t last_reason;    /* armdrv_lim_e of the latest rejection      */
    uint32_t link_age_ms;
    uint32_t _pad0;
} wfs_arm_status_t;

_Static_assert(sizeof(wfs_arm_status_t) == 32, "wfs_arm_status_t size");

// VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/d/devctl.html): __DION(_DCMD_MISC, n) and __DIOF(_DCMD_MISC, n, type) build the codes; NOT in the docs: that command numbers 0xA1..0xA5 of _DCMD_MISC are free of a standard command
#define WFS_ARM_DCMD_ENABLE   __DION(_DCMD_MISC, 0xA1)   /* clear the brake latch, accept commands */
#define WFS_ARM_DCMD_DISABLE  __DION(_DCMD_MISC, 0xA2)   /* stop accepting commands, hold position */
#define WFS_ARM_DCMD_BRAKE    __DION(_DCMD_MISC, 0xA3)   /* latch the brake: hold position         */
#define WFS_ARM_DCMD_STATUS   __DIOF(_DCMD_MISC, 0xA4, wfs_arm_status_t)   /* returns the status */
#define WFS_ARM_DCMD_PING     __DION(_DCMD_MISC, 0xA5)   /* monitor keep-alive (WFS_SAFE_DRV_SILENCE_MS) */

#endif /* WFS_ARM_DCMD_H */
