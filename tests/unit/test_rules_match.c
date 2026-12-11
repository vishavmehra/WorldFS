// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/rules_form.c
/* tests/unit/test_rules_match.c -- site rules matcher: first deny wins, unless, limit, slow,
 * keep, closed zones, and the label-confidence gate on class= conditions (an uncertain label
 * fails closed since SEC-01; the other SEC cases are in test_rules_security.c). */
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

static int named(void *ctx, uint32_t gid, const char *name) {
    (void)ctx;
    return (gid == 50 && strcmp(name, "supervisor") == 0) ||
           (gid == 20 && strcmp(name, "stock") == 0);
}

static wfs_rules_caller_t who(uint32_t uid, uint32_t gid, uint32_t g0) {
    wfs_rules_caller_t w;
    memset(&w, 0, sizeof w);
    w.uid = uid;
    w.gid = gid;
    if (g0 != 0) {
        w.ngroups = 1;
        w.groups[0] = g0;
    }
    w.gid_is_named = named;
    return w;
}

static wfs_rules_thing_t thing(const char *cls, const char *name, const char *path, int fragile) {
    wfs_rules_thing_t t = {cls, name, path, 0.9, fragile, 0};
    return t;
}

static void load(const char *txt) {
    wfs_rules_error_t e;
    CHECK_EQ_INT(rules_parse(txt, strlen(txt), &g_tab, &e), 0);
}

static void test_deny_unless_group(void) {
    load(SITE_RULES);
    wfs_rules_effect_t eff;
    wfs_rules_thing_t solvent = thing("solvent", "solvent", "shelf/lower", 0);
    wfs_rules_thing_t tote = thing("", "orders/1042", "orders/1042", 0);
    wfs_rules_caller_t arjun = who(1001, 20, 0);          /* stock only */
    wfs_rules_caller_t priya = who(1002, 20, 50);         /* supplementary group supervisor */
    wfs_rules_caller_t lead = who(1003, 50, 0);           /* primary group supervisor */
    rules_match(&g_tab, &arjun, &solvent, &tote, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 1);
    rules_match(&g_tab, &priya, &solvent, &tote, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 0);
    rules_match(&g_tab, &lead, &solvent, &tote, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 0);
    /* Without a name resolver a group name never matches, so the deny stands. */
    priya.gid_is_named = NULL;
    rules_match(&g_tab, &priya, &solvent, &tote, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 1);
    /* Another class is untouched. */
    wfs_rules_thing_t gear = thing("gear", "gear", "shelf/upper", 0);
    rules_match(&g_tab, &arjun, &gear, &tote, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 0);
    CHECK_NEAR(eff.speed_frac, 1.0, 1e-12);
}

static void test_deny_on_fragile_destination(void) {
    load(SITE_RULES);
    wfs_rules_effect_t eff;
    wfs_rules_caller_t w = who(1, 20, 0);
    wfs_rules_thing_t gear = thing("gear", "gear", "shelf/upper", 0);
    wfs_rules_thing_t glass = thing("vial", "vial", "shelf/lower", 1);
    wfs_rules_thing_t shelf = thing("", "upper", "shelf/upper", 0);
    rules_match(&g_tab, &w, &gear, &glass, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 2);                      /* nothing goes onto a fragile object */
    rules_match(&g_tab, &w, &gear, &shelf, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 0);
}

static void test_first_deny_wins(void) {
    load("deny move name=a\ndeny move any\n");
    wfs_rules_effect_t eff;
    wfs_rules_caller_t w = who(1, 20, 0);
    wfs_rules_thing_t a = thing("x", "a", "p", 0), b = thing("x", "b", "p", 0);
    wfs_rules_thing_t d = thing("", "q", "q", 0);
    rules_match(&g_tab, &w, &a, &d, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 1);
    rules_match(&g_tab, &w, &b, &d, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 2);
    rules_match(NULL, &w, &a, &d, 0, &eff);               /* no table: nothing applies */
    CHECK_EQ_INT(eff.deny_line, 0);
    CHECK_NEAR(eff.speed_frac, 1.0, 1e-12);
}

static void test_uid_exception(void) {
    load("deny move any unless uid=1001\n");
    wfs_rules_effect_t eff;
    wfs_rules_thing_t a = thing("x", "a", "p", 0), d = thing("", "q", "q", 0);
    wfs_rules_caller_t w = who(1001, 20, 0);
    rules_match(&g_tab, &w, &a, &d, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 0);
    w.uid = 1002;
    rules_match(&g_tab, &w, &a, &d, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 1);
    load("deny move any unless group=20\n");              /* numeric group */
    w = who(5, 20, 0);
    rules_match(&g_tab, &w, &a, &d, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 0);
    w = who(5, 21, 22);
    rules_match(&g_tab, &w, &a, &d, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 1);
}

