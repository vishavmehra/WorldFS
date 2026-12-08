// SOURCES: qnx/common/logring.c qnx/tree/events.c qnx/tree/audit.c
/* tests/unit/test_logring_ring.c -- the fixed-size line ring: order, overwrite, truncation, a
 * model-checked wrap-around at the two real sizes (WFS_HISTORY_LINES, WFS_EVENT_RING), guard
 * bytes around the storage, and unusable rings. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "../../qnx/common/logring.h"
#include "../../qnx/tree/events.h"
#include "ut.h"

#define GUARD 16
#define CANARY 0xA5

static int guard_ok(const unsigned char *raw, size_t used) {
    for (size_t i = 0; i < GUARD; i++) {
        if (raw[i] != CANARY || raw[GUARD + used + i] != CANARY) {
            return 0;
        }
    }
    return 1;
}

static void test_basic_order(void) {
    char store[4 * 16];
    logring_t r;
    char out[16];

    logring_init(&r, store, 4, 16);
    CHECK_EQ_INT((long long)logring_next(&r), 1);
    CHECK_EQ_INT((long long)logring_oldest(&r), 1);
    CHECK_EQ_INT(logring_count(&r), 0);
    CHECK_EQ_INT(logring_get(&r, 1, out, sizeof out), LOGRING_FUTURE);
    CHECK_EQ_INT(logring_get(&r, 0, out, sizeof out), LOGRING_E_ARG);

    CHECK_EQ_INT((long long)logring_push(&r, "one"), 1);
    CHECK_EQ_INT((long long)logring_push(&r, "two"), 2);
    CHECK_EQ_INT((long long)logring_push(&r, ""), 3);
    CHECK_EQ_INT(logring_count(&r), 3);
    CHECK_EQ_INT((long long)logring_next(&r), 4);
    CHECK_EQ_INT(logring_get(&r, 1, out, sizeof out), 3);
    CHECK_STR_EQ(out, "one");
    CHECK_EQ_INT(logring_get(&r, 2, out, sizeof out), 3);
    CHECK_STR_EQ(out, "two");
    CHECK_EQ_INT(logring_get(&r, 3, out, sizeof out), 0);
    CHECK_STR_EQ(out, "");
    CHECK_EQ_INT(logring_get(&r, 4, out, sizeof out), LOGRING_FUTURE);
}

static void test_overwrite_oldest(void) {
    char store[3 * 8];
    logring_t r;
    char out[8];

    logring_init(&r, store, 3, 8);
    logring_push(&r, "a");
    logring_push(&r, "b");
    logring_push(&r, "c");
    CHECK_EQ_INT(logring_count(&r), 3);                  /* exactly full, nothing lost yet */
    CHECK_EQ_INT((long long)logring_oldest(&r), 1);
    CHECK_EQ_INT(logring_get(&r, 1, out, sizeof out), 1);
    CHECK_STR_EQ(out, "a");

    CHECK_EQ_INT((long long)logring_push(&r, "d"), 4);   /* the 4th line replaces the 1st */
    CHECK_EQ_INT(logring_count(&r), 3);
    CHECK_EQ_INT((long long)logring_oldest(&r), 2);
    CHECK_EQ_INT(logring_get(&r, 1, out, sizeof out), LOGRING_GONE);
    CHECK_EQ_INT(logring_get(&r, 2, out, sizeof out), 1);
    CHECK_STR_EQ(out, "b");
    CHECK_EQ_INT(logring_get(&r, 4, out, sizeof out), 1);
    CHECK_STR_EQ(out, "d");

    logring_push(&r, "e");
    logring_push(&r, "f");
    logring_push(&r, "g");                               /* a whole lap further */
    CHECK_EQ_INT((long long)logring_oldest(&r), 5);
    CHECK_EQ_INT(logring_get(&r, 4, out, sizeof out), LOGRING_GONE);
    CHECK_EQ_INT(logring_get(&r, 5, out, sizeof out), 1);
    CHECK_STR_EQ(out, "e");
    CHECK_EQ_INT(logring_get(&r, 7, out, sizeof out), 1);
    CHECK_STR_EQ(out, "g");
    CHECK_EQ_INT(logring_get(&r, 8, out, sizeof out), LOGRING_FUTURE);
}

static void test_slow_reader_resumes_at_oldest(void) {
    char store[4 * 8];
    logring_t r;
    char out[8], want[8];
    uint64_t at = 2;                                     /* the reader is waiting for line 2 */

    logring_init(&r, store, 4, 8);
    for (int i = 1; i <= 10; i++) {
        snprintf(want, sizeof want, "L%d", i);
        logring_push(&r, want);
    }
    CHECK_EQ_INT(logring_get(&r, at, out, sizeof out), LOGRING_GONE);
    at = logring_oldest(&r);
    CHECK_EQ_INT((long long)at, 7);
    for (int i = 7; i <= 10; i++, at++) {
        snprintf(want, sizeof want, "L%d", i);
        CHECK_EQ_INT(logring_get(&r, at, out, sizeof out), (int)strlen(want));
        CHECK_STR_EQ(out, want);
    }
    CHECK_EQ_INT(at == logring_next(&r), 1);
}

