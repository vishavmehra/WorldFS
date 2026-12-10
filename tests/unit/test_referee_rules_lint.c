// SOURCES: qnx/referee/rules_lint.c qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/rules_form.c
/* tests/unit/test_referee_rules_lint.c -- the rule checker (P1-22).
 *
 * Part 1: hand-worked tables, one per kind, plus the near misses it must stay silent on.
 * The claims are checked against the real matcher in test_referee_rules_lint_claims.c.
 */
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/rules_lint.h"
#include "ut.h"

static wfs_rules_t T;
static wfs_lint_t L;

static int lint(const char *text, const char *const *classes, size_t nc) {
    wfs_rules_error_t e;
    int rc = rules_parse(text, strlen(text), &T, &e);
    if (rc != 0) {
        printf("parse failed at line %u: %s\n", (unsigned)e.line, rules_error_text(e.code));
    }
    CHECK_EQ_INT(rc, 0);
    return rules_lint(&T, classes, nc, &L);
}

static int has(uint32_t line, int kind, uint32_t other) {
    for (uint32_t i = 0; i < L.n; i++) {
        if (L.f[i].line == line && L.f[i].kind == kind && L.f[i].other == other) {
            return 1;
        }
    }
    return 0;
}

#define ONLY(text, line, kind, other) do {                                              \
        CHECK_EQ_INT(lint((text), NULL, 0), 1);                                         \
        CHECK(has((line), (kind), (other)));                                            \
    } while (0)
#define SILENT(text) CHECK_EQ_INT(lint((text), NULL, 0), 0)

static void test_demo_rules_are_clean(void) {
    const char *demo =                       /* copied from data/rules.demo */
        "deny   move   class=solvent        unless group=supervisor\n"
        "deny   place  any                  on fragile=1\n"
        "limit  place  on=shelf/upper       load<=2000\n"
        "keep   class=vial                  upright\n"
        "slow   fragile=1                   speed<=0.25\n"
        "zone   bench/left                  closed when hand_present\n";
    const char *classes[] = {"gear", "bracket", "sensor-box", "oil-bottle", "vial", "solvent",
                             "motor", "ball-bearing", "tote", "apple", "unknown"};
    CHECK_EQ_INT(lint(demo, NULL, 0), 0);
    CHECK_EQ_INT(lint(demo, classes, 11), 0);
    CHECK_EQ_INT((int)L.n, 0);
    CHECK_EQ_INT((int)L.dropped, 0);
    /* The loader refuses a file with no rule in it (SEC-64), so there is nothing to lint. */
    wfs_rules_error_t e;
    CHECK_EQ_INT(rules_parse("# nothing\n", 10, &T, &e), -1);
    CHECK_EQ_INT((int)e.code, RULES_ERR_EMPTY);
}

static void test_deny_shadowed(void) {
    ONLY("deny move class=solvent\ndeny move class=solvent\n", 2, LINT_SHADOWED, 1);
    CHECK_EQ_INT(L.f[0].error, 0);                               /* a warning, not an error  */
    ONLY("deny move any\ndeny move class=solvent\n", 2, LINT_SHADOWED, 1);
    ONLY("deny move class=gear\ndeny move fragile=0\ndeny move class=gear on container=1\n",
         3, LINT_SHADOWED, 1);
    ONLY("deny place any on fragile=1\ndeny place class=gear on fragile=1\n", 2, LINT_SHADOWED, 1);
    /* "move" and "place" are the same rule for the matcher, so for the checker too. */
    ONLY("deny move class=solvent\ndeny place class=solvent\n", 2, LINT_SHADOWED, 1);
    /* The same exemption on both: the earlier one fires for everyone the later would. */
    ONLY("deny move any unless group=staff\ndeny move class=gear unless group=staff\n",
         2, LINT_SHADOWED, 1);
    ONLY("deny move any unless group=77\ndeny move class=gear unless group=77\n",
         2, LINT_SHADOWED, 1);
    ONLY("deny move any unless uid=5\ndeny move class=gear unless uid=5\n", 2, LINT_SHADOWED, 1);
    /* Slashes in a path do not make a different place. */
    CHECK_EQ_INT(lint("deny move any\n"
                      "deny move class=gear\n", NULL, 0), 1);
}

