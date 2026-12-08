// SOURCES: qnx/safety/estop.c
/* tests/unit/test_safety_estop.c -- the stop latch of wfs-safety (invariant I-8; FS-81: anyone
 * may stop; FS-85: only the operator group re-arms). The latch clears in one place only,
 * estop_rearm, and only for an operator when the conditions hold. */
#include <errno.h>
#include <stdint.h>

#include "../../qnx/safety/estop.h"
#include "ut.h"

#define OP WFS_GID_OPERATOR

static const estop_reason_e REASONS[] = { ESTOP_STARTUP, ESTOP_USER, ESTOP_LIMIT, ESTOP_HEARTBEAT,
                                          ESTOP_DRIVER };

/* A latch that starts set, with nothing moving before an operator arms it. */
static void test_init(void) {
    estop_t e;

    memset(&e, 0xAA, sizeof e);                         /* garbage in, defined state out */
    estop_init(&e);
    CHECK_EQ_INT(e.latched, 1);
    CHECK_EQ_INT(e.reason, ESTOP_STARTUP);
    CHECK_EQ_INT(e.sets, 0);
    CHECK_EQ_INT((long long)e.t_set_ns, 0);
}

/* FS-81: a stop on a stop changes nothing, the first reason stays, and the caller brakes once. */
static void test_set_is_idempotent_and_keeps_first_reason(void) {
    estop_t e;

    estop_init(&e);
    for (size_t i = 0; i < sizeof REASONS / sizeof REASONS[0]; i++) {
        CHECK_EQ_INT(estop_set(&e, REASONS[i], 1000 + i), 0);   /* already latched: no change */
    }
    CHECK_EQ_INT(e.latched, 1);
    CHECK_EQ_INT(e.reason, ESTOP_STARTUP);
    CHECK_EQ_INT(e.sets, 0);
    CHECK_EQ_INT((long long)e.t_set_ns, 0);
    CHECK_EQ_INT(estop_rearm(&e, 1, 1), 0);
    CHECK_EQ_INT(e.latched, 0);
    CHECK_EQ_INT(estop_set(&e, ESTOP_LIMIT, 5000), 1);      /* the one that changed state */
    CHECK_EQ_INT(estop_set(&e, ESTOP_USER, 6000), 0);       /* later reasons do not replace it */
    CHECK_EQ_INT(estop_set(&e, ESTOP_HEARTBEAT, 7000), 0);
    CHECK_EQ_INT(e.reason, ESTOP_LIMIT);
    CHECK_EQ_INT((long long)e.t_set_ns, 5000);
    CHECK_EQ_INT(e.sets, 1);
}

/* Every reason is stored as given, on the first stop since a re-arm. */
static void test_each_reason_is_stored(void) {
    for (size_t i = 1; i < sizeof REASONS / sizeof REASONS[0]; i++) {
        estop_t e;
        estop_init(&e);
        CHECK_EQ_INT(estop_rearm(&e, 1, 1), 0);
        CHECK_EQ_INT(estop_set(&e, REASONS[i], 42), 1);
        CHECK_EQ_INT(e.reason, REASONS[i]);
        CHECK_EQ_INT(e.latched, 1);
    }
}

/* FS-85: who may re-arm. Root, the primary group, or any supplementary group. */
static void test_may_rearm(void) {
    uint32_t none[2] = { 1, 2 };
    uint32_t second[3] = { 1, OP, 3 };
    uint32_t beyond[WFS_IPC_MAX_GROUPS + 2];

    CHECK_EQ_INT(estop_may_rearm(1000, 1000, NULL, 0), 0);
    CHECK_EQ_INT(estop_may_rearm(0, 1000, NULL, 0), 1);            /* root */
    CHECK_EQ_INT(estop_may_rearm(0, 0, none, 2), 1);
    CHECK_EQ_INT(estop_may_rearm(1000, OP, NULL, 0), 1);           /* primary group */
    CHECK_EQ_INT(estop_may_rearm(1000, 1000, none, 2), 0);
    CHECK_EQ_INT(estop_may_rearm(1000, 1000, second, 3), 1);       /* supplementary group */
    CHECK_EQ_INT(estop_may_rearm(1000, 1000, second, 1), 0);       /* only ngroups are read */
    CHECK_EQ_INT(estop_may_rearm(1000, 1000, second, 2), 1);
    CHECK_EQ_INT(estop_may_rearm(1000, OP - 1, none, 2), 0);       /* neighbours of the gid */
    CHECK_EQ_INT(estop_may_rearm(1000, OP + 1, none, 2), 0);
    CHECK_EQ_INT(estop_may_rearm(OP, OP - 1, none, 2), 0);         /* the uid is not a gid */
    CHECK_EQ_INT(estop_may_rearm(1000, 1000, NULL, 7), 0);         /* NULL list: no crash, no */
    CHECK_EQ_INT(estop_may_rearm(1000, 1000, none, 0), 0);
    for (size_t i = 0; i < sizeof beyond / sizeof beyond[0]; i++) {
        beyond[i] = 5;
    }
    beyond[WFS_IPC_MAX_GROUPS] = OP;                               /* past the cap: not read */
    CHECK_EQ_INT(estop_may_rearm(1000, 1000, beyond, WFS_IPC_MAX_GROUPS), 0);
    CHECK_EQ_INT(estop_may_rearm(1000, 1000, beyond, WFS_IPC_MAX_GROUPS + 1), 0);
    CHECK_EQ_INT(estop_may_rearm(1000, 1000, beyond, WFS_IPC_MAX_GROUPS + 2), 0);
    beyond[WFS_IPC_MAX_GROUPS - 1] = OP;                           /* the last one read */
    CHECK_EQ_INT(estop_may_rearm(1000, 1000, beyond, UINT32_MAX), 1);
    CHECK_EQ_INT(estop_may_rearm(1000, 1000, beyond, WFS_IPC_MAX_GROUPS), 1);
}

