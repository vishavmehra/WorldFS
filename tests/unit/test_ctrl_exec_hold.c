// SOURCES: qnx/ctrl/exec.c qnx/ctrl/law.c qnx/plan/kin.c qnx/common/math3d.c
/* tests/unit/test_ctrl_exec_hold.c -- the idle hold of the sequencer follows a braked or faulted
 * arm and is taken afresh from the first state that is neither (exec.c). Why: the driver compares
 * the first command after a break in the stream with the measured state, and a hold the arm has
 * sagged away from during a brake was refused for ever (QEMU on the laptop, 2026-12-10: 224 to
 * 9600 rejected commands, the move ended 0.4 s in). The running and settling phases are tested in
 * test_ctrl_exec.c and are not touched. */
#include <math.h>
#include <string.h>

#include "../../qnx/ctrl/exec.h"
#include "../../qnx/ctrl/law.h"
#include "ut.h"

static wfs_arm_state_t at(double q0, uint32_t flags) {
    wfs_arm_state_t s;
    memset(&s, 0, sizeof s);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) s.q[i] = q0;
    s.flags = flags;
    return s;
}

/* The boot case: the driver's empty record (FAULT, all zero) comes before the plant's first state. */
static void test_the_empty_boot_record_is_not_the_hold(void) {
    exec_t e;
    exec_event_t ev;
    exec_init(&e);
    wfs_arm_state_t empty = at(0.0, WFS_ARM_F_FAULT);
    const wfs_traj_sample_t *t = exec_step(&e, &empty, &ev);
    CHECK(t != NULL);
    t = exec_step(&e, &empty, &ev);
    wfs_arm_state_t real = at(-1.5, 0);
    t = exec_step(&e, &real, &ev);
    CHECK_NEAR(t->q[0], -1.5, 1e-12);                  /* where the arm is, not zero */
    wfs_arm_state_t drift = at(-1.49, 0);
    t = exec_step(&e, &drift, &ev);
    CHECK_NEAR(t->q[0], -1.5, 1e-12);                  /* then kept: the hold does not chase the arm */
}

/* A brake: the hold follows the arm while it lasts, and the first state after it is the hold. */
static void test_the_hold_is_taken_afresh_when_a_brake_ends(void) {
    exec_t e;
    exec_event_t ev;
    exec_init(&e);
    wfs_arm_state_t s = at(-1.0, 0);
    const wfs_traj_sample_t *t = exec_step(&e, &s, &ev);
    CHECK_NEAR(t->q[0], -1.0, 1e-12);
    s = at(-1.0, WFS_ARM_F_BRAKED);
    exec_step(&e, &s, &ev);
    s = at(-1.012, WFS_ARM_F_BRAKED);                  /* sagged while braked */
    t = exec_step(&e, &s, &ev);
    CHECK_NEAR(t->q[0], -1.012, 1e-12);                /* follows the arm while braked */
    s = at(-1.0125, 0);                                /* the brake ends */
    t = exec_step(&e, &s, &ev);
    CHECK_NEAR(t->q[0], -1.0125, 1e-12);               /* the first command is where the arm is */
    s = at(-1.02, 0);
    t = exec_step(&e, &s, &ev);
    CHECK_NEAR(t->q[0], -1.0125, 1e-12);               /* and is then kept */
}

/* No brake, no fault: nothing changes (the idle hold of test_ctrl_exec.c). */
static void test_a_fit_arm_keeps_its_first_hold(void) {
    exec_t e;
    exec_event_t ev;
    exec_init(&e);
    wfs_arm_state_t s = at(0.3, WFS_ARM_F_ENABLED);
    exec_step(&e, &s, &ev);
    for (int k = 0; k < 50; k++) {
        s = at(0.3 + 0.001 * k, WFS_ARM_F_ENABLED);
        const wfs_traj_sample_t *t = exec_step(&e, &s, &ev);
        CHECK_NEAR(t->q[0], 0.3, 1e-12);
    }
}

/* The driver refused the last command: its baseline is then stale, and the next command is
 * compared with the measured state. The idle hold follows the state while the flag is up. */
static void test_a_refused_stretch_follows_the_arm(void) {
    exec_t e;
    exec_event_t ev;
    exec_init(&e);
    wfs_arm_state_t s = at(0.3, WFS_ARM_F_ENABLED);
    exec_step(&e, &s, &ev);
    s = at(0.335, WFS_ARM_F_ENABLED | WFS_ARM_F_REJECTED);
    const wfs_traj_sample_t *t = exec_step(&e, &s, &ev);
    CHECK_NEAR(t->q[0], 0.335, 1e-12);
    s = at(0.337, WFS_ARM_F_ENABLED);                  /* accepted again: that is the hold */
    t = exec_step(&e, &s, &ev);
    CHECK_NEAR(t->q[0], 0.337, 1e-12);
    s = at(0.34, WFS_ARM_F_ENABLED);
    t = exec_step(&e, &s, &ev);
    CHECK_NEAR(t->q[0], 0.337, 1e-12);
}

/* A trajectory starts where the planner thinks the arm is, not where the hold is: 13 mrad apart
 * here. No tick may command a step above what the driver allows, and the trajectory is reached. */
static wfs_traj_slot_t slot;

static void test_a_start_offset_is_slewed_not_jumped(void) {
    exec_t e;
    exec_event_t ev;
    memset(&slot, 0, sizeof slot);
    slot.n_samples = 100;
    for (uint32_t k = 0; k < slot.n_samples; k++) {
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) slot.s[k].q[i] = 0.013 + 0.0005 * k;
        slot.s[k].grip_m = 0.04;
    }
    exec_init(&e);
    wfs_arm_state_t s = at(0.0, WFS_ARM_F_ENABLED);
    const wfs_traj_sample_t *t = exec_step(&e, &s, &ev);
    double last = t->q[0];
    CHECK_EQ_INT(exec_begin(&e, &slot, 3), 0);
    double limit = WFS_ARM_QD_MAX[0] * WFS_CTRL_PERIOD_US * 1e-6;
    for (uint32_t k = 0; k < 40; k++) {
        s = at(last, WFS_ARM_F_ENABLED);               /* the arm is where it was told */
        t = exec_step(&e, &s, &ev);
        CHECK_EQ_INT(ev.finished, 0);
        CHECK(fabs(t->q[0] - last) <= limit);          /* never a step the driver would refuse */
        last = t->q[0];
    }
    CHECK_NEAR(last, 0.013 + 0.0005 * 39, 1e-9);        /* and caught up with the trajectory */
}

int main(void) {
    test_the_empty_boot_record_is_not_the_hold();
    test_the_hold_is_taken_afresh_when_a_brake_ends();
    test_a_fit_arm_keeps_its_first_hold();
    test_a_refused_stretch_follows_the_arm();
    test_a_start_offset_is_slewed_not_jumped();
    return UT_DONE();
}
