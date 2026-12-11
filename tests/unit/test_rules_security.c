// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c
/* tests/unit/test_rules_security.c -- the five findings of the L13 security review of rules.c
 * (SEC-01, 02, 04, 05, 06), one test per finding. Each asserts that the rule now FIRES, or the
 * parse is now REFUSED, for the input that used to slip through.
 *
 * The probe files of the review (P1b, P2b, P3a, P3y, P3z, P5) were not available to this lane,
 * so each probe is rebuilt from the text of its finding. SEC-04 names six forms; every one of
 * them is here, so each of P3a, P3y and P3z is covered whichever form it was. The existing
 * tests are untouched except the two assertions that pinned the old behaviour (see below). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../qnx/referee/rules.h"
#include "../../qnx/referee/why.h"
#include "config.h"
#include "ut.h"

static wfs_rules_t g_tab;

static int parse(const char *txt, wfs_rules_error_t *e) {
    return rules_parse(txt, strlen(txt), &g_tab, e);
}

static int named(void *ctx, uint32_t gid, const char *name) {
    (void)ctx;
    return gid == 50 && strcmp(name, "supervisor") == 0;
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

static wfs_rules_thing_t thing(const char *cls, const char *name, const char *path, double conf) {
    wfs_rules_thing_t t = {cls, name, path, conf, 0, 0};
    return t;
}

/* ---- SEC-01: an uncertain label counts as a match (P1b) ---------------------------------- */

static wfs_rules_effect_t judge(const char *rules, const wfs_rules_thing_t *obj,
                                const wfs_rules_thing_t *dst, const wfs_rules_caller_t *w,
                                int hand) {
    wfs_rules_effect_t eff;
    wfs_rules_error_t e;
    CHECK_EQ_INT(parse(rules, &e), 0);
    rules_match(&g_tab, w, obj, dst, hand, &eff);
    return eff;
}

static void test_sec01_uncertain_label_fires_deny(void) {
    wfs_rules_caller_t stock = who(1001, 100, 0), sup = who(1002, 100, 50);
    wfs_rules_thing_t tote = thing("", "1042", "orders/1042", 1.0);
    const char *site = "deny move class=solvent unless group=supervisor\n";
    const double confs[] = {0.49, 0.1, 0.0, -1.0, NAN};
    for (size_t i = 0; i < sizeof confs / sizeof confs[0]; i++) {
        wfs_rules_thing_t o = thing("solvent", "solvent", "shelf/lower", confs[i]);
        wfs_rules_effect_t eff = judge(site, &o, &tote, &stock, 0);
        CHECK_EQ_INT(eff.deny_line, 1);
        CHECK_EQ_INT(eff.deny_uncertain, 1);                 /* the moved object's label */
        eff = judge(site, &o, &tote, &sup, 0);
        CHECK_EQ_INT(eff.deny_line, 0);                      /* the exception still works */
    }
    /* A label that is some other class and uncertain is a possible solvent too. */
    wfs_rules_thing_t gear = thing("gear", "gear", "shelf/upper", 0.2);
    CHECK_EQ_INT(judge(site, &gear, &tote, &stock, 0).deny_line, 1);
    wfs_rules_thing_t nocls = thing(NULL, "x", "shelf/upper", 0.95);   /* no class at all */
    CHECK_EQ_INT(judge(site, &nocls, &tote, &stock, 0).deny_line, 1);
    /* Certain labels behave as before: at the limit counts, a different class does not match. */
    wfs_rules_thing_t edge = thing("solvent", "solvent", "shelf/lower", WFS_LABEL_CONF_MIN);
    wfs_rules_effect_t eff = judge(site, &edge, &tote, &stock, 0);
    CHECK_EQ_INT(eff.deny_line, 1);
    CHECK_EQ_INT(eff.deny_uncertain, 0);                     /* a sure match says so */
    wfs_rules_thing_t sure_gear = thing("gear", "gear", "shelf/upper", 0.9);
    CHECK_EQ_INT(judge(site, &sure_gear, &tote, &stock, 0).deny_line, 0);
    /* A place is never uncertain: "on class=" does not fire on a place. */
    CHECK_EQ_INT(judge("deny move any on class=solvent\n", &edge, &tote, &stock, 0).deny_line, 0);
}