/* FS-85 and I-8: the latch does not clear for a caller who may not, nor with bad conditions;
 * who-may is judged before conditions, so a stranger learns nothing about the state. */
static void test_rearm_matrix(void) {
    estop_t e;

    estop_init(&e);
    CHECK_EQ_INT(estop_rearm(&e, 0, 1), EPERM);
    CHECK_EQ_INT(e.latched, 1);
    CHECK_EQ_INT(estop_rearm(&e, 0, 0), EPERM);                    /* EPERM before EBUSY */
    CHECK_EQ_INT(e.latched, 1);
    CHECK_EQ_INT(estop_rearm(&e, 1, 0), EBUSY);
    CHECK_EQ_INT(e.latched, 1);
    CHECK_EQ_INT(e.reason, ESTOP_STARTUP);                         /* a refusal changes nothing */
    CHECK_EQ_INT(estop_rearm(&e, 1, 1), 0);
    CHECK_EQ_INT(e.latched, 0);
    CHECK_EQ_INT(e.reason, ESTOP_NONE);
}

/* A latch that is not set is left alone, whoever asks (nothing to refuse). */
static void test_rearm_when_clear(void) {
    estop_t e;

    estop_init(&e);
    CHECK_EQ_INT(estop_rearm(&e, 1, 1), 0);
    CHECK_EQ_INT(estop_rearm(&e, 0, 0), 0);
    CHECK_EQ_INT(estop_rearm(&e, 0, 1), 0);
    CHECK_EQ_INT(e.latched, 0);
    CHECK_EQ_INT(e.sets, 0);
}

/* The sets counter wraps; the wrap must not unlatch or otherwise change the state. */
static void test_sets_counter_wraps(void) {
    estop_t e;

    estop_init(&e);
    CHECK_EQ_INT(estop_rearm(&e, 1, 1), 0);
    e.sets = UINT32_MAX;
    CHECK_EQ_INT(estop_set(&e, ESTOP_USER, 9), 1);
    CHECK_EQ_INT(e.sets, 0);                                       /* wrapped */
    CHECK_EQ_INT(e.latched, 1);
    CHECK_EQ_INT(e.reason, ESTOP_USER);
    CHECK_EQ_INT(estop_set(&e, ESTOP_LIMIT, 10), 0);
    CHECK_EQ_INT(e.sets, 0);
}

/* No sequence of stops, with any reason and any time, clears the latch. */
static void test_set_never_clears(void) {
    estop_t e;

    estop_init(&e);
    for (int i = 0; i < 1000; i++) {
        estop_set(&e, REASONS[i % 5], (uint64_t)i * 1000003u);
        CHECK_EQ_INT(e.latched, 1);
        (void)estop_may_rearm(0, 0, NULL, 0);                      /* asking is not doing */
    }
    CHECK_EQ_INT(e.latched, 1);
}

/* Model check: for 50000 random steps the state matches a three-line model, and the latch goes
 * from set to clear only on estop_rearm(may=1, ok=1). */
static void test_against_a_model(void) {
    estop_t e;
    int m_latched = 1;
    estop_reason_e m_reason = ESTOP_STARTUP;
    uint32_t m_sets = 0;
    uint64_t s = 12345;

    estop_init(&e);
    for (int i = 0; i < 50000; i++) {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        unsigned r = (unsigned)(s >> 33);
        int was = e.latched;

        if (r % 3 == 0) {
            estop_reason_e why = REASONS[(r >> 2) % 5];
            int changed = estop_set(&e, why, i);
            CHECK_EQ_INT(changed, !m_latched);
            if (!m_latched) {
                m_latched = 1;
                m_reason = why;
                m_sets++;
            }
        } else {
            int may = (r >> 3) & 1, ok = (r >> 4) & 1;
            int err = estop_rearm(&e, may, ok);
            int want = !m_latched ? 0 : (!may ? EPERM : (!ok ? EBUSY : 0));
            CHECK_EQ_INT(err, want);
            if (m_latched && may && ok) {
                m_latched = 0;
                m_reason = ESTOP_NONE;
            }
            if (was && !e.latched) {
                CHECK(may && ok);                                  /* the only way out */
            }
        }
        CHECK_EQ_INT(e.latched, m_latched);
        CHECK_EQ_INT(e.reason, m_reason);
        CHECK_EQ_INT(e.sets, m_sets);
    }
}

int main(void) {
    test_init();
    test_set_is_idempotent_and_keeps_first_reason();
    test_each_reason_is_stored();
    test_may_rearm();
    test_rearm_matrix();
    test_rearm_when_clear();
    test_sets_counter_wraps();
    test_set_never_clears();
    test_against_a_model();
    return UT_DONE();
}
