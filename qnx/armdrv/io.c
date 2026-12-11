/* qnx/armdrv/io.c -- read, write and devctl handlers of /dev/arm0. UNVERIFIED DRAFT.
 *
 * read    one wfs_arm_state_t (flags merged with the driver's own bits)
 * write   one wfs_arm_cmd_t, validated by limits.c, forwarded to the plant
 * devctl  WFS_ARM_DCMD_* (arm_dcmd.h)
 * errno of a refused write: EINVAL malformed, ERANGE over a limit, EBUSY disabled or braked,
 * EIO link down (technical-doc 6.2).
 */
#include <errno.h>
#include <math.h>
#include <string.h>

#include "armdrv.h"
#include "silence.h"

/* True when every number the driver would copy into a hold command is finite (the same fields
 * as law_state_finite in ctrl/law.c, kept here so the driver does not link the controller). */
static int state_finite(const wfs_arm_state_t *s) {
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        if (!isfinite(s->q[i]) || !isfinite(s->qd[i])) return 0;
    }
    return isfinite(s->grip_m) != 0;
}

static uint32_t own_flags(const armdrv_ctx_t *ctx) {
    uint32_t f = armdrv_limits_state_flags(&ctx->lim);
    if (ctx->enabled) f |= WFS_ARM_F_ENABLED;
    if (ctx->braked) f |= WFS_ARM_F_BRAKED;
    if (ctx->fault) f |= WFS_ARM_F_FAULT;
    return f;
}

/* The state to serve: the plant's latest, or an empty one marked FAULT before the first. */
static void current_state(armdrv_ctx_t *ctx, wfs_arm_state_t *out) {
    uint32_t age_ms = 0;
    if (arm_link_latest(&ctx->link, out, &age_ms) != 0) {
        memset(out, 0, sizeof *out);
        wfs_hdr_init(&out->hdr, WFS_MSG_ARM_STATE, 0);
        out->flags = WFS_ARM_F_FAULT;
    } else if (age_ms > arm_link_timeout_ms(&ctx->link)) {
        out->flags |= WFS_ARM_F_FAULT;
    }
    out->flags |= own_flags(ctx);
}

static int arm_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb) {
    armdrv_ctx_t *ctx = ocb->attr->ctx;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_read_verify.html): iofunc_read_verify() signature and its use with a NULL nonblock out
    int status = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (status != EOK) return status;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/read_write_Sample_IO_READ.html): _IO_XTYPE_MASK / _IO_XTYPE_NONE names for rejecting extended reads
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (msg->i.nbytes < sizeof(wfs_arm_state_t)) return EMSGSIZE;   /* records are whole */

    wfs_arm_state_t st;
    current_state(ctx, &st);
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/r/resmgr_msgwrite.html): resmgr_msgwrite(ctp, buf, size, offset) copies to the client now
    if (resmgr_msgwrite(ctp, &st, sizeof st, 0) != (int)sizeof st) return EIO;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/read_write_RETURNandREPLY.html): _IO_SET_READ_NBYTES and _RESMGR_NPARTS(0) report the bytes read
    _IO_SET_READ_NBYTES(ctp, sizeof st);
    return _RESMGR_NPARTS(0);
}

static int arm_write(resmgr_context_t *ctp, io_write_t *msg, iofunc_ocb_t *ocb) {
    armdrv_ctx_t *ctx = ocb->attr->ctx;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_write_verify.html): iofunc_write_verify() signature
    int status = iofunc_write_verify(ctp, msg, ocb, NULL);
    if (status != EOK) return status;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/read_write_Sample_IO_READ.html): _IO_XTYPE_MASK / _IO_XTYPE_NONE names for rejecting extended writes
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (msg->i.nbytes != sizeof(wfs_arm_cmd_t)) return EMSGSIZE;

    wfs_arm_cmd_t cmd;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/r/resmgr_msgread.html): resmgr_msgread(ctp, buf, size, offset): data follows io_write_t
    if (resmgr_msgread(ctp, &cmd, sizeof cmd, sizeof msg->i) != (int)sizeof cmd) return EIO;

    if (!ctx->enabled || ctx->braked) return EBUSY;

    wfs_arm_state_t st;
    uint32_t age_ms = 0;
    int have_state = arm_link_latest(&ctx->link, &st, &age_ms) == 0;
    /* limits.h: armdrv_limits_check refuses a non-finite state as NOT_FINITE without saying
     * whether command or state was bad. Here the driver knows, and a bad state is a fault. */
    if (have_state && !state_finite(&st)) ctx->fault = 1;
    armdrv_lim_e why = armdrv_limits_check(&ctx->lim, &cmd, have_state ? &st : NULL);
    if (why != ARMDRV_LIM_OK) return armdrv_limits_errno(why);
    if (arm_link_send_cmd(&ctx->link, &cmd) != 0) return EIO;

    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/read_write_Sample_IO_WRITE.html): _IO_SET_WRITE_NBYTES reports the bytes written
    _IO_SET_WRITE_NBYTES(ctp, sizeof cmd);
    return _RESMGR_NPARTS(0);
}

static void fill_status(armdrv_ctx_t *ctx, wfs_arm_status_t *s) {
    wfs_arm_state_t st;
    uint32_t age_ms = UINT32_MAX;
    int have = arm_link_latest(&ctx->link, &st, &age_ms) == 0;
    memset(s, 0, sizeof *s);
    s->enabled = (uint32_t)ctx->enabled;
    s->braked = (uint32_t)ctx->braked;
    s->fault = (uint32_t)ctx->fault;
    s->link_ok = have && age_ms <= arm_link_timeout_ms(&ctx->link);
    s->rejected = ctx->lim.rejected;
    s->last_reason = (uint32_t)ctx->lim.last_reason;
    s->link_age_ms = age_ms;
}

