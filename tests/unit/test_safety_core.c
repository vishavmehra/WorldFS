// SOURCES: qnx/safety/core.c qnx/safety/estop.c qnx/safety/watchdog.c qnx/safety/monitor.c qnx/plan/kin.c qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_safety_core.c -- the stop logic of wfs-safety as one state machine (invariant
 * I-8, FS-81 anyone may stop, FS-85 only the operator group re-arms). LATCHED starts set; the
 * latch clears only in safety_rearm, for an operator, when a fresh check made inside that call
 * finds the arm healthy and wfs-ctrl is beating. Time is an argument everywhere. */
#include <errno.h>
#include <math.h>
#include <stdint.h>

#include "../../qnx/safety/core.h"
#include "ut.h"

#define P ((uint64_t)WFS_CTRL_HEARTBEAT_TICKS * WFS_CTRL_PERIOD_US * 1000ULL)
#define N ((uint64_t)WFS_SAFE_MISSED_HEARTBEATS)
#define OP WFS_GID_OPERATOR
#define T0 (100 * P)

typedef enum { S_GOOD, S_NULL, S_FAULT, S_LIMIT, S_SPEED, S_WS, S_NAN, S_COUNT } cls_e;

/* The arm at the Panda home pose, still, and a state of each kind of trouble. S_WS is in limits
 * with the tool outside the box (joint 0 turned to its margin). */
static const double HOME[WFS_ARM_NJOINTS] = { 0, -0.785398, 0, -2.356194, 0, 1.570796, 0.785398 };

static const wfs_arm_state_t *make_state(wfs_arm_state_t *st, cls_e k) {
    memset(st, 0, sizeof *st);
    memcpy(st->q, HOME, sizeof HOME);
    switch (k) {
    case S_NULL:  return NULL;
    case S_FAULT: st->flags = WFS_ARM_F_FAULT; break;
    case S_LIMIT: st->q[2] = WFS_ARM_Q_MAX[2] + 0.1; break;
    case S_SPEED: st->qd[1] = 1e3; break;
    case S_WS:    st->q[0] = WFS_ARM_Q_MIN[0] + 0.06; break;
    case S_NAN:   st->q[4] = NAN; break;
    default:      break;
    }
    return st;
}

static int poll(safety_core_t *c, cls_e k, uint64_t t) {
    wfs_arm_state_t st;
    return safety_poll(c, make_state(&st, k), t);
}

/* A re-arm with a freshly read state of kind k, from the given caller. */
static int rearm_with(safety_core_t *c, cls_e k, uint32_t uid, uint32_t gid,
                      const uint32_t *groups, uint32_t ngroups, uint64_t t, int *enable) {
    wfs_arm_state_t st;
    return safety_rearm(c, make_state(&st, k), uid, gid, groups, ngroups, t, enable);
}

static int rearm_op_k(safety_core_t *c, cls_e k, uint64_t t, int *enable) {
    return rearm_with(c, k, 1000, OP, NULL, 0, t, enable);
}

/* An operator re-arms with a healthy arm. */
static int rearm_op(safety_core_t *c, uint64_t t, int *enable) {
    return rearm_op_k(c, S_GOOD, t, enable);
}

/* A core that has a healthy poll and a live controller, still latched from start-up. */
static void healthy(safety_core_t *c, uint64_t t) {
    safety_init(c);
    safety_heartbeat(c, 1, t);
    poll(c, S_GOOD, t);
}

static void test_start_state(void) {
    safety_core_t c;
    safety_snapshot_t n;

    memset(&c, 0xAA, sizeof c);
    safety_init(&c);
    safety_snapshot(&c, 5, &n);
    CHECK_EQ_INT(n.latched, 1);
    CHECK_EQ_INT(n.reason, ESTOP_STARTUP);
    CHECK_EQ_INT(n.sets, 0);
    CHECK_EQ_INT(n.verdict, MON_OK);
    CHECK_EQ_INT(n.joint, UINT32_MAX);
    CHECK_EQ_INT(n.hb_missed, 0);
    CHECK_EQ_INT(n.polls, 0);
    CHECK_EQ_INT(c.wd.armed, 0);
    safety_heartbeat(&c, 5, 77);                                /* the tick and time go through */
    CHECK_EQ_INT(c.wd.armed, 1);
    CHECK_EQ_INT(c.wd.last_tick, 5);
    CHECK_EQ_INT((long long)c.wd.last_ns, 77);
}

