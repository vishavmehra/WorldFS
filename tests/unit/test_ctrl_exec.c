// SOURCES: qnx/ctrl/exec.c qnx/ctrl/law.c qnx/plan/kin.c qnx/common/math3d.c
/* tests/unit/test_ctrl_exec.c -- sequencer of one trajectory execution: which sample each tick
 * commands, when the move ends and why, the grip-contact events, the tracking-error limit at
 * both sides, and a state with a NaN. Time is the tick count; nothing reads a clock. */
#include <errno.h>
#include <string.h>

#include "../../qnx/ctrl/exec.h"
#include "../../qnx/ctrl/law.h"
#include "ut.h"

#define SETTLE ((WFS_CTRL_SETTLE_MS * 1000u) / WFS_CTRL_PERIOD_US)

static wfs_traj_slot_t slot;

static void make_slot(uint32_t n) {
    memset(&slot, 0, sizeof slot);
    slot.n_samples = n;
    for (uint32_t k = 0; k < n; k++) {
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) slot.s[k].q[i] = 0.001 * k;
        slot.s[k].grip_m = 0.04;
    }
}

/* The arm sits exactly where the trajectory wants it. */
static wfs_arm_state_t on_track(uint32_t k) {
    wfs_arm_state_t s;
    memset(&s, 0, sizeof s);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) s.q[i] = 0.001 * k;
    return s;
}

static void test_idle_holds(void) {
    exec_t e;
    exec_event_t ev;
    exec_init(&e);
    wfs_arm_state_t s = on_track(7);
    const wfs_traj_sample_t *t = exec_step(&e, &s, &ev);
    CHECK_NEAR(t->q[0], 0.007, 1e-12);                 /* holds where it started */
    CHECK_EQ_INT(ev.finished, 0);
    s = on_track(9);                                   /* the arm drifted: still the first hold */
    t = exec_step(&e, &s, &ev);
    CHECK_NEAR(t->q[0], 0.007, 1e-12);
}

static void test_full_run(void) {
    exec_t e;
    exec_event_t ev;
    make_slot(5);
    exec_init(&e);
    wfs_arm_state_t s = on_track(0);
    exec_step(&e, &s, &ev);                            /* capture the hold */
    CHECK_EQ_INT(exec_begin(&e, &slot, 17), 0);
    CHECK_EQ_INT(exec_begin(&e, &slot, 18), EBUSY);

    for (uint32_t k = 0; k < 5; k++) {
        s = on_track(k);
        const wfs_traj_sample_t *t = exec_step(&e, &s, &ev);
        CHECK_NEAR(t->q[0], 0.001 * k, 1e-12);
        CHECK_EQ_INT(ev.finished, 0);
    }
    /* settling: the last sample is held for SETTLE ticks, then the move is done */
    int done_at = -1;
    for (uint32_t i = 0; i < SETTLE + 3; i++) {
        s = on_track(4);
        const wfs_traj_sample_t *t = exec_step(&e, &s, &ev);
        CHECK_NEAR(t->q[0], 0.004, 1e-12);
        if (ev.finished) { done_at = (int)i; break; }
    }
    CHECK_EQ_INT(done_at, (int)SETTLE - 1);
    CHECK_EQ_INT(ev.result, WFS_EXEC_OK);
    CHECK_EQ_INT(ev.object_id, 17);
    CHECK_EQ_INT(e.phase, EXEC_IDLE);
    CHECK_EQ_INT(exec_begin(&e, &slot, 18), 0);        /* free again */
}

static void test_aborts(void) {
    exec_t e;
    exec_event_t ev;
    make_slot(50);

    exec_init(&e);
    wfs_arm_state_t s = on_track(0);
    exec_step(&e, &s, &ev);
    exec_begin(&e, &slot, 3);
    exec_step(&e, &s, &ev);
    s = on_track(1);
    s.flags = WFS_ARM_F_BRAKED;                        /* safety stopped the arm */
    const wfs_traj_sample_t *t = exec_step(&e, &s, &ev);
    CHECK_EQ_INT(ev.finished, 1);
    CHECK_EQ_INT(ev.result, WFS_EXEC_ESTOP);
    CHECK_NEAR(t->q[0], 0.001, 1e-12);                 /* holds where it stopped */

    exec_begin(&e, &slot, 3);
    s = on_track(0);
    s.flags = WFS_ARM_F_FAULT;
    exec_step(&e, &s, &ev);
    CHECK_EQ_INT(ev.result, WFS_EXEC_FAULT);

    exec_begin(&e, &slot, 3);
    s = on_track(0);
    s.q[2] += 2.0 * WFS_CTRL_TRACK_ERR_RAD;            /* lagging far behind the trajectory */
    exec_step(&e, &s, &ev);
    CHECK_EQ_INT(ev.finished, 1);
    CHECK_EQ_INT(ev.result, WFS_EXEC_TRACK_ERR);

    make_slot(0);
    CHECK_EQ_INT(exec_begin(&e, &slot, 3), EINVAL);
}

