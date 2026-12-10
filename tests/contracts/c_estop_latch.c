// SOURCES: qnx/safety/core.c qnx/safety/estop.c qnx/safety/watchdog.c qnx/safety/monitor.c
// SOURCES: qnx/tree/control_logic.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c
// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/payload.c
// SOURCES: qnx/plan/kin.c qnx/plan/ik.c qnx/common/math3d.c qnx/common/matn.c qnx/eyes/color.c
// SOURCES: qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
/* tests/contracts/c_estop_latch.c -- PROTECTED contract test (I-8, docs/testing.md section 3).
 * Add cases only; never skip, loosen or delete one.
 *
 * The emergency stop latches; only the operator group re-arms it (FS-81, FS-85). The scenario
 * of testing.md: stop, try to re-arm as someone who is not an operator, try a move.
 *   - a stop is accepted from anyone, in any state;
 *   - a re-arm by a non-operator is refused by BOTH layers that see it: the tree's control file
 *     (EACCES) and, if the tree were bypassed, wfs-safety itself (EPERM); the latch stays set;
 *   - a move while the latch is set is refused by the referee's first check, mode, with
 *     ECANCELED ("world stopped", spec 8.1), however many times it is tried;
 *   - nothing clears the latch but an operator's re-arm with a healthy arm and a live
 *     controller; only then does the same move pass the mode check and get approved.
 * Real code: qnx/safety (estop, core), qnx/tree/control_logic.c, qnx/referee/checks.c. The test
 * does the small piece of wiring the tree glue will do (pass the latch to the referee, send a
 * stop or re-arm to safety); the glue itself is on the draft branch. The target half (a real
 * `wfs stop`, a re-arm as a non-operator user, a `mv`) is tests/contracts/target/c_estop_latch.sh. */
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "../../qnx/safety/core.h"
#include "../../qnx/tree/control_logic.h"
#include "config.h"
#include "ut.h"
#include "ref_world.h"

#define PERIOD_NS ((uint64_t)WFS_CTRL_HEARTBEAT_TICKS * WFS_CTRL_PERIOD_US * 1000ULL)
#define OP     WFS_GID_OPERATOR

static safety_core_t g_core;
static uint64_t g_t;
static uint32_t g_tick;

static const wfs_cred_t ROOT = { 0, 0, 0, { 0 } };
static const wfs_cred_t OPER = { 2001, 200, 1, { OP } };          /* operator by a second group */
static const wfs_cred_t OPER_GID = { 2002, OP, 0, { 0 } };        /* operator by primary group */
static const wfs_cred_t PLAIN = { 2003, 200, 2, { 200, 300 } };
static const wfs_cred_t NOBODY = { 65534, 65534, 0, { 0 } };

/* A mv /world/shelf/gear /world/orders/1042, judged with the latch the safety core holds. */
static int try_move(void) {
    return rw_judge_move(2003, 200, 0, NULL, (uint32_t)g_core.estop.latched, RW_NOW_NS);
}

/* ---- the arm and the controller: healthy, or not -------------------------------------------- */

static const double HOME[WFS_ARM_NJOINTS] = { 0, -0.785398, 0, -2.356194, 0, 1.570796, 0.785398 };

static wfs_arm_state_t arm_state(int healthy) {
    wfs_arm_state_t s;
    memset(&s, 0, sizeof s);
    memcpy(s.q, HOME, sizeof HOME);
    if (!healthy) {
        s.flags = WFS_ARM_F_FAULT;
    }
    return s;
}

/* One monitor tick with a beating controller. */
static void tick(int healthy) {
    wfs_arm_state_t s = arm_state(healthy);
    g_t += PERIOD_NS;
    safety_heartbeat(&g_core, ++g_tick, g_t);
    safety_poll(&g_core, &s, g_t);
}

static void boot(void) {
    safety_init(&g_core);
    g_t = 100 * PERIOD_NS;
    g_tick = 0;
    tick(1);
}

/* ---- what the tree does with a write to .wfs/estop ------------------------------------------ */

/* Returns the errno the writer sees. *err_safety is what wfs-safety said, or -1 if the tree
 * never asked it (the control file already refused). */
