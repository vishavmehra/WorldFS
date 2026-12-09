// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c
/* tests/unit/test_rules_op.c -- `deny move` and `deny place`. The docs give two examples and no
 * more, and every request moves one object and places it at one destination, so the two words are
 * the same test (rules.h, "move and place"). This pins that down so it is a fact, not an accident:
 * for every subject and destination pair they fire together, with the same line and the same
 * uncertainty; the subject is the object and "on" is the destination, for both; `limit` takes
 * `place` only; any other word is refused at load. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/rules.h"
#include "config.h"
#include "ut.h"

static wfs_rules_t g_tab;

static wfs_rules_thing_t thing(const char *cls, const char *name, const char *path, double conf,
                               int fragile) {
    wfs_rules_thing_t t = {cls, name, path, conf, fragile, 0};
    return t;
}

static wfs_rules_effect_t judge(const char *text, const wfs_rules_thing_t *obj,
                                const wfs_rules_thing_t *dst) {
    wfs_rules_caller_t w;
    wfs_rules_effect_t eff;
    wfs_rules_error_t e;
    memset(&w, 0, sizeof w);
    CHECK_EQ_INT(rules_parse(text, strlen(text), &g_tab, &e), 0);
    rules_match(&g_tab, &w, obj, dst, 0, &eff);
    return eff;
}

/* The same rule body under both words, against every object/destination pair. */
static void same_under_both(const char *body) {
    const wfs_rules_thing_t objs[] = {
        thing("solvent", "solvent", "shelf", 0.9, 0), thing("gear", "gear", "shelf", 0.9, 0),
        thing("vial", "vial.2", "shelf", 0.9, 1),     thing("solvent", "x", "shelf", 0.1, 0),
        thing("", "", "", 0.0, 0)};
    const wfs_rules_thing_t dsts[] = {
        thing("", "1042", "orders/1042", 1.0, 0),     thing("", "upper", "shelf/upper", 1.0, 0),
        thing("gear", "gear", "shelf", 0.9, 1),       thing("solvent", "y", "bench/left", 0.2, 0)};
    for (size_t i = 0; i < sizeof objs / sizeof objs[0]; i++) {
        for (size_t k = 0; k < sizeof dsts / sizeof dsts[0]; k++) {
            char mv[160], pl[160];
            snprintf(mv, sizeof mv, "deny move %s\n", body);
            snprintf(pl, sizeof pl, "deny place %s\n", body);
            wfs_rules_effect_t a = judge(mv, &objs[i], &dsts[k]);
            wfs_rules_effect_t b = judge(pl, &objs[i], &dsts[k]);
            if (a.deny_line != b.deny_line || a.deny_uncertain != b.deny_uncertain) {
                fprintf(stderr, "  \"%s\" differs for object %zu, destination %zu\n", body, i, k);
            }
            CHECK_EQ_INT(a.deny_line, b.deny_line);
            CHECK_EQ_INT(a.deny_uncertain, b.deny_uncertain);
        }
    }
}

static void test_the_two_words_are_the_same_test(void) {
    same_under_both("any");
    same_under_both("class=solvent");
    same_under_both("class=solvent unless uid=0");
    same_under_both("any on fragile=1");
    same_under_both("name=vial on class=gear");
    same_under_both("fragile=1 on container=1");
    same_under_both("class=gear on container=0");
}

/* The subject is the object and "on" is the destination, whichever word starts the rule. */
static void test_subject_is_the_object_and_on_is_the_destination(void) {
    const wfs_rules_thing_t solvent = thing("solvent", "s", "shelf", 0.9, 0);
    const wfs_rules_thing_t gear = thing("gear", "g", "shelf", 0.9, 0);
    const wfs_rules_thing_t tote = thing("", "1042", "orders/1042", 1.0, 0);
    const char *op[] = {"move", "place"};
    for (int i = 0; i < 2; i++) {
        char t[128];
        snprintf(t, sizeof t, "deny %s class=solvent\n", op[i]);
        CHECK_EQ_INT(judge(t, &solvent, &tote).deny_line, 1);     /* the object is the solvent */
        CHECK_EQ_INT(judge(t, &gear, &tote).deny_line, 0);
        CHECK_EQ_INT(judge(t, &gear, &solvent).deny_line, 0);     /* the destination is not it */
        snprintf(t, sizeof t, "deny %s any on class=solvent\n", op[i]);
        CHECK_EQ_INT(judge(t, &gear, &solvent).deny_line, 1);     /* "on" is the destination */
        CHECK_EQ_INT(judge(t, &solvent, &gear).deny_line, 0);
        snprintf(t, sizeof t, "deny %s any on name=1042\n", op[i]);
        CHECK_EQ_INT(judge(t, &gear, &tote).deny_line, 1);
        CHECK_EQ_INT(judge(t, &gear, &solvent).deny_line, 0);
    }
}

/* The two demo rules, as design-doc 11.3 writes them. */
static void test_the_demo_rules(void) {
    const char *demo = "deny   move   class=solvent        unless group=supervisor\n"
                       "deny   place  any                  on fragile=1\n";
    const wfs_rules_thing_t solvent = thing("solvent", "s", "shelf", 0.9, 0);
    const wfs_rules_thing_t gear = thing("gear", "g", "shelf", 0.9, 0);
    const wfs_rules_thing_t tote = thing("", "1042", "orders/1042", 1.0, 0);
    const wfs_rules_thing_t glass = thing("vial", "v", "shelf", 0.9, 1);
    CHECK_EQ_INT(judge(demo, &solvent, &tote).deny_line, 1);
    CHECK_EQ_INT(judge(demo, &gear, &glass).deny_line, 2);        /* on a fragile destination */
    CHECK_EQ_INT(judge(demo, &gear, &tote).deny_line, 0);
}

static void expect_load(const char *text, int code, uint32_t line) {
    wfs_rules_error_t e = {99, 99};
    int rc = rules_parse(text, strlen(text), &g_tab, &e);
    CHECK_EQ_INT(rc, code == RULES_OK ? 0 : -1);
    CHECK_EQ_INT(e.code, code);
    if (code != RULES_OK) {
        CHECK_EQ_INT(e.line, line);
        CHECK_EQ_INT(g_tab.failed, 1);
    }
}

static void test_other_words_are_refused_at_load(void) {
    expect_load("deny move any\n", RULES_OK, 0);
    expect_load("deny place any\n", RULES_OK, 0);
    expect_load("limit place on=shelf/upper load<=2000\n", RULES_OK, 0);
    expect_load("deny any any\n", RULES_ERR_OP, 1);
    expect_load("deny pick any\n", RULES_ERR_OP, 1);
    expect_load("deny Move any\n", RULES_ERR_OP, 1);          /* the words are lower case */
    expect_load("deny move any\ndeny drop any\n", RULES_ERR_OP, 2);
    expect_load("limit move on=shelf/upper load<=2000\n", RULES_ERR_OP, 1);   /* place only */
    expect_load("limit any on=shelf/upper load<=2000\n", RULES_ERR_OP, 1);
    expect_load("deny\n", RULES_ERR_SYNTAX, 1);
}

int main(void) {
    test_the_two_words_are_the_same_test();
    test_subject_is_the_object_and_on_is_the_destination();
    test_the_demo_rules();
    test_other_words_are_refused_at_load();
    return UT_DONE();
}
