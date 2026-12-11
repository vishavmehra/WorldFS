// SOURCES: qnx/safety/core.c qnx/safety/estop.c qnx/safety/watchdog.c qnx/safety/monitor.c qnx/plan/kin.c qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_safety_braked.c -- the driver braked itself while no stop is set (no keep-alive
 * in time): wfs-safety sets the stop (core.c safety_poll), so the brake is seen and one re-arm
 * releases it. Before, nothing did: the arm stayed braked with "stop: clear" and every move ended
 * with a stop that was not recorded (QEMU on the laptop, 2026-12-10). A re-arm itself happens
 * with the driver braked, so the re-arm check must not refuse for it. */
#include <errno.h>
#include <stdint.h>

#include "../../qnx/safety/core.h"
#include "ut.h"

#define P ((uint64_t)WFS_CTRL_HEARTBEAT_TICKS * WFS_CTRL_PERIOD_US * 1000ULL)
#define T0 (100 * P)

static const double HOME[WFS_ARM_NJOINTS] = { 0, -0.785398, 0, -2.356194, 0, 1.570796, 0.785398 };

static wfs_arm_state_t home(uint32_t flags) {
    wfs_arm_state_t st;
    memset(&st, 0, sizeof st);
    memcpy(st.q, HOME, sizeof HOME);
    st.flags = flags;
    return st;
}

static void armed(safety_core_t *c) {
    int enable = 0;
    wfs_arm_state_t st = home(WFS_ARM_F_BRAKED);        /* the start-up brake */
    safety_init(c);
    safety_heartbeat(c, 1, T0);
    CHECK_EQ_INT(safety_rearm(c, &st, 1000, WFS_GID_OPERATOR, NULL, 0, T0, &enable), 0);
    CHECK_EQ_INT(enable, 1);                            /* a braked driver does not stop a re-arm */
    CHECK_EQ_INT(c->estop.latched, 0);
}

static void test_a_self_brake_sets_the_stop(void) {
    safety_core_t c;
    armed(&c);
    wfs_arm_state_t ok = home(WFS_ARM_F_ENABLED);
    CHECK_EQ_INT(safety_poll(&c, &ok, T0 + P), 0);
    wfs_arm_state_t braked = home(WFS_ARM_F_ENABLED | WFS_ARM_F_BRAKED);
    safety_heartbeat(&c, 2, T0 + 2 * P);
    CHECK_EQ_INT(safety_poll(&c, &braked, T0 + 2 * P), 1);
    CHECK_EQ_INT(c.estop.latched, 1);
    CHECK_EQ_INT(c.estop.reason, ESTOP_DRIVER);
    CHECK_EQ_INT(safety_poll(&c, &braked, T0 + 3 * P), 0);   /* already set: no second stop */
}

static void test_a_self_brake_does_not_outrank_an_earlier_reason(void) {
    safety_core_t c;
    armed(&c);
    wfs_arm_state_t braked = home(WFS_ARM_F_BRAKED);
    CHECK_EQ_INT(safety_user_stop(&c, T0 + P), 1);
    CHECK_EQ_INT(safety_poll(&c, &braked, T0 + 2 * P), 0);
    CHECK_EQ_INT(c.estop.reason, ESTOP_USER);                /* the first reason is kept */
}

static void test_the_stop_clears_with_the_driver_still_braked(void) {
    safety_core_t c;
    int enable = 0;
    armed(&c);
    wfs_arm_state_t braked = home(WFS_ARM_F_ENABLED | WFS_ARM_F_BRAKED);
    safety_heartbeat(&c, 2, T0 + 2 * P);
    CHECK_EQ_INT(safety_poll(&c, &braked, T0 + 2 * P), 1);
    safety_heartbeat(&c, 3, T0 + 3 * P);
    CHECK_EQ_INT(safety_rearm(&c, &braked, 1000, WFS_GID_OPERATOR, NULL, 0, T0 + 3 * P, &enable), 0);
    CHECK_EQ_INT(enable, 1);                                 /* the caller then enables the driver */
    CHECK_EQ_INT(c.estop.latched, 0);
}

static void test_no_state_and_a_plain_state_are_as_before(void) {
    safety_core_t c;
    armed(&c);
    wfs_arm_state_t ok = home(WFS_ARM_F_ENABLED | WFS_ARM_F_REJECTED | WFS_ARM_F_GRIP_CONTACT);
    CHECK_EQ_INT(safety_poll(&c, &ok, T0 + P), 0);
    CHECK_EQ_INT(c.estop.latched, 0);
    CHECK_EQ_INT(safety_poll(&c, NULL, T0 + 2 * P), 1);      /* no state at all: the driver reason */
    CHECK_EQ_INT(c.estop.reason, ESTOP_DRIVER);
}

int main(void) {
    test_a_self_brake_sets_the_stop();
    test_a_self_brake_does_not_outrank_an_earlier_reason();
    test_the_stop_clears_with_the_driver_still_braked();
    test_no_state_and_a_plain_state_are_as_before();
    return UT_DONE();
}
