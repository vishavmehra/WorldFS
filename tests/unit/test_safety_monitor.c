// SOURCES: qnx/safety/monitor.c
/* tests/unit/test_safety_monitor.c -- the limit and workspace checks of wfs-safety (invariant
 * I-8). Every bound is tested on both sides to the last representable number; a bound itself
 * passes; NaN, infinity and NULL are violations, never passes. */
#include <math.h>
#include <stdint.h>

#include "../../qnx/safety/monitor.h"
#include "ut.h"

#define NJ WFS_ARM_NJOINTS

static void mid_state(wfs_arm_state_t *s) {
    memset(s, 0, sizeof *s);
    for (int i = 0; i < NJ; i++) {
        s->q[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
    }
}

static double lo(int i) { return WFS_ARM_Q_MIN[i] + WFS_SAFE_JOINT_MARGIN_RAD; }
static double hi(int i) { return WFS_ARM_Q_MAX[i] - WFS_SAFE_JOINT_MARGIN_RAD; }
static double vmax(int i) { return WFS_SAFE_VEL_LIMIT_FRAC * WFS_ARM_QD_MAX[i]; }

static void expect(const wfs_arm_state_t *s, mon_verdict_e v, int joint) {
    mon_result_t r = monitor_check_state(s);
    CHECK_EQ_INT(r.verdict, v);
    CHECK_EQ_INT(r.joint, joint);
}

/* The window the margin leaves must exist, or no state could ever pass. */
static void test_margin_leaves_a_window(void) {
    wfs_arm_state_t s;

    for (int i = 0; i < NJ; i++) {
        CHECK(lo(i) < hi(i));
        CHECK(vmax(i) > 0.0);
    }
    mid_state(&s);
    expect(&s, MON_OK, -1);
    memset(&s, 0, sizeof s);                               /* all zeros: joint 3 is out of range */
    expect(&s, MON_JOINT_LIMIT, 3);
}

/* Joint position: on the margin passes, the next number past it does not, both ends. */
static void test_joint_limit_boundaries(void) {
    for (int i = 0; i < NJ; i++) {
        wfs_arm_state_t s;

        mid_state(&s);
        s.q[i] = lo(i);
        expect(&s, MON_OK, -1);
        s.q[i] = nextafter(lo(i), -INFINITY);
        expect(&s, MON_JOINT_LIMIT, i);
        s.q[i] = hi(i);
        expect(&s, MON_OK, -1);
        s.q[i] = nextafter(hi(i), INFINITY);
        expect(&s, MON_JOINT_LIMIT, i);
        s.q[i] = WFS_ARM_Q_MAX[i];                         /* the hard limit itself */
        expect(&s, MON_JOINT_LIMIT, i);
        s.q[i] = WFS_ARM_Q_MIN[i] - 1.0;                   /* far beyond */
        expect(&s, MON_JOINT_LIMIT, i);
        s.q[i] = WFS_ARM_Q_MAX[i] + 100.0;
        expect(&s, MON_JOINT_LIMIT, i);
    }
}

/* Joint speed: the limit passes in both directions, the next number above it does not. */
static void test_joint_speed_boundaries(void) {
    for (int i = 0; i < NJ; i++) {
        wfs_arm_state_t s;

        mid_state(&s);
        s.qd[i] = vmax(i);
        expect(&s, MON_OK, -1);
        s.qd[i] = -vmax(i);
        expect(&s, MON_OK, -1);
        s.qd[i] = nextafter(vmax(i), INFINITY);
        expect(&s, MON_JOINT_SPEED, i);
        s.qd[i] = -nextafter(vmax(i), INFINITY);
        expect(&s, MON_JOINT_SPEED, i);
        s.qd[i] = WFS_ARM_QD_MAX[i];                       /* the rating itself is over 0.8 of it */
        expect(&s, MON_JOINT_SPEED, i);
        s.qd[i] = 1e9;
        expect(&s, MON_JOINT_SPEED, i);
    }
}

/* NaN and infinity, in a position or a speed, on any joint, are violations that name the joint. */
static void test_not_finite(void) {
    static const double bad[] = { NAN, INFINITY, -INFINITY };

    for (int i = 0; i < NJ; i++) {
        for (size_t b = 0; b < sizeof bad / sizeof bad[0]; b++) {
            wfs_arm_state_t s;

            mid_state(&s);
            s.q[i] = bad[b];
            expect(&s, MON_NOT_FINITE, i);
            mid_state(&s);
            s.qd[i] = bad[b];
            expect(&s, MON_NOT_FINITE, i);
        }
    }
    expect(NULL, MON_NOT_FINITE, -1);                      /* no state at all */
}

/* The order of the checks: not finite, then limit, then speed; the lowest joint within one. */
static void test_order_of_verdicts(void) {
    wfs_arm_state_t s;

    mid_state(&s);
    s.q[0] = WFS_ARM_Q_MAX[0] + 1.0;                       /* a limit on joint 0 ... */
    s.qd[1] = 1e9;                                         /* ... a speed on joint 1 ... */
    s.q[4] = NAN;                                          /* ... and a NaN on joint 4 */
    expect(&s, MON_NOT_FINITE, 4);                         /* the NaN wins over both */
    s.q[4] = 0.0;
    expect(&s, MON_JOINT_LIMIT, 0);                        /* a limit wins over a speed */
    s.q[0] = 0.0;
    expect(&s, MON_JOINT_SPEED, 1);
    mid_state(&s);
    s.q[5] = WFS_ARM_Q_MAX[5] + 1.0;
    s.q[2] = WFS_ARM_Q_MAX[2] + 1.0;
    expect(&s, MON_JOINT_LIMIT, 2);                        /* the lowest joint first */
    mid_state(&s);
    s.qd[6] = 1e9;
    s.qd[3] = 1e9;
    expect(&s, MON_JOINT_SPEED, 3);
    mid_state(&s);
    s.q[6] = NAN;
    s.qd[2] = NAN;
    expect(&s, MON_NOT_FINITE, 2);
}

/* Nothing but position and speed is judged here: other fields, even NaN, are not this check. */
static void test_other_fields_are_ignored(void) {
    wfs_arm_state_t s;

    mid_state(&s);
    s.tau[0] = NAN;
    s.flags = 0xFFFFFFFFu;
    expect(&s, MON_OK, -1);
}

/* The workspace box: on the face passes, the next number past it does not, six faces. */
static void test_workspace_faces(void) {
    const double c[3] = { 0.5 * (WFS_SAFE_WORKSPACE_MIN[0] + WFS_SAFE_WORKSPACE_MAX[0]),
                          0.5 * (WFS_SAFE_WORKSPACE_MIN[1] + WFS_SAFE_WORKSPACE_MAX[1]),
                          0.5 * (WFS_SAFE_WORKSPACE_MIN[2] + WFS_SAFE_WORKSPACE_MAX[2]) };
    mon_result_t r = monitor_check_workspace(c);

    CHECK_EQ_INT(r.verdict, MON_OK);
    CHECK_EQ_INT(r.joint, -1);
    for (int a = 0; a < 3; a++) {
        double p[3] = { c[0], c[1], c[2] };

        p[a] = WFS_SAFE_WORKSPACE_MIN[a];
        r = monitor_check_workspace(p);
        CHECK_EQ_INT(r.verdict, MON_OK);
        p[a] = nextafter(WFS_SAFE_WORKSPACE_MIN[a], -INFINITY);
        r = monitor_check_workspace(p);
        CHECK_EQ_INT(r.verdict, MON_WORKSPACE);
        CHECK_EQ_INT(r.joint, a);                          /* the axis */
        p[a] = WFS_SAFE_WORKSPACE_MAX[a];
        r = monitor_check_workspace(p);
        CHECK_EQ_INT(r.verdict, MON_OK);
        p[a] = nextafter(WFS_SAFE_WORKSPACE_MAX[a], INFINITY);
        r = monitor_check_workspace(p);
        CHECK_EQ_INT(r.verdict, MON_WORKSPACE);
        CHECK_EQ_INT(r.joint, a);
        p[a] = 1e9;
        CHECK_EQ_INT(monitor_check_workspace(p).verdict, MON_WORKSPACE);
    }
}

static void test_workspace_not_finite(void) {
    static const double bad[] = { NAN, INFINITY, -INFINITY };

    for (int a = 0; a < 3; a++) {
        for (size_t b = 0; b < sizeof bad / sizeof bad[0]; b++) {
            double p[3] = { 0.3, 0.0, 0.3 };
            p[a] = bad[b];
            mon_result_t r = monitor_check_workspace(p);
            CHECK_EQ_INT(r.verdict, MON_NOT_FINITE);
            CHECK_EQ_INT(r.joint, a);
        }
    }
    CHECK_EQ_INT(monitor_check_workspace(NULL).verdict, MON_NOT_FINITE);
    CHECK_EQ_INT(monitor_check_workspace(NULL).joint, -1);
}

/* 30000 random states, some with NaN or huge values, against an independent reference. */
static void test_against_a_reference(void) {
    uint64_t s = 7;

    for (int n = 0; n < 30000; n++) {
        wfs_arm_state_t st;
        mon_verdict_e want = MON_OK;
        int wj = -1;

        mid_state(&st);
        for (int i = 0; i < NJ; i++) {
            s = s * 6364136223846793005ULL + 1442695040888963407ULL;
            unsigned r = (unsigned)(s >> 33);
            double u = (double)(r % 10001) / 10000.0;      /* 0..1 */
            st.q[i] = WFS_ARM_Q_MIN[i] + u * (WFS_ARM_Q_MAX[i] - WFS_ARM_Q_MIN[i]);
            st.qd[i] = (u - 0.5) * 2.0 * WFS_ARM_QD_MAX[i] * 1.2;
            if (r % 97 == 0) {
                st.q[i] = NAN;
            } else if (r % 89 == 0) {
                st.qd[i] = (r & 1) ? INFINITY : -INFINITY;
            }
        }
        for (int i = 0; i < NJ && want == MON_OK; i++) {
            if (isnan(st.q[i]) || isnan(st.qd[i]) || isinf(st.q[i]) || isinf(st.qd[i])) {
                want = MON_NOT_FINITE;
                wj = i;
            }
        }
        for (int i = 0; i < NJ && want == MON_OK; i++) {
            if (st.q[i] < lo(i) || st.q[i] > hi(i)) {
                want = MON_JOINT_LIMIT;
                wj = i;
            }
        }
        for (int i = 0; i < NJ && want == MON_OK; i++) {
            if (fabs(st.qd[i]) > vmax(i)) {
                want = MON_JOINT_SPEED;
                wj = i;
            }
        }
        expect(&st, want, wj);
    }
}

int main(void) {
    test_margin_leaves_a_window();
    test_joint_limit_boundaries();
    test_joint_speed_boundaries();
    test_not_finite();
    test_order_of_verdicts();
    test_other_fields_are_ignored();
    test_workspace_faces();
    test_workspace_not_finite();
    test_against_a_reference();
    return UT_DONE();
}
