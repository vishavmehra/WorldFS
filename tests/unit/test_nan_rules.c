// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c
/* tests/unit/test_nan_rules.c -- the numbers of a rule. A load limit or a speed that is NaN,
 * infinite or out of its range must not load (rules_parse), and a table that holds one anyway
 * (built by hand, or damaged in memory) must refuse what the rule would have applied to, not skip
 * the rule: `a < b` and `a > b` are false for NaN, so a NaN limit "tightened" nothing and a NaN
 * speed was never the lowest. NaN, +inf and -inf, against a finite control. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/rules.h"
#include "config.h"
#include "ut.h"

static wfs_rules_t g_tab;

static int parse(const char *text, wfs_rules_error_t *e) {
    return rules_parse(text, strlen(text), &g_tab, e);
}

static const char *const BAD_TEXT[] = {"nan", "NaN", "-nan", "nan(0x1)", "inf", "-inf",
                                       "infinity", "-infinity", "1e999", "-1e999", "0x1p99999"};

static void test_the_numbers_of_the_file(void) {
    const char *const form[] = {"limit place on=shelf/upper load<=%s\n", "slow any speed<=%s\n"};
    for (int f = 0; f < 2; f++) {
        for (size_t i = 0; i < sizeof BAD_TEXT / sizeof BAD_TEXT[0]; i++) {
            char line[96];
            wfs_rules_error_t e = {99, 99};
            snprintf(line, sizeof line, form[f], BAD_TEXT[i]);
            int rc = parse(line, &e);
            if (rc != -1 || e.code != RULES_ERR_NUMBER) {
                fprintf(stderr, "  loaded or wrong code: %s", line);
            }
            CHECK_EQ_INT(rc, -1);
            CHECK_EQ_INT(e.code, RULES_ERR_NUMBER);
            CHECK_EQ_INT(e.line, 1);
            CHECK_EQ_INT(g_tab.failed, 1);
        }
    }
    const char *const range[] = {"limit place on=shelf/upper load<=0\n",
                                 "limit place on=shelf/upper load<=-5\n",
                                 "limit place on=shelf/upper load<=1000001\n",
                                 "slow any speed<=0\n", "slow any speed<=-0.5\n",
                                 "slow any speed<=1.0000001\n", "slow any speed<=1e-400\n"};
    for (size_t i = 0; i < sizeof range / sizeof range[0]; i++) {
        wfs_rules_error_t e = {99, 99};
        CHECK_EQ_INT(parse(range[i], &e), -1);
        CHECK_EQ_INT(e.code, RULES_ERR_RANGE);
    }
    wfs_rules_error_t e;
    CHECK_EQ_INT(parse("limit place on=shelf/upper load<=2000\n", &e), 0);   /* the controls */
    CHECK_EQ_INT(parse("slow any speed<=0.25\n", &e), 0);
    CHECK_EQ_INT(parse("slow any speed<=1\n", &e), 0);
}

/* ---- a damaged table ------------------------------------------------------------------ */

static wfs_rules_thing_t thing(const char *cls, const char *name, const char *path) {
    wfs_rules_thing_t t = {cls, name, path, 0.9, 0, 0};
    return t;
}

static wfs_rules_effect_t judge(const char *text, double value, const char *obj_cls) {
    wfs_rules_caller_t w;
    wfs_rules_effect_t eff;
    wfs_rules_error_t e;
    wfs_rules_thing_t o = thing(obj_cls, "vial", "shelf"), d = thing("", "bench", "bench");
    memset(&w, 0, sizeof w);
    CHECK_EQ_INT(rules_parse(text, strlen(text), &g_tab, &e), 0);
    g_tab.r[0].value = value;                   /* damaged after the load */
    rules_match(&g_tab, &w, &o, &d, 0, &eff);
    return eff;
}

static void test_a_limit_with_a_bad_number_refuses(void) {
    const char *rule = "limit place on=bench load<=2000\n";
    const double bad[] = {NAN, INFINITY, -INFINITY, 0.0, -1.0};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        wfs_rules_effect_t e = judge(rule, bad[i], "vial");
        if (e.deny_line != 1) {
            fprintf(stderr, "  limit value %g did not refuse (limit_line %u)\n", bad[i],
                    (unsigned)e.limit_line);
        }
        CHECK_EQ_INT(e.deny_line, 1);           /* the rule's own line, so the sentence quotes it */
        CHECK_EQ_INT(e.deny_uncertain, 0);
    }
    wfs_rules_effect_t e = judge(rule, 2.0, "vial");                      /* the control */
    CHECK_EQ_INT(e.deny_line, 0);
    CHECK_EQ_INT(e.limit_line, 1);
    CHECK_NEAR(e.limit_kg, 2.0, 1e-12);
    e = judge("limit place on=shelf load<=2000\n", NAN, "vial");          /* not this place */
    CHECK_EQ_INT(e.deny_line, 0);
    CHECK_EQ_INT(e.limit_line, 0);
}

static void test_a_slow_with_a_bad_number_refuses(void) {
    const char *rule = "slow class=vial speed<=0.5\n";
    const double bad[] = {NAN, INFINITY, -INFINITY, 0.0, -0.5, 1.5};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        wfs_rules_effect_t e = judge(rule, bad[i], "vial");
        if (e.deny_line != 1) {
            fprintf(stderr, "  slow value %g did not refuse (slow_line %u)\n", bad[i],
                    (unsigned)e.slow_line);
        }
        CHECK_EQ_INT(e.deny_line, 1);
    }
    wfs_rules_effect_t e = judge(rule, 0.5, "vial");                      /* the control */
    CHECK_EQ_INT(e.deny_line, 0);
    CHECK_EQ_INT(e.slow_line, 1);
    CHECK_NEAR(e.speed_frac, 0.5, 1e-12);
    e = judge(rule, NAN, "gear");                                         /* not this object */
    CHECK_EQ_INT(e.deny_line, 0);
    CHECK_EQ_INT(e.slow_line, 0);
}

int main(void) {
    test_the_numbers_of_the_file();
    test_a_limit_with_a_bad_number_refuses();
    test_a_slow_with_a_bad_number_refuses();
    return UT_DONE();
}
