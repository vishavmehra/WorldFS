// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c
/* tests/unit/test_rules_label.c -- SEC-78: the class text that reaches the rules matcher is not
 * trusted. "Solvent", "SOLVENT" and "solvent " used to skip a deny rule written for class=solvent.
 * Now the class is compared as a label: case and white space around it are set aside, so those
 * three ARE "solvent" and the rule fires as a sure match. Text that cannot be made a label the way
 * sanitize_label() writes one ("sol vent", "solvent-", 33 characters, no end) fires it as an
 * unsure match (fail closed, like a low confidence, SEC-01). Real labels, an empty class (a
 * place) and NULL are covered at the end. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/rules.h"
#include "config.h"
#include "ut.h"

static wfs_rules_t g_tab;

static wfs_rules_caller_t who(uint32_t uid, uint32_t gid) {
    wfs_rules_caller_t w;
    memset(&w, 0, sizeof w);
    w.uid = uid;
    w.gid = gid;
    return w;
}

static wfs_rules_thing_t thing(const char *cls, const char *name, const char *path, double conf) {
    wfs_rules_thing_t t = {cls, name, path, conf, 0, 0};
    return t;
}

static wfs_rules_effect_t judge(const char *rules, const wfs_rules_thing_t *obj,
                                const wfs_rules_thing_t *dst, const wfs_rules_caller_t *w,
                                int hand) {
    wfs_rules_effect_t eff;
    wfs_rules_error_t e;
    CHECK_EQ_INT(rules_parse(rules, strlen(rules), &g_tab, &e), 0);
    rules_match(&g_tab, w, obj, dst, hand, &eff);
    return eff;
}

/* A deny, a slow and a destination deny, with obj and dst each as the class text under test. */
static void expect_sure(const char *cls) {
    wfs_rules_caller_t w = who(1, 100);
    wfs_rules_thing_t d = thing("", "1042", "orders/1042", 1.0);
    wfs_rules_thing_t o = thing(cls, "solvent", "shelf", 0.9);
    wfs_rules_effect_t e = judge("deny move class=solvent\n", &o, &d, &w, 0);
    CHECK_EQ_INT(e.deny_line, 1);                           /* before: skipped the rule */
    CHECK_EQ_INT(e.deny_uncertain, 0);                      /* a sure match, not a guess */
    e = judge("deny move any on class=solvent\n", &d, &o, &w, 0);   /* as the destination */
    CHECK_EQ_INT(e.deny_line, 1);
    CHECK_EQ_INT(e.deny_uncertain, 0);
    e = judge("slow class=solvent speed<=0.3\n", &o, &d, &w, 0);
    CHECK_EQ_INT(e.slow_line, 1);
    CHECK_EQ_INT(e.slow_uncertain, 0);
    e = judge("keep class=solvent upright\n", &o, &d, &w, 0);
    CHECK_EQ_INT(e.upright, 1);
}

static void expect_unsure(const char *cls) {
    wfs_rules_caller_t w = who(1, 100);
    wfs_rules_thing_t d = thing("", "1042", "orders/1042", 1.0);
    wfs_rules_thing_t o = thing(cls, "solvent", "shelf", 0.9);
    wfs_rules_effect_t e = judge("deny move class=solvent\n", &o, &d, &w, 0);
    CHECK_EQ_INT(e.deny_line, 1);                           /* fails closed: the rule fires */
    CHECK_EQ_INT(e.deny_uncertain, 1);                      /* and says it was unsure */
    e = judge("deny move any on class=solvent\n", &d, &o, &w, 0);
    CHECK_EQ_INT(e.deny_line, 1);
    CHECK_EQ_INT(e.deny_uncertain, 2);
    e = judge("slow class=solvent speed<=0.3\n", &o, &d, &w, 0);
    CHECK_EQ_INT(e.slow_line, 1);
    CHECK_EQ_INT(e.slow_uncertain, 1);
    e = judge("keep class=solvent upright\n", &o, &d, &w, 0);
    CHECK_EQ_INT(e.upright, 1);
}

