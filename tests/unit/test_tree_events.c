// SOURCES: qnx/tree/events.c
/* tests/unit/test_tree_events.c -- event lines against the literal examples in docs/content.md
 * section 7.1, one per kind. */
#include <string.h>

#include "../../qnx/tree/events.h"
#include "ut.h"

#define T(h, m, s, ms) ((((uint32_t)(h) * 60 + (m)) * 60 + (s)) * 1000 + (ms))

static void line(uint32_t t, event_kind_e k, const char *subj, const char *det, const char *want) {
    char buf[256];
    int n = events_format(buf, sizeof buf, t, k, subj, det);
    CHECK_EQ_INT(n, (int)strlen(want));
    CHECK_STR_EQ(buf, want);
}

static void test_content_md_examples(void) {
    char nudge[32];

    line(T(10, 40, 12, 331), EV_APPEAR, "shelf/gear", NULL, "10:40:12.331 appear shelf/gear");
    line(T(10, 52, 3, 118), EV_VANISH, "bench/apple", NULL, "10:52:03.118 vanish bench/apple");
    line(T(10, 41, 7, 902), EV_MOVED, "shelf/gear", "-> orders/1042",
         "10:41:07.902 moved shelf/gear -> orders/1042");
    events_detail_nudge(nudge, sizeof nudge, 0.04);
    CHECK_STR_EQ(nudge, "0.04 m");
    line(T(10, 44, 51, 6), EV_NUDGED, "bench/apple", nudge,
         "10:44:51.006 nudged bench/apple 0.04 m");
    line(T(10, 40, 14, 870), EV_RENAMED, "shelf/object-3", "-> shelf/gear",
         "10:40:14.870 renamed shelf/object-3 -> shelf/gear");
    line(T(10, 41, 2, 440), EV_STATE, "shelf/gear", "held", "10:41:02.440 state shelf/gear held");
    line(T(10, 39, 58, 1), EV_MODE, "act", NULL, "10:39:58.001 mode act");
    line(T(10, 47, 30, 512), EV_STOP, "set", "by lead", "10:47:30.512 stop set by lead");
    line(T(10, 47, 55, 90), EV_CLEAR, "by lead", NULL, "10:47:55.090 clear by lead");
    line(T(10, 49, 10, 220), EV_PROC, "wfs-eyes", "restarted",
         "10:49:10.220 proc wfs-eyes restarted");
}

static void test_clock_edges(void) {
    line(0, EV_MODE, "observe", NULL, "00:00:00.000 mode observe");
    line(T(23, 59, 59, 999), EV_MODE, "act", NULL, "23:59:59.999 mode act");
    line(86400000u, EV_MODE, "act", NULL, "00:00:00.000 mode act");        /* wraps at midnight */
    line(86400000u + 61001u, EV_MODE, "act", NULL, "00:01:01.001 mode act");
}

static void test_kind_words(void) {
    static const char *const w[] = { "appear", "vanish", "moved", "nudged", "renamed", "state",
                                     "mode", "stop", "clear", "proc" };
    for (int k = 0; k < EV_COUNT; k++) {
        CHECK_STR_EQ(events_kind_word((event_kind_e)k), w[k]);
    }
    CHECK(events_kind_word(EV_COUNT) == NULL);
    CHECK(events_kind_word((event_kind_e)-1) == NULL);
}

static void test_empty_parts_leave_no_trailing_space(void) {
    line(T(1, 2, 3, 4), EV_APPEAR, NULL, NULL, "01:02:03.004 appear");
    line(T(1, 2, 3, 4), EV_APPEAR, "", "", "01:02:03.004 appear");
    line(T(1, 2, 3, 4), EV_APPEAR, NULL, "detail only", "01:02:03.004 appear detail only");
}

static void test_hostile_text(void) {
    line(0, EV_APPEAR, "a\nb", "c\rd\te\x7f", "00:00:00.000 appear a?b c?d?e?");
    line(0, EV_APPEAR, "\x1b[2J", NULL, "00:00:00.000 appear ?[2J");
}

/* SEC-07: no byte of 0x80 or above (raw UTF-8) reaches the event stream. */
static void test_no_high_bytes(void) {
    char buf[256];

    line(0, EV_APPEAR, "caf\xC3\xA9", "\xE2\x82\xAC\x80\xFF", "00:00:00.000 appear caf?? ?????");
    events_format(buf, sizeof buf, 0, EV_APPEAR, "g\xF0\x9F\x98\x80", "d\xC3\xA9");
    for (const char *p = buf; *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;
        CHECK(c >= 0x20 && c < 0x7F);
    }
}

static void test_short_buffers_and_bad_input(void) {
    char buf[16];
    char big[1000];

    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    CHECK_EQ_INT(events_format(buf, sizeof buf, 0, EV_APPEAR, "shelf/gear", NULL), 15);
    CHECK_STR_EQ(buf, "00:00:00.000 ap");                  /* 15 bytes and the NUL */
    CHECK_EQ_INT(events_format(buf, 1, 0, EV_APPEAR, "x", NULL), 0);
    CHECK_STR_EQ(buf, "");
    CHECK_EQ_INT(events_format(buf, 0, 0, EV_APPEAR, "x", NULL), 0);
    CHECK_EQ_INT(events_format(NULL, 16, 0, EV_APPEAR, "x", NULL), 0);
    CHECK_EQ_INT(events_format(buf, sizeof buf, 0, EV_COUNT, "x", NULL), 0);
    CHECK_STR_EQ(buf, "");
    char out[400];
    int n = events_format(out, sizeof out, 0, EV_APPEAR, big, big);
    CHECK(n > 0 && n < (int)sizeof out && (int)strlen(out) == n);       /* long text: cut, safe */
    CHECK_EQ_INT(events_detail_nudge(buf, 3, 1.234), 2);
    CHECK_STR_EQ(buf, "1.");
    CHECK_EQ_INT(events_detail_nudge(buf, sizeof buf, -0.055), 6);      /* distance has no sign */
    CHECK_STR_EQ(buf, "0.06 m");
}

int main(void) {
    test_content_md_examples();
    test_clock_edges();
    test_kind_words();
    test_empty_parts_leave_no_trailing_space();
    test_hostile_text();
    test_no_high_bytes();
    test_short_buffers_and_bad_input();
    return UT_DONE();
}
