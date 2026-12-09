// SOURCES: qnx/tree/props_obj.c qnx/common/logring.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c
/* tests/unit/test_tree_history.c -- .history (filesystem-spec 5.2, OP-6): the line format against
 * the spec's own example, UTC dates against known epochs, the newest-last text, and the bound of
 * WFS_HISTORY_LINES lines. */
#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "../../qnx/tree/props_obj.h"
#include "ut.h"

/* 2026-12-14T10:22:31Z, computed with Python's calendar module */
#define EPOCH_SPEC_EXAMPLE 1797243751LL

static char g_store[PROPS_HISTORY_STORE_BYTES];
static char g_text[PROPS_HISTORY_TEXT_MAX];

static const char *line(int64_t t, const char *src, const char *dst, uint32_t uid) {
    static char buf[WFS_HISTORY_LINE_MAX];
    return props_format_history_line(buf, sizeof buf, t, src, dst, uid) < 0 ? "<error>" : buf;
}

/* The line of filesystem-spec 5.2, word for word. */
static void test_spec_example(void) {
    CHECK_STR_EQ(line(EPOCH_SPEC_EXAMPLE, "shelf/upper", "orders/1043", 1001),
                 "2026-12-14T10:22:31Z shelf/upper -> orders/1043 uid=1001");
}

static void test_dates(void) {
    CHECK_STR_EQ(line(0, "a", "b", 0), "1970-01-01T00:00:00Z a -> b uid=0");
    /* leap day */
    CHECK_STR_EQ(line(951868799LL, "a", "b", 1), "2000-02-29T23:59:59Z a -> b uid=1");
    CHECK_STR_EQ(line(1709251200LL, "a", "b", 1), "2024-03-01T00:00:00Z a -> b uid=1");
    /* past int32 */
    CHECK_STR_EQ(line(2147483648LL, "a", "b", 1), "2038-01-19T03:14:08Z a -> b uid=1");
    CHECK_STR_EQ(line(253402300799LL, "a", "b", 1), "9999-12-31T23:59:59Z a -> b uid=1");
    /* clamped */
    CHECK_STR_EQ(line(-5, "a", "b", 1), "1970-01-01T00:00:00Z a -> b uid=1");
    /* clamped */
    CHECK_STR_EQ(line(253402300800LL, "a", "b", 1), "9999-12-31T23:59:59Z a -> b uid=1");
    CHECK_STR_EQ(line(INT64_MAX, "a", "b", 1), "9999-12-31T23:59:59Z a -> b uid=1");
    CHECK_STR_EQ(line(4102444800LL, "a", "b", 4294967295u),
                 /* 2100: no leap */
                 "2100-01-01T00:00:00Z a -> b uid=4294967295");
    CHECK_STR_EQ(line(4107542400LL, "a", "b", 7), "2100-03-01T00:00:00Z a -> b uid=7");
}

static void test_paths(void) {
    char longp[200], want[200];
    char a[WFS_HISTORY_PATH_MAX + 1], b[WFS_HISTORY_PATH_MAX + 1];
    char full[WFS_HISTORY_LINE_MAX];
    int n;

    /* A byte that could end the line or confuse a reader becomes '?'. */
    CHECK_STR_EQ(line(0, "a\nb c\x1b\xc3\xa9", "d\t", 5),
                 "1970-01-01T00:00:00Z a?b?c??? -> d? uid=5");
    CHECK_EQ_INT(strchr(line(0, "x\ny", "x\ry", 0), '\n') == NULL, 1);

    /* A path over the cap keeps its end, behind "...", and the line still ends with the uid. */
    memset(longp, 'p', sizeof longp - 1);
    longp[sizeof longp - 1] = '\0';
    memcpy(longp + sizeof longp - 1 - 6, "/gear2", 6);
    memset(a, 'p', WFS_HISTORY_PATH_MAX);
    a[WFS_HISTORY_PATH_MAX] = '\0';
    memcpy(a, "...", 3);
    memcpy(a + WFS_HISTORY_PATH_MAX - 6, "/gear2", 6);
    snprintf(want, sizeof want, "1970-01-01T00:00:00Z %s -> short uid=9", a);
    CHECK_STR_EQ(line(0, longp, "short", 9), want);

    /* A path of exactly the cap is kept whole. */
    memset(b, 'q', WFS_HISTORY_PATH_MAX);
    b[WFS_HISTORY_PATH_MAX] = '\0';
    snprintf(want, sizeof want, "1970-01-01T00:00:00Z %s -> %s uid=9", b, b);
    CHECK_STR_EQ(line(0, b, b, 9), want);

    /* The longest line (two full paths, the largest uid) fits its slot with room for the NUL. */
    n = props_format_history_line(full, sizeof full, 0, longp, longp, 4294967295u);
    CHECK(n > 0);
    CHECK(n < WFS_HISTORY_LINE_MAX);
    CHECK_EQ_INT(n, 21 + 2 * WFS_HISTORY_PATH_MAX + 4 + 5 + 10);
}