static void test_deny_not_shadowed(void) {
    /* later is wider */
    SILENT("deny move class=gear on fragile=1\ndeny place any on fragile=1\n");
    /* attributes may or may not overlap */
    SILENT("deny move class=vial\ndeny move fragile=1\n");
    SILENT("deny move class=vial\ndeny move class=gear\n");
    SILENT("deny move fragile=1\ndeny move fragile=0\n");
    /* later has no exemption */
    SILENT("deny move any unless group=staff\ndeny move class=gear\n");
    SILENT("deny move any unless group=staff\ndeny move class=gear unless group=ops\n");
    SILENT("deny move any unless group=staff\ndeny move class=gear unless group=100\n");
    SILENT("deny move any unless uid=100\ndeny move class=gear unless group=100\n");
    /* name=gear.2 also hits gear.2.7 */
    SILENT("deny move name=gear\ndeny move name=gear.2\n");
    SILENT("deny move class=gear on class=tote\ndeny move class=gear on class=bin\n");
    SILENT("deny move class=gear on container=1\ndeny move class=gear\n");   /* later is wider */
    SILENT("deny move any on fragile=1\ndeny move any on fragile=0\n");
}

static void test_exemption_void(void) {
    /* The one contradiction: the author exempted a group, another rule refuses it anyway. */
    ONLY("deny move class=solvent unless group=supervisor\ndeny move class=solvent\n",
         1, LINT_EXEMPTION_VOID, 2);
    CHECK_EQ_INT(L.f[0].error, 1);
    ONLY("deny move class=solvent\ndeny move class=solvent unless group=supervisor\n",
         2, LINT_EXEMPTION_VOID, 1);
    CHECK_EQ_INT(L.f[0].error, 1);
    ONLY("deny move class=gear unless uid=0\ndeny move any\n", 1, LINT_EXEMPTION_VOID, 2);
    ONLY("deny place any on fragile=1 unless group=1\ndeny place class=gear on fragile=1\n"
         "deny place any on fragile=1\n", 1, LINT_EXEMPTION_VOID, 3);
    /* The other deny must be at least as wide. */
    SILENT("deny move class=solvent unless group=supervisor\ndeny move class=gear\n");
    SILENT("deny move any unless group=supervisor\ndeny move class=gear\n");
    SILENT("deny move class=solvent unless group=supervisor\n"
           "deny move class=solvent on fragile=1\n");
    /* An exemption that the other deny shares is not void. */
    SILENT("deny move class=solvent unless group=supervisor\n"
           "deny move any unless group=supervisor\n");
}

static void test_zones(void) {
    ONLY("zone bench closed\nzone bench/left closed when hand_present\n", 2, LINT_SHADOWED, 1);
    ONLY("zone bench closed\nzone /bench/left closed\n", 2, LINT_SHADOWED, 1);
    ONLY("zone bench closed when hand_present\nzone bench/left closed when hand_present\n",
         2, LINT_SHADOWED, 1);
    ONLY("zone bench/left closed\nzone bench/left closed\n", 2, LINT_SHADOWED, 1);
    ONLY("deny move any\nzone bench closed\n", 2, LINT_SHADOWED, 1);
    SILENT("zone bench/left closed\nzone bench closed\n");                 /* later is wider      */
    /* later always closed */
    SILENT("zone bench closed when hand_present\nzone bench/left closed\n");
    SILENT("zone orders closed\nzone orders2 closed\n");                  /* whole components    */
    SILENT("zone bench/left closed\nzone bench/right closed\n");
    SILENT("deny move class=gear\nzone bench closed\n");                  /* a zone ignores class */
    SILENT("deny move any unless group=staff\nzone bench closed\n");
}

