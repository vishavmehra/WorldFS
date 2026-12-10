// SOURCES: qnx/referee/rules_lint.c qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/rules_form.c
/* tests/unit/test_tools_rules_lint.c -- the program behind `wfs lint rules` (P1-22).
 *
 * The tool's logic is lint_run(), which fills caller buffers; this test includes the tool's source
 * (without its main) and calls it the way main does. It reads the real data/rules.demo and
 * data/class_properties.csv, and writes small files under build/host/ for the cases it needs. */
#include <stdio.h>
#include <string.h>

#define WFS_LINT_NO_MAIN
#include "../../qnx/tools/wfs_rules_lint.c"
#include "ut.h"

static char OUT[WFS_LINT_OUT_MAX];
static char ERR[256];

static int run(int argc, const char *const *argv) {
    return lint_run(argc, (char **)(void *)argv, OUT, sizeof OUT, ERR, sizeof ERR);
}

static const char *tmp(const char *name, const char *text, size_t len) {
    static char path[4][64];
    static int k;
    char *p = path[k++ % 4];
    snprintf(p, 64, "build/host/lint_%s", name);
    FILE *f = fopen(p, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK_EQ_INT((int)fwrite(text, 1, len, f), (int)len);
        fclose(f);
    }
    return p;
}

static void test_usage(void) {
    const char *none[] = {"wfs-rules-lint"};
    CHECK_EQ_INT(run(1, none), 3);
    CHECK(strstr(ERR, "usage: wfs lint rules") == ERR);
    CHECK_STR_EQ(OUT, "");
    const char *help[] = {"x", "-h"};
    CHECK_EQ_INT(run(2, help), 0);
    CHECK(strstr(OUT, "usage: wfs lint rules") == OUT);
    const char *bad_opt[] = {"x", "-z", "f"};
    CHECK_EQ_INT(run(3, bad_opt), 3);
    const char *two_files[] = {"x", "a", "b"};
    CHECK_EQ_INT(run(3, two_files), 3);
    const char *c_no_arg[] = {"x", "-c"};
    CHECK_EQ_INT(run(2, c_no_arg), 3);
}

static void test_unreadable(void) {
    const char *nofile[] = {"x", "build/host/no_such_rules_file"};
    CHECK_EQ_INT(run(2, nofile), 5);
    CHECK_STR_EQ(ERR, "wfs lint: cannot read build/host/no_such_rules_file\n");
    CHECK_STR_EQ(OUT, "");
    const char *nocsv[] = {"x", "-c", "build/host/no_such.csv", "data/rules.demo"};
    CHECK_EQ_INT(run(4, nocsv), 5);
    CHECK(strstr(ERR, "cannot read build/host/no_such.csv") != NULL);
}

static void test_the_demo_rules_are_clean(void) {
    const char *demo[] = {"x", "data/rules.demo"};
    CHECK_EQ_INT(run(2, demo), 0);
    CHECK_STR_EQ(OUT, "data/rules.demo: no findings\n");
    const char *with[] = {"x", "-c", "data/class_properties.csv", "data/rules.demo"};
    CHECK_EQ_INT(run(4, with), 0);
    CHECK_STR_EQ(OUT, "data/rules.demo: no findings\n");
}

static void test_findings_and_exit_status(void) {
    const char *t = "deny move class=solvent unless group=supervisor\n"
                    "deny move class=solvent\n"
                    "keep class=vial upright\n"
                    "keep class=vial upright\n";
    const char *path = tmp("found", t, strlen(t));
    const char *argv[] = {"x", path};
    CHECK_EQ_INT(run(2, argv), 1);
    CHECK(strstr(OUT, "build/host/lint_found:1: error: the unless on line 1 exempts nobody") ==
          OUT);
    CHECK(strstr(OUT, "build/host/lint_found:4: warning: line 4 changes nothing: line 3") != NULL);
    CHECK(strstr(OUT, "build/host/lint_found: 2 findings, 1 error\n") != NULL);
    CHECK_STR_EQ(ERR, "");
    /* A clean file of the same size: exit 0. */
    t = "deny move class=solvent unless group=supervisor\nkeep class=vial upright\n";
    path = tmp("clean", t, strlen(t));
    const char *argv2[] = {"x", path};
    CHECK_EQ_INT(run(2, argv2), 0);
}

