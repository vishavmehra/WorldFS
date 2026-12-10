/* qnx/armdrv/hw_bus.c -- the policy of the servo bus: start-up, one cycle, fail-safe (pure).
 * See hw_bus.h. All I/O goes through b->io. */
#include "hw_bus.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PRESENT_BYTES 6u    /* position, speed, load: two bytes each */

void hw_bus_init(hw_bus_t *b, const hw_io_t *io, const hw_cal_set_t *cal) {
    memset(b, 0, sizeof *b);
    b->io = *io;
    b->cal = *cal;
    b->bad_ch = -1;
    hw_parser_init(&b->parser);
}

/* ---- one request and its reply -------------------------------------------------------- */

/* After a write the line may hand the host its own bytes back (hw.echo_tx). Take exactly those
 * n bytes off the input, and no more, so a fast reply behind them is not lost. */
static int swallow_echo(hw_bus_t *b, size_t n) {
    uint8_t rx[HW_FRAME_MAX];
    uint64_t t0 = b->io.now_ns(b->io.ctx);
    while (n > 0) {
        uint64_t used = b->io.now_ns(b->io.ctx) - t0;
        if (used >= (uint64_t)WFS_HW_REPLY_TIMEOUT_US * 1000u) return HW_E_TIMEOUT;
        uint32_t left_us = (uint32_t)(((uint64_t)WFS_HW_REPLY_TIMEOUT_US * 1000u - used) / 1000u);
        int got = b->io.read(b->io.ctx, rx, n < sizeof rx ? n : sizeof rx, left_us);
        if (got < 0) return HW_E_IO;
        if (got == 0) return HW_E_TIMEOUT;
        n -= (size_t)got;
    }
    return HW_OK;
}

static int send_frame(hw_bus_t *b, const uint8_t *buf, size_t n) {
    if (b->io.drain != NULL) b->io.drain(b->io.ctx);
    if (b->io.write(b->io.ctx, buf, n) != (int)n) {
        b->st.io_errors++;
        return HW_E_IO;
    }
    if (b->cal.prof.echo_tx) {
        int r = swallow_echo(b, n);
        if (r != HW_OK) {
            b->st.timeouts++;
            return r;
        }
    }
    return HW_OK;
}

/* Wait for a good frame from servo `id`. Frames from other ids are skipped; a frame with a bad
 * checksum or length ends the wait, because the reply it replaced will not come again. */
static int recv_frame(hw_bus_t *b, uint8_t id) {
    uint8_t rx[32];
    const uint64_t budget_ns = (uint64_t)WFS_HW_REPLY_TIMEOUT_US * 1000u;
    const uint64_t t0 = b->io.now_ns(b->io.ctx);
    b->parser.st = HW_P_H0;
    for (;;) {
        uint64_t used = b->io.now_ns(b->io.ctx) - t0;
        if (used >= budget_ns) {
            b->st.timeouts++;
            return HW_E_TIMEOUT;
        }
        int n = b->io.read(b->io.ctx, rx, sizeof rx, (uint32_t)((budget_ns - used) / 1000u));
        if (n < 0) {
            b->st.io_errors++;
            return HW_E_IO;
        }
        if (n == 0) {
            b->st.timeouts++;
            return HW_E_TIMEOUT;
        }
        for (int i = 0; i < n; i++) {
            hw_parse_e e = hw_parser_feed(&b->parser, rx[i]);
            if (e == HW_PARSE_FRAME && b->parser.id == id) return HW_OK;
            if (e == HW_PARSE_BAD_CKSUM || e == HW_PARSE_BAD_LEN) {
                b->st.bad_replies++;
                return HW_E_REPLY;
            }
        }
    }
}

static int xfer(hw_bus_t *b, uint8_t id, const uint8_t *req, size_t n) {
    if (n == 0) return HW_E_ARG;
    int r = send_frame(b, req, n);
    return r != HW_OK ? r : recv_frame(b, id);
}

/* ---- single-servo operations ---------------------------------------------------------- */