/* I-8: nothing clears the latch but a re-arm. Healthy polls and heartbeats for a long time. */
static void test_never_clears_by_itself(void) {
    safety_core_t c;
    int enable = 7;

    safety_init(&c);
    for (uint64_t i = 0; i < 5000; i++) {
        safety_heartbeat(&c, (uint32_t)i, T0 + i * P);
        CHECK_EQ_INT(poll(&c, S_GOOD, T0 + i * P), 0);          /* already latched: no new stop */
        CHECK_EQ_INT(c.estop.latched, 1);
    }
    CHECK_EQ_INT(c.estop.reason, ESTOP_STARTUP);
    CHECK_EQ_INT(safety_user_stop(&c, T0), 0);
    CHECK_EQ_INT(c.estop.latched, 1);
    CHECK_EQ_INT(rearm_with(&c, S_GOOD, 1000, 1000, NULL, 0, T0 + 5000 * P, &enable), EPERM);
    CHECK_EQ_INT(enable, 0);
    CHECK_EQ_INT(c.estop.latched, 1);
}

/* FS-85: operator, healthy arm, live controller: the latch clears, the caller enables once. */
static void test_rearm_happy_path(void) {
    safety_core_t c;
    int enable = 0;

    safety_init(&c);
    poll(&c, S_GOOD, T0);                                       /* healthy arm, no heartbeat yet */
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), EBUSY);
    CHECK_EQ_INT(enable, 0);
    safety_heartbeat(&c, 1, T0);
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);
    CHECK_EQ_INT(enable, 1);
    CHECK_EQ_INT(c.estop.latched, 0);
    CHECK_EQ_INT(c.estop.reason, ESTOP_NONE);
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);                 /* nothing latched: ok, no enable */
    CHECK_EQ_INT(enable, 0);
    CHECK_EQ_INT(poll(&c, S_GOOD, T0 + 1), 0);                  /* and a healthy arm stays clear */
    CHECK_EQ_INT(c.estop.latched, 0);
}

/* Every failing condition refuses the operator with EBUSY and leaves the latch set. The arm is
 * judged by a fresh check inside the re-arm. */
static void test_rearm_refused_per_condition(void) {
    static const cls_e bad[] = { S_NULL, S_FAULT, S_LIMIT, S_SPEED, S_WS, S_NAN };

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        safety_core_t c;
        int enable = 7;

        healthy(&c, T0);
        poll(&c, bad[i], T0 + 1);
        CHECK_EQ_INT(rearm_op_k(&c, bad[i], T0 + 1, &enable), EBUSY);
        CHECK_EQ_INT(enable, 0);
        CHECK_EQ_INT(c.estop.latched, 1);
        CHECK_EQ_INT(rearm_op(&c, T0 + 2, &enable), 0);         /* conditions return: it works */
        CHECK_EQ_INT(enable, 1);
    }
    safety_core_t c;
    int enable;
    safety_init(&c);                                            /* never polled at all */
    safety_heartbeat(&c, 1, T0);
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);                 /* a fresh good state is enough */
    healthy(&c, T0);                                            /* controller silent: boundary */
    CHECK_EQ_INT(rearm_op(&c, T0 + N * P - 1, &enable), 0);
    healthy(&c, T0);
    CHECK_EQ_INT(rearm_op(&c, T0 + N * P, &enable), EBUSY);
    safety_init(&c);                                            /* no heartbeat ever */
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), EBUSY);
}

/* Change 2 of the line review: the re-arm judges the arm NOW, not the last poll. A clean last
 * poll must not let a NULL state, a faulted driver or an out-of-limit arm through. */
