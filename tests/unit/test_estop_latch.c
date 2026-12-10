// SOURCES: qnx/safety/estop.c
/* tests/unit/test_estop_latch.c -- emergency-stop latch and re-arm (invariant I-8). */
#include <errno.h>

#include "../../qnx/safety/estop.h"
#include "ut.h"

static void test_starts_latched(void) {
    estop_t e;
    estop_init(&e);
    CHECK_EQ_INT(e.latched, 1);
    CHECK_EQ_INT(e.reason, ESTOP_STARTUP);
    CHECK_EQ_INT(estop_set(&e, ESTOP_USER, 5), 0);                  /* already latched */
    CHECK_EQ_INT(e.reason, ESTOP_STARTUP);
}

static void test_latch_and_rearm(void) {
    estop_t e;
    estop_init(&e);
    CHECK_EQ_INT(estop_rearm(&e, 1, 1), 0);
    CHECK_EQ_INT(e.latched, 0);

    CHECK_EQ_INT(estop_set(&e, ESTOP_LIMIT, 1000), 1);              /* newly latched */
    CHECK_EQ_INT(e.reason, ESTOP_LIMIT);
    CHECK_EQ_INT(e.t_set_ns, 1000);
    CHECK_EQ_INT(estop_set(&e, ESTOP_USER, 2000), 0);               /* keeps the first reason */
    CHECK_EQ_INT(e.reason, ESTOP_LIMIT);
    CHECK_EQ_INT(e.sets, 1);
}

static void test_rearm_needs_operator(void) {
    estop_t e;
    estop_init(&e);
    estop_rearm(&e, 1, 1);
    estop_set(&e, ESTOP_USER, 1);

    CHECK_EQ_INT(estop_rearm(&e, 0, 1), EPERM);                     /* not an operator */
    CHECK_EQ_INT(e.latched, 1);
    CHECK_EQ_INT(estop_rearm(&e, 1, 0), EBUSY);                     /* conditions still bad */
    CHECK_EQ_INT(e.latched, 1);
    CHECK_EQ_INT(estop_rearm(&e, 1, 1), 0);
    CHECK_EQ_INT(e.latched, 0);
    CHECK_EQ_INT(e.reason, ESTOP_NONE);
    CHECK_EQ_INT(estop_rearm(&e, 0, 0), 0);                         /* nothing to release */
}

static void test_who_may_rearm(void) {
    uint32_t none[1] = {0};
    uint32_t some[3] = {7, WFS_GID_OPERATOR, 9};
    CHECK_EQ_INT(estop_may_rearm(0, 55, none, 0), 1);               /* root */
    CHECK_EQ_INT(estop_may_rearm(1001, WFS_GID_OPERATOR, none, 0), 1);
    CHECK_EQ_INT(estop_may_rearm(1001, 55, some, 3), 1);            /* supplementary group */
    CHECK_EQ_INT(estop_may_rearm(1001, 55, some, 1), 0);            /* only the first listed */
    CHECK_EQ_INT(estop_may_rearm(1001, 55, none, 0), 0);
    /* a count past the wire limit is clamped, not trusted */
    uint32_t many[WFS_IPC_MAX_GROUPS + 2] = {0};
    many[WFS_IPC_MAX_GROUPS + 1] = WFS_GID_OPERATOR;
    CHECK_EQ_INT(estop_may_rearm(1001, 55, many, WFS_IPC_MAX_GROUPS + 2), 0);
}

int main(void) {
    test_starts_latched();
    test_latch_and_rearm();
    test_rearm_needs_operator();
    test_who_may_rearm();
    return UT_DONE();
}