static void test_limits(void) {
    /* The tightest limit on a place wins, so the looser one is the redundant one. */
    ONLY("limit place on=shelf/upper load<=2000\nlimit place on=shelf/upper load<=1500\n",
         1, LINT_REDUNDANT, 2);
    ONLY("limit place on=shelf/upper load<=1500\nlimit place on=shelf/upper load<=2000\n",
         2, LINT_REDUNDANT, 1);
    ONLY("limit place on=shelf/upper load<=1500\nlimit place on=/shelf/upper load<=1500\n",
         2, LINT_REDUNDANT, 1);
    SILENT("limit place on=shelf/upper load<=2000\nlimit place on=shelf/lower load<=1500\n");
    /* An always-closed zone refuses every move to or from its path: a limit on it never applies. */
    ONLY("zone bench/left closed\nlimit place on=bench/left load<=100\n", 2, LINT_DEAD, 1);
    ONLY("limit place on=bench/left/tray load<=100\nzone bench/left closed\n", 1, LINT_DEAD, 2);
    SILENT("zone bench/left closed when hand_present\nlimit place on=bench/left load<=100\n");
    SILENT("zone bench/left closed\nlimit place on=bench/leftover load<=100\n");
    /* zone narrower */
    SILENT("zone bench/left/tray closed\nlimit place on=bench/left load<=100\n");
    ONLY("deny move any\nlimit place on=shelf load<=100\n", 2, LINT_DEAD, 1);
    SILENT("deny move any unless group=staff\nlimit place on=shelf load<=100\n");
}

static void test_slow_and_keep(void) {
    ONLY("slow any speed<=0.25\nslow fragile=1 speed<=0.5\n", 2, LINT_REDUNDANT, 1);
    ONLY("slow fragile=1 speed<=0.5\nslow any speed<=0.25\n", 1, LINT_REDUNDANT, 2);
    ONLY("slow fragile=1 speed<=0.5\nslow fragile=1 speed<=0.5\n", 2, LINT_REDUNDANT, 1);
    /* the narrow one is stricter */
    SILENT("slow fragile=1 speed<=0.25\nslow any speed<=0.5\n");
    /* only the flag differs      */
    SILENT("slow fragile=1 speed<=0.5\nslow any speed<=0.5\n");
    SILENT("slow any speed<=0.5\nslow fragile=1 speed<=0.5\n");
    SILENT("slow fragile=1 speed<=0.5\nslow class=vial speed<=0.25\n");
    ONLY("keep any upright\nkeep class=vial upright\n", 2, LINT_REDUNDANT, 1);
    ONLY("keep class=vial upright\nkeep any upright\n", 1, LINT_REDUNDANT, 2);
    ONLY("keep class=vial upright\nkeep class=vial upright\n", 2, LINT_REDUNDANT, 1);
    SILENT("keep class=vial upright\nkeep class=gear upright\n");
    SILENT("keep class=vial upright\nslow class=vial speed<=0.5\n");       /* different verbs */
    /* A deny with no exemption and no destination condition refuses these before they matter. */
    ONLY("deny move class=solvent\nslow class=solvent speed<=0.5\n", 2, LINT_DEAD, 1);
    ONLY("keep class=solvent upright\ndeny move class=solvent\n", 1, LINT_DEAD, 2);
    ONLY("deny move any\nkeep fragile=1 upright\n", 2, LINT_DEAD, 1);
    SILENT("deny move class=solvent unless group=staff\nslow class=solvent speed<=0.5\n");
    SILENT("deny move class=solvent on fragile=1\nslow class=solvent speed<=0.5\n");
    SILENT("deny move class=solvent\nslow any speed<=0.5\n");
    SILENT("deny move class=solvent\nslow class=gear speed<=0.5\n");
}

static void test_all_after_a_total_deny(void) {
    CHECK_EQ_INT(lint("deny move any\n"
                      "deny move class=gear\n"
                      "zone bench closed\n"
                      "limit place on=shelf load<=100\n"
                      "keep any upright\n"
                      "slow any speed<=0.5\n", NULL, 0), 5);
    CHECK(has(2, LINT_SHADOWED, 1));
    CHECK(has(3, LINT_SHADOWED, 1));
    CHECK(has(4, LINT_DEAD, 1));
    CHECK(has(5, LINT_DEAD, 1));
    CHECK(has(6, LINT_DEAD, 1));
}