static void test_rearm_judges_a_fresh_check(void) {
    static const cls_e bad[] = { S_NULL, S_FAULT, S_LIMIT, S_SPEED, S_WS, S_NAN };
    static const mon_verdict_e verdict[] = { MON_OK, MON_OK, MON_JOINT_LIMIT, MON_JOINT_SPEED,
                                             MON_WORKSPACE, MON_NOT_FINITE };

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        safety_core_t c;
        safety_snapshot_t n;
        int enable = 7;

        healthy(&c, T0);                                        /* the last poll was clean */
        CHECK_EQ_INT(c.last_mon.verdict, MON_OK);
        CHECK_EQ_INT(rearm_op_k(&c, bad[i], T0, &enable), EBUSY);
        CHECK_EQ_INT(enable, 0);
        CHECK_EQ_INT(c.estop.latched, 1);
        CHECK_EQ_INT(c.estop.reason, ESTOP_STARTUP);            /* the latch is untouched */
        CHECK_EQ_INT(c.estop.sets, 0);
        safety_snapshot(&c, T0, &n);                            /* and the fresh result is shown */
        CHECK_EQ_INT(n.verdict, verdict[i]);
        CHECK_EQ_INT(rearm_op_k(&c, bad[i], T0, &enable), EBUSY);   /* every time, no memory */
        CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);             /* a good state clears it */
        CHECK_EQ_INT(enable, 1);
        /* the other way round: a bad last poll does not hold a good fresh check back */
        healthy(&c, T0);
        poll(&c, bad[i], T0 + 1);
        CHECK_EQ_INT(rearm_op(&c, T0 + 1, &enable), 0);
        CHECK_EQ_INT(c.estop.latched, 0);
    }
    /* a state that goes bad after a re-arm is caught by the next poll, as before */
    safety_core_t c;
    int enable;
    healthy(&c, T0);
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);
    CHECK_EQ_INT(poll(&c, S_LIMIT, T0 + 1), 1);
    CHECK_EQ_INT(c.estop.reason, ESTOP_LIMIT);
    /* not latched: a re-arm with a bad state is a no-op for the latch (the next poll stops it) */
    healthy(&c, T0);
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);
    CHECK_EQ_INT(rearm_op_k(&c, S_LIMIT, T0 + 1, &enable), 0);
    CHECK_EQ_INT(enable, 0);
    CHECK_EQ_INT(c.estop.latched, 0);
    CHECK_EQ_INT(poll(&c, S_LIMIT, T0 + 2), 1);
}

/* A stop names its cause, the first cause is kept, and only the call that latched returns 1. */
static void test_reasons_and_first_reason(void) {
    static const struct { cls_e k; estop_reason_e why; } T[] = {
        { S_NULL, ESTOP_DRIVER }, { S_FAULT, ESTOP_DRIVER }, { S_LIMIT, ESTOP_LIMIT },
        { S_SPEED, ESTOP_LIMIT }, { S_WS, ESTOP_LIMIT }, { S_NAN, ESTOP_LIMIT },
    };

    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        safety_core_t c;
        int enable;

        healthy(&c, T0);
        CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);
        CHECK_EQ_INT(poll(&c, T[i].k, T0 + 1), 1);
        CHECK_EQ_INT(c.estop.reason, T[i].why);
        CHECK_EQ_INT(c.estop.sets, 1);
        CHECK_EQ_INT((long long)c.estop.t_set_ns, (long long)(T0 + 1));
        /* a second cause changes nothing */
        CHECK_EQ_INT(poll(&c, S_LIMIT == T[i].k ? S_NULL : S_LIMIT, T0 + 2), 0);
        CHECK_EQ_INT(c.estop.reason, T[i].why);
        CHECK_EQ_INT(c.estop.sets, 1);
    }
}

/* The heartbeat boundary through the core: the poll on the last good nanosecond does not stop,
 * the next one does. Arm checks come first in one poll; the heartbeat is judged last. */
