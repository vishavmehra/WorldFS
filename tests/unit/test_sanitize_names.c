// SOURCES: qnx/eyes/sanitize.c
/* tests/unit/test_sanitize_names.c -- the name pattern check and ordinary labels (FS-6, FS-7).
 * The hostile inputs are in tests/contracts/c_sanitize.c. */
#include <string.h>

#include "../../qnx/eyes/sanitize.h"
#include "ut.h"

static void test_name_ok(void) {
    CHECK(sanitize_name_ok("gear", WFS_NAME_LEN - 1));
    CHECK(sanitize_name_ok("gear.2", WFS_NAME_LEN - 1));
    CHECK(sanitize_name_ok("gear-2", WFS_NAME_LEN - 1));
    CHECK(sanitize_name_ok("1042", WFS_NAME_LEN - 1));
    CHECK(sanitize_name_ok("a", WFS_NAME_LEN - 1));
    CHECK(!sanitize_name_ok("", WFS_NAME_LEN - 1));
    CHECK(!sanitize_name_ok(NULL, WFS_NAME_LEN - 1));
    CHECK(!sanitize_name_ok(".class", WFS_NAME_LEN - 1));     /* FS-10: dot names are reserved */
    CHECK(!sanitize_name_ok("-gear", WFS_NAME_LEN - 1));
    CHECK(!sanitize_name_ok("Gear", WFS_NAME_LEN - 1));
    CHECK(!sanitize_name_ok("a/b", WFS_NAME_LEN - 1));
    CHECK(!sanitize_name_ok("a b", WFS_NAME_LEN - 1));
    CHECK(!sanitize_name_ok("lost+found", WFS_NAME_LEN - 1));
    CHECK(!sanitize_name_ok("caf\xc3\xa9", WFS_NAME_LEN - 1));
}

static void test_name_length_edge(void) {
    char s[WFS_NAME_LEN + 8];

    memset(s, 'a', sizeof s);
    s[WFS_NAME_LEN - 1] = '\0';                  /* 47 characters: the longest valid name */
    CHECK(sanitize_name_ok(s, WFS_NAME_LEN - 1));
    s[WFS_NAME_LEN - 1] = 'a';
    s[WFS_NAME_LEN] = '\0';                      /* 48 characters: one too many */
    CHECK(!sanitize_name_ok(s, WFS_NAME_LEN - 1));
    CHECK(sanitize_name_ok("gear", 4));
    CHECK(!sanitize_name_ok("gears", 4));
}

static void test_ordinary_labels(void) {
    char out[WFS_NAME_LEN];

    CHECK_EQ_INT(sanitize_make_name("gear", 4, "gear", NULL, 0, out), 0);
    CHECK_STR_EQ(out, "gear");
    sanitize_make_name("Soup Can", 8, NULL, NULL, 0, out);
    CHECK_STR_EQ(out, "soup-can");
    sanitize_make_name("m4 bolt", 7, NULL, NULL, 0, out);
    CHECK_STR_EQ(out, "m4-bolt");
    sanitize_make_name("", 0, "bottle", NULL, 0, out);
    CHECK_STR_EQ(out, "bottle");
    sanitize_make_name("", 0, "", NULL, 0, out);
    CHECK_STR_EQ(out, "unknown");
}

static void test_second_and_later(void) {
    const char *have[] = { "gear" };
    const char *have2[] = { "gear", "gear.2" };
    char out[WFS_NAME_LEN];

    sanitize_make_name("gear", 4, NULL, have, 1, out);
    CHECK_STR_EQ(out, "gear.2");                 /* FS-7 */
    sanitize_make_name("gear", 4, NULL, have2, 2, out);
    CHECK_STR_EQ(out, "gear.3");
    /* A label that already reads "gear 2" is "gear-2": it never collides with the number. */
    sanitize_make_name("gear 2", 6, NULL, have2, 2, out);
    CHECK_STR_EQ(out, "gear-2");
}

static void test_label_cap(void) {
    char out[WFS_NAME_LEN];
    char longlab[100];
    char small[8];

    memset(longlab, 'x', sizeof longlab);
    CHECK_EQ_INT(sanitize_label(longlab, sizeof longlab, out, sizeof out), WFS_LABEL_MAX);
    CHECK_EQ_INT(sanitize_label("abcdefghijklmnop", 16, small, sizeof small), 7);
    CHECK_STR_EQ(small, "abcdefg");
    CHECK_EQ_INT(sanitize_label("abc", 3, NULL, 0), 0);
    CHECK_EQ_INT(sanitize_label(NULL, 3, out, sizeof out), 0);
    CHECK_STR_EQ(out, "");
    /* The cap may fall just after a hyphen: no trailing hyphen is left. */
    memset(longlab, 'x', sizeof longlab);
    longlab[WFS_LABEL_MAX - 1] = ' ';
    CHECK_EQ_INT(sanitize_label(longlab, sizeof longlab, out, sizeof out), WFS_LABEL_MAX - 1);
}

int main(void) {
    test_name_ok();
    test_name_length_edge();
    test_ordinary_labels();
    test_second_and_later();
    test_label_cap();
    return UT_DONE();
}