static void test_bad_arguments(void) {
    char buf[WFS_HISTORY_LINE_MAX];

    CHECK_EQ_INT(props_format_history_line(buf, sizeof buf, 0, NULL, "b", 1), -1);
    CHECK_EQ_INT(props_format_history_line(buf, sizeof buf, 0, "a", NULL, 1), -1);
    CHECK_EQ_INT(props_format_history_line(buf, sizeof buf, 0, "", "b", 1), -1);
    CHECK_EQ_INT(props_format_history_line(buf, sizeof buf, 0, "a", "", 1), -1);
    CHECK_STR_EQ(buf, "");
    CHECK_EQ_INT(props_format_history_line(NULL, 10, 0, "a", "b", 1), -1);
    CHECK_EQ_INT(props_format_history_line(buf, 0, 0, "a", "b", 1), -1);
    /* "1970-01-01T00:00:00Z a -> b uid=1" is 33 bytes: 33 does not fit, 34 does. */
    CHECK_EQ_INT(props_format_history_line(buf, 33, 0, "a", "b", 1), -1);
    CHECK_STR_EQ(buf, "");
    CHECK_EQ_INT(props_format_history_line(buf, 34, 0, "a", "b", 1), 33);
}

static void test_ring_order(void) {
    logring_t r;
    const char *want =
        "2026-12-14T10:22:31Z shelf/upper -> orders/1043 uid=1001\n"
        "2026-12-14T10:23:31Z orders/1043 -> shelf/upper uid=1001\n"
        "2026-12-14T10:24:31Z shelf/lower -> bench uid=0\n";
    int len;

    logring_init(&r, g_store, WFS_HISTORY_LINES, WFS_HISTORY_LINE_MAX);
    CHECK_EQ_INT(props_format_history(&r, g_text, sizeof g_text), 0);   /* empty ring: empty file */
    CHECK_STR_EQ(g_text, "");

    CHECK_EQ_INT(props_push_history(&r, EPOCH_SPEC_EXAMPLE, "shelf/upper", "orders/1043", 1001), 0);
    CHECK_EQ_INT(props_push_history(&r, EPOCH_SPEC_EXAMPLE + 60, "orders/1043", "shelf/upper",
                                    1001), 0);
    CHECK_EQ_INT(props_push_history(&r, EPOCH_SPEC_EXAMPLE + 120, "shelf/lower", "bench", 0), 0);
    len = props_format_history(&r, g_text, sizeof g_text);
    CHECK_EQ_INT(len, (int)strlen(want));
    /* oldest first, newest last */
    CHECK_STR_EQ(g_text, want);

    /* The buffer needs the NUL as well: one byte short is refused whole, never half-filled. */
    CHECK_EQ_INT(props_format_history(&r, g_text, (size_t)len), -1);
    CHECK_EQ_INT(props_format_history(&r, g_text, (size_t)len + 1), len);
    CHECK_EQ_INT(props_format_history(&r, g_text, 1), -1);
    CHECK_EQ_INT(props_format_history(&r, NULL, 100), -1);
    CHECK_EQ_INT(props_format_history(&r, g_text, 0), -1);
    CHECK_EQ_INT(props_format_history(NULL, g_text, sizeof g_text), -1);
}