static void test_heartbeat_stop_and_precedence(void) {
    safety_core_t c;
    int enable;

    healthy(&c, T0);
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);
    CHECK_EQ_INT(poll(&c, S_GOOD, T0 + N * P - 1), 0);
    CHECK_EQ_INT(c.estop.latched, 0);
    CHECK_EQ_INT(poll(&c, S_GOOD, T0 + N * P), 1);
    CHECK_EQ_INT(c.estop.reason, ESTOP_HEARTBEAT);
    healthy(&c, T0);                                            /* both at once: the arm wins */
    rearm_op(&c, T0, &enable);
    CHECK_EQ_INT(poll(&c, S_LIMIT, T0 + 10 * N * P), 1);
    CHECK_EQ_INT(c.estop.reason, ESTOP_LIMIT);
    healthy(&c, T0);
    rearm_op(&c, T0, &enable);
    CHECK_EQ_INT(poll(&c, S_NULL, T0 + 10 * N * P), 1);
    CHECK_EQ_INT(c.estop.reason, ESTOP_DRIVER);
    healthy(&c, T0);                                            /* a beat keeps it alive */
    rearm_op(&c, T0, &enable);
    for (uint64_t i = 1; i < 1000; i++) {
        safety_heartbeat(&c, (uint32_t)(i + 1), T0 + i * P);
        CHECK_EQ_INT(poll(&c, S_GOOD, T0 + i * P + P / 2), 0);
    }
    CHECK_EQ_INT(c.estop.latched, 0);
}

/* A controller stuck alternating tick values A,B,A,B does not keep the monitor quiet. It feeds
 * the watchdog once (the forward step), then the first beat on the expired watchdog lands exactly
 * at fed + N periods: accepted as a new run, and recorded as a lapse. Polls just before and just
 * after that beat see a live watchdog, yet the poll after it stops the arm. */
static void test_stuck_controller_stops_the_arm(void) {
    safety_core_t c;
    int enable, stopped = 0;
    uint64_t fed;

    healthy(&c, T0);                                            /* heartbeat 1 at T0 */
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);
    safety_heartbeat(&c, 2, T0 + P / 2);                        /* the last forward step */
    fed = T0 + P / 2;
    for (uint64_t k = 2; !stopped && k < 4 * N + 4; k++) {      /* then 1,2,1,2,... again */
        uint64_t t = T0 + k * (P / 2);

        CHECK_EQ_INT(poll(&c, S_GOOD, t - 1), 0);               /* just before the beat: live */
        safety_heartbeat(&c, (uint32_t)(1 + (k & 1)), t);
        stopped = poll(&c, S_GOOD, t + 1);
        CHECK_EQ_INT(stopped, t >= fed + N * P);                /* the first stop: fed + N * P */
        CHECK_EQ_INT(c.estop.latched, stopped);
    }
    CHECK_EQ_INT(stopped, 1);
    CHECK_EQ_INT(c.estop.reason, ESTOP_HEARTBEAT);
}

/* The lapse is what the poll stops on: a stutter beating exactly on the boundary, polled just
 * after every beat and never on the boundary. After every operator re-arm the arm is stopped
 * again within one more window, whatever the beat period. */
static void test_stutter_latches_every_window(void) {
    for (int half = 0; half < 2; half++) {
        uint64_t step = half ? P / 2 : P;
        safety_core_t c;
        int enable, latches = 0;
        uint64_t since = T0, last_latch = 0;

        healthy(&c, T0);                                        /* tick 1 */
        CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);
        for (uint64_t k = 1; k <= 60 * N; k++) {
            uint64_t t = T0 + k * step;

            safety_heartbeat(&c, (k & 1) ? 2 : 1, t);           /* 2,1,2,1,...: one step forward */
            if (poll(&c, S_GOOD, t + 1)) {
                CHECK_EQ_INT(c.estop.reason, ESTOP_HEARTBEAT);
                if (latches > 0) {
                    CHECK(t - last_latch >= N * P);
                    CHECK(t - last_latch <= (N + 1) * P);
                }
                last_latch = t;
                latches++;
                CHECK_EQ_INT(rearm_op(&c, t + 1, &enable), 0);  /* the beat is accepted: re-arm ok */
                CHECK_EQ_INT(enable, 1);
                since = t + 1;
            }
            CHECK(t + 1 - since <= (N + 2) * P);                /* never enabled past a window */
        }
        CHECK(latches >= 20);
    }
}

/* A restart after expiry (a). wfs-ctrl ran an hour at 1 kHz (counter 3,600,000), dies, and comes
 * back counting from 0. The silence latched the arm; the restart does not clear it; its first
 * beat is a lapse the next poll sees; then the operator re-arms and the run goes on. */