static void test_sec01_slow_and_keep_fail_closed_limit_has_no_class(void) {
    wfs_rules_caller_t w = who(1, 100, 0);
    wfs_rules_thing_t dst = thing("", "upper", "shelf/upper", 1.0);
    wfs_rules_thing_t vial = thing("vial", "vial", "shelf/lower", 0.3);
    wfs_rules_effect_t eff = judge("slow class=vial speed<=0.3\nkeep class=vial upright\n"
                                   "limit place on=shelf/upper load<=1000\n", &vial, &dst, &w, 0);
    CHECK_EQ_INT(eff.slow_line, 1);
    CHECK_NEAR(eff.speed_frac, 0.3, 1e-12);
    CHECK_EQ_INT(eff.slow_uncertain, 1);
    CHECK_EQ_INT(eff.upright, 1);
    CHECK_EQ_INT(eff.limit_line, 3);                         /* keyed on the place, as before */
    wfs_rules_thing_t sure = thing("vial", "vial", "shelf/lower", 0.9);
    eff = judge("slow class=vial speed<=0.3\n", &sure, &dst, &w, 0);
    CHECK_EQ_INT(eff.slow_uncertain, 0);
    wfs_rules_thing_t other = thing("gear", "gear", "shelf/lower", 0.9);
    eff = judge("slow class=vial speed<=0.3\nkeep class=vial upright\n", &other, &dst, &w, 0);
    CHECK_EQ_INT(eff.slow_line, 0);
    CHECK_EQ_INT(eff.upright, 0);
}

static void test_sec01_sentence(void) {
    char buf[WFS_WHY_LEN];
    why_format_rule_unsure(buf, sizeof buf, 3, "deny move class=solvent unless group=supervisor",
                           "gear.2");
    CHECK_STR_EQ(buf, "Rule 3 in /world/.wfs/rules: deny move class=solvent unless "
                      "group=supervisor. The label of gear.2 is uncertain, so the rule applies "
                      "to be safe.\n");
    CHECK_EQ_INT(why_format_rule_unsure(NULL, 5, 1, "x", "y"), -1);
}

/* ---- SEC-02: name= covers the numbered copies (P2b) -------------------------------------- */

static int denied(const char *rule, const char *name) {
    wfs_rules_caller_t w = who(1, 100, 0);
    wfs_rules_thing_t o = thing("solvent", name, "shelf/lower", 0.9);
    wfs_rules_thing_t d = thing("", "1042", "orders/1042", 1.0);
    return judge(rule, &o, &d, &w, 0).deny_line != 0;
}

static void test_sec02_name_covers_numbered_copies(void) {
    CHECK(denied("deny move name=solvent\n", "solvent"));
    CHECK(denied("deny move name=solvent\n", "solvent.2"));
    CHECK(denied("deny move name=solvent\n", "solvent.17"));
    CHECK(denied("deny move name=solvent\n", "solvent.4294967295"));
    CHECK(!denied("deny move name=solvent\n", "solvent."));           /* no digits */
    CHECK(!denied("deny move name=solvent\n", "solvent2"));           /* not a suffix */
    CHECK(!denied("deny move name=solvent\n", "solvent.2.3"));        /* one suffix only */
    CHECK(!denied("deny move name=solvent\n", "my-solvent.2"));
    CHECK(!denied("deny move name=solvent\n", ".2"));
    CHECK(!denied("deny move name=solvent\n", "solven.2"));
    /* A rule that writes the suffix means exactly that name. */
    CHECK(denied("deny move name=gear.2\n", "gear.2"));
    CHECK(!denied("deny move name=gear.2\n", "gear"));
    CHECK(!denied("deny move name=gear.2\n", "gear.3"));
    /* name= as a destination condition covers the numbered copy as well. */
    wfs_rules_caller_t w = who(1, 100, 0);
    wfs_rules_thing_t o = thing("gear", "gear", "shelf/upper", 0.9);
    wfs_rules_thing_t tote2 = thing("", "tote.2", "orders/tote.2", 1.0);
    CHECK_EQ_INT(judge("deny move any on name=tote\n", &o, &tote2, &w, 0).deny_line, 1);
}

