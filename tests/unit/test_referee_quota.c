// SOURCES: qnx/referee/quota.c qnx/referee/why.c
/* tests/unit/test_referee_quota.c -- kilograms moved per hour per user (P1-12).
 *
 * Worked by hand (default limit 3 kg an hour, minutes are t / 60, the window is the current
 * minute and the 60 before it, so minute m leaves at the start of minute m + 61):
 *   t = 0 s (minute 0)    1.0 kg    t = 100 s (minute 1)   1.0 kg    t = 200 s (minute 3)  1.0 kg
 * so 3.0 kg is in the window and a fourth move of 0.5 kg is refused; minute 0 leaves the window
 * at t = 61 * 60 = 3660 s, minute 1 at 3720 s and minute 3 at 3840 s.
 * A 1000-step model check compares the ledger with a list of every charge: it must equal the sum
 * of the last 61 whole minutes, and so is never LESS than the exact last 3600 seconds. (With 60
 * buckets this check failed 42 times: a charge made late in a minute was dropped up to 59 s
 * before its hour was over.) */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/quota.h"
#include "ut.h"

#define VISH 1002
#define LEAD 1003
#define AGENT 1004

static quota_ledger_t L;

static void test_the_worked_example(void) {
    quota_verdict_t v;
    quota_init(&L, 3.0);
    CHECK_EQ_INT(quota_charge(&L, VISH, 1.0, 0, &v), 0);
    CHECK_EQ_INT(quota_charge(&L, VISH, 1.0, 100, &v), 0);
    CHECK_EQ_INT(quota_charge(&L, VISH, 1.0, 200, &v), 0);          /* exactly 3.0: allowed */
    CHECK_NEAR(quota_used(&L, VISH, 200), 3.0, 1e-12);
    CHECK_EQ_INT(quota_charge(&L, VISH, 0.5, 300, &v), WFS_ERR_QUOTA);
    CHECK_EQ_INT(v.refused, 1);
    CHECK_EQ_INT(v.never, 0);
    CHECK_EQ_INT(v.full, 0);
    CHECK_NEAR(v.used_kg, 3.0, 1e-12);
    CHECK_NEAR(v.limit_kg, 3.0, 0.0);
    CHECK_NEAR(v.mass_kg, 0.5, 0.0);
    CHECK_EQ_INT(v.retry_s, 3660 - 300);                            /* minute 0 leaves at 3660 */
    CHECK_NEAR(quota_used(&L, VISH, 300), 3.0, 1e-12);              /* the refusal charged none */
    CHECK_EQ_INT(quota_check(&L, VISH, 0.5, 3659, &v), WFS_ERR_QUOTA);   /* still in the window */
    CHECK_EQ_INT(v.retry_s, 1);
    CHECK_NEAR(quota_used(&L, VISH, 3600), 3.0, 1e-12);       /* the exact hour is over: kept  */
    CHECK_EQ_INT(quota_check(&L, VISH, 0.5, 3660, &v), 0);              /* minute 0 is out */
    CHECK_NEAR(quota_used(&L, VISH, 3660), 2.0, 1e-12);
    CHECK_NEAR(quota_used(&L, VISH, 3720), 1.0, 1e-12);                 /* minute 1 out at 3720 */
    CHECK_NEAR(quota_used(&L, VISH, 3840), 0.0, 1e-12);                 /* minute 3 out at 3840 */
    CHECK_EQ_INT(quota_charge(&L, VISH, 0.5, 3660, &v), 0);
    CHECK_NEAR(quota_used(&L, VISH, 3660), 2.5, 1e-12);
    /* Needing more than one bucket to leave: 2.5 + 1.5 over 3.0 waits for minute 1 as well. */
    CHECK_EQ_INT(quota_check(&L, VISH, 1.5, 3660, &v), WFS_ERR_QUOTA);
    CHECK_EQ_INT(v.retry_s, 3720 - 3660);                               /* minute 1: 1.0 kg  */
    CHECK_EQ_INT(quota_check(&L, VISH, 2.5, 3660, &v), WFS_ERR_QUOTA);
    CHECK_EQ_INT(v.retry_s, 3840 - 3660);                               /* needs minute 3 too */
}