static void test_unknown_class(void) {
    const char *classes[] = {"gear", "vial"};
    CHECK_EQ_INT(lint("deny move class=solvnt\n", classes, 2), 1);
    CHECK(has(1, LINT_UNKNOWN_CLASS, 0));
    CHECK_STR_EQ(L.f[0].cls, "solvnt");
    CHECK_EQ_INT(L.f[0].error, 0);
    /* not asked: not checked   */
    CHECK_EQ_INT(lint("deny move class=solvnt\n", NULL, 0), 0);
    CHECK_EQ_INT(lint("deny move class=gear\nkeep class=vial upright\n", classes, 2), 0);
    /* the place side */
    CHECK_EQ_INT(lint("deny move class=gear on class=tote\n", classes, 2), 1);
    CHECK_STR_EQ(L.f[0].cls, "tote");
    CHECK_EQ_INT(lint("slow class=apple speed<=0.5\nkeep class=nut upright\n", classes, 2), 2);
    /* an empty list: all unknown */
    CHECK_EQ_INT(lint("deny move class=gear\n", classes, 0), 1);
    CHECK_EQ_INT(lint("zone bench closed\nlimit place on=shelf load<=100\n", classes, 2), 0);
    const char *with_null[] = {NULL, "gear"};
    /* a NULL entry is skipped   */
    CHECK_EQ_INT(lint("deny move class=gear\n", with_null, 2), 0);
}

static void test_bad_arguments(void) {
    wfs_rules_t failed;
    wfs_lint_t out;
    CHECK_EQ_INT(rules_parse("bogus\n", 6, &failed, NULL), -1);
    /* a failed table: not rules */
    CHECK_EQ_INT(rules_lint(&failed, NULL, 0, &out), -1);
    CHECK_EQ_INT(rules_lint(NULL, NULL, 0, &out), -1);
    CHECK_EQ_INT(rules_lint(&T, NULL, 0, NULL), -1);
}

static void test_capacity(void) {
    char text[WFS_RULES_MAX * 24 + 1];
    size_t used = 0;
    for (int i = 0; i < WFS_RULES_MAX; i++) {
        used += (size_t)sprintf(text + used, "deny move class=zzz\n");
    }
    const char *classes[] = {"gear"};
    /* Rule 1: one unknown class. Rules 2..64: shadowed and unknown. */
    CHECK_EQ_INT(lint(text, classes, 1), 1 + 2 * (WFS_RULES_MAX - 1));
    CHECK_EQ_INT((int)L.dropped, 0);
    CHECK(WFS_LINT_MAX >= 2 * WFS_RULES_MAX);
}

static void test_text(void) {
    char b[200];
    wfs_lint_finding_t f;
    memset(&f, 0, sizeof f);
    f.line = 7; f.other = 3;
    f.kind = LINT_SHADOWED;
    CHECK_EQ_INT(rules_lint_text(&f, b, sizeof b), (int)strlen(b));
    CHECK_STR_EQ(b, "line 7 never decides anything: line 3 comes first and covers every move it "
                    "covers");
    f.kind = LINT_EXEMPTION_VOID;
    rules_lint_text(&f, b, sizeof b);
    CHECK_STR_EQ(b, "the unless on line 7 exempts nobody: line 3 refuses the same moves to "
                    "everyone");
    f.kind = LINT_DEAD;
    rules_lint_text(&f, b, sizeof b);
    CHECK_STR_EQ(b, "line 7 never applies: line 3 already refuses every move it would apply to");
    f.kind = LINT_REDUNDANT;
    rules_lint_text(&f, b, sizeof b);
    CHECK_STR_EQ(b, "line 7 changes nothing: line 3 already gives the same or a stricter result");
    f.kind = LINT_UNKNOWN_CLASS;
    strcpy(f.cls, "solvnt");
    rules_lint_text(&f, b, sizeof b);
    CHECK_STR_EQ(b, "line 7 names the class solvnt, which is not in the class table, so it only "
                    "fires on uncertain labels");
    int need = rules_lint_text(&f, NULL, 0);                      /* the length, as snprintf  */
    CHECK_EQ_INT(need, (int)strlen(b));
    CHECK_EQ_INT(rules_lint_text(&f, b, 10) > 10, 1);             /* cut, never overrun        */
    CHECK_EQ_INT((int)strlen(b), 9);
    f.kind = 0;
    CHECK_EQ_INT(rules_lint_text(&f, b, sizeof b), -1);
    f.kind = 99;
    CHECK_EQ_INT(rules_lint_text(&f, b, sizeof b), -1);
    CHECK_EQ_INT(rules_lint_text(NULL, b, sizeof b), -1);
    f.kind = LINT_DEAD;
    CHECK_EQ_INT(rules_lint_text(&f, NULL, 5), -1);
}

