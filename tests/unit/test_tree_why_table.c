// SOURCES: qnx/tree/control_logic.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/eyes/color.c
/* tests/unit/test_tree_why_table.c -- the per-caller why and plan texts: FS-83 (keyed by uid, one
 * user never sees another's), a fixed capacity with the oldest text evicted, bounded and cleaned
 * storage, and content.md 4.4 (why is empty after a success). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/control_logic.h"
#include "ut.h"

static void get_is(const ctl_texts_t *t, ctl_text_e which, uint32_t uid, const char *want) {
    char out[WFS_CTL_PLAN_TEXT_MAX + 8];
    int n = ctl_text_get(t, which, uid, out, sizeof out);

    CHECK_STR_EQ(out, want);
    CHECK_EQ_INT(n, (int)strlen(want));
}

/* FS-83: why and plan are per caller (keyed by uid); one user never sees another's. */
static void test_per_caller_texts(void) {
    ctl_texts_t t;

    ctl_texts_init(&t);
    get_is(&t, CTX_WHY, 1001, "");                                 /* nobody has anything yet */
    ctl_text_set(&t, CTX_WHY, 1001, "motor is too heavy.\n");
    ctl_text_set(&t, CTX_WHY, 1002, "gear is busy.\n");
    ctl_text_set(&t, CTX_PLAN, 1001, "would succeed\n");
    get_is(&t, CTX_WHY, 1001, "motor is too heavy.\n");
    get_is(&t, CTX_WHY, 1002, "gear is busy.\n");
    get_is(&t, CTX_WHY, 1003, "");  /* FS-83: a third user sees none */
    get_is(&t, CTX_PLAN, 1001, "would succeed\n");
    get_is(&t, CTX_PLAN, 1002, "");                                /* 1002 never planned */
    get_is(&t, CTX_WHY, 0, "");                                    /* root's is not anyone's */
    ctl_text_set(&t, CTX_WHY, 1001, "a newer refusal.\n");         /* a new refusal replaces */
    get_is(&t, CTX_WHY, 1001, "a newer refusal.\n");
    get_is(&t, CTX_WHY, 1002, "gear is busy.\n");                  /* and touches no one else */
    ctl_text_clear(&t, CTX_WHY, 1001);  /* content.md 4.4: empty on success */
    get_is(&t, CTX_WHY, 1001, "");
    get_is(&t, CTX_PLAN, 1001, "would succeed\n");                 /* the plan text is separate */
    get_is(&t, CTX_WHY, 1002, "gear is busy.\n");
    ctl_text_clear(&t, CTX_PLAN, 1001);
    CHECK_EQ_INT(t.slot[0].used, 0);                               /* both empty: slot freed */
    ctl_text_clear(&t, CTX_WHY, 4242);  /* clearing a stranger is a no-op */
    get_is(&t, CTX_WHY, 1002, "gear is busy.\n");
    ctl_text_set(&t, CTX_WHY, 0xFFFFFFFFu, "edge uid.\n");
    get_is(&t, CTX_WHY, 0xFFFFFFFFu, "edge uid.\n");
    ctl_text_set(&t, CTX_WHY, 0, "root's own.\n");
    get_is(&t, CTX_WHY, 0, "root's own.\n");
    get_is(&t, CTX_WHY, 1002, "gear is busy.\n");
}

/* FS-83: the table is bounded and the oldest text goes first. */
static void test_texts_capacity_and_eviction(void) {
    ctl_texts_t t;
    char text[32];

    ctl_texts_init(&t);
    for (uint32_t u = 1; u <= WFS_CTL_CALLERS_MAX; u++) {          /* exactly full: nobody lost */
        snprintf(text, sizeof text, "why of %u.\n", (unsigned)u);
        ctl_text_set(&t, CTX_WHY, u, text);
        if (u == 2 || u == 3) {                                    /* these two also hold a plan */
            ctl_text_set(&t, CTX_PLAN, u, u == 2 ? "plan of 2.\n" : "plan of 3.\n");
        }
    }
    for (uint32_t u = 1; u <= WFS_CTL_CALLERS_MAX; u++) {
        snprintf(text, sizeof text, "why of %u.\n", (unsigned)u);
        get_is(&t, CTX_WHY, u, text);
    }
    ctl_text_set(&t, CTX_WHY, 1, "refreshed one.\n");             /* uid 1 is now the newest... */
    ctl_text_set(&t, CTX_WHY, 500, "a newcomer.\n");              /* ...so uid 2 is the oldest */
    get_is(&t, CTX_WHY, 2, "");
    get_is(&t, CTX_PLAN, 2, "");
    get_is(&t, CTX_PLAN, 500, ""); /* FS-83: no trace of uid 2 */
    get_is(&t, CTX_WHY, 1, "refreshed one.\n");
    get_is(&t, CTX_WHY, 500, "a newcomer.\n");
    get_is(&t, CTX_WHY, 3, "why of 3.\n");
    ctl_text_set(&t, CTX_PLAN, 501, "plan text\n");               /* another newcomer: uid 3 goes */
    get_is(&t, CTX_WHY, 3, "");
    get_is(&t, CTX_WHY, 501, "");                                  /* FS-83: nor of uid 3 */
    get_is(&t, CTX_PLAN, 3, "");
    get_is(&t, CTX_PLAN, 501, "plan text\n");
    for (uint32_t u = 1000; u < 1000 + 5 * WFS_CTL_CALLERS_MAX; u++) {   /* a long run of callers */
        ctl_text_set(&t, CTX_WHY, u, "x.\n");
    }
    int used = 0;
    for (int i = 0; i < WFS_CTL_CALLERS_MAX; i++) {
        used += t.slot[i].used;
    }
    CHECK_EQ_INT(used, WFS_CTL_CALLERS_MAX);  /* never more than the capacity */
    get_is(&t, CTX_WHY, 1000 + 5 * WFS_CTL_CALLERS_MAX - 1, "x.\n");   /* the newest are kept */
    get_is(&t, CTX_WHY, 1, "");                                    /* the old ones are gone */
    ctl_text_set(&t, CTX_WHY, 7777, "free slot after clear.\n");
    ctl_text_clear(&t, CTX_WHY, 7777);
    ctl_text_set(&t, CTX_WHY, 7778, "reuses it.\n");  /* a cleared slot is reused first */
    get_is(&t, CTX_WHY, 1000 + 5 * WFS_CTL_CALLERS_MAX - 1, "x.\n");   /* no one else was evicted */
}

