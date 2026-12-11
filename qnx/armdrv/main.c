/* qnx/armdrv/main.c -- wfs-armdrv: the resource manager for /dev/arm0. PROTECTED. UNVERIFIED.
 *
 * The only door to the arm (invariant I-4). Start-up order step 1 (technical-doc 7.3). One
 * resource-manager thread plus the link's own thread: the plant link's receive thread
 * (sim_backend.c) or the serial servo bus thread (hw_backend.c). A timer pulse drives the
 * watchdog: link timeout, monitor silence, hold command while braked.
 *
 * Usage: wfs-armdrv [--loopback | --hw]
 *        --loopback: simulated loopback arm, no plant (technical-doc 8)
 *        --hw:       the serial servos of the real arm instead of the plant (P1-13)
 * Environment: WFS_HOST_ADDR (required unless --loopback or --hw), WFS_PLANT_CMD_PORT,
 *              WFS_PLANT_STATE_PORT (docs/env.template.md);
 *              with --hw: WFS_ARM_TTY (default WFS_HW_TTY_DEFAULT) and WFS_ARM_CAL (default
 *              WFS_HW_CAL_DEFAULT), the serial port and the calibration file
 */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/siginfo.h>
#include <sys/stat.h>
#include <time.h>

#include "armdrv.h"
#include "fixed_chan.h"
#include "prio.h"

/* CONFIG-REQUEST: watchdog runs this many times per WFS_SAFE_DRV_SILENCE_MS */
#define WFS_ARMDRV_WD_DIV    4

static armdrv_ctx_t ctx;
static struct arm_device dev;

/* Start-up only: say why the process cannot start, on the console it was started from. This
 * process has no message to write after start-up, so it does not use the system logger.
 * c_rt_forbidden_calls waives only this line. */
static void startup_fail(const char *why) {
    fprintf(stderr, "wfs-armdrv: cannot start: %s\n", why);  /* rt-startup-only */
}

static int on_watchdog(message_context_t *mctp, int code, unsigned flags, void *handle) {
    (void)mctp; (void)code; (void)flags;
    armdrv_watchdog_tick(handle);
    return 0;
}

static int start_watchdog(dispatch_t *dpp) {
    struct sigevent ev;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/message_connect.html): message_connect(dpp, MSG_FLAG_SIDE_CHANNEL) gives a coid that delivers
    // pulses to this dispatch handle
    int coid = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL);
    if (coid == -1) return -1;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/p/pulse_attach.html): pulse_attach() with MSG_FLAG_ALLOC_PULSE returns the code it allocated
    // (so the code is not chosen here), and the handler signature is
    // int (*)(message_context_t *, int code, unsigned flags, void *handle)
    int code = pulse_attach(dpp, MSG_FLAG_ALLOC_PULSE, 0, on_watchdog, &ctx);
    if (code == -1) return -1;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/s/sigevent.html): SIGEV_PULSE_INIT argument order and SIGEV_PULSE_PRIO_INHERIT
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, code, 0);
    timer_t tid;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/timer_create.html): timer_create() with a SIGEV_PULSE event
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) != 0) return -1;
    struct itimerspec its;
    memset(&its, 0, sizeof its);
    its.it_value.tv_nsec = (WFS_SAFE_DRV_SILENCE_MS / WFS_ARMDRV_WD_DIV) * 1000000L;
    its.it_interval = its.it_value;
    return timer_settime(tid, 0, &its, NULL);
}

/* The serial servos. hw_backend_open prints nothing and says why in a buffer. The bus thread
 * it starts takes this thread's SCHED_FIFO priority, so this runs after the priority is set. */
static int open_hw_link(void) {
    const char *tty = getenv("WFS_ARM_TTY");
    const char *cal = getenv("WFS_ARM_CAL");
    char why[160];
    if (tty == NULL || tty[0] == '\0') tty = WFS_HW_TTY_DEFAULT;
    if (cal == NULL || cal[0] == '\0') cal = WFS_HW_CAL_DEFAULT;
    if (hw_backend_open(&ctx.link.hwb, tty, cal, why, sizeof why) != 0) {
        startup_fail(why);
        return -1;
    }
    ctx.link.hw = 1;
    return 0;
}

