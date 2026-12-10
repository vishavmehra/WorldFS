// SOURCES: qnx/armdrv/hw_bus.c qnx/armdrv/hw_cal.c qnx/armdrv/hw_proto.c qnx/common/conf.c
/* tests/unit/test_armdrv_hw_bus.c -- start-up, cycle and fail-safe of the servo bus (P1-13).
 *
 * The bus talks to an emulated servo board built here from the same frame code: eight servos with a
 * register file each, an instant follower, and a switch for every fault the hardware can show:
 * a silent servo, a damaged checksum, a reply from the wrong id, a cut-off reply, an error byte,
 * a reply with an impossible position, input that arrives one byte at a time, an echoing line.
 * "Emulated device, host": the checks say the policy is right against this model, nothing more.
 * host/hwemu/ runs the same C code against a second, independent model and the MuJoCo arm. */
#include <math.h>
#include <string.h>

#include "../../qnx/armdrv/hw_bus.h"
#include "conf.h"
#include "ut.h"

#define NJ WFS_ARM_NJOINTS
#define REG_TORQUE   40
#define REG_GOAL     42
#define REG_PRESENT  56

typedef struct {
    uint8_t regs[HW_NCH][256];
    uint8_t rx[2048];
    size_t rx_n, rx_pos;
    uint8_t seen[16384];
    size_t seen_n;
    uint64_t now_ns;
    size_t chunk;                 /* most bytes one read returns; 0 = all there is */
    int echo;                     /* the line hands the host's bytes back */
    int no_ack;                   /* the servos do not answer a WRITE (return level 1) */
    int lose_sync;                /* a broadcast that never arrives */
    int silent[HW_NCH], garble[HW_NCH], wrongid[HW_NCH], trunc[HW_NCH], shortp[HW_NCH];
    int err_on_torque[HW_NCH];    /* the servo raises an error the moment torque goes on */
    uint8_t err[HW_NCH];
    int torque[HW_NCH];
    int torque_writes, sync_writes, jump_risk;
} emu_t;

static void put_reply(emu_t *f, int i, const uint8_t *params, size_t np) {
    uint8_t fr[HW_FRAME_MAX];
    if (f->silent[i]) return;
    if (f->shortp[i] && np > 2) np = 2;     /* a sound frame with too few parameters */
    size_t n = hw_enc_frame((uint8_t)(f->wrongid[i] ? i + 2 : i + 1), f->err[i], params, np, fr,
                            sizeof fr);
    if (f->garble[i] > 0) { f->garble[i]--; fr[n - 1] ^= 0x55; }
    if (f->trunc[i] > 0) { f->trunc[i]--; n -= 3; }
    memcpy(f->rx + f->rx_n, fr, n);
    f->rx_n += n;
}

/* The servo follows its goal at once when torque is on. */
static void follow(emu_t *f, int i) {
    if (f->torque[i]) memcpy(&f->regs[i][REG_PRESENT], &f->regs[i][REG_GOAL], 2);
}

static void store(emu_t *f, int i, uint8_t addr, const uint8_t *d, size_t n) {
    memcpy(&f->regs[i][addr], d, n);
    if (addr == REG_TORQUE) {
        f->torque_writes++;
        if (d[0] != 0 && memcmp(&f->regs[i][REG_GOAL], &f->regs[i][REG_PRESENT], 2) != 0) {
            f->jump_risk++;                      /* torque on with a goal that is not where it is */
        }
        f->torque[i] = d[0] != 0;
        if (d[0] != 0 && f->err_on_torque[i]) f->err[i] = 0x01;
    }
    if (addr == REG_GOAL) follow(f, i);
}