static void test_restart_after_expiry(void) {
    safety_core_t c;
    int enable;
    uint64_t t;

    safety_init(&c);
    safety_heartbeat(&c, 3600000u, T0);
    poll(&c, S_GOOD, T0);
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);
    CHECK_EQ_INT(poll(&c, S_GOOD, T0 + N * P - 1), 0);
    CHECK_EQ_INT(poll(&c, S_GOOD, T0 + N * P), 1);              /* silent: stopped */
    CHECK_EQ_INT(c.estop.reason, ESTOP_HEARTBEAT);
    t = T0 + N * P + 3 * P;
    safety_heartbeat(&c, 0, t);                                 /* the restart: counter 0 */
    CHECK_EQ_INT(c.wd.last_tick, 0);
    CHECK_EQ_INT(c.estop.latched, 1);                           /* a beat clears nothing */
    CHECK_EQ_INT(rearm_op(&c, t, &enable), EBUSY);              /* the lapse is not yet seen */
    CHECK_EQ_INT(enable, 0);
    CHECK_EQ_INT(poll(&c, S_GOOD, t + 1), 0);                   /* seen; already latched */
    CHECK_EQ_INT(c.estop.reason, ESTOP_HEARTBEAT);
    CHECK_EQ_INT(rearm_op(&c, t + 1, &enable), 0);
    CHECK_EQ_INT(enable, 1);
    for (uint32_t tick = 1; tick < 200; tick++) {               /* it keeps the arm alive */
        t += P;
        safety_heartbeat(&c, tick, t);
        CHECK_EQ_INT(poll(&c, S_GOOD, t + 1), 0);
    }
    CHECK_EQ_INT(c.estop.latched, 0);

    /* No poll saw the silence at all: the lapse alone stops the arm, and a re-arm follows. */
    safety_init(&c);
    safety_heartbeat(&c, 3600000u, T0);
    poll(&c, S_GOOD, T0);
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);
    safety_heartbeat(&c, 0, T0 + N * P + 5);
    CHECK_EQ_INT(poll(&c, S_GOOD, T0 + N * P + 6), 1);
    CHECK_EQ_INT(c.estop.reason, ESTOP_HEARTBEAT);
    CHECK_EQ_INT(rearm_op(&c, T0 + N * P + 6, &enable), 0);
    CHECK_EQ_INT(c.estop.latched, 0);
}

/* A restart before expiry (b): the low ticks are ignored while the watchdog is live, so the arm
 * is stopped N periods after the last good beat; the first beat after that starts the new run,
 * the poll sees the lapse, and one operator re-arm later it is running again. */
static void test_restart_before_expiry(void) {
    safety_core_t c;
    int enable;
    uint64_t t;
    uint32_t tick = 0;

    healthy(&c, T0);
    safety_heartbeat(&c, 3600000u, T0);
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);
    for (t = T0 + P / 2; t < T0 + N * P; t += P / 2, tick++) {
        safety_heartbeat(&c, tick, t);                          /* 0, 1, 2, ...: ignored */
        CHECK_EQ_INT(c.wd.last_tick, 3600000u);
        CHECK_EQ_INT(poll(&c, S_GOOD, t + 1), 0);
    }
    safety_heartbeat(&c, tick, t);                              /* on the expired watchdog */
    CHECK_EQ_INT(c.wd.last_tick, tick);
    CHECK_EQ_INT(poll(&c, S_GOOD, t + 1), 1);
    CHECK_EQ_INT(c.estop.reason, ESTOP_HEARTBEAT);
    CHECK_EQ_INT(rearm_op(&c, t + 1, &enable), 0);
    for (int i = 0; i < 200; i++) {
        tick++;
        t += P;
        safety_heartbeat(&c, tick, t);
        CHECK_EQ_INT(poll(&c, S_GOOD, t + 1), 0);
    }
    CHECK_EQ_INT(c.estop.latched, 0);
}