static void test_a_file_that_would_not_load(void) {
    const char *t = "# site rules\n\ndeny move class=solvent\nlimit place on=shelf load<=lots\n";
    const char *path = tmp("bad", t, strlen(t));
    const char *argv[] = {"x", path};
    CHECK_EQ_INT(run(2, argv), 1);
    CHECK_STR_EQ(OUT, "build/host/lint_bad:4: error: not a number.\n");
    /* Same reason and line the referee would log: the parser is the same code. */
    wfs_rules_error_t e;
    wfs_rules_t r;
    CHECK_EQ_INT(rules_parse(t, strlen(t), &r, &e), -1);
    CHECK_EQ_INT((int)e.line, 4);
    CHECK_STR_EQ(rules_error_text(e.code), "not a number");
    /* A file over the byte limit has no line number. */
    static char big[WFS_RULES_MAX_BYTES + 2];
    memset(big, '#', sizeof big);
    big[sizeof big - 1] = '\n';
    path = tmp("big", big, WFS_RULES_MAX_BYTES + 1);
    const char *argv2[] = {"x", path};
    CHECK_EQ_INT(run(2, argv2), 1);
    CHECK_STR_EQ(OUT, "build/host/lint_big: error: rules text too big.\n");
    /* Exactly at the limit still loads, with one rule at its end. */
    const char *last = "deny move class=solvent\n";
    size_t ll = strlen(last);
    big[WFS_RULES_MAX_BYTES - ll - 1] = '\n';
    memcpy(big + WFS_RULES_MAX_BYTES - ll, last, ll);
    path = tmp("edge", big, WFS_RULES_MAX_BYTES);
    const char *argv3[] = {"x", path};
    CHECK_EQ_INT(run(2, argv3), 0);
    /* A file with no rule in it does not load (SEC-64); the checker says so as the referee would. */
    path = tmp("empty", "", 0);
    const char *argv4[] = {"x", path};
    CHECK_EQ_INT(run(2, argv4), 1);
    CHECK_STR_EQ(OUT, "build/host/lint_empty: error: the file holds no rules, so it may have been "
                      "cut short.\n");
}

static void test_class_table(void) {
    const char *csv = "class,density_kg_m3,notes\r\ngear,7800,steel; fill tuned\r\n\r\n"
                      "# a comment\r\n  vial,1000,glass\r\nsolvent,800,\r\n";
    const char *cpath = tmp("classes.csv", csv, strlen(csv));
    const char *t = "deny move class=solvnt\nkeep class=vial upright\nslow class=gear speed<=0.5\n";
    const char *rpath = tmp("typo", t, strlen(t));
    const char *argv[] = {"x", "-c", cpath, rpath};
    CHECK_EQ_INT(run(4, argv), 1);
    CHECK(strstr(OUT, "build/host/lint_typo:1: warning: line 1 names the class solvnt") == OUT);
    CHECK(strstr(OUT, "build/host/lint_typo: 1 finding, 0 errors\n") != NULL);
    /* The same file without -c: class names are not checked. */
    const char *argv2[] = {"x", rpath};
    CHECK_EQ_INT(run(2, argv2), 0);
    /* The class file's own limits. */
    static char many[WFS_LINT_CLASSES_MAX * 8 + 64];
    size_t used = (size_t)snprintf(many, sizeof many, "class\n");
    for (int i = 0; i < WFS_LINT_CLASSES_MAX; i++) {
        used += (size_t)snprintf(many + used, sizeof many - used, "c%d\n", i);
    }
    cpath = tmp("many.csv", many, used);
    const char *argv3[] = {"x", "-c", cpath, rpath};
    /* exactly the limit is fine; findings remain */
    CHECK_EQ_INT(run(4, argv3), 1);
    used += (size_t)snprintf(many + used, sizeof many - used, "one_too_many\n");
    cpath = tmp("toomany.csv", many, used);
    const char *argv4[] = {"x", "-c", cpath, rpath};
    CHECK_EQ_INT(run(4, argv4), 5);
    CHECK(strstr(ERR, "too many or too long class names in") != NULL);
}

int main(void) {
    test_usage();
    test_unreadable();
    test_the_demo_rules_are_clean();
    test_findings_and_exit_status();
    test_a_file_that_would_not_load();
    test_class_table();
    return UT_DONE();
}