static int f_write(void *ctx, const uint8_t *b, size_t n) {
    emu_t *f = ctx;
    memcpy(f->seen + f->seen_n, b, n);
    f->seen_n += n;
    f->now_ns += 100000;
    if (f->rx_pos == f->rx_n) f->rx_pos = f->rx_n = 0;
    if (f->echo) { memcpy(f->rx + f->rx_n, b, n); f->rx_n += n; }
    uint8_t id = b[2], instr = b[4];
    const uint8_t *p = b + 5;
    size_t np = (size_t)b[3] - 2;
    if (instr == HW_INSTR_SYNC_WRITE) {
        f->sync_writes++;
        if (f->lose_sync) return (int)n;
        for (size_t k = 2; k + 1 + p[1] <= np; k += 1u + p[1]) {
            int i = (int)p[k] - 1;
            if (i >= 0 && i < HW_NCH) store(f, i, p[0], p + k + 1, p[1]);
        }
        return (int)n;
    }
    int i = (int)id - 1;
    if (i < 0 || i >= HW_NCH) return (int)n;
    if (instr == HW_INSTR_PING) put_reply(f, i, NULL, 0);
    if (instr == HW_INSTR_READ) put_reply(f, i, &f->regs[i][p[0]], p[1]);
    if (instr == HW_INSTR_WRITE) {
        store(f, i, p[0], p + 1, np - 1);
        if (!f->no_ack) put_reply(f, i, NULL, 0);
    }
    return (int)n;
}

static int f_read(void *ctx, uint8_t *buf, size_t cap, uint32_t timeout_us) {
    emu_t *f = ctx;
    size_t avail = f->rx_n - f->rx_pos;
    if (avail == 0) {
        f->now_ns += (uint64_t)timeout_us * 1000u;
        return 0;
    }
    size_t k = avail < cap ? avail : cap;
    if (f->chunk != 0 && k > f->chunk) k = f->chunk;
    memcpy(buf, f->rx + f->rx_pos, k);
    f->rx_pos += k;
    f->now_ns += (uint64_t)k * 10000u;                 /* 10 bits per byte at 1 Mbit/s */
    return (int)k;
}

static uint64_t f_now(void *ctx) { return ((emu_t *)ctx)->now_ns; }
static void f_drain(void *ctx) { emu_t *f = ctx; f->rx_pos = f->rx_n; }

static hw_cal_set_t example_cal(void) {
    char text[4096], why[96];
    hw_cal_set_t c;
    long n = conf_read_file("host/hwemu/hw_cal.example", text, sizeof text);
    CHECK(n > 0);
    CHECK_EQ_INT(hw_cal_load(&c, text, (size_t)(n > 0 ? n : 0), why, sizeof why), HW_OK);
    return c;
}

static void put_pos(emu_t *f, int i, int raw) {
    hw_put_u16(&f->regs[i][REG_PRESENT], (uint16_t)raw, 0);
    hw_put_u16(&f->regs[i][REG_GOAL], (uint16_t)raw, 0);      /* a servo that was parked here */
}

static void emu_init(emu_t *f, const hw_cal_set_t *c) {
    memset(f, 0, sizeof *f);
    for (int i = 0; i < NJ; i++) {
        double mid = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
        int32_t raw;
        CHECK_EQ_INT(hw_cal_to_raw(&c->ch[i], mid, &raw), HW_OK);
        put_pos(f, i, raw);
    }
    int32_t g;
    CHECK_EQ_INT(hw_cal_to_raw(&c->ch[HW_CH_GRIP], 0.04, &g), HW_OK);
    put_pos(f, HW_CH_GRIP, g);
}

static hw_io_t io_of(emu_t *f, int with_drain) {
    hw_io_t io = { f, f_write, f_read, f_now, with_drain ? f_drain : NULL };
    return io;
}

static wfs_arm_cmd_t mid_cmd(double dq, double grip_m, double force_n) {
    wfs_arm_cmd_t m;
    memset(&m, 0, sizeof m);
    wfs_hdr_init(&m.hdr, WFS_MSG_ARM_CMD, 5);
    m.tick = 5;
    m.mode = WFS_ARM_MODE_POSITION;
    for (int j = 0; j < NJ; j++) m.val[j] = 0.5 * (WFS_ARM_Q_MIN[j] + WFS_ARM_Q_MAX[j]) + dq;
    m.grip_target_m = grip_m;
    m.grip_force_n = force_n;
    return m;
}

