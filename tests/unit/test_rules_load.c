// SOURCES: qnx/referee/rules.c qnx/referee/rules_form.c
/* tests/unit/test_rules_load.c -- how a rules FILE may be read: what a file cut short or damaged
 * looks like to the parser, from L13's probes of the rules parser (task 6).
 *
 *   SEC-65  a last line that holds a rule but has no newline is refused: the file may be cut.
 *   BOM     a UTF-8 byte order mark at the very start is skipped, as mass.c does.
 *
 * The file as a whole fails closed (a failed table, never "no rules"); the per-form errors of the
 * values are in test_rules_form.c and the empty file is in test_rules_parse.c. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/rules.h"
#include "ut.h"

static wfs_rules_t g_tab;

static const char SITE_RULES[] =
    "deny   move   class=solvent        unless group=supervisor\n"
    "deny   place  any                  on fragile=1\n"
    "limit  place  on=shelf/upper       load<=2000\n"
    "keep   class=vial                  upright\n"
    "slow   fragile=1                   speed<=0.25\n"
    "zone   bench/left                  closed when hand_present\n";

static int parse(const char *s, wfs_rules_error_t *e) {
    return rules_parse(s, strlen(s), &g_tab, e);
}

/* ---- SEC-65 ------------------------------------------------------------------------------- */

static void expect_cut(const char *txt, uint32_t line) {
    wfs_rules_error_t e = {99, 99};
    int rc = parse(txt, &e);
    if (rc != -1 || e.code != RULES_ERR_CUT || e.line != line) {
        fprintf(stderr, "  not refused as cut on line %u: \"%s\" (rc %d code %d line %u)\n",
                (unsigned)line, txt, rc, e.code, (unsigned)e.line);
    }
    CHECK_EQ_INT(rc, -1);
    CHECK_EQ_INT(e.code, RULES_ERR_CUT);
    CHECK_EQ_INT(e.line, line);
    CHECK_EQ_INT(g_tab.failed, 1);                       /* a failed table, never "no rules" */
    CHECK_EQ_INT(g_tab.n, 0);
    CHECK_EQ_INT(g_tab.fail_line, line);
    CHECK_EQ_INT(g_tab.fail_code, RULES_ERR_CUT);
}

static void expect_ok(const char *txt, uint32_t n) {
    wfs_rules_error_t e = {99, 99};
    int rc = parse(txt, &e);
    if (rc != 0) {
        fprintf(stderr, "  refused: \"%s\" (code %d line %u)\n", txt, e.code, (unsigned)e.line);
    }
    CHECK_EQ_INT(rc, 0);
    CHECK_EQ_INT(g_tab.n, n);
    CHECK_EQ_INT(g_tab.failed, 0);
}

static void test_sec65_a_last_rule_needs_its_newline(void) {
    expect_cut("deny move class=solvent", 1);
    expect_cut("deny move any\nslow any speed<=0.5", 2);
    expect_cut("# header\n\ndeny move class=sol", 3);              /* the cut that never matches */
    expect_cut("deny move any # a note", 1);                  /* code, then a comment: a rule */
    expect_cut("deny move any\r\nkeep any upright", 2);            /* CRLF file, last line cut */
    expect_cut("deny move any\n  \tzone bench closed", 2);
    expect_ok("deny move any\n", 1);
    expect_ok("deny move any\r\n", 1);
    /* Only white space or a comment may lack the newline: nothing is lost if it is cut. */
    expect_ok("deny move any\n   ", 1);
    expect_ok("deny move any\n\t \r", 1);
    expect_ok("deny move any\n# the end", 1);
    expect_ok("deny move any\n   # the end", 1);
}

/* L13's probe P5: every prefix of the rules file. One that ends mid-line must not load: it reads
 * as a different rule than the file's. One that ends after a newline is a real, shorter file. */