static int read_servo(hw_bus_t *b, int ch) {
    uint8_t req[HW_FRAME_MAX];
    const hw_profile_t *p = &b->cal.prof;
    uint8_t id = b->cal.ch[ch].id;
    int r = xfer(b, id, req, hw_enc_read(id, p->reg_present, PRESENT_BYTES, req, sizeof req));
    if (r != HW_OK) return r;
    if (b->parser.np != PRESENT_BYTES) {
        b->st.bad_replies++;
        return HW_E_REPLY;
    }
    uint16_t pos = hw_get_u16(b->parser.params, p->big_endian);
    if (pos > p->raw_full) {                     /* a reply that cannot be a position */
        b->st.bad_replies++;
        return HW_E_REPLY;
    }
    b->pos_raw[ch] = pos;
    b->speed_raw[ch] = hw_signmag(hw_get_u16(b->parser.params + 2, p->big_endian),
                                  p->speed_sign_bit);
    b->load_raw[ch] = hw_signmag(hw_get_u16(b->parser.params + 4, p->big_endian),
                                 p->load_sign_bit);
    b->servo_err[ch] = b->parser.err;
    if (b->parser.err != 0) {
        b->st.servo_faults++;
        if (b->state == HW_BUS_READY) b->state = HW_BUS_FAULT;
    }
    return HW_OK;
}

static int write_reg(hw_bus_t *b, int ch, uint8_t addr, const uint8_t *data, size_t n) {
    uint8_t req[HW_FRAME_MAX];
    uint8_t id = b->cal.ch[ch].id;
    size_t len = hw_enc_write(id, addr, data, n, req, sizeof req);
    int r = (len == 0) ? HW_E_ARG : send_frame(b, req, len);
    if (r != HW_OK || !b->cal.prof.ack_writes) return r;
    r = recv_frame(b, id);
    if (r != HW_OK) return r;
    return b->parser.err != 0 ? HW_E_FAULT : HW_OK;
}

static int write_u16(hw_bus_t *b, int ch, uint8_t addr, uint32_t v) {
    uint8_t d[2];
    hw_put_u16(d, (uint16_t)(v > 0xFFFFu ? 0xFFFFu : v), b->cal.prof.big_endian);
    return write_reg(b, ch, addr, d, 2);
}

/* ---- goal ----------------------------------------------------------------------------- */

static void goal_bytes(const hw_bus_t *b, const int32_t *raw, uint8_t *ids, uint8_t *data) {
    for (int i = 0; i < HW_NCH; i++) {
        ids[i] = b->cal.ch[i].id;
        hw_put_u16(data + 2 * i, (uint16_t)raw[i], b->cal.prof.big_endian);
    }
}

static int sync_goal(hw_bus_t *b, const int32_t *raw) {
    uint8_t ids[HW_NCH], data[2 * HW_NCH], frame[HW_FRAME_MAX];
    goal_bytes(b, raw, ids, data);
    size_t n = hw_enc_sync_write(b->cal.prof.reg_goal_pos, 2, ids, data, HW_NCH, frame,
                                 sizeof frame);
    return n == 0 ? HW_E_ARG : send_frame(b, frame, n);     /* a broadcast: no reply */
}

int hw_bus_set_goal(hw_bus_t *b, const wfs_arm_cmd_t *cmd) {
    int32_t raw[HW_NCH];
    uint16_t torque;
    if (b->state == HW_BUS_FAULT) return HW_E_FAULT;
    if (b->state != HW_BUS_READY) return HW_E_STATE;
    int r = hw_cal_cmd_to_raw(&b->cal, cmd, raw, &torque);
    if (r != HW_OK) {
        b->st.refused++;
        return r;
    }
    memcpy(b->goal_raw, raw, sizeof raw);
    b->torque_goal = torque;
    b->grip_cmd_m = cmd->grip_target_m;
    b->tick = cmd->tick;
    b->have_goal = 1;
    return HW_OK;
}

/* ---- start-up ------------------------------------------------------------------------- */

static uint32_t speed_limit_raw(const hw_bus_t *b, int ch) {
    double rate = (ch == HW_CH_GRIP) ? WFS_HW_GRIP_V_MAX_M_S : WFS_ARM_QD_MAX[ch];
    return (uint32_t)ceil(rate * b->cal.ch[ch].raw_per_unit);
}

/* Limits that hold whatever goal arrives: the servo's own speed and acceleration ceiling, and
 * a torque limit (full for a joint, the gentle grip force for the gripper). */
