// SOURCES: qnx/scene/mass.c
/* tests/unit/test_mass_vectors.c -- qnx/scene/mass.c against the shared class-table vectors.
 *
 * The .csv files in tests/vectors/class_table are read by two programs: this reader and
 * host/coproc/hosted.py. Each file's first line says what both must do with it:
 *     # expect: accept      the table loads
 *     # expect: refuse      the whole table is refused
 * Every file in the directory is a case, so a vector added there is run here with no edit. The
 * tests run from the repository root. */
#include <dirent.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/scene/mass.h"
#include "ut.h"

#define VECTOR_DIR "tests/vectors/class_table"

static wfs_class_table_t g_t;
static char g_text[16384];

/* "accept", "refuse", or NULL if the first line is not an expectation. A byte order mark before
 * the '#' is allowed (bom-ok.csv has one), and so is a carriage return after the word. */
static const char *expectation(const char *text, size_t n) {
    static const char BOM[] = "\xEF\xBB\xBF";
    if (n >= 3 && memcmp(text, BOM, 3) == 0) {
        text += 3;
        n -= 3;
    }
    static const char KEY[] = "# expect: ";
    if (n < sizeof KEY - 1 || memcmp(text, KEY, sizeof KEY - 1) != 0) {
        return NULL;
    }
    const char *w = text + sizeof KEY - 1;
    size_t left = n - (sizeof KEY - 1);
    size_t len = 0;
    while (len < left && w[len] != '\n' && w[len] != '\r') {
        len++;
    }
    if (len == 6 && memcmp(w, "accept", 6) == 0) {
        return "accept";
    }
    if (len == 6 && memcmp(w, "refuse", 6) == 0) {
        return "refuse";
    }
    return NULL;
}

static void run_vector(const char *name, int *n_accept, int *n_refuse) {
    char path[256];
    snprintf(path, sizeof path, "%s/%s", VECTOR_DIR, name);
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (f == NULL) {
        return;
    }
    size_t n = fread(g_text, 1, sizeof g_text, f);
    fclose(f);
    CHECK(n > 0 && n < sizeof g_text);
    const char *want = expectation(g_text, n);
    if (want == NULL) {
        fprintf(stderr, "vector %s: first line is not '# expect: accept|refuse'\n", name);
    }
    CHECK(want != NULL);
    if (want == NULL) {
        return;
    }
    int rc = mass_parse_table(&g_t, g_text, n);
    int accept = strcmp(want, "accept") == 0;
    if (accept ? rc < 1 : rc != -1) {
        fprintf(stderr, "vector %s: expected %s, mass_parse_table returned %d\n", name, want, rc);
    }
    if (accept) {
        CHECK(rc >= 1);
        CHECK_EQ_INT(g_t.n_bad, 0);
        wfs_class_row_t r;
        CHECK_EQ_INT(mass_lookup_class(&g_t, "unknown", &r), 1);   /* the table has its own */
        (*n_accept)++;
    } else {
        CHECK_EQ_INT(rc, -1);
        CHECK_EQ_INT(g_t.n_rows, 0);                      /* nothing is served from a refused table */
        (*n_refuse)++;
    }
}

static int ends_with_csv(const char *s) {
    size_t n = strlen(s);
    return n > 4 && strcmp(s + n - 4, ".csv") == 0;
}

static void test_every_vector(void) {
    DIR *d = opendir(VECTOR_DIR);
    CHECK(d != NULL);
    if (d == NULL) {
        fprintf(stderr, "no %s: run from the repository root; needs lane L17's vectors\n",
                VECTOR_DIR);
        return;
    }
    int n_accept = 0, n_refuse = 0;
    for (struct dirent *e = readdir(d); e != NULL; e = readdir(d)) {
        if (ends_with_csv(e->d_name)) {
            run_vector(e->d_name, &n_accept, &n_refuse);
        }
    }
    closedir(d);
    /* An empty directory would pass every loop above: it must not. */
    if (n_accept == 0 || n_refuse == 0) {
        fprintf(stderr, "no vectors found in %s (accept %d, refuse %d)\n", VECTOR_DIR, n_accept,
                n_refuse);
    }
    CHECK(n_accept > 0);
    CHECK(n_refuse > 0);
}

int main(void) {
    test_every_vector();
    return UT_DONE();
}