static void test_sec65_every_prefix_of_the_rules_file(void) {
    size_t n = sizeof SITE_RULES - 1;
    wfs_rules_error_t e;
    for (size_t k = 1; k <= n; k++) {
        int rc = rules_parse(SITE_RULES, k, &g_tab, &e);
        int whole_lines = SITE_RULES[k - 1] == '\n';
        if ((rc == 0) != whole_lines) {
            fprintf(stderr, "  prefix of %zu bytes: rc %d, newline-ended %d\n", k, rc, whole_lines);
        }
        CHECK_EQ_INT(rc == 0, whole_lines);
        if (!whole_lines) {
            CHECK_EQ_INT(e.code, RULES_ERR_CUT);
            CHECK_EQ_INT(g_tab.failed, 1);
        }
    }
    CHECK_EQ_INT(rules_parse(SITE_RULES, n, &g_tab, &e), 0);
    CHECK_EQ_INT(g_tab.n, 6);
}

/* BOM: an editor on Windows puts EF BB BF at the front of a UTF-8 file. It is skipped there, as
 * mass.c does, and nowhere else: the line numbers do not move, and one anywhere later is a
 * non-ASCII character like any other. */
static void test_a_leading_bom_is_skipped(void) {
    wfs_rules_error_t e = {99, 99};
    const char *bom = "\xEF\xBB\xBF";
    char buf[512];

    CHECK_EQ_INT(snprintf(buf, sizeof buf, "%s%s", bom, SITE_RULES) < (int)sizeof buf, 1);
    CHECK_EQ_INT(rules_parse(buf, strlen(buf), &g_tab, &e), 0);
    CHECK_EQ_INT(g_tab.n, 6);
    CHECK_EQ_INT(g_tab.failed, 0);

    /* the same file with and without the BOM fails on the same line */
    snprintf(buf, sizeof buf, "%sdeny move any\nfrobnicate\n", bom);
    CHECK_EQ_INT(rules_parse(buf, strlen(buf), &g_tab, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_VERB);
    CHECK_EQ_INT(e.line, 2);

    /* a BOM with nothing after it is an empty file; cut mid-rule is cut */
    CHECK_EQ_INT(rules_parse(bom, 3, &g_tab, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_EMPTY);
    CHECK_EQ_INT(e.line, 0);
    CHECK_EQ_INT(g_tab.failed, 1);
    snprintf(buf, sizeof buf, "%sdeny move any", bom);
    CHECK_EQ_INT(rules_parse(buf, strlen(buf), &g_tab, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_CUT);
    CHECK_EQ_INT(e.line, 1);

    /* two BOMs, a BOM after the first line, or a short half of one are all still refused */
    snprintf(buf, sizeof buf, "%s%sdeny move any\n", bom, bom);
    CHECK_EQ_INT(rules_parse(buf, strlen(buf), &g_tab, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_CHAR);
    CHECK_EQ_INT(e.line, 1);
    snprintf(buf, sizeof buf, "deny move any\n%sdeny place any\n", bom);
    CHECK_EQ_INT(rules_parse(buf, strlen(buf), &g_tab, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_CHAR);
    CHECK_EQ_INT(e.line, 2);
    CHECK_EQ_INT(rules_parse("\xEF\xBB\n", 3, &g_tab, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_CHAR);
    CHECK_EQ_INT(rules_parse("\xEF\xBB", 2, &g_tab, &e), -1);   /* no newline: cut, still refused */
    CHECK_EQ_INT(e.code, RULES_ERR_CUT);
    snprintf(buf, sizeof buf, "\xEF\xBB\xBE" "deny move any\n");
    CHECK_EQ_INT(rules_parse(buf, strlen(buf), &g_tab, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_CHAR);
}

static void test_the_error_texts_are_there(void) {
    CHECK(strstr(rules_error_text(RULES_ERR_CUT), "end of line") != NULL);
    CHECK(strstr(rules_error_text(RULES_ERR_EMPTY), "no rules") != NULL);
}

int main(void) {
    test_sec65_a_last_rule_needs_its_newline();
    test_sec65_every_prefix_of_the_rules_file();
    test_a_leading_bom_is_skipped();
    test_the_error_texts_are_there();
    return UT_DONE();
}