static void test_users_are_separate_and_limits_are_per_user(void) {
    quota_verdict_t v;
    quota_init(&L, 3.0);
    CHECK_EQ_INT(quota_charge(&L, VISH, 3.0, 10, &v), 0);
    CHECK_EQ_INT(quota_charge(&L, VISH, 0.1, 11, &v), WFS_ERR_QUOTA);
    CHECK_EQ_INT(quota_charge(&L, LEAD, 3.0, 12, &v), 0);           /* another user, own ledger */
    CHECK_EQ_INT(quota_set_limit(&L, LEAD, 10.0), 0);
    CHECK_EQ_INT(quota_charge(&L, LEAD, 7.0, 13, &v), 0);           /* the 3.0 counted, 10 now  */
    CHECK_EQ_INT(quota_charge(&L, LEAD, 0.1, 14, &v), WFS_ERR_QUOTA);
    CHECK_NEAR(v.limit_kg, 10.0, 0.0);
    CHECK_EQ_INT(quota_set_limit(&L, AGENT, 0.0), 0);               /* 0 is "no quota"          */
    CHECK_EQ_INT(quota_charge(&L, AGENT, 500.0, 15, &v), 0);
    CHECK_NEAR(quota_used(&L, AGENT, 15), 0.0, 0.0);                /* nothing is kept for them */
    CHECK_EQ_INT(quota_charge(&L, 7777, 3.0, 16, &v), 0);           /* unknown user: default   */
    CHECK_EQ_INT(quota_charge(&L, 7777, 0.1, 17, &v), WFS_ERR_QUOTA);
    CHECK_EQ_INT(quota_set_limit(&L, VISH, 4.0), 0);                /* a limit set later applies */
    CHECK_EQ_INT(quota_check(&L, VISH, 1.0, 20, &v), 0);
    CHECK_NEAR(quota_used(&L, VISH, 20), 3.0, 1e-12);               /* and the charges stay      */
    /* With no default and no own limit nothing is ever refused. */
    quota_init(&L, 0.0);
    CHECK_EQ_INT(quota_charge(&L, VISH, 1e6, 1, &v), 0);
    quota_init(&L, NAN);
    CHECK_EQ_INT(quota_charge(&L, VISH, 1e6, 1, &v), 0);
    quota_init(&L, -5.0);
    CHECK_EQ_INT(quota_charge(&L, VISH, 1e6, 1, &v), 0);
}

static void test_a_move_over_the_limit_alone_can_never_fit(void) {
    quota_verdict_t v;
    quota_init(&L, 3.0);
    CHECK_EQ_INT(quota_check(&L, VISH, 3.0, 0, &v), 0);             /* exactly the limit fits   */
    CHECK_EQ_INT(quota_check(&L, VISH, 3.0001, 0, &v), WFS_ERR_QUOTA);
    CHECK_EQ_INT(v.never, 1);
    CHECK_EQ_INT(v.retry_s, 0);
    CHECK_EQ_INT(quota_charge(&L, VISH, 4.0, 0, &v), WFS_ERR_QUOTA);
    CHECK_NEAR(quota_used(&L, VISH, 0), 0.0, 0.0);
}

static void test_check_changes_nothing(void) {
    quota_ledger_t before;
    quota_verdict_t v;
    quota_init(&L, 3.0);
    quota_charge(&L, VISH, 1.0, 100, &v);
    quota_set_limit(&L, LEAD, 9.0);
    before = L;
    quota_check(&L, VISH, 1.0, 5000, &v);
    quota_check(&L, VISH, 5.0, 100, &v);
    quota_check(&L, 31337, 1.0, 100, &v);
    quota_used(&L, VISH, 90000);
    CHECK(memcmp(&before, &L, sizeof L) == 0);
}

static void test_refund(void) {
    quota_verdict_t v;
    quota_init(&L, 3.0);
    CHECK_EQ_INT(quota_charge(&L, VISH, 2.0, 100, &v), 0);
    CHECK_EQ_INT(quota_charge(&L, VISH, 0.5, 700, &v), 0);
    CHECK_EQ_INT(quota_refund(&L, VISH, 2.0, 100, 710), 0);          /* the first move never ran */
    CHECK_NEAR(quota_used(&L, VISH, 710), 0.5, 1e-12);
    CHECK_EQ_INT(quota_refund(&L, VISH, 5.0, 700, 710), 0);          /* never below zero         */
    CHECK_NEAR(quota_used(&L, VISH, 710), 0.0, 0.0);
    CHECK_EQ_INT(quota_refund(&L, VISH, 1.0, 100, 710), 0);          /* a minute with nothing    */
    CHECK_EQ_INT(quota_refund(&L, VISH, 1.0, 100, 4000), -1);        /* aged out: nothing to take */
    CHECK_EQ_INT(quota_refund(&L, VISH, 1.0, 5000, 710), -1);        /* from the future          */
    CHECK_EQ_INT(quota_refund(&L, LEAD, 1.0, 100, 710), -1);         /* unknown user             */
    CHECK_EQ_INT(quota_refund(&L, VISH, -1.0, 100, 710), -1);
    CHECK_EQ_INT(quota_refund(NULL, VISH, 1.0, 100, 710), -1);
    /* A refund frees room for the next move. */
    quota_init(&L, 3.0);
    quota_charge(&L, VISH, 3.0, 50, &v);
    CHECK_EQ_INT(quota_check(&L, VISH, 1.0, 60, &v), WFS_ERR_QUOTA);
    CHECK_EQ_INT(quota_refund(&L, VISH, 3.0, 50, 60), 0);
    CHECK_EQ_INT(quota_check(&L, VISH, 1.0, 60, &v), 0);
}