/* Stored text is bounded, cleaned and never overruns. */
static void test_texts_bounds_and_cleaning(void) {
    static char huge[5000];
    char out[WFS_CTL_PLAN_TEXT_MAX + 64], small[8];
    ctl_texts_t t;

    ctl_texts_init(&t);
    memset(huge, 'w', sizeof huge - 1);
    ctl_text_set(&t, CTX_WHY, 5, huge);
    CHECK_EQ_INT(ctl_text_get(&t, CTX_WHY, 5, out, sizeof out), WFS_WHY_LEN - 1);
    ctl_text_set(&t, CTX_PLAN, 5, huge);
    CHECK_EQ_INT(ctl_text_get(&t, CTX_PLAN, 5, out, sizeof out), WFS_CTL_PLAN_TEXT_MAX - 1);
    CHECK_EQ_INT(ctl_text_get(&t, CTX_WHY, 5, out, sizeof out), WFS_WHY_LEN - 1);   /* untouched */

    ctl_text_set(&t, CTX_WHY, 6, "a\x01" "b\x1b[0m\x7f" "c\nd\t\xff" "e.\n");
    /* controls become '?', '\n' stays; SEC-07: a byte of 0x80 or above becomes '?' too (this
     * expectation was "d?\xff" "e" before the coordinator's SEC-07 ruling) */
    get_is(&t, CTX_WHY, 6, "a?b?[0m?c\nd??e.\n");

    /* SEC-07: UTF-8 never gets through: not a 2-byte, 3-byte or 4-byte sequence, not a lone
     * continuation byte, not 0x80 or 0xFF; every byte is replaced, so the length is unchanged */
    ctl_text_set(&t, CTX_WHY, 9, "caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80 \x80\xBF\xFF.\n");
    get_is(&t, CTX_WHY, 9, "caf?? ??? ???? ???.\n");
    ctl_text_set(&t, CTX_PLAN, 9, "move g\xC3\xA9" "ar\n");
    get_is(&t, CTX_PLAN, 9, "move g??ar\n");
    for (int b = 0x80; b <= 0xFF; b++) {                           /* every high byte, one by one */
        char in[4] = { 'a', (char)b, 'z', '\0' };
        ctl_text_set(&t, CTX_WHY, 9, in);
        get_is(&t, CTX_WHY, 9, "a?z");
    }
    for (int b = 1; b <= 0x7F; b++) {                              /* and every 7-bit byte */
        char in[4] = { 'a', (char)b, 'z', '\0' };
        char want[4] = { 'a', (char)b, 'z', '\0' };
        if ((b < 0x20 && b != '\n') || b == 0x7F) {
            want[1] = '?';
        }
        ctl_text_set(&t, CTX_WHY, 9, in);
        get_is(&t, CTX_WHY, 9, want);
    }

    ctl_text_set(&t, CTX_WHY, 7, "hello world\n");                 /* a small read buffer */
    CHECK_EQ_INT(ctl_text_get(&t, CTX_WHY, 7, small, sizeof small), 12);  /* full length reported */
    CHECK_STR_EQ(small, "hello w");                                /* copy cut and terminated */
    CHECK_EQ_INT(ctl_text_get(&t, CTX_WHY, 7, small, 1), 12);
    CHECK_STR_EQ(small, "");
    CHECK_EQ_INT(ctl_text_get(&t, CTX_WHY, 7, small, 0), 0);
    CHECK_EQ_INT(ctl_text_get(&t, CTX_WHY, 7, NULL, 8), 0);
    CHECK_EQ_INT(ctl_text_get(NULL, CTX_WHY, 7, small, sizeof small), 0);
    CHECK_STR_EQ(small, "");
    CHECK_EQ_INT(ctl_text_get(&t, (ctl_text_e)5, 7, small, sizeof small), 0);

    ctl_text_set(NULL, CTX_WHY, 1, "x");                           /* none of these may crash */
    ctl_text_set(&t, CTX_WHY, 8, NULL);
    ctl_text_set(&t, (ctl_text_e)9, 8, "x");
    ctl_text_clear(NULL, CTX_WHY, 1);
    ctl_text_clear(&t, (ctl_text_e)9, 7);
    ctl_texts_init(NULL);
    get_is(&t, CTX_WHY, 8, "");
    get_is(&t, CTX_WHY, 7, "hello world\n");
}

int main(void) {
    test_per_caller_texts();
    test_texts_capacity_and_eviction();
    test_texts_bounds_and_cleaning();
    return UT_DONE();
}