static void test_hold_pulses(void) {
    exec_t e;
    exec_event_t ev;
    make_slot(50);
    exec_init(&e);
    wfs_arm_state_t s = on_track(0);
    exec_step(&e, &s, &ev);
    exec_begin(&e, &slot, 0x1234);

    s = on_track(0);
    exec_step(&e, &s, &ev);
    CHECK_EQ_INT(ev.hold_changed, 0);
    s = on_track(1);
    s.flags = WFS_ARM_F_GRIP_CONTACT;
    exec_step(&e, &s, &ev);
    CHECK_EQ_INT(ev.hold_changed, 1);
    CHECK_EQ_INT(ev.hold_value, WFS_HOLD_HELD_BIT | 0x1234);
    s = on_track(2);
    s.flags = WFS_ARM_F_GRIP_CONTACT;
    exec_step(&e, &s, &ev);
    CHECK_EQ_INT(ev.hold_changed, 0);                  /* only edges are reported */
    s = on_track(3);
    exec_step(&e, &s, &ev);
    CHECK_EQ_INT(ev.hold_changed, 1);
    CHECK_EQ_INT(ev.hold_value, 0x1234);               /* released: bit 31 clear */

    /* a stop while carrying also reports the release */
    s = on_track(4);
    s.flags = WFS_ARM_F_GRIP_CONTACT;
    exec_step(&e, &s, &ev);
    s = on_track(5);
    s.flags = WFS_ARM_F_GRIP_CONTACT | WFS_ARM_F_BRAKED;
    exec_step(&e, &s, &ev);
    CHECK_EQ_INT(ev.result, WFS_EXEC_ESTOP);
    CHECK_EQ_INT(ev.hold_changed, 1);
    CHECK_EQ_INT(ev.hold_value, 0x1234);
}

/* The tracking limit is on the largest joint error, and a gap exactly at it is still allowed. */
static void test_track_error_boundary(void) {
    exec_t e;
    exec_event_t ev;
    make_slot(50);
    exec_init(&e);
    wfs_arm_state_t s = on_track(0);
    exec_step(&e, &s, &ev);
    exec_begin(&e, &slot, 3);
    s.q[4] -= WFS_CTRL_TRACK_ERR_RAD;                   /* behind by exactly the limit */
    exec_step(&e, &s, &ev);
    CHECK_EQ_INT(ev.finished, 0);
    s = on_track(1);
    s.q[4] += WFS_CTRL_TRACK_ERR_RAD * (1.0 + 1e-9);    /* ahead by a hair more */
    exec_step(&e, &s, &ev);
    CHECK_EQ_INT(ev.finished, 1);
    CHECK_EQ_INT(ev.result, WFS_EXEC_TRACK_ERR);
}

/* A NaN or an infinity in the state ends a running move as a fault, and the hold is taken from
 * the first sound state afterwards, not from the one with the NaN. */
static void test_nan_state(void) {
    exec_t e;
    exec_event_t ev;
    make_slot(50);
    exec_init(&e);
    wfs_arm_state_t s = on_track(0);
    s.q[0] = NAN;                                      /* not a place to hold */
    const wfs_traj_sample_t *t = exec_step(&e, &s, &ev);
    CHECK(t != NULL);
    CHECK_EQ_INT(e.have_hold, 0);
    CHECK_EQ_INT(ev.finished, 0);
    s = on_track(5);                                   /* the first sound state is the hold */
    t = exec_step(&e, &s, &ev);
    CHECK_NEAR(t->q[0], 0.005, 1e-12);
    CHECK_EQ_INT(e.have_hold, 1);

    CHECK_EQ_INT(exec_begin(&e, &slot, 9), 0);
    s = on_track(0);
    exec_step(&e, &s, &ev);
    s = on_track(1);
    s.qd[3] = INFINITY;
    t = exec_step(&e, &s, &ev);
    CHECK(t != NULL);
    CHECK_EQ_INT(ev.finished, 1);
    CHECK_EQ_INT(ev.result, WFS_EXEC_FAULT);
    CHECK_EQ_INT(e.phase, EXEC_IDLE);
    CHECK_EQ_INT(e.have_hold, 0);                      /* nothing trustworthy to hold yet */
    s = on_track(2);
    t = exec_step(&e, &s, &ev);
    CHECK_NEAR(t->q[0], 0.002, 1e-12);
    CHECK_EQ_INT(exec_begin(&e, &slot, 10), 0);        /* free again */
}

static void test_bad_slots(void) {
    exec_t e;
    exec_init(&e);
    make_slot(3);
    slot.n_samples = WFS_TRAJ_MAX_SAMPLES + 1;         /* corrupt count */
    CHECK_EQ_INT(exec_begin(&e, &slot, 1), EINVAL);
    CHECK_EQ_INT(e.phase, EXEC_IDLE);
}

int main(void) {
    test_track_error_boundary();
    test_nan_state();
    test_bad_slots();
    test_idle_holds();
    test_full_run();
    test_aborts();
    test_hold_pulses();
    return UT_DONE();
}