static int goal_reg(const emu_t *f, int i) { return hw_get_u16(&f->regs[i][REG_GOAL], 0); }

/* ---- start-up --------------------------------------------------------------------------- */

static void test_start_is_safe_and_complete(void) {
    hw_cal_set_t c = example_cal();
    emu_t f;
    hw_bus_t b;
    emu_init(&f, &c);
    hw_io_t io = io_of(&f, 1);
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);
    CHECK_EQ_INT(b.state, HW_BUS_READY);
    CHECK_EQ_INT(f.jump_risk, 0);                 /* every goal was the position before torque on */
    CHECK_EQ_INT(f.torque_writes, HW_NCH);
    for (int i = 0; i < HW_NCH; i++) {
        CHECK_EQ_INT(f.torque[i], 1);
        CHECK_EQ_INT(f.regs[i][41], WFS_HW_ACCEL_RAW);
    }
    /* the servo's own speed ceiling is the arm's speed limit, in counts per second */
    for (int j = 0; j < NJ; j++) {
        int want = (int)ceil(WFS_ARM_QD_MAX[j] * c.ch[j].raw_per_unit);
        CHECK_EQ_INT(hw_get_u16(&f.regs[j][46], 0), want);
        CHECK_EQ_INT(hw_get_u16(&f.regs[j][48], 0), WFS_HW_TORQUE_FULL_RAW);
    }
    /* the gripper starts with the gentle force */
    CHECK_EQ_INT(hw_get_u16(&f.regs[HW_CH_GRIP][48], 0),
                 (int)floor(WFS_ARM_GRIP_FORCE_FRAGILE_N / c.grip_force_full_n *
                            WFS_HW_TORQUE_FULL_RAW + 0.5));
    CHECK_EQ_INT(b.have_goal, 0);
}

static void test_start_refuses_and_leaves_torque_off(void) {
    hw_cal_set_t c = example_cal();
    emu_t f;
    hw_bus_t b;
    hw_io_t io = io_of(&f, 1);

    for (int dead = 0; dead < HW_NCH; dead++) {          /* any one servo silent */
        emu_init(&f, &c);
        f.silent[dead] = 1;
        hw_bus_init(&b, &io, &c);
        CHECK_EQ_INT(hw_bus_start(&b), HW_E_NOSERVO);
        CHECK_EQ_INT(b.bad_ch, dead);
        CHECK_EQ_INT(b.state, HW_BUS_NEW);
        CHECK_EQ_INT(f.torque_writes, 0);                /* the arm was never energised */
        CHECK_EQ_INT(f.sync_writes, 0);
    }

    emu_init(&f, &c);                                   /* a servo that already reports an error */
    f.err[3] = 0x20;
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_E_FAULT);
    CHECK_EQ_INT(b.bad_ch, 3);
    CHECK_EQ_INT(f.torque_writes, 0);

    /* parked far outside its calibrated range */
    emu_init(&f, &c);
    put_pos(&f, 2, c.ch[2].raw_max + WFS_HW_START_MARGIN_RAW + 1);
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_E_RANGE);
    CHECK_EQ_INT(b.bad_ch, 2);
    CHECK_EQ_INT(f.torque_writes, 0);

    emu_init(&f, &c);                                   /* just inside the margin is accepted */
    put_pos(&f, 2, c.ch[2].raw_max + WFS_HW_START_MARGIN_RAW);
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);

    emu_init(&f, &c);                                   /* a position no servo can report */
    put_pos(&f, 1, 5000);
    hw_bus_init(&b, &io, &c);
    CHECK(hw_bus_start(&b) != HW_OK);
    CHECK_EQ_INT(f.torque_writes, 0);

    /* an error that only appears at torque on */
    emu_init(&f, &c);
    f.err_on_torque[5] = 1;
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_E_FAULT);
    CHECK_EQ_INT(b.bad_ch, 5);
    CHECK_EQ_INT(b.state, HW_BUS_NEW);
    CHECK_EQ_INT(f.jump_risk, 0);                        /* and it held where it was */

    c.prof.ack_writes = 0;                               /* same, with writes unanswered */
    emu_init(&f, &c);
    f.no_ack = 1;
    f.err_on_torque[5] = 1;
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_E_FAULT);
    CHECK_EQ_INT(b.bad_ch, 5);
    CHECK_EQ_INT(b.state, HW_BUS_NEW);
    c.prof.ack_writes = 1;

    emu_init(&f, &c);                                   /* the goal broadcast is lost */
    f.lose_sync = 1;                                     /* goal registers hold a stale 0 */
    for (int i = 0; i < HW_NCH; i++) hw_put_u16(&f.regs[i][REG_GOAL], 0, 0);
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_E_REPLY);
    CHECK_EQ_INT(b.bad_ch, 0);
    CHECK_EQ_INT(f.torque_writes, 0);                    /* so torque never went on */
    CHECK_EQ_INT(f.jump_risk, 0);

    emu_init(&f, &c);                                   /* a damaged ping reply */
    f.garble[4] = 1;
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_E_NOSERVO);
    CHECK_EQ_INT(f.torque_writes, 0);
}