static void test_truncation_and_guards(void) {
    unsigned char raw[GUARD + 3 * 6 + GUARD];
    logring_t r;
    char out[16];

    memset(raw, CANARY, sizeof raw);
    logring_init(&r, (char *)raw + GUARD, 3, 6);         /* 5 characters and a NUL per line */
    logring_push(&r, "12345");                           /* exactly fits */
    logring_push(&r, "123456");                          /* one too long: cut */
    logring_push(&r, "0123456789ABCDEFGHIJ");            /* far too long */
    CHECK_EQ_INT(logring_get(&r, 1, out, sizeof out), 5);
    CHECK_STR_EQ(out, "12345");
    CHECK_EQ_INT(logring_get(&r, 2, out, sizeof out), 5);
    CHECK_STR_EQ(out, "12345");
    CHECK_EQ_INT(logring_get(&r, 3, out, sizeof out), 5);
    CHECK_STR_EQ(out, "01234");
    for (int i = 0; i < 100; i++) {
        logring_push(&r, "zzzzzzzzzzzzzzzzzzzzzzzzzzzz");
    }
    CHECK(guard_ok(raw, 3 * 6));                         /* nothing written outside the storage */

    logring_init(&r, (char *)raw + GUARD, 3, 2);         /* smallest legal line: one character */
    logring_push(&r, "xyz");
    CHECK_EQ_INT(logring_get(&r, 1, out, sizeof out), 1);
    CHECK_STR_EQ(out, "x");
    CHECK(guard_ok(raw, 3 * 6));
}

static void test_out_buffer_size(void) {
    char store[2 * 16];
    logring_t r;
    char out[16];

    logring_init(&r, store, 2, 16);
    logring_push(&r, "hello");
    memset(out, 'x', sizeof out);
    CHECK_EQ_INT(logring_get(&r, 1, out, 6), 5);         /* 5 + NUL fits in 6 */
    CHECK_STR_EQ(out, "hello");
    CHECK_EQ_INT(logring_get(&r, 1, out, 5), LOGRING_E_ARG);
    CHECK_EQ_INT(logring_get(&r, 1, out, 0), LOGRING_E_ARG);
    CHECK_EQ_INT(logring_get(&r, 1, NULL, 16), LOGRING_E_ARG);
}

static void test_unusable_rings(void) {
    char store[16];
    logring_t r;
    char out[8];

    logring_init(&r, NULL, 4, 8);
    CHECK_EQ_INT((long long)logring_push(&r, "a"), 0);
    CHECK_EQ_INT(logring_get(&r, 1, out, sizeof out), LOGRING_E_ARG);
    CHECK_EQ_INT(logring_count(&r), 0);
    logring_init(&r, store, 0, 8);
    CHECK_EQ_INT((long long)logring_push(&r, "a"), 0);
    CHECK_EQ_INT(logring_count(&r), 0);
    CHECK_EQ_INT((long long)logring_oldest(&r), 1);
    logring_init(&r, store, 4, 1);                       /* no room for a character */
    CHECK_EQ_INT((long long)logring_push(&r, "a"), 0);
    CHECK_EQ_INT(logring_get(&r, 1, out, sizeof out), LOGRING_E_ARG);
    logring_init(&r, store, 4, 0);
    CHECK_EQ_INT((long long)logring_push(&r, "a"), 0);

    logring_init(&r, store, 2, 8);
    CHECK_EQ_INT((long long)logring_push(&r, NULL), 0);
    CHECK_EQ_INT(logring_count(&r), 0);                  /* a refused push stores nothing */
    CHECK_EQ_INT((long long)logring_push(&r, "ok"), 1);

    logring_init(NULL, store, 2, 8);                     /* must not crash */
    CHECK_EQ_INT((long long)logring_push(NULL, "a"), 0);
    CHECK_EQ_INT((long long)logring_next(NULL), 1);
    CHECK_EQ_INT((long long)logring_oldest(NULL), 1);
    CHECK_EQ_INT(logring_count(NULL), 0);
    CHECK_EQ_INT(logring_get(NULL, 1, out, sizeof out), LOGRING_E_ARG);
}

/* Push 3.4 laps of lines into a ring and, after every push, compare the whole retained window
 * with a plain array of everything ever pushed. Same length lines would hide a slot mix-up, so
 * the text carries its own sequence number. */