static void expect_no_match(const char *cls) {
    wfs_rules_caller_t w = who(1, 100);
    wfs_rules_thing_t d = thing("", "1042", "orders/1042", 1.0);
    wfs_rules_thing_t o = thing(cls, "x", "shelf", 0.9);
    wfs_rules_effect_t e = judge("deny move class=solvent\n", &o, &d, &w, 0);
    CHECK_EQ_INT(e.deny_line, 0);
    e = judge("slow class=solvent speed<=0.3\n", &o, &d, &w, 0);
    CHECK_EQ_INT(e.slow_line, 0);
}

/* ---- SEC-78 ------------------------------------------------------------------------------- */

static void test_sec78_case_and_white_space_are_set_aside(void) {
    static const char *const same[] = {
        "Solvent", "SOLVENT", "sOlVeNt", "solvent ", " solvent", "  solvent  ", "solvent\n",
        "\tsolvent", "\r\nSolvent\r\n", "solvent\v", "\fsolvent",
    };
    for (size_t i = 0; i < sizeof same / sizeof same[0]; i++) {
        expect_sure(same[i]);
    }
}

static void test_sec78_text_that_is_no_label_fails_closed(void) {
    static const char *const odd[] = {
        "sol vent", "sol\tvent", "solvent\x7f", "solvent.", ".solvent", "-solvent", "solvent-",
        "sol--vent", "sol_vent", "sol/vent", "sol\xc3\xa9vent", "solvent\x01", "   ", "\t\n",
        "solvent2.", "so lvent ",
    };
    char fill[48], max33[34];

    for (size_t i = 0; i < sizeof odd / sizeof odd[0]; i++) {
        expect_unsure(odd[i]);
    }
    memset(fill, 'a', sizeof fill);                         /* 48 bytes and no end: not read on */
    expect_unsure(fill);
    memset(max33, 'a', 33);                                 /* WFS_LABEL_MAX + 1 */
    max33[33] = '\0';
    expect_unsure(max33);
    max33[32] = '\0';                                       /* WFS_LABEL_MAX: a label, no match */
    expect_no_match(max33);
}

static void test_sec78_real_labels_are_judged_as_before(void) {
    wfs_rules_caller_t w = who(1, 100);
    wfs_rules_thing_t d = thing("", "1042", "orders/1042", 1.0);
    wfs_rules_thing_t sure = thing("solvent", "s", "shelf", 0.9);
    wfs_rules_effect_t e = judge("deny move class=solvent\n", &sure, &d, &w, 0);
    CHECK_EQ_INT(e.deny_line, 1);
    CHECK_EQ_INT(e.deny_uncertain, 0);
    expect_no_match("gear-2");
    expect_no_match("GEAR ");                               /* normalised to gear: not solvent */
    expect_no_match("solvent2 ");                           /* a different label, not a prefix */
    expect_no_match("solvents");
}

static void test_sec78_empty_and_null(void) {
    wfs_rules_caller_t w = who(1, 100);
    wfs_rules_thing_t d = thing("", "1042", "orders/1042", 1.0);
    wfs_rules_thing_t sure = thing("solvent", "s", "shelf", 0.9);
    wfs_rules_thing_t none = thing(NULL, "n", "shelf", 0.9);
    wfs_rules_effect_t e;

    /* NULL is unsure. */
    e = judge("deny move class=solvent\n", &none, &d, &w, 0);
    CHECK_EQ_INT(e.deny_line, 1);
    CHECK_EQ_INT(e.deny_uncertain, 1);
    /* Empty with a good confidence is a place's way of having no class: it matches nothing, so a
     * place destination is no solvent. The moved object's empty class is made unsure one level up
     * (confidence 0, SEC-47) and that is tested through referee_judge(). */
    e = judge("deny move any on class=solvent\n", &sure, &d, &w, 0);
    CHECK_EQ_INT(e.deny_line, 0);
    expect_no_match("");
}

int main(void) {
    test_sec78_case_and_white_space_are_set_aside();
    test_sec78_text_that_is_no_label_fails_closed();
    test_sec78_real_labels_are_judged_as_before();
    test_sec78_empty_and_null();
    return UT_DONE();
}