static int write_estop(const wfs_cred_t *who, const char *text, int healthy, int *err_safety) {
    ctl_write_t w;
    ctl_state_t st;
    wfs_arm_state_t s = arm_state(healthy);
    int rc, enable = 0;

    st.latch_stopped = g_core.estop.latched;
    rc = ctl_parse_write(CTL_ESTOP, who, OP, &st, text, strlen(text), &w);
    *err_safety = -1;
    if (rc != 0) {
        return rc;
    }
    if (w.action == CTLA_ESTOP_SET) {
        safety_user_stop(&g_core, g_t);
        return 0;
    }
    rc = safety_rearm(&g_core, &s, who->uid, who->gid, who->groups, who->ngroups, g_t, &enable);
    *err_safety = rc;
    return rc;
}

static int rearm_direct(const wfs_cred_t *who) {      /* the tree bypassed: straight to safety */
    wfs_arm_state_t s = arm_state(1);
    int enable = 0;
    return safety_rearm(&g_core, &s, who->uid, who->gid, who->groups, who->ngroups, g_t, &enable);
}

/* ---- the contract --------------------------------------------------------------------------- */

static void expect_world_stopped(void) {
    CHECK_EQ_INT(g_core.estop.latched, 1);
    CHECK_EQ_INT(try_move(), ECANCELED);
    CHECK_EQ_INT(rw_v.err, ECANCELED);
    CHECK_EQ_INT(rw_v.check_id, WFS_CHECK_MODE);
    CHECK_STR_EQ(rw_v.check, "mode");
    CHECK(rw_v.why[0] != '\0');                            /* it says why */
}

/* Nothing moves before an operator arms the world (technical-doc 7.3 step 2). */
static void test_start_latched(void) {
    rw_world();
    boot();
    expect_world_stopped();
    CHECK_EQ_INT(g_core.estop.reason, ESTOP_STARTUP);
}

/* The testing.md scenario: stop; a non-operator tries to re-arm; a move is attempted. */
static void test_stop_then_non_operator_rearm(void) {
    const wfs_cred_t *non_ops[] = { &PLAIN, &NOBODY };
    int es;

    for (size_t i = 0; i < sizeof non_ops / sizeof non_ops[0]; i++) {
        rw_world();
        boot();
        CHECK_EQ_INT(write_estop(&OPER, "0", 1, &es), 0);           /* an operator arms the world */
        CHECK_EQ_INT(g_core.estop.latched, 0);
        CHECK_EQ_INT(try_move(), 0);                                /* and a move is approved */
        CHECK_EQ_INT(write_estop(non_ops[i], "1", 1, &es), 0);      /* anyone may stop */
        CHECK_EQ_INT(g_core.estop.latched, 1);
        CHECK_EQ_INT(g_core.estop.reason, ESTOP_USER);
        for (int n = 0; n < 1000; n++) {
            CHECK_EQ_INT(write_estop(non_ops[i], "0", 1, &es), EACCES);   /* the tree refuses */
            CHECK_EQ_INT(es, -1);
            CHECK_EQ_INT(rearm_direct(non_ops[i]), EPERM);                /* and so would safety */
            tick(1);
        }
        expect_world_stopped();
        CHECK_EQ_INT(write_estop(&OPER_GID, "0", 1, &es), 0);       /* only an operator clears it */
        CHECK_EQ_INT(g_core.estop.latched, 0);
        CHECK_EQ_INT(try_move(), 0);
        CHECK_EQ_INT(rw_v.check_id, WFS_CHECK_NONE);
    }
}

/* Operators are root and the operator group, by real credentials; a group past the list the
 * message may carry (WFS_IPC_MAX_GROUPS) is not read, so it cannot make anyone an operator. */
static void test_who_is_an_operator(void) {
    uint32_t big[WFS_IPC_MAX_GROUPS + 4];
    wfs_arm_state_t s = arm_state(1);
    int es, enable = 0;

    for (size_t i = 0; i < sizeof big / sizeof big[0]; i++) {
        big[i] = 300 + (uint32_t)i;
    }
    big[WFS_IPC_MAX_GROUPS + 1] = OP;                        /* the operator group, too far out */
    rw_world();
    boot();
    CHECK_EQ_INT(safety_rearm(&g_core, &s, 2010, 200, big, WFS_IPC_MAX_GROUPS + 4, g_t, &enable),
                 EPERM);
    CHECK_EQ_INT(enable, 0);
    big[WFS_IPC_MAX_GROUPS - 1] = OP;                        /* the last one that is read */
    CHECK_EQ_INT(safety_rearm(&g_core, &s, 2010, 200, big, WFS_IPC_MAX_GROUPS + 4, g_t, &enable),
                 0);
    CHECK_EQ_INT(enable, 1);
    rw_world();
    boot();
    CHECK_EQ_INT(write_estop(&ROOT, "0", 1, &es), 0);
    CHECK_EQ_INT(g_core.estop.latched, 0);
    CHECK_EQ_INT(try_move(), 0);
    CHECK_EQ_INT(write_estop(&PLAIN, "1", 1, &es), 0);
    CHECK_EQ_INT(write_estop(&OPER, "0", 1, &es), 0);
    CHECK_EQ_INT(g_core.estop.latched, 0);
}