static void model_check(uint32_t lines, uint32_t line_max) {
    static char store[1024 * 24];
    static char model[3500][24];
    logring_t r;
    char out[24];
    uint32_t total = lines * 3 + lines * 4 / 10;
    int bad = 0;

    CHECK(total <= 3500 && (size_t)lines * line_max <= sizeof store);
    logring_init(&r, store, lines, line_max);
    for (uint32_t i = 1; i <= total; i++) {
        snprintf(model[i], sizeof model[i], "line %u of %u", (unsigned)i, (unsigned)lines);
        if ((uint32_t)logring_push(&r, model[i]) != i) {
            bad++;
        }
        uint64_t oldest = i > lines ? i - lines + 1 : 1;
        if (logring_oldest(&r) != oldest || logring_next(&r) != i + 1ull
            || logring_count(&r) != i - oldest + 1) {
            bad++;
        }
        if ((i % 7 == 0 || i == total) && i > 0) {       /* the full window, in order */
            for (uint64_t s = oldest; s <= i; s++) {
                if (logring_get(&r, s, out, sizeof out) != (int)strlen(model[s])
                    || strcmp(out, model[s]) != 0) {
                    bad++;
                }
            }
            if (oldest > 1 && logring_get(&r, oldest - 1, out, sizeof out) != LOGRING_GONE) {
                bad++;
            }
            if (logring_get(&r, i + 1, out, sizeof out) != LOGRING_FUTURE) {
                bad++;
            }
        }
    }
    CHECK_EQ_INT(bad, 0);
}

static void test_model_at_real_sizes(void) {
    model_check(WFS_HISTORY_LINES, 24);
    model_check(WFS_EVENT_RING, 24);
    model_check(1, 24);                                  /* a one-line ring always holds the last */
    model_check(2, 24);
    model_check(7, 24);
}

/* The events ring as wfs-tree will use it: formatted event lines, WFS_EVENT_RING of them. */
static void test_event_lines_in_the_event_ring(void) {
    enum { LINE_MAX = 160 };
    static char store[WFS_EVENT_RING * LINE_MAX];
    logring_t r;
    char line[LINE_MAX], out[LINE_MAX], want[LINE_MAX];
    unsigned total = WFS_EVENT_RING + 500;

    CHECK_EQ_INT((long long)LOGRING_BYTES(WFS_EVENT_RING, LINE_MAX), (long long)sizeof store);
    logring_init(&r, store, WFS_EVENT_RING, LINE_MAX);
    for (unsigned i = 1; i <= total; i++) {
        events_format(line, sizeof line, i * 1000u, EV_APPEAR, "gear", "");
        CHECK_EQ_INT((long long)logring_push(&r, line), (long long)i);
    }
    CHECK_EQ_INT(logring_count(&r), WFS_EVENT_RING);
    CHECK_EQ_INT((long long)logring_oldest(&r), 501);
    events_format(want, sizeof want, 501u * 1000u, EV_APPEAR, "gear", "");
    CHECK_EQ_INT(logring_get(&r, 501, out, sizeof out) > 0, 1);
    CHECK_STR_EQ(out, want);
    CHECK_EQ_INT(logring_get(&r, 500, out, sizeof out), LOGRING_GONE);
    events_format(want, sizeof want, total * 1000u, EV_APPEAR, "gear", "");
    CHECK_EQ_INT(logring_get(&r, total, out, sizeof out) > 0, 1);
    CHECK_STR_EQ(out, want);
    CHECK(strchr(out, '\n') == NULL);                    /* lines are stored without a newline */
}

static void test_history_ring_size(void) {
    static char store[WFS_HISTORY_LINES * 96];
    logring_t r;
    char out[96];

    logring_init(&r, store, WFS_HISTORY_LINES, 96);
    for (unsigned i = 1; i <= WFS_HISTORY_LINES; i++) {
        logring_push(&r, "x");
    }
    CHECK_EQ_INT(logring_count(&r), WFS_HISTORY_LINES);  /* a full .history, nothing lost */
    CHECK_EQ_INT((long long)logring_oldest(&r), 1);
    logring_push(&r, "y");
    CHECK_EQ_INT(logring_count(&r), WFS_HISTORY_LINES);
    CHECK_EQ_INT((long long)logring_oldest(&r), 2);
    CHECK_EQ_INT(logring_get(&r, WFS_HISTORY_LINES + 1, out, sizeof out), 1);
    CHECK_STR_EQ(out, "y");
}

int main(void) {
    test_basic_order();
    test_overwrite_oldest();
    test_slow_reader_resumes_at_oldest();
    test_truncation_and_guards();
    test_out_buffer_size();
    test_unusable_rings();
    test_model_at_real_sizes();
    test_event_lines_in_the_event_ring();
    test_history_ring_size();
    return UT_DONE();
}