static void brake_now(armdrv_ctx_t *ctx) {
    if (!ctx->braked) ctx->brake_hold_valid = 0;   /* a new brake holds where the arm is now */
    ctx->braked = 1;
    armdrv_watchdog_tick(ctx);       /* send the first hold command without waiting a period */
}

static int arm_devctl(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb) {
    armdrv_ctx_t *ctx = ocb->attr->ctx;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_devctl_default.html): iofunc_devctl_default() returns _RESMGR_DEFAULT for unknown dcmds
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT) return status;

    size_t nbytes = 0;
    switch (msg->i.dcmd) {
    case WFS_ARM_DCMD_ENABLE:
        /* Which process may re-enable is a policy question: the security policy lets only
         * wfs-ctrl and wfs-safety open the device (I-4); telling them apart is not done here. */
        ctx->enabled = 1;
        ctx->braked = 0;
        arm_link_enable(&ctx->link);     /* servos: run the start-up again if the arm needs it */
        break;
    case WFS_ARM_DCMD_DISABLE:
        ctx->enabled = 0;
        brake_now(ctx);
        break;
    case WFS_ARM_DCMD_BRAKE:
        brake_now(ctx);
        break;
    case WFS_ARM_DCMD_PING:
        ctx->last_ping_ns = sim_backend_now_ns();
        break;
    case WFS_ARM_DCMD_STATUS: {
        wfs_arm_status_t s;
        fill_status(ctx, &s);
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/messages_Sample_IO_DEVCTL.html)
        // The 8.0 sample names _IO_OUTPUT_PAYLOAD(msg) as the reply data area and returns with
        // _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o) + nbytes). The first draft used _DEVCTL_DATA,
        // which no fetched 8.0 page mentions.
        memcpy(_IO_OUTPUT_PAYLOAD(msg), &s, sizeof s);
        nbytes = sizeof s;
        break;
    }
    default:
        return ENOSYS;
    }
    memset(&msg->o, 0, sizeof msg->o);
    msg->o.nbytes = (int32_t)nbytes;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/messages_Sample_IO_DEVCTL.html)
    // Same page: return(_RESMGR_PTR(ctp, &msg->o, sizeof(msg->o) + nbytes));
    return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o + nbytes);
}

void armdrv_io_init(resmgr_connect_funcs_t *connect_funcs, resmgr_io_funcs_t *io_funcs) {
    (void)connect_funcs;                    /* open, close and stat stay the library defaults */
    io_funcs->read = arm_read;
    io_funcs->write = arm_write;
    io_funcs->devctl = arm_devctl;
}

void armdrv_watchdog_tick(armdrv_ctx_t *ctx) {
    wfs_arm_state_t st;
    uint32_t age_ms = 0;
    int have = arm_link_latest(&ctx->link, &st, &age_ms) == 0;
    /* A state with a NaN or an infinity is a fault AND is never the source of a hold command
     * (limits.h): copying it would put the NaN into the motors' target. The fault reaches
     * wfs-safety through WFS_ARM_F_FAULT in the state it reads, and safety owns the stop. */
    int finite = have && state_finite(&st);
    ctx->fault = !have || !finite || age_ms > arm_link_timeout_ms(&ctx->link);

    /* The monitor is only enforced once it has been heard (start-up order: driver first). */
    if (ctx->last_ping_ns != 0) {
        /* A check that comes half the window late is the driver's own stall: its queue holds the
         * keep-alives. The window starts again instead of braking (silence.h). */
        uint64_t now = sim_backend_now_ns();
        ctx->last_ping_ns = armdrv_silence_base(now, ctx->last_check_ns, ctx->last_ping_ns);
        ctx->last_check_ns = now;
        uint64_t silent = now - ctx->last_ping_ns;
        if (silent > (uint64_t)WFS_SAFE_DRV_SILENCE_MS * 1000000ULL) ctx->braked = 1;
    }
    if (!ctx->braked) ctx->brake_hold_valid = 0;   /* the next brake takes a new target */
    if (ctx->braked && finite) {
        /* The target is where the arm was when the brake came on, taken once and kept until the
         * brake is released. Re-aiming it at the measured position on every tick (what this did
         * before) lets a gravity-loaded arm sag: against the simulated plant, in QEMU on the
         * laptop, q[3] went from -2.82 rad to its limit (-3.07) within 28 s of boot and the stop
         * could not be cleared again (wfs-safety: joint inside the 0.05 rad margin). */
        if (!ctx->brake_hold_valid) {
            /* -1: the state has a NaN or an infinity after all (the finite guard above is the
             * first line, this the second); the target is all zero and is not sent. A fault, to
             * wfs-safety. */
            if (armdrv_limits_hold_cmd(&st, &ctx->brake_hold) == 0) ctx->brake_hold_valid = 1;
            else ctx->fault = 1;
        }
        if (ctx->brake_hold_valid && arm_link_send_cmd(&ctx->link, &ctx->brake_hold) == 0) {
            ctx->hold_sent++;
            /* The next command is compared with what the motors really got (limits.h). */
            armdrv_limits_note_sent(&ctx->lim, &ctx->brake_hold);
        }
    }
}