/* A clock that steps back must not make charges age out early. */
static void test_clock_steps_back(void) {
    quota_verdict_t v;
    quota_init(&L, 3.0);
    CHECK_EQ_INT(quota_charge(&L, VISH, 3.0, 10000, &v), 0);
    CHECK_NEAR(quota_used(&L, VISH, 5), 3.0, 1e-12);
    CHECK_EQ_INT(quota_check(&L, VISH, 1.0, 5, &v), WFS_ERR_QUOTA);
    CHECK_EQ_INT(quota_charge(&L, VISH, 1.0, 9000, &v), WFS_ERR_QUOTA);
}

static void test_full_ledger(void) {
    quota_verdict_t v;
    char why[200];
    quota_init(&L, 3.0);
    for (uint32_t i = 0; i < WFS_QUOTA_USERS_MAX; i++) {
        CHECK_EQ_INT(quota_charge(&L, 2000 + i, 1.0, 100, &v), 0);
    }
    CHECK_EQ_INT(quota_charge(&L, 3000, 1.0, 101, &v), WFS_ERR_QUOTA);   /* no slot: do not guess */
    CHECK_EQ_INT(v.full, 1);
    int nfull = quota_format_why(why, sizeof why, "newcomer", "gear", &v);
    CHECK_EQ_INT(nfull, (int)strlen(why));
    CHECK_STR_EQ(why, "The quota ledger holds 16 users who have all moved parts in the last hour. "
                      "Try again later.\n");
    CHECK_EQ_INT(quota_check(&L, 3000, 1.0, 101, &v), 0);                /* a look needs no slot  */
    CHECK_EQ_INT(quota_charge(&L, 2000, 1.0, 101, &v), 0);               /* a known user can */
    /* An hour later every window is empty: the slots are reclaimed. */
    CHECK_EQ_INT(quota_charge(&L, 3000, 1.0, 100 + 3600 + 60, &v), 0);   /* minute 1 left at 3720 */
    CHECK_NEAR(quota_used(&L, 3000, 100 + 3600 + 60), 1.0, 0.0);
    /* Own limits are never reclaimed, so a full table of them refuses a 17th. */
    quota_init(&L, 3.0);
    for (uint32_t i = 0; i < WFS_QUOTA_USERS_MAX; i++) {
        CHECK_EQ_INT(quota_set_limit(&L, 2000 + i, 5.0), 0);
    }
    CHECK_EQ_INT(quota_set_limit(&L, 3000, 5.0), -1);
    CHECK_EQ_INT(quota_set_limit(&L, 2005, 6.0), 0);                     /* but a change is fine  */
    CHECK_EQ_INT(quota_charge(&L, 3000, 1.0, 1000000, &v), WFS_ERR_QUOTA);
    CHECK_EQ_INT(v.full, 1);
}

static void test_bad_arguments(void) {
    quota_verdict_t v;
    quota_init(&L, 3.0);
    CHECK_EQ_INT(quota_check(NULL, VISH, 1.0, 0, &v), EINVAL);
    CHECK_EQ_INT(quota_check(&L, VISH, -1.0, 0, &v), EINVAL);
    CHECK_EQ_INT(quota_check(&L, VISH, NAN, 0, &v), EINVAL);
    CHECK_EQ_INT(quota_check(&L, VISH, INFINITY, 0, &v), EINVAL);
    CHECK_EQ_INT(quota_charge(&L, VISH, NAN, 0, &v), EINVAL);
    CHECK_EQ_INT(quota_charge(&L, VISH, 0.5, 0, NULL), 0);               /* v may be NULL         */
    CHECK_EQ_INT(quota_check(&L, VISH, 0.0, 0, NULL), 0);                /* zero mass is fine     */
    CHECK_EQ_INT(quota_set_limit(NULL, VISH, 1.0), -1);
    CHECK_EQ_INT(quota_set_limit(&L, VISH, -1.0), -1);
    CHECK_EQ_INT(quota_set_limit(&L, VISH, NAN), -1);
    CHECK_EQ_INT(quota_set_limit(&L, VISH, INFINITY), -1);
    CHECK_NEAR(quota_used(NULL, VISH, 0), 0.0, 0.0);
    /* The user decides between EACCES (FS-91's row, proposed) and EDQUOT in errmap.h; either. */
    CHECK(WFS_ERR_QUOTA == EACCES || WFS_ERR_QUOTA == EDQUOT);
}

