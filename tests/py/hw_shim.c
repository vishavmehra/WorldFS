/* tests/py/hw_shim.c -- host stand-in for how wfs-armdrv uses the hardware back end.
 *
 * Built with the REAL qnx/armdrv/hw_bus.c, hw_cal.c, hw_proto.c, limits.c and qnx/common/conf.c
 * into a shared library for tests/py/test_hwemu_*.py (tests/py/hw_driver.py builds and loads it).
 * It does what io.c and hw_backend.c do between the client and the wire, in the same order:
 * armdrv_limits_check on a command, then hw_bus_set_goal, and per cycle hw_bus_cycle. All I/O
 * goes through the hw_io_t the Python side supplies (the emulated servo board). It reads no
 * clock of its own and starts no thread. Not part of the QNX build.
 *
 * "Emulated device, host": nothing here has run against real servos. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../../qnx/armdrv/hw_bus.h"
#include "../../qnx/armdrv/limits.h"
#include "../../qnx/common/conf.h"

typedef struct {
    hw_bus_t bus;
    armdrv_limits_t lim;
    wfs_arm_state_t state;     /* the last state hw_bus_cycle produced */
    int have_state;
    int last_lim;              /* armdrv_lim_e of the last command */
    uint32_t cmds_ok, cmds_refused;
    char why[96];
} hw_sim_t;

#define HW_SIM_REFUSED_BY_LIMITS (-100)

/* The Python side checks its structs against these. */
size_t hw_sim_sizeof(int what) {
    switch (what) {
    case 0: return sizeof(hw_sim_t);
    case 1: return sizeof(wfs_arm_state_t);
    case 2: return sizeof(wfs_arm_cmd_t);
    case 3: return sizeof(hw_io_t);
    default: return 0;
    }
}

int hw_sim_init(hw_sim_t *s, const hw_io_t *io, const char *cal, size_t n) {
    hw_cal_set_t c;
    memset(s, 0, sizeof *s);
    int r = hw_cal_load(&c, cal, n, s->why, sizeof s->why);
    if (r != HW_OK) return r;
    hw_bus_init(&s->bus, io, &c);
    armdrv_limits_init(&s->lim);
    return HW_OK;
}

const char *hw_sim_why(const hw_sim_t *s) { return s->why; }

int hw_sim_start(hw_sim_t *s) { return hw_bus_start(&s->bus); }

/* io.c: limits first (EINVAL or ERANGE for the client), then the back end. Returns 0 when the
 * goal was taken, HW_SIM_REFUSED_BY_LIMITS when limits.c refused (reason in last_lim), else the
 * back end's hw_err_e. Nothing is ever put on the wire here: goals leave in hw_sim_cycle. */
int hw_sim_command(hw_sim_t *s, const wfs_arm_cmd_t *cmd) {
    armdrv_lim_e r = armdrv_limits_check(&s->lim, cmd, s->have_state ? &s->state : NULL);
    s->last_lim = (int)r;
    if (r != ARMDRV_LIM_OK) {
        s->cmds_refused++;
        return HW_SIM_REFUSED_BY_LIMITS;
    }
    int e = hw_bus_set_goal(&s->bus, cmd);
    if (e == HW_OK) s->cmds_ok++;
    else s->cmds_refused++;
    return e;
}

/* One bus cycle. HW_OK: *out is a fresh state (also kept for the next limits check). */
int hw_sim_cycle(hw_sim_t *s, wfs_arm_state_t *out) {
    int r = hw_bus_cycle(&s->bus, &s->state);
    if (r == HW_OK) {
        s->have_state = 1;
        *out = s->state;
    }
    return r;
}

/* Read-only views of the bus for the tests. */
int hw_sim_info(const hw_sim_t *s, int what) {
    const hw_bus_t *b = &s->bus;
    switch (what) {
    case 0: return (int)b->state;
    case 1: return b->bad_ch;
    case 2: return (int)b->st.cycles;
    case 3: return (int)b->st.timeouts;
    case 4: return (int)b->st.bad_replies;
    case 5: return (int)b->st.io_errors;
    case 6: return (int)b->st.refused;
    case 7: return (int)b->st.servo_faults;
    case 8: return s->last_lim;
    case 9: return (int)s->cmds_ok;
    case 10: return (int)s->cmds_refused;
    case 11: return s->have_state;
    default: return -1;
    }
}

int hw_sim_pos_raw(const hw_sim_t *s, int ch) { return s->bus.pos_raw[ch]; }
int hw_sim_goal_raw(const hw_sim_t *s, int ch) { return s->bus.goal_raw[ch]; }
int hw_sim_servo_err(const hw_sim_t *s, int ch) { return s->bus.servo_err[ch]; }