/* ---- goals ------------------------------------------------------------------------------ */

static void test_goal_reaches_the_servos_and_state_comes_back(void) {
    hw_cal_set_t c = example_cal();
    emu_t f;
    hw_bus_t b;
    emu_init(&f, &c);
    hw_io_t io = io_of(&f, 1);
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);

    wfs_arm_cmd_t m = mid_cmd(0.1, 0.06, 12.0);
    wfs_arm_state_t st;
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_OK);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);      /* sends the goal, then reads */
    CHECK_EQ_INT(f.sync_writes, 2);                  /* one at start-up, one now */
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK(wfs_hdr_ok(&st.hdr, WFS_MSG_ARM_STATE));
    CHECK_EQ_INT(st.tick, 5);
    CHECK(st.flags & WFS_ARM_F_ENABLED);
    CHECK(!(st.flags & WFS_ARM_F_FAULT));
    for (int j = 0; j < NJ; j++) CHECK_NEAR(st.q[j], m.val[j], 1.0 / c.ch[j].raw_per_unit);
    CHECK_NEAR(st.grip_m, 0.06, 1.0 / c.ch[HW_CH_GRIP].raw_per_unit);
    for (int j = 0; j < NJ; j++) CHECK_EQ_INT(st.tau[j] == 0.0, 1);
    /* the grip force went out as a torque limit: 12 N of 25 N */
    CHECK_EQ_INT(hw_get_u16(&f.regs[HW_CH_GRIP][48], 0), 480);
    /* one clean cycle moves exactly the bytes the budget function says */
    size_t before = f.seen_n;
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    size_t sent = f.seen_n - before;                 /* requests and the sync write */
    size_t replies = (size_t)HW_NCH * 12u;
    CHECK_EQ_INT(sent + replies, hw_bus_cycle_bytes());
}