/* FS-81: anyone stops, with no credential at all, from any state; one brake per latch. */
static void test_user_stop(void) {
    safety_core_t c;
    int enable;

    healthy(&c, T0);
    rearm_op(&c, T0, &enable);
    CHECK_EQ_INT(safety_user_stop(&c, T0 + 5), 1);
    CHECK_EQ_INT(c.estop.reason, ESTOP_USER);
    CHECK_EQ_INT(c.estop.latched, 1);
    CHECK_EQ_INT(safety_user_stop(&c, T0 + 6), 0);
    CHECK_EQ_INT(c.estop.sets, 1);
    CHECK_EQ_INT((long long)c.estop.t_set_ns, (long long)(T0 + 5));
    poll(&c, S_GOOD, T0 + 7);                                   /* the arm is fine: still stopped */
    CHECK_EQ_INT(c.estop.latched, 1);
    CHECK_EQ_INT(rearm_op(&c, T0 + 7, &enable), 0);             /* an operator releases it */
    CHECK_EQ_INT(c.estop.latched, 0);
}

/* FS-85: who may re-arm, end to end: root, primary group, supplementary group; nobody else. */
static void test_rearm_credentials(void) {
    safety_core_t c;
    int enable;
    uint32_t supp[3] = { 4, 5, OP };
    uint32_t other[3] = { 4, 5, 6 };

    healthy(&c, T0);
    CHECK_EQ_INT(rearm_with(&c, S_GOOD, 1000, 1000, other, 3, T0, &enable), EPERM);
    CHECK_EQ_INT(rearm_with(&c, S_GOOD, 1000, 1000, supp, 2, T0, &enable), EPERM);
    CHECK_EQ_INT(rearm_with(&c, S_GOOD, 1000, 1000, NULL, 3, T0, &enable), EPERM);
    CHECK_EQ_INT(c.estop.latched, 1);
    CHECK_EQ_INT(rearm_with(&c, S_GOOD, 1000, 1000, supp, 3, T0, &enable), 0);
    CHECK_EQ_INT(enable, 1);
    healthy(&c, T0);
    CHECK_EQ_INT(rearm_with(&c, S_GOOD, 0, 0, NULL, 0, T0, &enable), 0);        /* root */
    healthy(&c, T0);
    CHECK_EQ_INT(rearm_with(&c, S_GOOD, 1000, OP, NULL, 0, T0, &enable), 0);    /* primary group */
    healthy(&c, T0);                                            /* EPERM comes before EBUSY */
    poll(&c, S_LIMIT, T0 + 1);
    CHECK_EQ_INT(rearm_with(&c, S_LIMIT, 1000, 1000, NULL, 0, T0 + 1, &enable), EPERM);
    CHECK_EQ_INT(rearm_with(&c, S_NULL, 1000, 1000, NULL, 0, T0 + 1, &enable), EPERM);
}

/* Cycles repeat, the counters wrap harmlessly. */
static void test_cycles_and_wrap(void) {
    safety_core_t c;
    safety_snapshot_t n;
    int enable;

    healthy(&c, T0);
    c.polls = UINT32_MAX;
    c.estop.sets = UINT32_MAX;
    CHECK_EQ_INT(rearm_op(&c, T0, &enable), 0);
    CHECK_EQ_INT(poll(&c, S_LIMIT, T0 + 1), 1);                 /* polls wraps from MAX to 0 here */
    CHECK_EQ_INT(c.estop.sets, 0);
    CHECK_EQ_INT(c.estop.latched, 1);
    CHECK_EQ_INT(c.polls, 0);
    CHECK_EQ_INT(poll(&c, S_GOOD, T0 + 2), 0);
    safety_snapshot(&c, T0 + 2, &n);
    CHECK_EQ_INT(n.polls, 1);
    CHECK_EQ_INT(rearm_op(&c, T0 + 2, &enable), 0);
    CHECK_EQ_INT(c.estop.latched, 0);
    for (int i = 0; i < 100; i++) {                             /* many stop / re-arm cycles */
        CHECK_EQ_INT(safety_user_stop(&c, T0 + 10 + (uint64_t)i), 1);
        CHECK_EQ_INT(rearm_op(&c, T0 + 10 + (uint64_t)i, &enable), 0);
        CHECK_EQ_INT(enable, 1);
    }
}