/* ---- SEC-04: a value that could never match is refused, with its line (P3a, P3y, P3z) ---- */

static void refused(const char *txt, uint32_t line) {
    wfs_rules_error_t e = {99, 99};
    int rc = parse(txt, &e);
    CHECK_EQ_INT(rc, -1);
    CHECK_EQ_INT(e.line, line);
    CHECK_EQ_INT(e.code, RULES_ERR_FORM);
    CHECK_EQ_INT(g_tab.failed, 1);
    if (rc != -1 || e.line != line || e.code != RULES_ERR_FORM) {
        fprintf(stderr, "  while parsing: %s\n", txt);
    }
}

static void test_sec04_malformed_zone_and_path_forms(void) {
    refused("zone bench/left/ closed\n", 1);                  /* trailing / */
    refused("zone /world/bench/left closed\n", 1);            /* /world prefix */
    refused("zone world/bench/left closed\n", 1);             /* the same, written without the / */
    refused("zone /world closed\n", 1);
    refused("zone Bench/left closed\n", 1);                   /* upper case */
    refused("zone bench//left closed\n", 1);                  /* // */
    refused("zone bench/./left closed\n", 1);                 /* . component */
    refused("zone bench/../left closed\n", 1);                /* .. component */
    refused("zone . closed\n", 1);
    refused("zone .. closed\n", 1);
    refused("zone / closed\n", 1);
    refused("limit place on=shelf/upper/ load<=2000\n", 1);
    refused("limit place on=/world/shelf/upper load<=2000\n", 1);
    refused("limit place on=Shelf/upper load<=2000\n", 1);
    refused("limit place on=shelf//upper load<=2000\n", 1);
    refused("limit place on=shelf/./upper load<=2000\n", 1);
    refused("deny move any on name=Left\n", 1);
    refused("deny move any on class=bench/left/\n", 1);
}

static void test_sec04_malformed_class_and_name(void) {
    refused("deny move class=Solvent\n", 1);                  /* upper case */
    refused("deny move name=Gear.2\n", 1);
    refused("keep class=Vial upright\n", 1);
    refused("slow name=Gear speed<=0.5\n", 1);
    refused("deny move class=solvent/\n", 1);                 /* trailing / */
    refused("deny move name=a//b\n", 1);
    refused("deny move name=.\n", 1);
    refused("deny move name=..\n", 1);
    refused("deny move name=/world/gear\n", 1);               /* /world prefix */
    refused("deny move class=a/b\n", 1);                      /* a class holds no / */
    /* The error names the line, comments and blanks counted. */
    refused("# site rules\n\ndeny move any\nzone bench/left/ closed\ndeny move any\n", 4);
    refused("deny move any\ndeny move any on name=Left\n", 2);
}

static void test_sec04_good_forms_still_parse(void) {
    wfs_rules_error_t e;
    CHECK_EQ_INT(parse("zone bench/left closed\nzone /bench/left closed\nzone orders closed\n"
                       "zone a.b/c.d closed\nzone x/world closed\nzone world2/x closed\n"
                       "limit place on=shelf/upper load<=2000\n"
                       "deny move class=ball-bearing\ndeny move name=solvent.2\n"
                       "deny move any on name=1044\nkeep class=vial upright\n", &e), 0);
    CHECK_EQ_INT(g_tab.n, 11);
    CHECK_EQ_INT(g_tab.failed, 0);
    CHECK_STR_EQ(g_tab.r[0].zone, "bench/left");
    CHECK_STR_EQ(rules_error_text(RULES_ERR_FORM), "value can never match; write it like "
                                                   "bench/left");
}