static int open_link(int loopback, int hw) {
    if (hw) return open_hw_link();
    if (loopback) return sim_backend_open_loopback(&ctx.link.sim);
    const char *host = getenv("WFS_HOST_ADDR");
    const char *cmd_port = getenv("WFS_PLANT_CMD_PORT");
    const char *state_port = getenv("WFS_PLANT_STATE_PORT");
    /* No default address: the old fallback 10.0.2.2 is the machine QEMU runs on (WSL), not the
     * plant, so a run without the variable would talk to the wrong host and look healthy. */
    if (host == NULL || host[0] == '\0') {
        startup_fail("WFS_HOST_ADDR is not set: it must hold the plant's address "
                     "(wfs-start exports it from WFS_HOST_IP in wfs.conf)");
        return -1;
    }
    if (sim_backend_open(&ctx.link.sim, host,
                         (uint16_t)(cmd_port ? atoi(cmd_port) : WFS_ARM_PLANT_CMD_PORT),
                         (uint16_t)(state_port ? atoi(state_port) : WFS_ARM_PLANT_STATE_PORT))
        != 0) {
        startup_fail("cannot open the plant link (address, bind or thread)");
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    int loopback = argc > 1 && strcmp(argv[1], "--loopback") == 0;
    int hw = argc > 1 && strcmp(argv[1], "--hw") == 0;

    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = WFS_PRIO_ARMDRV;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.prog/topic/overview_Priority_range.html): SCHED_FIFO at WFS_PRIO_ARMDRV is allowed for our uid (U-07)
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) {
        startup_fail("cannot set the SCHED_FIFO priority");
        return EXIT_FAILURE;
    }

    armdrv_limits_init(&ctx.lim);
    if (open_link(loopback, hw) != 0) return EXIT_FAILURE;      /* open_link said why */
    dev.ctx = &ctx;

    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/d/dispatch_create.html): dispatch_create() returns NULL on failure
    dispatch_t *dpp = wfs_dispatch_create_fixed(0);   /* keeps WFS_PRIO_ARMDRV (fixed_chan.h) */
    if (dpp == NULL) return EXIT_FAILURE;

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    resmgr_connect_funcs_t connect_funcs;
    resmgr_io_funcs_t io_funcs;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_func_init.html): iofunc_func_init() with the _RESMGR_*_NFUNCS counts
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    armdrv_io_init(&connect_funcs, &io_funcs);
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_attr_init.html): iofunc_attr_init(attr, mode, dir, client) argument list
    iofunc_attr_init(&dev.attr, S_IFCHR | 0660, NULL, NULL);

    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/r/resmgr_attach.html): resmgr_attach() arguments for a character device under /dev
    if (resmgr_attach(dpp, &rattr, WFS_ARM_DEV_PATH, _FTYPE_ANY, 0, &connect_funcs, &io_funcs,
                      &dev) == -1) {
        startup_fail("cannot attach " WFS_ARM_DEV_PATH);
        return EXIT_FAILURE;
    }
    if (start_watchdog(dpp) != 0) {
        startup_fail("cannot start the watchdog timer");
        return EXIT_FAILURE;
    }

    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/d/dispatch_block.html)
    // Docs: dispatch_block() returns NULL on error, for example when a signal interrupts
    // MsgReceive(), and "the old context pointer is still valid". The first draft overwrote the
    // context with NULL and left the loop, so one stray signal would have ended the only door to
    // the arm.
    dispatch_context_t *dctp = dispatch_context_alloc(dpp);
    if (dctp == NULL) return EXIT_FAILURE;
    for (;;) {
        dispatch_context_t *next = dispatch_block(dctp);
        if (next == NULL) {
            if (errno == EINTR) continue;
            break;
        }
        dctp = next;
        dispatch_handler(dctp);
    }
    return EXIT_FAILURE;
}
