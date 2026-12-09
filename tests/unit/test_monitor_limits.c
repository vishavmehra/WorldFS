// SOURCES: qnx/safety/monitor.c
/* tests/unit/test_monitor_limits.c -- joint and workspace checks of the safety monitor. */
#include <math.h>
#include <string.h>

#include "../../qnx/safety/monitor.h"
#include "ut.h"

static wfs_arm_state_t mid_state(void) {
    wfs_arm_state_t s;
    memset(&s, 0, sizeof s);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        s.q[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
    }
    return s;
}

static void test_state_ok(void) {
    wfs_arm_state_t s = mid_state();
    mon_result_t r = monitor_check_state(&s);
    CHECK_EQ_INT(r.verdict, MON_OK);
    CHECK_EQ_INT(r.joint, -1);
}

static void test_joint_margin(void) {
    wfs_arm_state_t s = mid_state();
    s.q[2] = WFS_ARM_Q_MAX[2] - WFS_SAFE_JOINT_MARGIN_RAD + 0.001;   /* inside the margin */
    mon_result_t r = monitor_check_state(&s);
    CHECK_EQ_INT(r.verdict, MON_JOINT_LIMIT);
    CHECK_EQ_INT(r.joint, 2);

    s = mid_state();
    s.q[2] = WFS_ARM_Q_MAX[2] - WFS_SAFE_JOINT_MARGIN_RAD - 0.001;   /* just outside it: fine */
    CHECK_EQ_INT(monitor_check_state(&s).verdict, MON_OK);

    s = mid_state();
    s.q[5] = WFS_ARM_Q_MIN[5];                                       /* on the hard limit */
    r = monitor_check_state(&s);
    CHECK_EQ_INT(r.verdict, MON_JOINT_LIMIT);
    CHECK_EQ_INT(r.joint, 5);
}

static void test_speed(void) {
    wfs_arm_state_t s = mid_state();
    s.qd[4] = 0.79 * WFS_ARM_QD_MAX[4];
    CHECK_EQ_INT(monitor_check_state(&s).verdict, MON_OK);
    s.qd[4] = 0.81 * WFS_ARM_QD_MAX[4];
    mon_result_t r = monitor_check_state(&s);
    CHECK_EQ_INT(r.verdict, MON_JOINT_SPEED);
    CHECK_EQ_INT(r.joint, 4);
    s.qd[4] = -0.81 * WFS_ARM_QD_MAX[4];                             /* either direction */
    CHECK_EQ_INT(monitor_check_state(&s).verdict, MON_JOINT_SPEED);
}

static void test_not_finite_first(void) {
    wfs_arm_state_t s = mid_state();
    s.q[0] = WFS_ARM_Q_MAX[0] + 1.0;                                 /* also over a limit */
    s.qd[3] = NAN;
    mon_result_t r = monitor_check_state(&s);
    CHECK_EQ_INT(r.verdict, MON_NOT_FINITE);                         /* reported first */
    CHECK_EQ_INT(r.joint, 3);
}

static void test_workspace(void) {
    double p[3] = {0.4, 0.0, 0.3};
    CHECK_EQ_INT(monitor_check_workspace(p).verdict, MON_OK);

    p[0] = WFS_SAFE_WORKSPACE_MAX[0] + 0.01;
    mon_result_t r = monitor_check_workspace(p);
    CHECK_EQ_INT(r.verdict, MON_WORKSPACE);
    CHECK_EQ_INT(r.joint, 0);

    p[0] = 0.4;
    p[2] = WFS_SAFE_WORKSPACE_MIN[2] - 0.01;                         /* below the table */
    r = monitor_check_workspace(p);
    CHECK_EQ_INT(r.verdict, MON_WORKSPACE);
    CHECK_EQ_INT(r.joint, 2);

    p[2] = 0.3;
    p[1] = WFS_SAFE_WORKSPACE_MIN[1];                                /* on the edge: allowed */
    CHECK_EQ_INT(monitor_check_workspace(p).verdict, MON_OK);
    p[1] = NAN;
    CHECK_EQ_INT(monitor_check_workspace(p).verdict, MON_NOT_FINITE);
}

int main(void) {
    test_state_ok();
    test_joint_margin();
    test_speed();
    test_not_finite_first();
    test_workspace();
    return UT_DONE();
}