static void test_snapshot(void) {
    safety_core_t c;
    safety_snapshot_t n;
    int enable;

    healthy(&c, T0);
    rearm_op(&c, T0, &enable);
    poll(&c, S_SPEED, T0 + 3 * P);                              /* speed on joint 1, beat stale */
    safety_snapshot(&c, T0 + 3 * P, &n);
    CHECK_EQ_INT(n.latched, 1);
    CHECK_EQ_INT(n.reason, ESTOP_LIMIT);
    CHECK_EQ_INT(n.sets, 1);
    CHECK_EQ_INT(n.verdict, MON_JOINT_SPEED);
    CHECK_EQ_INT(n.joint, 1);
    CHECK_EQ_INT(n.hb_missed, 3);
    safety_snapshot(&c, T0, &n);
    CHECK_EQ_INT(n.hb_missed, 0);
}

/* Random mixes of polls, beats, stops and re-arms against a reference. The latch must go from
 * set to clear only in a re-arm by an operator with a healthy fresh state and a live controller. */
static void test_against_a_model(void) {
    safety_core_t c;
    uint64_t s = 2026, t = T0, hb_t = 0;
    int m_latched = 1, hb_armed = 0, cleared = 0, m_lapse = 0;
    uint32_t tick = 0;

    safety_init(&c);
    for (int i = 0; i < 40000; i++) {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        unsigned r = (unsigned)(s >> 33);
        int was = c.estop.latched;

        t += (r % 5) * (P / 2);
        switch (r % 6) {
        case 0:
        case 1: {                                               /* a poll, mostly healthy */
            cls_e k = (r >> 4) % 4 == 0 ? (cls_e)((r >> 8) % S_COUNT) : S_GOOD;
            int late = hb_armed && t > hb_t && (t - hb_t) / P >= N;
            int stop = k != S_GOOD || late || m_lapse;
            CHECK_EQ_INT(poll(&c, k, t), stop && !m_latched);
            m_latched = m_latched || stop;
            m_lapse = 0;                                        /* every poll consumes a lapse */
            break;
        }
        case 2:
            if (hb_armed && t > hb_t && (t - hb_t) / P >= N) {
                m_lapse = 1;                                    /* a beat on an expired watchdog */
            }
            safety_heartbeat(&c, ++tick, t);
            hb_armed = 1;
            hb_t = t;
            break;
        case 3:
            CHECK_EQ_INT(safety_user_stop(&c, t), !m_latched);
            m_latched = 1;
            break;
        default: {                                              /* a re-arm, operator or not */
            int op = (r >> 4) & 1, enable = -1;
            cls_e k = (r >> 9) % 3 == 0 ? (cls_e)((r >> 12) % S_COUNT) : S_GOOD;
            int live = hb_armed && !m_lapse && !(t > hb_t && (t - hb_t) / P >= N);
            int err = rearm_with(&c, k, op ? 7 : 1000, op ? OP : 1000, NULL, 0, t, &enable);
            int want = !m_latched ? 0 : (!op ? EPERM : (!(k == S_GOOD && live) ? EBUSY : 0));
            CHECK_EQ_INT(err, want);
            CHECK_EQ_INT(enable, m_latched && want == 0);
            if (m_latched && want == 0) {
                m_latched = 0;
                cleared++;
            }
            if (was && !c.estop.latched) {
                CHECK(op && k == S_GOOD && live);
            }
            break;
        }
        }
        if (r % 6 < 4) {
            CHECK(!(was && !c.estop.latched));                  /* nothing but a re-arm clears */
        }
        CHECK_EQ_INT(c.estop.latched, m_latched);
    }
    CHECK(cleared > 50);                                        /* the run really did cycle */
}

int main(void) {
    test_start_state();
    test_never_clears_by_itself();
    test_rearm_happy_path();
    test_rearm_refused_per_condition();
    test_rearm_judges_a_fresh_check();
    test_reasons_and_first_reason();
    test_heartbeat_stop_and_precedence();
    test_stuck_controller_stops_the_arm();
    test_stutter_latches_every_window();
    test_restart_after_expiry();
    test_restart_before_expiry();
    test_user_stop();
    test_rearm_credentials();
    test_cycles_and_wrap();
    test_snapshot();
    test_against_a_model();
    return UT_DONE();
}
