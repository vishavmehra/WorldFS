// SOURCES: qnx/eyes/sanitize.c
/* tests/unit/test_sanitize_props_l44.c -- L44 review of qnx/eyes/sanitize.c (I-11).
 *
 * What the contract test (tests/contracts/c_sanitize.c) does not pin, and what the rest of the tree
 * leans on: the name table parser and the rename handler accept a name only if sanitize_name_ok
 * says so, so everything the sanitiser makes must pass that same check; and a label that is
 * sanitised again (a restart reloads the names file) must not change. Also the encodings a path
 * attack uses, one by one, with the exact result: none of them can leave a separator, a dot or a
 * percent sign in a name. A different seed from the contract test, so the two cover different
 * ground. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/eyes/sanitize.h"
#include "ut.h"

static uint64_t g_rng = 0xD1B54A32D192ED03ull;
static uint32_t rnd(void) {
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return (uint32_t)(g_rng >> 11);
}

static void label_of(const char *in, char *out) {
    (void)sanitize_label(in, strlen(in), out, WFS_LABEL_MAX + 1);
}

/* Each hostile spelling of "../" and its friends, and what is left of it. */
static void test_path_attack_spellings(void) {
    char o[WFS_LABEL_MAX + 1];

    label_of("../../etc/passwd", o);          CHECK_STR_EQ(o, "etc-passwd");
    label_of("..\\..\\windows\\system32", o); CHECK_STR_EQ(o, "windows-system32");
    label_of("%2e%2e%2f%2e%2e%2f", o);        CHECK_STR_EQ(o, "2e-2e-2f-2e-2e-2f");
    label_of("%252e%252e%252f", o);           CHECK_STR_EQ(o, "252e-252e-252f");
    label_of("\xc0\xae\xc0\xae\xc0\xaf", o);  CHECK_STR_EQ(o, "");       /* overlong "../" */
    label_of("\xe0\x80\xae\xe0\x80\xaf", o);  CHECK_STR_EQ(o, "");       /* three-byte overlong */
    label_of("\xef\xbc\x8e\xef\xbc\x8e\xef\xbc\x8f", o);
    CHECK_STR_EQ(o, "");                                                 /* full-width ../ */
    label_of("\xe2\x80\xae" "gear", o);       CHECK_STR_EQ(o, "gear");   /* right-to-left override */
    label_of("g\xd0\xb5" "ar", o);            CHECK_STR_EQ(o, "g-ar");   /* a Cyrillic e: not "gear" */
    label_of("gear\n/world/x", o);            CHECK_STR_EQ(o, "gear-world-x");
    label_of("gear\r\nOK 2 evil", o);         CHECK_STR_EQ(o, "gear-ok-2-evil");
    label_of("a:b", o);                       CHECK_STR_EQ(o, "a-b");    /* a stream name on NTFS */
    label_of("$(reboot)`id`;rm -rf /", o);    CHECK_STR_EQ(o, "reboot-id-rm-rf");
    label_of("%s%n%x", o);                    CHECK_STR_EQ(o, "s-n-x");
    label_of(".wfs", o);                      CHECK_STR_EQ(o, "wfs");
    label_of("..", o);                        CHECK_STR_EQ(o, "");
    label_of("-", o);                         CHECK_STR_EQ(o, "");
}

/* The names the sanitiser makes for those, with the class as the way out of an empty label. */
static void test_empty_results_fall_back_to_a_valid_name(void) {
    static const char *const hostile[] = { "..", "\xc0\xae\xc0\xae", "////", "%%%", "\x01\x02", "" };
    for (size_t i = 0; i < sizeof hostile / sizeof hostile[0]; i++) {
        char out[WFS_NAME_LEN];
        CHECK_EQ_INT(sanitize_make_name(hostile[i], strlen(hostile[i]), "bolt", NULL, 0, out), 0);
        CHECK_STR_EQ(out, "bolt");
        CHECK_EQ_INT(sanitize_make_name(hostile[i], strlen(hostile[i]), "..", NULL, 0, out), 0);
        CHECK_STR_EQ(out, "unknown");
        CHECK(sanitize_name_ok(out, WFS_NAME_LEN - 1));
    }
}

/* Whatever bytes come in: a label has only [a-z0-9-], no edge or double hyphen, fits, is the same
 * when sanitised again, and is a name the table parser accepts. */
static void test_label_properties(void) {
    for (int iter = 0; iter < 60000; iter++) {
        char in[130], out[WFS_LABEL_MAX + 1], again[WFS_LABEL_MAX + 1];
        size_t len = rnd() % sizeof in;
        unsigned mode = rnd() % 3;
        for (size_t i = 0; i < len; i++) {
            uint32_t r = rnd();
            in[i] = (char)(mode == 0 ? r : mode == 1 ? ((r & 3) ? 'A' + r % 58 : r) : (r & 7) + 0x2c);
        }
        size_t n = sanitize_label(in, len, out, sizeof out);
        CHECK(n == strlen(out) && n <= WFS_LABEL_MAX);
        for (size_t i = 0; i < n; i++) {
            CHECK((out[i] >= 'a' && out[i] <= 'z') || (out[i] >= '0' && out[i] <= '9')
                  || out[i] == '-');
        }
        if (n > 0) {
            CHECK(out[0] != '-' && out[n - 1] != '-');
            CHECK(strstr(out, "--") == NULL);
            CHECK(sanitize_name_ok(out, WFS_NAME_LEN - 1));
        }
        CHECK_EQ_INT((long long)sanitize_label(out, n, again, sizeof again), (long long)n);
        CHECK_STR_EQ(again, out);                                        /* idempotent */
    }
}

/* Every name sanitize_make_name hands out passes sanitize_name_ok, however crowded the table. */
static void test_made_names_pass_the_table_check(void) {
    static char names[40][WFS_NAME_LEN];
    const char *list[40];
    size_t n = 0;

    for (int iter = 0; iter < 30000; iter++) {
        char in[40], out[WFS_NAME_LEN];
        size_t len = rnd() % sizeof in;
        for (size_t i = 0; i < len; i++) {
            in[i] = (char)((rnd() & 3) ? 'a' + rnd() % 3 : rnd());       /* few letters: many clashes */
        }
        CHECK_EQ_INT(sanitize_make_name(in, len, (rnd() & 1) ? "part" : "", list, n, out), 0);
        CHECK(sanitize_name_ok(out, WFS_NAME_LEN - 1));
        CHECK(!sanitize_is_reserved(out));
        for (size_t i = 0; i < n; i++) {
            CHECK(strcmp(out, list[i]) != 0);
        }
        if (n < 40) {
            memcpy(names[n], out, WFS_NAME_LEN);
            list[n] = names[n];
            n++;
        } else {
            n = 0;
        }
    }
}

int main(void) {
    test_path_attack_spellings();
    test_empty_results_fall_back_to_a_valid_name();
    test_label_properties();
    test_made_names_pass_the_table_check();
    return UT_DONE();
}