/* A closed zone covers its whole subtree, by whole path components. */
static int zone_hit(const char *zone, const char *dst_path, const char *obj_path, int hand) {
    wfs_rules_caller_t w = who(1, 100, 0);
    wfs_rules_thing_t o = thing("gear", "gear", obj_path, 0.9);
    wfs_rules_thing_t d = thing("", "x", dst_path, 1.0);
    return judge(zone, &o, &d, &w, hand).deny_line;
}

static void test_sec04_zone_covers_its_subtree(void) {
    const char *z = "zone orders closed\n";
    CHECK_EQ_INT(zone_hit(z, "orders", "bench", 0), 1);                /* the zone itself */
    CHECK_EQ_INT(zone_hit(z, "orders/1042", "bench", 0), 1);           /* a tote inside it */
    CHECK_EQ_INT(zone_hit(z, "orders/1042/", "bench", 0), 1);
    CHECK_EQ_INT(zone_hit(z, "/orders/1042", "bench", 0), 1);
    CHECK_EQ_INT(zone_hit(z, "bench", "orders/1042", 0), 1);          /* coming out of it */
    CHECK_EQ_INT(zone_hit(z, "orders2", "bench", 0), 0);               /* not a prefix match */
    CHECK_EQ_INT(zone_hit(z, "orders2/1042", "bench", 0), 0);
    CHECK_EQ_INT(zone_hit(z, "order", "bench", 0), 0);
    CHECK_EQ_INT(zone_hit(z, "bench", "shelf/orders", 0), 0);          /* below something else */
    CHECK_EQ_INT(zone_hit(z, NULL, "bench", 0), 0);
    const char *zh = "zone bench/left closed when hand_present\n";
    CHECK_EQ_INT(zone_hit(zh, "bench/left/sub", "shelf", 0), 0);       /* no hand: open */
    CHECK_EQ_INT(zone_hit(zh, "bench/left/sub", "shelf", 1), 1);
    CHECK_EQ_INT(zone_hit(zh, "bench/leftover", "shelf", 1), 0);
}

/* ---- SEC-47: a missing object or destination fails closed instead of being dereferenced ------ */

static void test_sec47_null_things_fail_closed(void) {
    wfs_rules_caller_t w = who(1, 100, 0);
    wfs_rules_thing_t o = thing("gear", "gear", "shelf", 0.9);
    wfs_rules_thing_t d = thing("", "1042", "orders/1042", 1.0);
    wfs_rules_effect_t e;

    /* A zone rule used to read dst->path and obj->path: a NULL thing now counts as covered. */
    e = judge("zone bench closed\n", &o, NULL, &w, 0);
    CHECK_EQ_INT(e.deny_line, 1);
    CHECK_EQ_INT(e.deny_uncertain, 2);                      /* the destination is the unknown one */
    e = judge("zone bench closed\n", NULL, &d, &w, 0);
    CHECK_EQ_INT(e.deny_line, 1);
    CHECK_EQ_INT(e.deny_uncertain, 1);
    e = judge("zone bench closed\n", NULL, NULL, &w, 0);
    CHECK_EQ_INT(e.deny_line, 1);
    CHECK_EQ_INT(e.deny_uncertain, 3);
    e = judge("zone bench closed when hand_present\n", NULL, NULL, &w, 0);
    CHECK_EQ_INT(e.deny_line, 0);                           /* the hand condition still counts */
    e = judge("zone bench closed\n", &o, &d, &w, 0);        /* both given and outside: no hit */
    CHECK_EQ_INT(e.deny_line, 0);

    /* No class: every class= test on a missing thing is unsure, so deny fires and slow slows. */
    e = judge("deny move class=solvent\n", NULL, &d, &w, 0);
    CHECK_EQ_INT(e.deny_line, 1);
    CHECK_EQ_INT(e.deny_uncertain, 1);
    e = judge("deny move any on class=solvent\n", &o, NULL, &w, 0);
    CHECK_EQ_INT(e.deny_line, 1);
    CHECK_EQ_INT(e.deny_uncertain, 2);
    e = judge("slow class=solvent speed<=0.3\n", NULL, &d, &w, 0);
    CHECK_EQ_INT(e.slow_line, 1);
    CHECK_EQ_INT(e.slow_uncertain, 1);
    e = judge("keep class=solvent upright\n", NULL, &d, &w, 0);
    CHECK_EQ_INT(e.upright, 1);

    /* A path or name test cannot match a thing that has none: unchanged, and no crash. */
    e = judge("limit place on=shelf/upper load<=1000\n", &o, NULL, &w, 0);
    CHECK_EQ_INT(e.limit_line, 0);
    e = judge("deny move name=gear\n", NULL, &d, &w, 0);
    CHECK_EQ_INT(e.deny_line, 0);
}