static int write_limits(hw_bus_t *b, int ch) {
    const hw_profile_t *p = &b->cal.prof;
    int r = HW_OK;
    if (p->reg_accel != 0) {
        uint8_t a = WFS_HW_ACCEL_RAW;
        r = write_reg(b, ch, p->reg_accel, &a, 1);
    }
    if (r == HW_OK && p->reg_goal_speed != 0) {
        r = write_u16(b, ch, p->reg_goal_speed, speed_limit_raw(b, ch));
    }
    if (r == HW_OK && p->reg_torque_limit != 0) {
        uint32_t t = p->torque_full;
        if (ch == HW_CH_GRIP) {
            double f = WFS_ARM_GRIP_FORCE_FRAGILE_N / b->cal.grip_force_full_n;
            t = (uint32_t)floor((f > 1.0 ? 1.0 : f) * p->torque_full + 0.5);
            b->torque_sent = (uint16_t)t;
        }
        r = write_u16(b, ch, p->reg_torque_limit, t);
    }
    return r;
}

static int start_fail(hw_bus_t *b, int ch, int err) {
    b->bad_ch = ch;
    b->state = HW_BUS_NEW;
    return err;
}

static int start_find(hw_bus_t *b) {
    uint8_t req[HW_FRAME_MAX];
    for (int ch = 0; ch < HW_NCH; ch++) {
        uint8_t id = b->cal.ch[ch].id;
        int r = xfer(b, id, req, hw_enc_ping(id, req, sizeof req));
        if (r == HW_E_IO) return start_fail(b, ch, r);
        if (r != HW_OK) return start_fail(b, ch, HW_E_NOSERVO);
        if (b->parser.err != 0) return start_fail(b, ch, HW_E_FAULT);
        if ((r = read_servo(b, ch)) != HW_OK) return start_fail(b, ch, r);
        if (b->servo_err[ch] != 0) return start_fail(b, ch, HW_E_FAULT);
        const hw_chan_cal_t *c = &b->cal.ch[ch];
        if (b->pos_raw[ch] < c->raw_min - WFS_HW_START_MARGIN_RAW ||
            b->pos_raw[ch] > c->raw_max + WFS_HW_START_MARGIN_RAW) {
            return start_fail(b, ch, HW_E_RANGE);
        }
    }
    return HW_OK;
}

/* The goal register of every servo must read back as the position it was just given, and no
 * servo may report an error. A broadcast has no acknowledgement: a goal that never arrived
 * would send the arm to a stale target the moment torque goes on. */
static int verify_goals(hw_bus_t *b) {
    uint8_t req[HW_FRAME_MAX];
    for (int ch = 0; ch < HW_NCH; ch++) {
        uint8_t id = b->cal.ch[ch].id;
        size_t n = hw_enc_read(id, b->cal.prof.reg_goal_pos, 2, req, sizeof req);
        int r = xfer(b, id, req, n);
        if (r != HW_OK) return start_fail(b, ch, r == HW_E_TIMEOUT ? HW_E_NOSERVO : r);
        if (b->parser.err != 0) return start_fail(b, ch, HW_E_FAULT);
        if (b->parser.np != 2) return start_fail(b, ch, HW_E_REPLY);
        int goal = hw_get_u16(b->parser.params, b->cal.prof.big_endian);
        if (abs(goal - b->pos_raw[ch]) > WFS_HW_GOAL_VERIFY_RAW) {
            return start_fail(b, ch, HW_E_REPLY);
        }
    }
    return HW_OK;
}

int hw_bus_start(hw_bus_t *b) {
    b->state = HW_BUS_NEW;
    b->bad_ch = -1;
    b->have_goal = b->last_ok = 0;
    memset(b->fail_run, 0, sizeof b->fail_run);
    memset(b->servo_err, 0, sizeof b->servo_err);
    int r = start_find(b);
    if (r != HW_OK) return r;
    for (int ch = 0; ch < HW_NCH; ch++) {
        if ((r = write_limits(b, ch)) != HW_OK) return start_fail(b, ch, r);
    }
    /* The goal of every servo becomes where it is, and only then does torque go on. */
    if ((r = sync_goal(b, b->pos_raw)) != HW_OK) return start_fail(b, -1, r);
    if ((r = verify_goals(b)) != HW_OK) return r;       /* torque is still off */
    for (int ch = 0; ch < HW_NCH; ch++) {
        uint8_t on = 1;
        if ((r = write_reg(b, ch, b->cal.prof.reg_torque_enable, &on, 1)) != HW_OK) {
            return start_fail(b, ch, r);
        }
    }
    for (int ch = 0; ch < HW_NCH; ch++) {
        if ((r = read_servo(b, ch)) != HW_OK) return start_fail(b, ch, r);
        if (b->servo_err[ch] != 0) return start_fail(b, ch, HW_E_FAULT);
    }
    memcpy(b->goal_raw, b->pos_raw, sizeof b->goal_raw);
    b->torque_goal = b->torque_sent;
    b->grip_cmd_m = hw_cal_from_raw(&b->cal.ch[HW_CH_GRIP], b->pos_raw[HW_CH_GRIP]);
    b->last_ok = 1;
    b->state = HW_BUS_READY;
    return HW_OK;
}