static void test_sentence(void) {
    quota_verdict_t v;
    char why[200];
    quota_init(&L, 3.0);
    quota_charge(&L, VISH, 2.9, 0, &v);
    CHECK_EQ_INT(quota_charge(&L, VISH, 0.5, 1, &v), WFS_ERR_QUOTA);
    int n = quota_format_why(why, sizeof why, "vishav", "motor", &v);
    CHECK_STR_EQ(why, "vishav has moved 2.9 kg in the last hour. "
                      "The limit is 3.0 kg an hour and motor adds 0.50 kg.\n");
    CHECK_EQ_INT(n, (int)strlen(why));
    CHECK_EQ_INT(quota_format_why(NULL, 10, "a", "b", &v), -1);
    CHECK_EQ_INT(quota_format_why(why, 0, "a", "b", &v), -1);
    CHECK_EQ_INT(quota_format_why(why, sizeof why, NULL, "b", &v), -1);
    CHECK_EQ_INT(quota_format_why(why, sizeof why, "a", "b", NULL), -1);
    CHECK_EQ_INT(quota_format_why(why, 10, "vishav", "motor", &v) > 10, 1);   /* cut, not overrun */
    CHECK_EQ_INT((int)strlen(why), 9);
}

/* ---- Model check ------------------------------------------------------------------------- */

typedef struct { uint64_t t; double kg; } ev_t;

static uint32_t rnd(void) {
    static uint32_t s = 88172645u;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

/* 1000 random charges and looks over about 33 simulated hours, three users. For each: the
 * ledger's total equals the sum of the events in the last 61 whole minutes (the stated rule), and
 * is never LESS than the sum of the events in the exact last 3600 seconds. */
static void test_model(void) {
    static ev_t ev[3][1200];
    int n[3] = {0, 0, 0};
    uint64_t t = 0;
    int refused = 0, allowed = 0;
    quota_verdict_t v;
    quota_init(&L, 4.0);
    for (int step = 0; step < 1000; step++) {
        int u = (int)(rnd() % 3);
        uint32_t uid = 5000 + (uint32_t)u;
        double kg = 0.1 * (double)(1 + rnd() % 20);                 /* 0.1 .. 2.0 kg */
        t += rnd() % 240;                                           /* up to 4 minutes */
        double minute_sum = 0.0, exact = 0.0;
        for (int i = 0; i < n[u]; i++) {
            if (t / 60 - ev[u][i].t / 60 < WFS_QUOTA_BUCKETS) minute_sum += ev[u][i].kg;
            if (t < ev[u][i].t + 3600) exact += ev[u][i].kg;
        }
        double used = quota_used(&L, uid, t);
        CHECK_NEAR(used, minute_sum, 1e-9);
        CHECK(used >= exact - 1e-9);
        int rc = quota_charge(&L, uid, kg, t, &v);
        CHECK_EQ_INT(rc != 0, minute_sum + kg > 4.0 + 1e-9);
        if (rc == 0) {
            ev[u][n[u]].t = t;
            ev[u][n[u]++].kg = kg;
            allowed++;
        } else {
            refused++;
        }
    }
    CHECK(allowed > 100);
    CHECK(refused > 100);                      /* the run really did hit the limit */
    printf("quota model: %d moves charged, %d refused over %llu simulated seconds\n", allowed,
           refused, (unsigned long long)t);
}

int main(void) {
    test_the_worked_example();
    test_users_are_separate_and_limits_are_per_user();
    test_a_move_over_the_limit_alone_can_never_fit();
    test_check_changes_nothing();
    test_refund();
    test_clock_steps_back();
    test_full_ledger();
    test_bad_arguments();
    test_sentence();
    test_model();
    return UT_DONE();
}