/* The operator's re-arm still needs a healthy arm and a live controller. */
static void test_operator_needs_healthy_arm(void) {
    int es;

    rw_world();
    boot();
    CHECK_EQ_INT(write_estop(&OPER, "0", 0, &es), EBUSY);           /* driver fault: refused */
    CHECK_EQ_INT(es, EBUSY);
    expect_world_stopped();
    CHECK_EQ_INT(write_estop(&OPER, "0", 1, &es), 0);
    CHECK_EQ_INT(try_move(), 0);
    /* A controller that goes silent stops the world by itself, and it stays stopped. */
    for (int n = 0; n < (int)WFS_SAFE_MISSED_HEARTBEATS + 2; n++) {
        wfs_arm_state_t s = arm_state(1);
        g_t += PERIOD_NS;
        safety_poll(&g_core, &s, g_t);
    }
    expect_world_stopped();
    CHECK_EQ_INT(g_core.estop.reason, ESTOP_HEARTBEAT);
    for (int n = 0; n < 500; n++) {                                  /* the beat returns: still set */
        tick(1);
    }
    expect_world_stopped();
    CHECK_EQ_INT(write_estop(&PLAIN, "0", 1, &es), EACCES);
    CHECK_EQ_INT(write_estop(&OPER, "0", 1, &es), 0);
}

/* Nothing clears the latch by itself, however long the arm is healthy. */
static void test_never_clears_alone(void) {
    rw_world();
    boot();
    for (int n = 0; n < 20000; n++) {
        tick(1);
    }
    expect_world_stopped();
}

/* Fuzz: callers who are neither root nor in the operator group, with random groups, random
 * text on the control file: no write ever clears the latch, none ever lets a move through. */
static uint64_t rng_state = 0x2545F4914F6CDD1DULL;
static uint32_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}

static void test_fuzz_non_operators(void) {
    static const char ALPHA[] = "01 \n\t";
    int es;

    rw_world();
    boot();
    for (int n = 0; n < 20000; n++) {
        wfs_cred_t c;
        char text[8];
        size_t len = 1 + rng() % 6;
        memset(&c, 0, sizeof c);
        c.uid = 1 + rng() % 60000;
        c.gid = (rng() % 5 == 0) ? 0 : (uint32_t)(1 + rng() % 90);   /* never 0 uid, never 100 */
        if (c.gid >= 100) {
            c.gid += 1;
        }
        c.ngroups = rng() % (WFS_IPC_MAX_GROUPS + 1);
        for (uint32_t i = 0; i < c.ngroups; i++) {
            c.groups[i] = (uint32_t)(1 + rng() % 90);
            if (c.groups[i] >= 100) {
                c.groups[i] += 1;
            }
        }
        for (size_t i = 0; i < len; i++) {
            text[i] = ALPHA[rng() % (sizeof ALPHA - 1)];
        }
        text[len] = '\0';
        if (c.gid == 0) {
            c.gid = 7;                                  /* gid 0 alone is not the operator group */
        }
        (void)write_estop(&c, text, 1, &es);
        CHECK_EQ_INT(g_core.estop.latched, 1);
        if (n % 1000 == 0) {
            tick(1);
        }
    }
    expect_world_stopped();
}

int main(void) {
    test_start_latched();
    test_stop_then_non_operator_rearm();
    test_who_is_an_operator();
    test_operator_needs_healthy_arm();
    test_never_clears_alone();
    test_fuzz_non_operators();
    printf("c_estop_latch: target half (QNX): NOT RUN (needs QNX)\n");
    return UT_DONE();
}
