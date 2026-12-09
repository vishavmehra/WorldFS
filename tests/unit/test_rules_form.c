// SOURCES: qnx/referee/rules.c qnx/referee/rules_form.c qnx/eyes/sanitize.c
/* tests/unit/test_rules_form.c -- SEC-63: a class= or name= value that no label or name can ever
 * equal is refused at load, with its line number, instead of parsing and then never matching.
 * rules_form.c copies the grammars of qnx/eyes/sanitize.c (a pure referee file may not include
 * another process's folder), so this test links both and compares them on every short string over
 * an alphabet of the characters that matter: a drift between the copy and the original fails here.
 * L13's probes P1b and P1c are the parse cases. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/sanitize.h"
#include "../../qnx/referee/rules.h"
#include "../../qnx/referee/rules_form.h"
#include "config.h"
#include "ut.h"

static wfs_rules_t g_tab;

/* The label grammar as sanitize_label() defines it: a string it leaves as it is. */
static int is_sanitized_label(const char *s) {
    char out[WFS_LABEL_MAX + 1];
    size_t n = strlen(s);
    return n > 0 && n <= WFS_LABEL_MAX && sanitize_label(s, n, out, sizeof out) == n &&
           memcmp(out, s, n) == 0;
}

static void compare_one(const char *s) {
    int label = rules_label_ok(s), name = rules_name_ok(s);
    if (label != is_sanitized_label(s) || name != sanitize_name_ok(s, WFS_NAME_LEN - 1)) {
        fprintf(stderr, "  drift on \"%s\": label %d vs %d, name %d vs %d\n", s, label,
                is_sanitized_label(s), name, sanitize_name_ok(s, WFS_NAME_LEN - 1));
    }
    CHECK_EQ_INT(label, is_sanitized_label(s));
    CHECK_EQ_INT(name, sanitize_name_ok(s, WFS_NAME_LEN - 1));
}

static void test_the_copies_agree_with_sanitize(void) {
    static const char alpha[] = {'a', 'z', '0', '9', '-', '.', '_', 'A', ' ', '/'};
    char s[6];
    for (size_t len = 0; len <= 5; len++) {          /* every string of 0 to 5 characters */
        size_t total = 1;
        for (size_t i = 0; i < len; i++) {
            total *= sizeof alpha;
        }
        for (size_t k = 0; k < total; k++) {
            size_t x = k;
            for (size_t i = 0; i < len; i++) {
                s[i] = alpha[x % sizeof alpha];
                x /= sizeof alpha;
            }
            s[len] = '\0';
            compare_one(s);
        }
    }
    /* The length limits: WFS_LABEL_MAX (32) and WFS_NAME_LEN - 1 (47), with a hyphen at each end. */
    for (size_t len = 28; len <= 50; len++) {
        char t[64];
        memset(t, 'a', len);
        t[len] = '\0';
        compare_one(t);
        t[len - 1] = '-';
        compare_one(t);
        t[len - 1] = '.';
        compare_one(t);
        t[0] = '-';
        compare_one(t);
    }
    /* Bytes of 0x80 and above, and a control byte. */
    compare_one("sol\xc3\xa9vent");
    compare_one("a\x01");
    compare_one("\x7f");
}

static void test_the_grammars_by_hand(void) {
    CHECK(rules_label_ok("solvent") && rules_label_ok("oil-bottle") && rules_label_ok("a-b-c"));
    CHECK(rules_label_ok("gear2") && rules_label_ok("x") && rules_label_ok("0"));
    CHECK(!rules_label_ok("") && !rules_label_ok("oil_bottle") && !rules_label_ok("a:b"));
    CHECK(!rules_label_ok(".x") && !rules_label_ok("-x") && !rules_label_ok("x-"));
    CHECK(!rules_label_ok("a--b") && !rules_label_ok("x.") && !rules_label_ok("gear.2"));
    CHECK(!rules_label_ok("Solvent") && !rules_label_ok("a b") && !rules_label_ok("a/b"));
    CHECK(rules_name_ok("gear") && rules_name_ok("gear.2") && rules_name_ok("oil-bottle.12"));
    CHECK(rules_name_ok("a") && rules_name_ok("0x"));
    CHECK(!rules_name_ok("") && !rules_name_ok("gear_2") && !rules_name_ok("Gear"));
    CHECK(!rules_name_ok("-gear") && !rules_name_ok(".gear") && !rules_name_ok("a b"));
    CHECK(!rules_name_ok("gear/2") && !rules_name_ok("a:b"));
    char a[WFS_NAME_LEN + 4];
    memset(a, 'a', sizeof a);                                /* no NUL: must not be read on */
    CHECK(!rules_label_ok(a) && !rules_name_ok(a));
    a[WFS_LABEL_MAX] = '\0';
    CHECK(rules_label_ok(a));                                /* 32: the longest label */
    a[WFS_LABEL_MAX] = 'a';
    a[WFS_LABEL_MAX + 1] = '\0';
    CHECK(!rules_label_ok(a));                               /* 33 */
    memset(a, 'a', sizeof a);
    a[WFS_NAME_LEN - 1] = '\0';
    CHECK(rules_name_ok(a));                                 /* 47: the longest name */
    a[WFS_NAME_LEN - 1] = 'a';
    a[WFS_NAME_LEN] = '\0';
    CHECK(!rules_name_ok(a));                                /* 48 */
}

