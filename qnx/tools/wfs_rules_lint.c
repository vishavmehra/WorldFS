/* qnx/tools/wfs_rules_lint.c -- the program behind `wfs lint rules` (P1-22).
 *
 * Reads a site rules file, parses it with the referee's own parser (so the file is judged by the
 * code that will load it), and prints what rules_lint() finds. Nothing is loaded and nothing is
 * changed: this runs before a reload, on any machine, and needs no /world.
 *
 *   wfs-rules-lint [-c classes.csv] <rules-file>
 *
 * -c names the class property table (data/class_properties.csv); with it, a class= that is not in
 * the first column is reported. Exit status follows wfs(1): 0 nothing to report, 1 findings or a
 * file that would not load, 3 wrong arguments, 5 a file could not be read.
 *
 * Build (a BUILD-REQUEST, the Makefile is not this lane's): this file, qnx/referee/rules.c,
 * rules_match.c, rules_form.c and rules_lint.c, with -Iqnx/common. The logic is in lint_run(), which fills
 * caller buffers; main() only prints them, so a host test can call lint_run() directly.
 */
#include <stdio.h>
#include <string.h>

#include "../referee/rules_lint.h"

#define LINT_EXIT_OK       0
#define LINT_EXIT_FOUND    1
#define LINT_EXIT_USAGE    3
#define LINT_EXIT_UNREADABLE 5

/* CONFIG-REQUEST: move to config.h. Classes read from the -c table, and its size in bytes. */
#define WFS_LINT_CLASSES_MAX 64
#define WFS_LINT_CSV_MAX     8192
/* The report buffer: WFS_LINT_MAX findings of at most 320 characters, plus the summary line. */
#define WFS_LINT_OUT_MAX     (WFS_LINT_MAX * 320 + 512)

static const char USAGE[] = "usage: wfs lint rules [-c classes.csv] [rules-file]\n";

static char g_class_text[WFS_LINT_CLASSES_MAX][WFS_RULE_VAL_LEN];
static const char *g_class[WFS_LINT_CLASSES_MAX];
static char g_csv[WFS_LINT_CSV_MAX + 1];
static char g_text[WFS_RULES_MAX_BYTES + 2];
static wfs_rules_t g_rules;
static wfs_lint_t g_lint;

/* Whole file into buf (cap bytes at most); the length, or -1 when it cannot be opened. */
static long slurp(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    size_t n;
    if (f == NULL) {
        return -1;
    }
    n = fread(buf, 1, cap, f);
    fclose(f);
    return (long)n;
}

/* The first column of every line after the header. Returns the count, or -1 when there are more
 * than WFS_LINT_CLASSES_MAX or a name will not fit. */
static int read_classes(const char *csv, size_t len) {
    int n = 0;
    size_t pos = 0, lineno = 0;
    while (pos < len) {
        size_t end = pos, k = 0;
        while (end < len && csv[end] != '\n') {
            end++;
        }
        lineno++;
        if (lineno > 1) {                              /* line 1 is the header */
            while (pos < end && (csv[pos] == ' ' || csv[pos] == '\t')) {
                pos++;
            }
            while (pos + k < end && csv[pos + k] != ',' && csv[pos + k] != '\r') {
                k++;
            }
            if (k > 0 && csv[pos] != '#') {
                if (n >= WFS_LINT_CLASSES_MAX || k >= WFS_RULE_VAL_LEN) {
                    return -1;
                }
                memcpy(g_class_text[n], csv + pos, k);
                g_class_text[n][k] = '\0';
                g_class[n] = g_class_text[n];
                n++;
            }
        }
        pos = end + 1;
    }
    return n;
}

static int fail(char *err, size_t errcap, int code, const char *what, const char *path) {
    snprintf(err, errcap, "wfs lint: %s%s%s\n", what, path != NULL ? " " : "",
             path != NULL ? path : "");
    return code;
}

/* Parse failure: the same line number and reason the referee would log at boot. */
static int report_load_failure(const char *file, const wfs_rules_error_t *e, char *out,
                               size_t outcap) {
    if (e->line > 0) {
        snprintf(out, outcap, "%s:%u: error: %s.\n", file, (unsigned)e->line,
                 rules_error_text(e->code));
    } else {
        snprintf(out, outcap, "%s: error: %s.\n", file, rules_error_text(e->code));
    }
    return LINT_EXIT_FOUND;
}

/* The whole tool. out and err are caller buffers (out holds up to WFS_LINT_OUT_MAX bytes). */
static int lint_run(int argc, char **argv, char *out, size_t outcap, char *err, size_t errcap) {
    const char *file = NULL, *csv_path = NULL;
    int nclass = -1;
    wfs_rules_error_t e;
    long n;
    out[0] = err[0] = '\0';
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            snprintf(out, outcap, "%s", USAGE);
            return LINT_EXIT_OK;
        } else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc && csv_path == NULL) {
            csv_path = argv[++i];
        } else if (argv[i][0] != '-' && file == NULL) {
            file = argv[i];
        } else {
            snprintf(err, errcap, "%s", USAGE);
            return LINT_EXIT_USAGE;
        }
    }
    if (file == NULL) {
        snprintf(err, errcap, "%s", USAGE);
        return LINT_EXIT_USAGE;
    }
    if (csv_path != NULL) {
        n = slurp(csv_path, g_csv, WFS_LINT_CSV_MAX);
        if (n < 0) {
            return fail(err, errcap, LINT_EXIT_UNREADABLE, "cannot read", csv_path);
        }
        nclass = read_classes(g_csv, (size_t)n);
        if (nclass < 0) {
            return fail(err, errcap, LINT_EXIT_UNREADABLE, "too many or too long class names in",
                        csv_path);
        }
    }
    n = slurp(file, g_text, WFS_RULES_MAX_BYTES + 1);
    if (n < 0) {
        return fail(err, errcap, LINT_EXIT_UNREADABLE, "cannot read", file);
    }
    if (rules_parse(g_text, (size_t)n, &g_rules, &e) != 0) {
        return report_load_failure(file, &e, out, outcap);
    }
    if (rules_lint(&g_rules, csv_path != NULL ? g_class : NULL, (size_t)nclass, &g_lint) < 0 ||
        rules_lint_report(file, &g_lint, out, outcap) < 0) {
        return fail(err, errcap, LINT_EXIT_UNREADABLE, "internal error on", file);
    }
    return g_lint.n > 0 ? LINT_EXIT_FOUND : LINT_EXIT_OK;
}

#ifndef WFS_LINT_NO_MAIN
int main(int argc, char **argv) {
    static char out[WFS_LINT_OUT_MAX];
    char err[256];
    int rc = lint_run(argc, argv, out, sizeof out, err, sizeof err);
    fputs(out, stdout);
    fputs(err, stderr);
    return rc;
}
#endif
