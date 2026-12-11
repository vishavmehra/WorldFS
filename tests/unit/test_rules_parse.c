// SOURCES: qnx/referee/rules.c qnx/referee/rules_form.c
/* tests/unit/test_rules_parse.c -- site rules parser: the rules file of design-doc 11.3,
 * comments, blank lines, CRLF, and malformed lines that must report their line number. */
#include <stdio.h>
#include <stdlib.h>

#include "../../qnx/referee/rules.h"
#include "ut.h"

static wfs_rules_t g_tab;     /* ~16 KB: static, as the referee process would hold it */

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

static void test_site_rules_file(void) {
    wfs_rules_error_t e;
    CHECK_EQ_INT(parse(SITE_RULES, &e), 0);
    CHECK_EQ_INT(g_tab.n, 6);
    CHECK_EQ_INT(g_tab.r[0].verb, RULE_DENY);
    CHECK_EQ_INT(g_tab.r[0].op, RULE_OP_MOVE);
    CHECK_EQ_INT(g_tab.r[0].subject.key, RULE_KEY_CLASS);
    CHECK_STR_EQ(g_tab.r[0].subject.val, "solvent");
    CHECK_EQ_INT(g_tab.r[0].unless_kind, RULE_UNLESS_GROUP);
    CHECK_STR_EQ(g_tab.r[0].unless_val, "supervisor");
    CHECK_STR_EQ(g_tab.r[0].text, "deny move class=solvent unless group=supervisor");
    CHECK_EQ_INT(g_tab.r[1].op, RULE_OP_PLACE);
    CHECK_EQ_INT(g_tab.r[1].subject.key, RULE_KEY_ANY);
    CHECK_EQ_INT(g_tab.r[1].dest.key, RULE_KEY_FRAGILE);
    CHECK_EQ_INT(g_tab.r[1].dest.num, 1);
    CHECK_EQ_INT(g_tab.r[2].verb, RULE_LIMIT);
    CHECK_STR_EQ(g_tab.r[2].dest.val, "shelf/upper");
    CHECK_NEAR(g_tab.r[2].value, 2.0, 1e-12);            /* 2000 g -> 2.0 kg */
    CHECK_EQ_INT(g_tab.r[3].verb, RULE_KEEP);
    CHECK_EQ_INT(g_tab.r[3].upright, 1);
    CHECK_EQ_INT(g_tab.r[4].verb, RULE_SLOW);
    CHECK_NEAR(g_tab.r[4].value, 0.25, 1e-12);
    CHECK_EQ_INT(g_tab.r[5].verb, RULE_ZONE);
    CHECK_STR_EQ(g_tab.r[5].zone, "bench/left");
    CHECK_EQ_INT(g_tab.r[5].when_hand, 1);
    for (uint32_t i = 0; i < 6; i++) {
        CHECK_EQ_INT(g_tab.r[i].line, i + 1);
    }
    CHECK(rules_find_line(&g_tab, 3) == &g_tab.r[2]);
    CHECK(rules_find_line(&g_tab, 99) == NULL);
}

static void test_comments_blanks_crlf(void) {
    wfs_rules_error_t e;
    const char *txt = "# site rules\r\n\r\n   \t\r\ndeny move name=gear  # inline comment\r\n"
                      "\n\tslow\tany\tspeed<=0.5\r\nzone bench/left closed\r\n";
    CHECK_EQ_INT(parse(txt, &e), 0);
    CHECK_EQ_INT(g_tab.n, 3);
    CHECK_EQ_INT(g_tab.r[0].line, 4);           /* line numbers count comments and blanks */
    CHECK_STR_EQ(g_tab.r[0].text, "deny move name=gear");
    CHECK_EQ_INT(g_tab.r[1].line, 6);
    CHECK_STR_EQ(g_tab.r[1].text, "slow any speed<=0.5");
    CHECK_EQ_INT(g_tab.r[2].when_hand, 0);
    CHECK_EQ_INT(g_tab.r[0].subject.key, RULE_KEY_NAME);
    CHECK_EQ_INT(g_tab.r[0].dest.key, RULE_KEY_ANY);
    CHECK_EQ_INT(g_tab.r[0].unless_kind, RULE_UNLESS_NONE);
}

/* SEC-64: a file with no rule in it is a FAILED load, never "no rules". The first form of this
 * test said such a file loads with n == 0; that let a solvent move go after a failed write, so
 * the decision was reversed and the expectations with it. */