static void test_garbage_command_sends_nothing(void) {
    hw_cal_set_t c = example_cal();
    emu_t f;
    hw_bus_t b;
    emu_init(&f, &c);
    hw_io_t io = io_of(&f, 1);
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);
    wfs_arm_state_t st;
    wfs_arm_cmd_t good = mid_cmd(0.05, 0.05, 5.0), m;
    CHECK_EQ_INT(hw_bus_set_goal(&b, &good), HW_OK);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    int32_t held[HW_NCH];
    for (int i = 0; i < HW_NCH; i++) held[i] = goal_reg(&f, i);

    size_t seen = f.seen_n;
    m = mid_cmd(0.2, 0.05, 5.0); m.mode = WFS_ARM_MODE_TORQUE;
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_E_MODE);
    m = mid_cmd(0.2, 0.05, 5.0); m.val[4] = NAN;
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_E_NONFINITE);
    m = mid_cmd(0.2, 0.05, 5.0); m.val[2] = 7.0;
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_E_RANGE);
    m = mid_cmd(0.2, 0.05, 5.0); m.grip_target_m = 0.5;
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_E_RANGE);
    m = mid_cmd(0.2, 0.05, 5.0); m.hdr.version = 9;
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_E_ARG);
    CHECK_EQ_INT(f.seen_n, seen);                          /* not one byte went out */
    CHECK_EQ_INT(b.st.refused, 5);

    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);            /* the goal in force is the old one */
    for (int i = 0; i < HW_NCH; i++) CHECK_EQ_INT(goal_reg(&f, i), held[i]);
    CHECK_EQ_INT(b.tick, 5);

    hw_bus_t fresh;                                        /* not started: no motion either */
    hw_bus_init(&fresh, &io, &c);
    CHECK_EQ_INT(hw_bus_set_goal(&fresh, &good), HW_E_STATE);
    CHECK_EQ_INT(hw_bus_cycle(&fresh, &st), HW_E_STATE);
}

/* ---- cycle faults ----------------------------------------------------------------------- */

static void test_a_bad_reply_publishes_nothing_and_holds_the_goals(void) {
    hw_cal_set_t c = example_cal();
    emu_t f;
    hw_bus_t b;
    emu_init(&f, &c);
    hw_io_t io = io_of(&f, 1);
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);
    wfs_arm_state_t st, keep;
    wfs_arm_cmd_t m = mid_cmd(0.1, 0.05, 5.0);
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_OK);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);

    struct { const char *name; int *arr; } faults[] = {
        { "silent", f.silent }, { "garble", f.garble }, { "wrongid", f.wrongid },
        { "trunc", f.trunc }, { "short", f.shortp },
    };
    for (size_t k = 0; k < sizeof faults / sizeof faults[0]; k++) {
        memset(&keep, 0x5A, sizeof keep);
        st = keep;
        faults[k].arr[3] = 1;
        int sync_before = f.sync_writes;
        CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_E_LINK);
        CHECK(memcmp(&st, &keep, sizeof st) == 0);            /* the state is not touched */
        faults[k].arr[3] = 0;
        /* this cycle did send, before reading */
        CHECK_EQ_INT(f.sync_writes, sync_before + 1);
        /* the next cycle must not push goals after a bad one, then recovers */
        sync_before = f.sync_writes;
        CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
        CHECK_EQ_INT(f.sync_writes, sync_before);
        CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
        CHECK_EQ_INT(f.sync_writes, sync_before + 1);
        CHECK_EQ_INT(b.state, HW_BUS_READY);
        CHECK_EQ_INT(b.fail_run[3], 0);
        f.silent[3] = f.garble[3] = f.wrongid[3] = f.trunc[3] = f.shortp[3] = 0;
    }
    CHECK(b.st.timeouts >= 3);
    CHECK(b.st.bad_replies >= 2);
}

