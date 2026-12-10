// SOURCES: qnx/supervisor/restart_policy.c
/* tests/unit/test_supervisor_restart_policy.c -- the restart budget (technical-doc 7.2).
 *
 * Guards: the delay grows with each death inside the window and is capped; the sixth death inside
 * the window is refused (tier C: stay down, say so); deaths that fall out of the window are
 * forgotten; two processes keep separate histories.
 */
#include <stdio.h>

#include "../../qnx/supervisor/restart_policy.h"
#include "ut.h"

#define SEC 1000000000ULL

static void test_delay_grows_and_caps(void) {
    sup_history_t h = {{0}, 0};
    CHECK(sup_next_restart(&h, 10 * SEC) == WFS_SUP_DELAY_STEP_MS);
    CHECK(sup_next_restart(&h, 11 * SEC) == 2 * WFS_SUP_DELAY_STEP_MS);
    CHECK(sup_next_restart(&h, 12 * SEC) == 3 * WFS_SUP_DELAY_STEP_MS);
    int d4 = sup_next_restart(&h, 13 * SEC);
    CHECK(d4 == (4 * WFS_SUP_DELAY_STEP_MS > WFS_SUP_DELAY_MAX_MS ? WFS_SUP_DELAY_MAX_MS
                                                                  : 4 * WFS_SUP_DELAY_STEP_MS));
    CHECK(sup_next_restart(&h, 14 * SEC) <= WFS_SUP_DELAY_MAX_MS);
}

static void test_gives_up_after_the_budget(void) {
    sup_history_t h = {{0}, 0};
    for (int i = 0; i < WFS_SUP_RESTARTS_MAX; i++) {
        CHECK(sup_next_restart(&h, (100 + (uint64_t)i) * SEC) >= 0);
    }
    CHECK(sup_next_restart(&h, 110 * SEC) == -1);              /* the next one inside the window */
    CHECK(sup_next_restart(&h, 111 * SEC) == -1);              /* and it stays refused */
}

static void test_old_deaths_are_forgotten(void) {
    sup_history_t h = {{0}, 0};
    for (int i = 0; i < WFS_SUP_RESTARTS_MAX; i++) sup_next_restart(&h, (100 + (uint64_t)i) * SEC);
    CHECK(sup_next_restart(&h, 100 * SEC + (uint64_t)WFS_SUP_WINDOW_S * SEC - 1) == -1);
    /* One window after the last of them, every old death is out of the window. */
    uint64_t later = (100 + WFS_SUP_RESTARTS_MAX) * SEC + (uint64_t)WFS_SUP_WINDOW_S * SEC;
    CHECK(sup_next_restart(&h, later) == WFS_SUP_DELAY_STEP_MS);
}

static void test_histories_are_separate(void) {
    sup_history_t a = {{0}, 0}, b = {{0}, 0};
    for (int i = 0; i < WFS_SUP_RESTARTS_MAX; i++) sup_next_restart(&a, (50 + (uint64_t)i) * SEC);
    CHECK(sup_next_restart(&a, 60 * SEC) == -1);
    CHECK(sup_next_restart(&b, 60 * SEC) == WFS_SUP_DELAY_STEP_MS);
}

int main(void) {
    test_delay_grows_and_caps();
    test_gives_up_after_the_budget();
    test_old_deaths_are_forgotten();
    test_histories_are_separate();
    return UT_DONE();
}