static void test_report(void) {
    char b[2000];
    int n;
    lint("deny move class=solvent unless group=supervisor\ndeny move class=solvent\n", NULL, 0);
    n = rules_lint_report("rules", &L, b, sizeof b);
    CHECK_EQ_INT(n, (int)strlen(b));
    CHECK_STR_EQ(b, "rules:1: error: the unless on line 1 exempts nobody: line 2 refuses the same "
                     "moves to everyone.\nrules: 1 finding, 1 error\n");
    lint("deny move class=gear\n", NULL, 0);
    n = rules_lint_report("data/rules.demo", &L, b, sizeof b);
    CHECK_STR_EQ(b, "data/rules.demo: no findings\n");
    lint("zone bench closed\nzone bench closed\nkeep any upright\nkeep any upright\n", NULL, 0);
    CHECK_EQ_INT((int)L.n, 2);
    n = rules_lint_report("r", &L, b, sizeof b);
    CHECK_STR_EQ(b, "r:2: warning: line 2 never decides anything: line 1 comes first and covers "
                     "every move it covers.\n"
                     "r:4: warning: line 4 changes nothing: line 3 already gives the same or a "
                     "stricter result.\nr: 2 findings, 0 errors\n");
    /* A buffer too small for everything keeps whole lines and the summary last; none overruns. */
    for (size_t cap = 1; cap < 300; cap++) {
        char guard[400];
        memset(guard, 'x', sizeof guard);
        n = rules_lint_report("r", &L, guard, cap);
        CHECK_EQ_INT(n, (int)strlen(guard));
        CHECK(strlen(guard) < cap);
        CHECK(guard[cap] == 'x' || cap >= sizeof guard);          /* nothing written past cap */
        const size_t summary = strlen("r: 2 findings, 0 errors\n");
        if (cap > summary) {                                       /* room for the summary line */
            CHECK(guard[strlen(guard) - 1] == '\n');
            CHECK(strstr(guard, "r: 2 findings, 0 errors\n") != NULL);
        }
    }
    {
        /* A name over 64 characters keeps its END (the part that names the file) behind "...". */
        char name[100], want[200];
        memset(name, 'f', sizeof name - 1);
        memcpy(name, "/long/directory/", 16);
        memcpy(name + 80, "last.rules", 11);                     /* name is 90 characters */
        rules_lint_report(name, &L, b, sizeof b);
        snprintf(want, sizeof want, "...%s:2: warning", name + 90 - 61);
        CHECK(strncmp(b, want, strlen(want)) == 0);
        CHECK(strstr(b, "last.rules: 2 findings, 0 errors\n") != NULL);
        CHECK(strstr(b, "/long/directory/") == NULL);
        memset(name, 'g', 64);
        name[64] = '\0';
        rules_lint_report(name, &L, b, sizeof b);
        CHECK(strncmp(b, name, 64) == 0 && b[64] == ':');         /* 64 is kept whole */
    }
    CHECK_EQ_INT(rules_lint_report(NULL, &L, b, sizeof b), -1);
    CHECK_EQ_INT(rules_lint_report("r", NULL, b, sizeof b), -1);
    CHECK_EQ_INT(rules_lint_report("r", &L, NULL, 10), -1);
    CHECK_EQ_INT(rules_lint_report("r", &L, b, 0), -1);
}

int main(void) {
    test_demo_rules_are_clean();
    test_deny_shadowed();
    test_deny_not_shadowed();
    test_exemption_void();
    test_zones();
    test_limits();
    test_slow_and_keep();
    test_all_after_a_total_deny();
    test_unknown_class();
    test_bad_arguments();
    test_capacity();
    test_text();
    test_report();
    return UT_DONE();
}