/* ---- SEC-05: a number that does not fit uint32 is refused, never wrapped (P5) -------------- */

static void test_sec05_numbers_are_checked(void) {
    wfs_rules_error_t e;
    int rc = parse("deny move any unless uid=4294967296\n", &e);   /* 2^32: wrapped to 0 = root */
    CHECK_EQ_INT(rc, -1);
    CHECK_EQ_INT(e.line, 1);
    CHECK_EQ_INT(e.code, RULES_ERR_RANGE);
    CHECK_EQ_INT(parse("deny move any unless uid=4294967297\n", &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_RANGE);
    CHECK_EQ_INT(parse("deny move any unless uid=18446744073709551616\n", &e), -1);   /* 2^64 */
    CHECK_EQ_INT(e.code, RULES_ERR_RANGE);
    CHECK_EQ_INT(parse("deny move any unless uid=99999999999999999999999\n", &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_RANGE);
    CHECK_EQ_INT(parse("deny move any unless group=4294967296\n", &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_RANGE);
    CHECK_EQ_INT(parse("deny move any unless uid=\n", &e), -1);       /* empty */
    CHECK_EQ_INT(e.code, RULES_ERR_COND);
    CHECK_EQ_INT(parse("deny move any unless uid=12abc\n", &e), -1);  /* trailing junk */
    CHECK_EQ_INT(e.code, RULES_ERR_COND);
    CHECK_EQ_INT(parse("deny move any unless uid=1.5\n", &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_COND);
    CHECK_EQ_INT(parse("deny move any unless uid=-1\n", &e), -1);     /* a sign */
    CHECK_EQ_INT(e.code, RULES_ERR_COND);
    CHECK_EQ_INT(parse("deny move any unless uid=+5\n", &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_COND);
    CHECK_EQ_INT(parse("deny move any unless uid= 5\n", &e), -1);
    /* The largest value fits, zero is zero, leading zeros are only zeros. */
    CHECK_EQ_INT(parse("deny move any unless uid=4294967295\n", &e), 0);
    CHECK_EQ_INT(g_tab.r[0].unless_num, 4294967295u);
    CHECK_EQ_INT(parse("deny move any unless uid=0\n", &e), 0);
    CHECK_EQ_INT(g_tab.r[0].unless_num, 0);
    CHECK_EQ_INT(parse("deny move any unless group=0000000000000000000000000012\n", &e), 0);
    CHECK_EQ_INT(g_tab.r[0].unless_num, 12);
}

/* ---- SEC-06: long lines load; a file that does not load refuses every move ---------------- */

static void test_sec06_long_lines_load(void) {
    wfs_rules_error_t e;
    char line[400];
    /* 255 characters: "deny" + 240 spaces + "move any" = 4 + 240 + 8 = 252, then pad to 255. */
    memset(line, ' ', sizeof line);
    memcpy(line, "deny", 4);
    memcpy(line + 4 + 243, "move any", 8);
    line[4 + 243 + 8] = '\n';
    line[4 + 243 + 8 + 1] = '\0';
    CHECK_EQ_INT((int)strlen(line) - 1, 255);
    CHECK_EQ_INT(parse(line, &e), 0);
    CHECK_STR_EQ(g_tab.r[0].text, "deny move any");
    memmove(line + 5, line + 4, strlen(line) - 3);           /* one more space: 256 characters */
    CHECK_EQ_INT(parse(line, &e), -1);
    CHECK_EQ_INT(e.code, RULES_ERR_TOO_LONG);

    /* The longest rule the grammar allows: every value 47 characters. 179 characters of text. */
    char v[48];
    memset(v, 'x', 47);
    v[47] = '\0';
    char rule[400];
    snprintf(rule, sizeof rule, "deny move name=%s on name=%s unless group=%s\n", v, v, v);
    CHECK_EQ_INT(parse(rule, &e), 0);
    CHECK_EQ_INT((int)strlen(g_tab.r[0].text), 179);
    CHECK(strlen(g_tab.r[0].text) >= 100);                   /* more than the old 96 */
    char why[WFS_WHY_LEN];
    int n = why_format_rule(why, sizeof why, 1, g_tab.r[0].text);
    CHECK(n > 0 && (size_t)n < sizeof why);
    CHECK_STR_EQ(why + n - 2, ".\n");
    CHECK(strstr(why, g_tab.r[0].text) != NULL);             /* nothing cut when it fits */

    /* Between 100 and 255 characters, the old failure: 120 characters of text. */
    snprintf(rule, sizeof rule, "deny move name=%.30s on name=%.30s unless group=%.30s\n", v, v, v);
    CHECK_EQ_INT(parse(rule, &e), 0);
    CHECK(strlen(g_tab.r[0].text) > 100);
}

static void test_sec06_short_buffer_keeps_the_sentence_whole(void) {
    char text[200], out[64];
    memset(text, 'a', sizeof text);
    text[199] = '\0';
    int n = why_format_rule(out, sizeof out, 12, text);
    CHECK(n > 0);
    CHECK_EQ_INT((int)strlen(out), (int)sizeof out - 1);
    CHECK_STR_EQ(out + strlen(out) - 5, "...." "\n");
    CHECK(strncmp(out, "Rule 12 in /world/.wfs/rules: aaa", 33) == 0);
    char out2[160];
    why_format_rule_unsure(out2, sizeof out2, 12, text, "gear");
    CHECK(strlen(out2) < sizeof out2 && out2[strlen(out2) - 1] == '\n');
    CHECK(strstr(out2, "is uncertain, so the rule applies to be safe.\n") != NULL);
    char tiny[8];
    CHECK(why_format_rule(tiny, sizeof tiny, 1, "x") >= 0);          /* no overrun, no crash */
    CHECK_EQ_INT(why_format_rule(NULL, 8, 1, "x"), -1);
}

static void test_sec06_failed_load_is_not_no_rules(void) {
    static wfs_rules_t t;
    const char bad[] = "deny move any\nzone bench/left/ closed\n";
    CHECK_EQ_INT(rules_load("/world/.wfs/rules", bad, sizeof bad - 1, &t), -1);
    CHECK_EQ_INT(t.failed, 1);
    CHECK_EQ_INT(t.n, 0);
    CHECK_EQ_INT(t.fail_line, 2);
    CHECK_EQ_INT(t.fail_code, RULES_ERR_FORM);
    CHECK_STR_EQ(t.fail_file, "/world/.wfs/rules");
    wfs_rules_caller_t w = who(1, 100, 0);
    wfs_rules_thing_t o = thing("gear", "gear", "shelf/upper", 0.9);
    wfs_rules_thing_t d = thing("", "1042", "orders/1042", 1.0);
    wfs_rules_effect_t eff;
    rules_match(&t, &w, &o, &d, 0, &eff);
    CHECK_EQ_INT(eff.unloaded, 1);                           /* the caller must refuse */
    rules_match(NULL, &w, &o, &d, 0, &eff);                  /* "no rules, on purpose": kept */
    CHECK_EQ_INT(eff.unloaded, 0);
    CHECK_EQ_INT(eff.deny_line, 0);

    char buf[WFS_WHY_LEN];
    why_format_rules_failed(buf, sizeof buf, t.fail_file, t.fail_line,
                            rules_error_text(t.fail_code));
    CHECK_STR_EQ(buf, "The site rules in /world/.wfs/rules did not load: line 2, value can never "
                      "match; write it like bench/left. Every move is refused until the file is "
                      "fixed.\n");
    why_format_rules_failed(buf, sizeof buf, "/etc/rules", 0, "rules text too big");
    CHECK_STR_EQ(buf, "The site rules in /etc/rules did not load: rules text too big. Every move "
                      "is refused until the file is fixed.\n");

    const char good[] = "deny move class=solvent unless group=supervisor\n";   /* a good file */
    CHECK_EQ_INT(rules_load("/world/.wfs/rules", good, sizeof good - 1, &t), 0);
    CHECK_EQ_INT(t.failed, 0);
    CHECK_EQ_INT(t.n, 1);
    rules_match(&t, &w, &o, &d, 0, &eff);
    CHECK_EQ_INT(eff.unloaded, 0);

    rules_load_unreadable("/world/.wfs/rules", &t);          /* missing or unreadable */
    CHECK_EQ_INT(t.failed, 1);
    CHECK_EQ_INT(t.fail_code, RULES_ERR_UNREADABLE);
    CHECK_EQ_INT(t.fail_line, 0);
    CHECK(strlen(rules_error_text(RULES_ERR_UNREADABLE)) > 0);
    rules_match(&t, &w, &o, &d, 0, &eff);
    CHECK_EQ_INT(eff.unloaded, 1);

    char longname[200];
    memset(longname, 'f', sizeof longname);
    longname[199] = '\0';
    CHECK_EQ_INT(rules_load(longname, bad, sizeof bad - 1, &t), -1);
    CHECK_EQ_INT((int)strlen(t.fail_file), WFS_RULE_FILE_LEN - 1);     /* cut, still a string */
    CHECK_EQ_INT(rules_load(NULL, bad, sizeof bad - 1, &t), -1);
    CHECK_STR_EQ(t.fail_file, "");
    CHECK_EQ_INT(rules_load("x", good, sizeof good - 1, NULL), -1);
    rules_load_unreadable("x", NULL);                        /* no crash */

    /* A bare rules_parse() failure is marked too, so a half-used table can never read as empty. */
    wfs_rules_error_t e;
    CHECK_EQ_INT(rules_parse(bad, sizeof bad - 1, &t, &e), -1);
    CHECK_EQ_INT(t.failed, 1);
    CHECK_EQ_INT(t.fail_line, 2);
    CHECK_EQ_INT(rules_parse(good, sizeof good - 1, &t, &e), 0);
    CHECK_EQ_INT(t.failed, 0);                               /* a good parse clears it */
}

int main(void) {
    test_sec01_uncertain_label_fires_deny();
    test_sec01_slow_and_keep_fail_closed_limit_has_no_class();
    test_sec01_sentence();
    test_sec02_name_covers_numbered_copies();
    test_sec04_malformed_zone_and_path_forms();
    test_sec04_malformed_class_and_name();
    test_sec04_good_forms_still_parse();
    test_sec04_zone_covers_its_subtree();
    test_sec47_null_things_fail_closed();
    test_sec05_numbers_are_checked();
    test_sec06_long_lines_load();
    test_sec06_short_buffer_keeps_the_sentence_whole();
    test_sec06_failed_load_is_not_no_rules();
    return UT_DONE();
}