/* OP-6: only the newest WFS_HISTORY_LINES lines are kept. */
static void test_bounded(void) {
    logring_t r;
    int len, newlines = 0;
    char first[WFS_HISTORY_LINE_MAX], last[WFS_HISTORY_LINE_MAX];

    logring_init(&r, g_store, WFS_HISTORY_LINES, WFS_HISTORY_LINE_MAX);
    for (uint32_t i = 1; i <= WFS_HISTORY_LINES + 5; i++) {
        CHECK_EQ_INT(props_push_history(&r, 1000 + i, "a/b", "c/d", i), 0);
    }
    len = props_format_history(&r, g_text, sizeof g_text);
    CHECK(len > 0);
    for (int i = 0; i < len; i++) {
        newlines += g_text[i] == '\n';
    }
    CHECK_EQ_INT(newlines, WFS_HISTORY_LINES);
    CHECK_EQ_INT(g_text[len - 1], '\n');

    snprintf(first, sizeof first, "uid=%d\n", 6);                      /* lines 1 to 5 fell off */
    snprintf(last, sizeof last, "uid=%d\n", WFS_HISTORY_LINES + 5);
    CHECK(strstr(g_text, "uid=5\n") == NULL);
    CHECK(strstr(g_text, first) != NULL);
    CHECK_STR_EQ(g_text + len - strlen(last), last);                    /* newest last */
    CHECK(strstr(g_text, "1970-01-01T00:16:46Z a/b -> c/d uid=6\n") == g_text);  /* 1006 s */

    /* The documented size is enough for a full ring of the longest lines. */
    CHECK((size_t)len < PROPS_HISTORY_TEXT_MAX);
}

static void test_full_lines_fit_text_max(void) {
    logring_t r;
    char path[WFS_HISTORY_PATH_MAX + 1];
    int len;

    memset(path, 'x', WFS_HISTORY_PATH_MAX);
    path[WFS_HISTORY_PATH_MAX] = '\0';
    logring_init(&r, g_store, WFS_HISTORY_LINES, WFS_HISTORY_LINE_MAX);
    for (int i = 0; i < WFS_HISTORY_LINES * 2; i++) {
        CHECK_EQ_INT(props_push_history(&r, 0, path, path, 4294967295u), 0);
    }
    len = props_format_history(&r, g_text, sizeof g_text);
    CHECK_EQ_INT(len, WFS_HISTORY_LINES * (21 + 2 * WFS_HISTORY_PATH_MAX + 4 + 5 + 10 + 1));
    CHECK((size_t)len < PROPS_HISTORY_TEXT_MAX);
}

static void test_push_refusals(void) {
    logring_t r, dead;

    logring_init(&r, g_store, WFS_HISTORY_LINES, WFS_HISTORY_LINE_MAX);
    CHECK_EQ_INT(props_push_history(&r, 0, NULL, "b", 1), EINVAL);
    CHECK_EQ_INT(props_push_history(&r, 0, "a", "", 1), EINVAL);
    CHECK_EQ_INT(logring_count(&r), 0);                                 /* nothing was stored */
    memset(&dead, 0, sizeof dead);                                      /* never initialised */
    CHECK_EQ_INT(props_push_history(&dead, 0, "a", "b", 1), EINVAL);
    CHECK_EQ_INT(props_push_history(NULL, 0, "a", "b", 1), EINVAL);
}

int main(void) {
    test_spec_example();
    test_dates();
    test_paths();
    test_bad_arguments();
    test_ring_order();
    test_bounded();
    test_full_lines_fit_text_max();
    test_push_refusals();
    return UT_DONE();
}
