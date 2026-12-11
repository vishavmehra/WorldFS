/* qnx/armdrv/armdrv.h -- shared declarations of wfs-armdrv's own files. UNVERIFIED DRAFT.
 *
 * The device state lives in one armdrv_ctx_t owned by main.c; the resource-manager framework
 * hands it back to every handler through the attribute structure, so no handler needs a global.
 * All handlers and the watchdog run on the single resource-manager thread: no lock is needed.
 */
#ifndef WFS_ARMDRV_H
#define WFS_ARMDRV_H

struct arm_device;               /* named in the iofunc prototypes once the macros are set */

// VERIFY IN QNX 8.0: RESMGR_HANDLE_T / IOFUNC_ATTR_T must be defined before <sys/iofunc.h> to
// extend the attribute structure, and the extended structure must start with iofunc_attr_t.
#define RESMGR_HANDLE_T struct arm_device
#define IOFUNC_ATTR_T   struct arm_device
// iofunc.h first, so RESMGR_OCB_T is iofunc_ocb_t and not the void that <sys/resmgr.h> defaults to.
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/resmgr.h>

#include "arm_dcmd.h"
#include "limits.h"
#include "arm_link.h"

typedef struct {
    arm_link_t      link;
    armdrv_limits_t lim;
    int      enabled;          /* set by WFS_ARM_DCMD_ENABLE, cleared by DISABLE               */
    int      braked;           /* latched by BRAKE, monitor silence or a dead link             */
    int      fault;            /* the plant has been silent for WFS_ARM_LINK_TIMEOUT_MS        */
    uint64_t last_ping_ns;     /* last WFS_ARM_DCMD_PING; 0 = no monitor seen yet              */
    uint64_t last_check_ns;    /* when the monitor-silence check last ran (silence.h)         */
    uint32_t hold_sent;        /* hold commands sent while braked, for the status record       */
    wfs_arm_cmd_t brake_hold;  /* the hold target taken when the brake came on (see io.c)     */
    int      brake_hold_valid; /* brake_hold is set; cleared when the brake is released        */
} armdrv_ctx_t;

struct arm_device {
    iofunc_attr_t attr;        /* must be first */
    armdrv_ctx_t *ctx;
};

/* Fill the function tables with this driver's read, write and devctl handlers. */
void armdrv_io_init(resmgr_connect_funcs_t *connect_funcs, resmgr_io_funcs_t *io_funcs);

/* Called every WFS_SAFE_DRV_SILENCE_MS / 4 from main.c's timer pulse: link timeout, monitor
 * silence, and the hold command while braked. */
void armdrv_watchdog_tick(armdrv_ctx_t *ctx);

#endif /* WFS_ARMDRV_H */
