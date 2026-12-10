// SOURCES: qnx/eyes/label_accept.c qnx/eyes/coproc_label.c qnx/eyes/coproc_common.c qnx/eyes/sanitize.c
/* tests/unit/test_eyes_label_accept.c -- a LABEL reply is never a trusted name (I-11).
 *
 * The labels are written as the parser would hand them over (printable text, no spaces) and as a
 * damaged struct might hold them (control bytes, no NUL). Whatever comes in, what goes out is
 * either refused or a lower-case a-z 0-9 hyphen word and a valid, non-reserved name. */
#include <string.h>

#include "../../qnx/eyes/label_accept.h"
#include "ut.h"

static wfs_coproc_label_t reply(const char *label, double conf) {
    wfs_coproc_label_t l;
    memset(&l, 0, sizeof l);
    l.kind = WFS_COPROC_KIND_OK;
    snprintf(l.label, sizeof l.label, "%s", label);
    l.conf = conf;
    return l;
}

static void test_plain_label(void) {
    char word[WFS_LABEL_MAX + 1], name[WFS_NAME_LEN];
    wfs_coproc_label_t l = reply("gear", 0.9);
    CHECK_EQ_INT(eyes_label_accept(&l, "box", word, name), 0);
    CHECK_STR_EQ(word, "gear");
    CHECK_STR_EQ(name, "gear");
}

static void test_hostile_labels_are_cleaned(void) {
    char word[WFS_LABEL_MAX + 1], name[WFS_NAME_LEN];
    const struct { const char *in, *word; } cases[] = {
        { "../Etc/Passwd", "etc-passwd" },
        { "a/b", "a-b" },
        { "Gear.2", "gear-2" },
        { "%s%n", "s-n" },
        { "$(rm-rf)", "rm-rf" },
        { "x\x01y", "x-y" },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        wfs_coproc_label_t l = reply(cases[i].in, 0.9);
        CHECK_EQ_INT(eyes_label_accept(&l, "box", word, name), 0);
        CHECK_STR_EQ(word, cases[i].word);
        CHECK(sanitize_name_ok(name, WFS_NAME_LEN - 1));
        CHECK(!sanitize_is_reserved(name));
    }
}

static void test_unusable_is_refused(void) {
    char word[WFS_LABEL_MAX + 1], name[WFS_NAME_LEN];
    const char *nothing[] = { "!!!", "../..", "...", "/", "\x01\x02\x03", "-", "" };
    for (size_t i = 0; i < sizeof nothing / sizeof nothing[0]; i++) {
        wfs_coproc_label_t l = reply(nothing[i], 0.9);
        strcpy(word, "stale");
        strcpy(name, "stale");
        CHECK_EQ_INT(eyes_label_accept(&l, "box", word, name), -1);
        CHECK_STR_EQ(word, "");                  /* nothing of a refused label is left behind */
        CHECK_STR_EQ(name, "");
    }
    wfs_coproc_label_t low = reply("gear", WFS_LABEL_CONF_MIN / 2);
    CHECK_EQ_INT(eyes_label_accept(&low, "box", word, name), -1);        /* too unsure */
    wfs_coproc_label_t none = reply("gear", 0.9);
    none.kind = WFS_COPROC_KIND_NONE;
    CHECK_EQ_INT(eyes_label_accept(&none, "box", word, name), -1);
    wfs_coproc_label_t bad = reply("gear", 0.9);
    bad.kind = WFS_COPROC_KIND_BAD;
    CHECK_EQ_INT(eyes_label_accept(&bad, "box", word, name), -1);
    CHECK_EQ_INT(eyes_label_accept(NULL, "box", word, name), -1);
}

/* A struct that was never NUL-terminated (a damaged copy) must not be read past its end. */
static void test_unterminated(void) {
    char word[WFS_LABEL_MAX + 1], name[WFS_NAME_LEN];
    wfs_coproc_label_t l = reply("", 0.9);
    memset(l.label, 'a', sizeof l.label);
    CHECK_EQ_INT(eyes_label_accept(&l, "box", word, name), 0);
    CHECK(strlen(word) <= WFS_LABEL_MAX);
    CHECK(sanitize_name_ok(name, WFS_NAME_LEN - 1));
}

/* A label that is a name the tree keeps for itself still gives a valid, non-reserved name. */
static void test_reserved_word(void) {
    char word[WFS_LABEL_MAX + 1], name[WFS_NAME_LEN];
    wfs_coproc_label_t l = reply("by-class", 0.9);
    CHECK_EQ_INT(eyes_label_accept(&l, "box", word, name), 0);
    CHECK(!sanitize_is_reserved(name));
    CHECK(sanitize_name_ok(name, WFS_NAME_LEN - 1));
}

int main(void) {
    test_plain_label();
    test_hostile_labels_are_cleaned();
    test_unusable_is_refused();
    test_unterminated();
    test_reserved_word();
    return UT_DONE();
}