static void test_a_dead_bus_stops_and_restarts_only_by_handshake(void) {
    hw_cal_set_t c = example_cal();
    emu_t f;
    hw_bus_t b;
    emu_init(&f, &c);
    hw_io_t io = io_of(&f, 1);
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);
    wfs_arm_state_t st;
    wfs_arm_cmd_t m = mid_cmd(0.1, 0.05, 5.0);
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_OK);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);

    f.silent[6] = 1;
    for (int i = 0; i < WFS_HW_FAIL_MAX - 1; i++) {
        CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_E_LINK);
        CHECK_EQ_INT(b.state, HW_BUS_READY);
    }
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_E_LINK);           /* the FAIL_MAX-th */
    CHECK_EQ_INT(b.state, HW_BUS_DEAD);

    size_t seen = f.seen_n;
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_E_STATE);          /* a dead bus does no I/O */
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_E_STATE);
    CHECK_EQ_INT(f.seen_n, seen);

    CHECK_EQ_INT(hw_bus_start(&b), HW_E_NOSERVO);             /* still silent: stays down */
    CHECK_EQ_INT(b.bad_ch, 6);
    CHECK_EQ_INT(b.state, HW_BUS_NEW);
    f.silent[6] = 0;
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);                    /* back: handshake first */
    CHECK_EQ_INT(b.state, HW_BUS_READY);
    CHECK_EQ_INT(b.have_goal, 0);                             /* the old goal is not replayed */
    CHECK_EQ_INT(f.jump_risk, 0);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
}

static void test_a_servo_error_latches_a_fault(void) {
    hw_cal_set_t c = example_cal();
    emu_t f;
    hw_bus_t b;
    emu_init(&f, &c);
    hw_io_t io = io_of(&f, 1);
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);
    wfs_arm_state_t st;
    wfs_arm_cmd_t m = mid_cmd(0.1, 0.05, 5.0);
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_OK);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);

    f.err[1] = 0x04;                                          /* overheat, say */
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);               /* the state is real, flagged */
    CHECK(st.flags & WFS_ARM_F_FAULT);
    CHECK_EQ_INT(b.state, HW_BUS_FAULT);
    f.err[1] = 0;                                             /* the error clears by itself ... */
    int sync_before = f.sync_writes;
    m = mid_cmd(0.2, 0.05, 5.0);
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_E_FAULT);        /* ... the latch does not */
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK(st.flags & WFS_ARM_F_FAULT);
    CHECK_EQ_INT(f.sync_writes, sync_before);                 /* and no goal goes out */
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);                    /* a deliberate restart clears it */
    CHECK_EQ_INT(b.state, HW_BUS_READY);
}

static void test_odd_inputs(void) {
    hw_cal_set_t c = example_cal();
    emu_t f;
    hw_bus_t b;
    wfs_arm_state_t st;
    hw_io_t io = io_of(&f, 1);

    emu_init(&f, &c);                                        /* bytes arrive one at a time */
    f.chunk = 1;
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);
    wfs_arm_cmd_t m = mid_cmd(0.1, 0.05, 5.0);
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_OK);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK_NEAR(st.q[2], m.val[2], 1.0 / c.ch[2].raw_per_unit);

    emu_init(&f, &c);                                        /* an echoing line, profile says so */
    f.echo = 1;
    hw_cal_set_t ce = c;
    ce.prof.echo_tx = 1;
    hw_bus_init(&b, &io, &ce);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_OK);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK_NEAR(st.q[2], m.val[2], 1.0 / c.ch[2].raw_per_unit);

    /* the same line, profile wrong: refused */
    emu_init(&f, &c);
    f.echo = 1;
    hw_bus_init(&b, &io, &c);
    CHECK(hw_bus_start(&b) != HW_OK);
    CHECK_EQ_INT(f.torque_writes, 0);

    emu_init(&f, &c);                                        /* no drain function: still correct */
    hw_io_t nodrain = io_of(&f, 0);
    hw_bus_init(&b, &nodrain, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);

    /* a position over raw_full in a reply */
    emu_init(&f, &c);
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);
    hw_put_u16(&f.regs[0][REG_PRESENT], 0x7000, 0);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_E_LINK);
    CHECK(b.st.bad_replies >= 1);
}