/* ---- one cycle ------------------------------------------------------------------------ */

static void push_goal(hw_bus_t *b) {
    if (sync_goal(b, b->goal_raw) != HW_OK) return;     /* counted as an I/O error already */
    if (b->cal.prof.reg_torque_limit != 0 && b->torque_goal != b->torque_sent &&
        write_u16(b, HW_CH_GRIP, b->cal.prof.reg_torque_limit, b->torque_goal) == HW_OK) {
        b->torque_sent = b->torque_goal;
    }
}

/* The pads hold something when the gripper is told to close, is not moving and pulls hard. A
 * heuristic with PLACEHOLDER thresholds; calibrate it on hardware (checklist). */
static int grip_contact(const hw_bus_t *b, double grip_m) {
    int32_t load = b->load_raw[HW_CH_GRIP], speed = b->speed_raw[HW_CH_GRIP];
    if (!b->have_goal || b->grip_cmd_m >= grip_m - WFS_HW_GRIP_CLOSE_TOL_M) return 0;
    int32_t need = (int32_t)(WFS_HW_GRIP_CONTACT_LOAD_FRAC * (double)b->torque_sent);
    if (need < 1) need = 1;                      /* never "contact" on a zero load */
    return abs(load) >= need && abs(speed) <= WFS_HW_GRIP_STALL_SPEED_RAW;
}

static void fill_state(const hw_bus_t *b, wfs_arm_state_t *out) {
    memset(out, 0, sizeof *out);
    wfs_hdr_init(&out->hdr, WFS_MSG_ARM_STATE, 0);
    out->tick = b->tick;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        out->q[j] = hw_cal_from_raw(&b->cal.ch[j], b->pos_raw[j]);
        out->qd[j] = hw_cal_speed_from_raw(&b->cal.ch[j], b->speed_raw[j]);
        /* out->tau stays 0: a position servo reports no joint torque (load is not N*m) */
    }
    out->grip_m = hw_cal_from_raw(&b->cal.ch[HW_CH_GRIP], b->pos_raw[HW_CH_GRIP]);
    out->flags = WFS_ARM_F_ENABLED;
    if (b->state == HW_BUS_FAULT) out->flags |= WFS_ARM_F_FAULT;
    if (grip_contact(b, out->grip_m)) out->flags |= WFS_ARM_F_GRIP_CONTACT;
}

int hw_bus_cycle(hw_bus_t *b, wfs_arm_state_t *out) {
    if (b->state != HW_BUS_READY && b->state != HW_BUS_FAULT) return HW_E_STATE;
    b->st.cycles++;
    if (b->state == HW_BUS_READY && b->have_goal && b->last_ok) push_goal(b);
    int ok = 1, dead = 0;
    for (int ch = 0; ch < HW_NCH; ch++) {
        if (read_servo(b, ch) == HW_OK) {
            b->fail_run[ch] = 0;
        } else {
            ok = 0;
            if (++b->fail_run[ch] >= WFS_HW_FAIL_MAX) dead = 1;
        }
    }
    b->last_ok = ok;
    if (dead) b->state = HW_BUS_DEAD;
    if (!ok) return HW_E_LINK;
    fill_state(b, out);
    return HW_OK;
}

size_t hw_bus_cycle_bytes(void) {
    /* per servo: a 8-byte READ request and a 12-byte reply; once: the sync write */
    return (size_t)HW_NCH * (8u + 6u + PRESENT_BYTES) + (6u + 2u + 3u * HW_NCH);
}