static void expect_empty_fails(const char *txt, size_t len) {
    wfs_rules_error_t e = {99, 99};
    CHECK_EQ_INT(rules_parse(txt, len, &g_tab, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_EMPTY);
    CHECK_EQ_INT(e.line, 0);                       /* the whole file is at fault */
    CHECK_EQ_INT(g_tab.failed, 1);
    CHECK_EQ_INT(g_tab.n, 0);
    CHECK_EQ_INT(g_tab.fail_line, 0);
    CHECK_EQ_INT(g_tab.fail_code, RULES_ERR_EMPTY);
}

static void test_empty(void) {
    static const char *const none[] = {
        "", "\n", "\r\n", "\n\n\n", "   \t\n", "   \t\n\n", "# only a comment\n\n",
        "# a\n# b\n   # c\n", "# cut in a comment", "   \t  ",
    };
    for (size_t i = 0; i < sizeof none / sizeof none[0]; i++) {
        expect_empty_fails(none[i], strlen(none[i]));
    }
    expect_empty_fails(NULL, 0);
    CHECK(strstr(rules_error_text(RULES_ERR_EMPTY), "no rules") != NULL);
    wfs_rules_error_t e;
    CHECK_EQ_INT(parse("# a comment\ndeny move any\n", &e), 0);   /* one rule among comments: fine */
    CHECK_EQ_INT(g_tab.n, 1);
    CHECK_EQ_INT(g_tab.failed, 0);
    CHECK_EQ_INT(rules_load("/world/.wfs/rules", "", 0, &g_tab), -1);       /* the boot path too */
    CHECK_EQ_INT(g_tab.failed, 1);
    CHECK_STR_EQ(g_tab.fail_file, "/world/.wfs/rules");
    CHECK_EQ_INT(g_tab.fail_code, RULES_ERR_EMPTY);
    /* SEC-65 reverses the first form of this line, which accepted a last rule with no newline:
     * the file may be cut mid-rule, so it fails (test_rules_load.c has the rest). */
    CHECK_EQ_INT(parse("deny move any", &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_CUT);
    CHECK_EQ_INT(e.line, 1);
    CHECK_EQ_INT(parse("deny move any\n", &e), 0);
    CHECK_EQ_INT(g_tab.n, 1);
}

static void bad(const char *txt, uint32_t line, int code) {
    wfs_rules_error_t e = {99, 99};
    int rc = parse(txt, &e);
    CHECK_EQ_INT(rc, -1);
    CHECK_EQ_INT(e.line, line);
    CHECK_EQ_INT(e.code, code);
    if (rc != -1 || e.line != line || e.code != code) {
        fprintf(stderr, "  while parsing: %s\n", txt);
    }
}

static void test_malformed_lines(void) {
    bad("deny move any\nfrobnicate all\n", 2, RULES_ERR_VERB);
    bad("\n\n\nDENY move any\n", 4, RULES_ERR_VERB);          /* verbs are lower case */
    bad("deny jump any\n", 1, RULES_ERR_OP);
    bad("limit move on=shelf/upper load<=2000\n", 1, RULES_ERR_OP);
    bad("deny move\n", 1, RULES_ERR_SYNTAX);
    bad("deny move any on\n", 1, RULES_ERR_SYNTAX);
    bad("deny move any unless\n", 1, RULES_ERR_SYNTAX);
    bad("deny move any extra\n", 1, RULES_ERR_SYNTAX);
    bad("deny move any unless group=a b\n", 1, RULES_ERR_SYNTAX);
    bad("deny move colour=red\n", 1, RULES_ERR_COND);
    bad("deny move fragile=2\n", 1, RULES_ERR_COND);
    bad("deny move class=\n", 1, RULES_ERR_COND);
    bad("deny move class=a;b\n", 1, RULES_ERR_COND);
    bad("deny move any unless team=x\n", 1, RULES_ERR_COND);
    bad("deny move any unless uid=root\n", 1, RULES_ERR_COND);
    bad("limit place on=shelf/upper\n", 1, RULES_ERR_SYNTAX);
    bad("limit place any load<=2000\n", 1, RULES_ERR_COND);
    bad("limit place on=shelf/upper load<=lots\n", 1, RULES_ERR_NUMBER);
    bad("limit place on=shelf/upper load<=0\n", 1, RULES_ERR_RANGE);
    bad("limit place on=shelf/upper load<2000\n", 1, RULES_ERR_SYNTAX);
    bad("slow any speed<=1.5\n", 1, RULES_ERR_RANGE);
    bad("slow any speed<=0\n", 1, RULES_ERR_RANGE);
    bad("slow any\n", 1, RULES_ERR_SYNTAX);
    bad("keep any sideways\n", 1, RULES_ERR_SYNTAX);
    bad("zone bench/left open\n", 1, RULES_ERR_SYNTAX);
    bad("zone bench/left closed when raining\n", 1, RULES_ERR_SYNTAX);
    bad("deny move any\nkeep class=vial upright\nbad line\n", 3, RULES_ERR_VERB);
    bad("deny move any\x01\n", 1, RULES_ERR_CHAR);
    bad("deny move any \xc3\xa9\n", 1, RULES_ERR_CHAR);
}

static void test_limits_of_the_format(void) {
    wfs_rules_error_t e;
    /* A comment may hold anything, including bytes the code part may not. */
    CHECK_EQ_INT(parse("deny move any # caf\xc3\xa9 \x01\n", &e), 0);

    char line[400];
    memset(line, 'x', sizeof line);
    memcpy(line, "deny move class=", 16);
    line[sizeof line - 2] = '\n';
    line[sizeof line - 1] = '\0';
    CHECK_EQ_INT(parse(line, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_TOO_LONG);

    /* WFS_RULES_MAX rules fit; one more does not, and the error names that line. */
    static char big[WFS_RULES_MAX_BYTES];
    size_t n = 0;
    for (int i = 0; i < WFS_RULES_MAX + 1; i++) {
        n += (size_t)snprintf(big + n, sizeof big - n, "deny move name=o%d\n", i);
    }
    CHECK_EQ_INT(rules_parse(big, n, &g_tab, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_TOO_MANY);
    CHECK_EQ_INT(e.line, WFS_RULES_MAX + 1);
    CHECK_EQ_INT(rules_parse(big, n - strlen("deny move name=o64\n"), &g_tab, &e), 0);
    CHECK_EQ_INT(g_tab.n, WFS_RULES_MAX);

    CHECK_EQ_INT(rules_parse("x", WFS_RULES_MAX_BYTES + 1, &g_tab, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_TOO_BIG);
    CHECK_EQ_INT(e.line, 0);
    CHECK_EQ_INT(rules_parse(NULL, 5, &g_tab, &e), -1);

    /* A 139-character rule. It was refused while WFS_RULE_TEXT_LEN was 96, so one long line cost
     * the whole file; SEC-06 (Opus decision) raised the text to the line limit, 256. It loads,
     * and the stored text is the whole line. A line over 255 is still too long: see above. */
    CHECK_EQ_INT(parse("deny move name=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa "
                       "on name=bbbbbbbbbbbbbb"
                       "bbbbbbbbbbbbbbbbbbbbbbbbb unless group="
                       "cccccccccccccccccccccccc\n", &e), 0);
    CHECK_EQ_INT((int)strlen(g_tab.r[0].text), 139);
}

static void test_error_text(void) {
    for (int c = RULES_OK; c <= RULES_ERR_TOO_BIG; c++) {
        CHECK(strlen(rules_error_text(c)) > 0);
    }
    CHECK_STR_EQ(rules_error_text(RULES_ERR_NUMBER), "not a number");
    CHECK_STR_EQ(rules_error_text(-1), "unknown error");
}

static void test_keep_old_rules_on_failure(void) {
    /* The caller's pattern: parse into scratch, swap on success only. */
    static wfs_rules_t active, scratch;
    wfs_rules_error_t e;
    CHECK_EQ_INT(rules_parse(SITE_RULES, sizeof SITE_RULES - 1, &scratch, &e), 0);
    active = scratch;
    const char *bad_txt = "deny move any\nthis is not a rule\n";
    CHECK_EQ_INT(rules_parse(bad_txt, strlen(bad_txt), &scratch, &e), -1);
    CHECK_EQ_INT(e.line, 2);
    CHECK_EQ_INT(active.n, 6);             /* untouched */
    CHECK_STR_EQ(active.r[0].text, "deny move class=solvent unless group=supervisor");
}

int main(void) {
    test_site_rules_file();
    test_comments_blanks_crlf();
    test_empty();
    test_malformed_lines();
    test_limits_of_the_format();
    test_error_text();
    test_keep_old_rules_on_failure();
    return UT_DONE();
}