static void test_grip_contact(void) {
    hw_cal_set_t c = example_cal();
    emu_t f;
    hw_bus_t b;
    wfs_arm_state_t st;
    emu_init(&f, &c);
    hw_io_t io = io_of(&f, 1);
    hw_bus_init(&b, &io, &c);
    CHECK_EQ_INT(hw_bus_start(&b), HW_OK);
    /* told to close well past its opening */
    wfs_arm_cmd_t m = mid_cmd(0.0, 0.01, 8.0);
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_OK);
    /* stalled on an object: it stays at 0.04 m, loaded, not moving */
    f.torque[HW_CH_GRIP] = 0;
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK(!(st.flags & WFS_ARM_F_GRIP_CONTACT));              /* no load yet */
    /* the threshold is a fraction of the torque limit the servo was given */
    int need = (int)(WFS_HW_GRIP_CONTACT_LOAD_FRAC * b.torque_sent);
    CHECK(need > 1);
    hw_put_u16(&f.regs[HW_CH_GRIP][REG_PRESENT + 4], (uint16_t)(need - 1), 0);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK(!(st.flags & WFS_ARM_F_GRIP_CONTACT));              /* just under: no contact */
    hw_put_u16(&f.regs[HW_CH_GRIP][REG_PRESENT + 4], (uint16_t)need, 0);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK(st.flags & WFS_ARM_F_GRIP_CONTACT);
    hw_put_u16(&f.regs[HW_CH_GRIP][REG_PRESENT + 4], (uint16_t)(0x0400 | need), 0);
    /* load of the other sign counts too */
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK(st.flags & WFS_ARM_F_GRIP_CONTACT);
    hw_put_u16(&f.regs[HW_CH_GRIP][REG_PRESENT + 2], 200, 0); /* still moving: not contact */
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK(!(st.flags & WFS_ARM_F_GRIP_CONTACT));
    hw_put_u16(&f.regs[HW_CH_GRIP][REG_PRESENT + 2], 0, 0);
    /* told to open: a load is not a grip */
    m = mid_cmd(0.0, 0.08, 8.0);
    f.torque[HW_CH_GRIP] = 1;
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_OK);
    f.torque[HW_CH_GRIP] = 0;
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK(!(st.flags & WFS_ARM_F_GRIP_CONTACT));
    /* a gentle 5 N grip lowers the torque limit; a stall at half of that is still contact, which
     * a fixed count above the limit would have missed */
    m = mid_cmd(0.0, 0.01, 5.0);
    CHECK_EQ_INT(hw_bus_set_goal(&b, &m), HW_OK);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);               /* sends the new limit */
    CHECK(b.torque_sent > 0 && b.torque_sent < 250);
    hw_put_u16(&f.regs[HW_CH_GRIP][REG_PRESENT + 4], (uint16_t)(b.torque_sent / 2), 0);
    CHECK_EQ_INT(hw_bus_cycle(&b, &st), HW_OK);
    CHECK(st.flags & WFS_ARM_F_GRIP_CONTACT);
}

static void test_wire_time_budget(void) {
    /* 8 servos: 160 bytes of read exchanges and a 32-byte sync write per cycle */
    CHECK_EQ_INT(hw_bus_cycle_bytes(), 192);
    double wire_ms_1m = (double)hw_bus_cycle_bytes() * 10.0 / 1.0e6 * 1e3;
    double wire_ms_115k = (double)hw_bus_cycle_bytes() * 10.0 / 115200.0 * 1e3;
    /* 1 Mbit/s leaves room for the link rule */
    CHECK(wire_ms_1m < 0.5 * WFS_ARM_LINK_TIMEOUT_MS);
    CHECK(wire_ms_115k > WFS_ARM_LINK_TIMEOUT_MS);           /* 115200 baud can never keep it */
}

int main(void) {
    test_start_is_safe_and_complete();
    test_start_refuses_and_leaves_torque_off();
    test_goal_reaches_the_servos_and_state_comes_back();
    test_garbage_command_sends_nothing();
    test_a_bad_reply_publishes_nothing_and_holds_the_goals();
    test_a_dead_bus_stops_and_restarts_only_by_handshake();
    test_a_servo_error_latches_a_fault();
    test_odd_inputs();
    test_grip_contact();
    test_wire_time_budget();
    return UT_DONE();
}