/* One rule on line 3, so a wrong line number shows. */
static int parse_rule(const char *rule, wfs_rules_error_t *e) {
    char text[200];
    snprintf(text, sizeof text, "# site rules\n\n%s\n", rule);
    return rules_parse(text, strlen(text), &g_tab, e);
}

static void refused(const char *rule) {
    wfs_rules_error_t e = {99, 99};
    int rc = parse_rule(rule, &e);
    if (rc != -1 || e.code != RULES_ERR_FORM || e.line != 3) {
        fprintf(stderr, "  not refused as a form error on line 3: %s (rc %d code %d line %u)\n",
                rule, rc, e.code, (unsigned)e.line);
    }
    CHECK_EQ_INT(rc, -1);
    CHECK_EQ_INT(e.code, RULES_ERR_FORM);
    CHECK_EQ_INT(e.line, 3);
    CHECK_EQ_INT(g_tab.failed, 1);                           /* a failed table, never "no rules" */
    CHECK_EQ_INT(g_tab.n, 0);
}

static void accepted(const char *rule) {
    wfs_rules_error_t e = {99, 99};
    int rc = parse_rule(rule, &e);
    if (rc != 0) {
        fprintf(stderr, "  refused: %s (code %d line %u)\n", rule, e.code, (unsigned)e.line);
    }
    CHECK_EQ_INT(rc, 0);
    CHECK_EQ_INT(g_tab.n, 1);
}

/* L13's probes P1b and P1c, in every place a value can stand. */
static void test_values_that_can_never_match_are_refused(void) {
    static const char *const bad[] = {
        "class=oil_bottle", "class=a:b", "class=.x", "class=-x", "class=x-", "class=a--b",
        "class=x.", "class=gear.2", "class=Solvent", "class=a/b",
        "name=gear_2", "name=Gear", "name=-gear", "name=.gear", "name=gear/2", "name=a:b",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char r[120];
        snprintf(r, sizeof r, "deny move %s", bad[i]);
        refused(r);
        snprintf(r, sizeof r, "deny move any on %s", bad[i]);          /* the destination */
        refused(r);
        snprintf(r, sizeof r, "slow %s speed<=0.5", bad[i]);
        refused(r);
        snprintf(r, sizeof r, "keep %s upright", bad[i]);
        refused(r);
    }
    refused("deny move class=oil_bottle");                   /* P1b */
    /* A class longer than a label can be, and a name longer than the tree allows. */
    char r[120];
    wfs_rules_error_t e;
    snprintf(r, sizeof r, "deny move class=%.33s", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    refused(r);                                              /* 33 */
    snprintf(r, sizeof r, "deny move name=%.48s", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    CHECK_EQ_INT(parse_rule(r, &e), -1);                     /* 48: too long for a value */
}

static void test_values_that_can_match_are_accepted(void) {
    accepted("deny move class=oil-bottle");
    accepted("deny move class=gear2");
    accepted("deny move class=a-b-c");
    accepted("deny move class=x");
    char r[120];
    snprintf(r, sizeof r, "deny move class=%.32s", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    accepted(r);                                             /* 32 */
    accepted("deny move name=gear");
    accepted("deny move name=gear.2");
    accepted("deny move name=oil-bottle.12");
    accepted("deny move name=a");
    snprintf(r, sizeof r, "deny move name=%.47s", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    accepted(r);                                             /* 47 */
    accepted("deny move any on class=solvent");
    accepted("slow class=vial speed<=0.5");
    accepted("keep name=vial.3 upright");
    accepted("limit place on=shelf/upper load<=2000");       /* paths: unchanged by SEC-63 */
    accepted("zone bench/left closed");
    refused("zone Bench/left closed");
    refused("limit place on=shelf/upper/ load<=2000");
}

int main(void) {
    test_the_copies_agree_with_sanitize();
    test_the_grammars_by_hand();
    test_values_that_can_never_match_are_refused();
    test_values_that_can_match_are_accepted();
    return UT_DONE();
}