static void test_limit_slow_keep(void) {
    load(SITE_RULES);
    wfs_rules_effect_t eff;
    wfs_rules_caller_t w = who(1, 20, 0);
    wfs_rules_thing_t vial = thing("vial", "vial", "shelf/lower", 1);
    wfs_rules_thing_t upper = thing("", "upper", "shelf/upper", 0);
    wfs_rules_thing_t lower = thing("", "lower", "shelf/lower", 0);
    rules_match(&g_tab, &w, &vial, &upper, 0, &eff);
    CHECK_EQ_INT(eff.limit_line, 3);
    CHECK_NEAR(eff.limit_kg, 2.0, 1e-12);
    CHECK_EQ_INT(eff.slow_line, 5);
    CHECK_NEAR(eff.speed_frac, 0.25, 1e-12);
    CHECK_EQ_INT(eff.upright, 1);
    rules_match(&g_tab, &w, &vial, &lower, 0, &eff);
    CHECK_EQ_INT(eff.limit_line, 0);
    wfs_rules_thing_t upper_slash = thing("", "upper", "/shelf/upper", 0);
    rules_match(&g_tab, &w, &vial, &upper_slash, 0, &eff);
    CHECK_EQ_INT(eff.limit_line, 3);                      /* a leading slash does not matter */
}

static void test_accumulation(void) {
    load("limit place on=a load<=3000\nlimit place on=a load<=1500\nlimit place on=a load<=2000\n"
         "slow any speed<=0.5\nslow any speed<=0.3\nslow any speed<=0.4\n");
    wfs_rules_effect_t eff;
    wfs_rules_caller_t w = who(1, 20, 0);
    wfs_rules_thing_t o = thing("x", "o", "p", 0), a = thing("", "a", "a", 0);
    rules_match(&g_tab, &w, &o, &a, 0, &eff);
    CHECK_EQ_INT(eff.limit_line, 2);                      /* the tightest limit */
    CHECK_NEAR(eff.limit_kg, 1.5, 1e-12);
    CHECK_EQ_INT(eff.slow_line, 5);                       /* the lowest speed */
    CHECK_NEAR(eff.speed_frac, 0.3, 1e-12);
}

static void test_zone(void) {
    load(SITE_RULES);
    wfs_rules_effect_t eff;
    wfs_rules_caller_t w = who(1, 20, 0);
    wfs_rules_thing_t apple = thing("apple", "apple", "bench", 0);
    wfs_rules_thing_t left = thing("", "left", "bench/left", 0);
    wfs_rules_thing_t inbox = thing("", "inbox", "inbox", 0);
    rules_match(&g_tab, &w, &apple, &left, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 0);                       /* closed only while a hand is there */
    rules_match(&g_tab, &w, &apple, &left, 1, &eff);
    CHECK_EQ_INT(eff.deny_line, 6);                       /* going in */
    wfs_rules_thing_t in_zone = thing("apple", "apple", "bench/left", 0);
    rules_match(&g_tab, &w, &in_zone, &inbox, 1, &eff);
    CHECK_EQ_INT(eff.deny_line, 6);                       /* coming out */
    rules_match(&g_tab, &w, &apple, &inbox, 1, &eff);
    CHECK_EQ_INT(eff.deny_line, 0);
    load("zone bench/left closed\n");                     /* always closed */
    rules_match(&g_tab, &w, &apple, &left, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 1);
}

static void test_label_confidence_gate(void) {
    load(SITE_RULES);
    wfs_rules_effect_t eff;
    wfs_rules_caller_t w = who(1, 20, 0);
    wfs_rules_thing_t tote = thing("", "orders/1042", "orders/1042", 0);
    wfs_rules_thing_t solvent = thing("solvent", "solvent", "shelf/lower", 0);
    solvent.confidence = 0.49;                            /* just under WFS_LABEL_CONF_MIN */
    rules_match(&g_tab, &w, &solvent, &tote, 0, &eff);
    /* Was 0: the rule was skipped for an uncertain label, and a mislabelled solvent slipped past
     * the deny rule. SEC-01 (Opus decision): an uncertain label fails closed, the rule fires and
     * says why. The other side of the gate, the 0.5 line below, is unchanged. */
    CHECK_EQ_INT(eff.deny_line, 1);
    CHECK_EQ_INT(eff.deny_uncertain, 1);
    solvent.confidence = 0.5;                             /* exactly at the limit counts */
    rules_match(&g_tab, &w, &solvent, &tote, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 1);
    /* name= does not depend on the label confidence */
    load("deny move name=solvent\n");
    solvent.confidence = 0.1;
    rules_match(&g_tab, &w, &solvent, &tote, 0, &eff);
    CHECK_EQ_INT(eff.deny_line, 1);
}

int main(void) {
    test_deny_unless_group();
    test_deny_on_fragile_destination();
    test_first_deny_wins();
    test_uid_exception();
    test_limit_slow_keep();
    test_accumulation();
    test_zone();
    test_label_confidence_gate();
    return UT_DONE();
}
