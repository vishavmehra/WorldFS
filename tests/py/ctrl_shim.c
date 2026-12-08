/* tests/py/ctrl_shim.c -- host stand-in for the body of one wfs-ctrl loop iteration.
 *
 * Built with the REAL qnx/ctrl/law.c, qnx/ctrl/exec.c, qnx/armdrv/limits.c, qnx/plan/kin.c and
 * traj.c into a shared library for tests/py/test_ctrl_closed_loop.py. It does what loop.c does
 * between the read and the write: exec_step, law_compute, then armdrv_limits_check on the result
 * as wfs-armdrv would. It reads no clock and sends nothing; the tick count is the only time.
 * Not part of the QNX build. */
#include <stddef.h>

#include "../../qnx/armdrv/limits.h"
#include "../../qnx/ctrl/exec.h"
#include "../../qnx/ctrl/law.h"
#include "../../qnx/plan/kin.h"
#include "../../qnx/plan/traj.h"

typedef struct {
    exec_t exec;
    armdrv_limits_t lim;
    wfs_arm_cmd_t prev;
    int have_prev;
    uint32_t held_ticks;      /* ticks on which exec said the gripper holds the object   */
    uint32_t fallbacks;       /* ticks where law_compute held because of a bad input     */
} ctrl_sim_t;

/* The Python side mirrors these structs and checks its sizes against these answers. */
size_t ctrl_size_of(int what) {
    switch (what) {
    case 0: return sizeof(ctrl_sim_t);
    case 1: return sizeof(wfs_arm_state_t);
    case 2: return sizeof(wfs_arm_cmd_t);
    case 3: return sizeof(wfs_traj_sample_t);
    case 4: return sizeof(wfs_traj_slot_t);
    case 5: return sizeof(exec_event_t);
    case 6: return sizeof(law_payload_t);
    case 7: return sizeof(wfs_traj_wp_t);
    default: return 0;
    }
}

void ctrl_sim_init(ctrl_sim_t *c) {
    exec_init(&c->exec);
    armdrv_limits_init(&c->lim);
    c->have_prev = 0;
    c->held_ticks = 0;
    c->fallbacks = 0;
}

int ctrl_sim_begin(ctrl_sim_t *c, const wfs_traj_slot_t *slot, uint32_t object_id) {
    return exec_begin(&c->exec, slot, object_id);
}

/* One tick. held: the payload to feed forward, or NULL. Returns the driver's verdict
 * (armdrv_lim_e, 0 = accepted), or CTRL_SIM_NOT_SENT when law_compute had no safe command (the
 * loop sends nothing and raises a fault). *rejected is the driver's running count. The command
 * goes to out; the baseline for the next tick is the command the driver accepted. */
#define CTRL_SIM_NOT_SENT (-1)

int ctrl_sim_tick(ctrl_sim_t *c, const wfs_arm_state_t *s, uint32_t mode, uint32_t tick,
                  const law_payload_t *held, wfs_arm_cmd_t *out, exec_event_t *ev,
                  uint32_t *rejected, uint32_t *held_seen) {
    const wfs_traj_sample_t *want = exec_step(&c->exec, s, ev);
    if (c->exec.held) c->held_ticks++;
    int law = law_compute(s, want, mode, tick, c->have_prev ? &c->prev : NULL, held,
                          WFS_ARM_GRIP_FORCE_N, out);
    if (law != 0) c->fallbacks++;
    if (law == 2) {
        *rejected = c->lim.rejected;
        *held_seen = c->held_ticks;
        return CTRL_SIM_NOT_SENT;
    }
    int verdict = (int)armdrv_limits_check(&c->lim, out, s);
    if (verdict == ARMDRV_LIM_OK) {
        c->prev = *out;
        c->have_prev = 1;
    }
    *rejected = c->lim.rejected;
    *held_seen = c->held_ticks;
    return verdict;
}

uint32_t ctrl_sim_fallbacks(const ctrl_sim_t *c) {
    return c->fallbacks;
}

/* Tool point in the bench frame for joint angles q (kin.c), so the test can report the error
 * where it matters, at the gripper, in metres. */
void ctrl_tool_pos(const double q[WFS_ARM_NJOINTS], double p[3]) {
    wfs_pose_t t;
    kin_compute_tool(q, &t);
    for (int i = 0; i < 3; i++) p[i] = t.p[i];
}
