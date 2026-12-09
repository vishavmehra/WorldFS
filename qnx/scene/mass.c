/* qnx/scene/mass.c -- see mass.h. */
#include "mass.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FIELD_BUF    48     /* longest numeric field we parse */

typedef struct { const char *p; size_t n; } field_t;

typedef struct {
    int cls, density, fill, fragile, container, graspable, stack_on;
} columns_t;

static char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static field_t trim(field_t f) {
    while (f.n > 0 && (f.p[0] == ' ' || f.p[0] == '\t')) {
        f.p++; f.n--;
    }
    while (f.n > 0 && (f.p[f.n - 1] == ' ' || f.p[f.n - 1] == '\t' || f.p[f.n - 1] == '\r')) {
        f.n--;
    }
    return f;
}

static int field_is(field_t f, const char *word) {
    f = trim(f);
    size_t n = strlen(word);
    if (f.n != n) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (f.p[i] != word[i]) {   /* exact: hosted.py matches the header the same way */
            return 0;
        }
    }
    return 1;
}

/* Splits one line on commas. Stores the first WFS_MASS_HEADER_MAX_FIELDS fields in out and
 * returns how many fields the line has in all, so a caller can tell a line that was cut from one
 * that was not. Columns past the limit (notes) are not read. */
static int split_line(const char *line, size_t n, field_t out[WFS_MASS_HEADER_MAX_FIELDS]) {
    int k = 0;
    size_t start = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || line[i] == ',') {
            if (k < WFS_MASS_HEADER_MAX_FIELDS) {
                out[k].p = line + start;
                out[k].n = i - start;
            }
            k++;
            start = i + 1;
        }
    }
    return k;
}

static int is_digit(char c) {
    return c >= '0' && c <= '9';
}

/* A plain decimal and nothing else: digits, then optionally a point and more digits. strtod also
 * takes hex floats, inf, nan, an exponent and a sign, and Python's float() takes 7_800: two
 * readers of one file must not take different numbers (SEC-68, tests/vectors/class_table). */
static int plain_decimal(field_t f) {
    size_t i = 0;
    while (i < f.n && is_digit(f.p[i])) {
        i++;
    }
    if (i == 0) {
        return 0;
    }
    if (i < f.n && f.p[i] == '.') {
        size_t frac = ++i;
        while (i < f.n && is_digit(f.p[i])) {
            i++;
        }
        if (i == frac) {
            return 0;
        }
    }
    return i == f.n;
}

static int parse_double(field_t f, double *v) {
    char buf[FIELD_BUF];
    f = trim(f);
    if (!plain_decimal(f) || f.n >= sizeof buf) {
        return -1;
    }
    memcpy(buf, f.p, f.n);
    buf[f.n] = '\0';
    double d = strtod(buf, NULL);
    if (!isfinite(d)) {
        return -1;
    }
    *v = d;
    return 0;
}

/* A flag is the text 0 or 1. "01", "1.0", "2" and "true" are errors, not rounded or read as 0. */
static int parse_flag(field_t f, uint8_t *v) {
    f = trim(f);
    if (f.n != 1 || (f.p[0] != '0' && f.p[0] != '1')) {
        return -1;
    }
    *v = (uint8_t)(f.p[0] - '0');
    return 0;
}

/* Header: finds each column by name. Returns -1 if a required one is missing, or if any column
 * is named twice: with two "fragile" columns the last used to win without a word, and another
 * reader may take the first. fragile is required: a typo ("fragil") or a missing column used to
 * leave every class fragile = 0, and a fragile object would then be gripped at full force. */
static int read_header(field_t *f, int nf, columns_t *c) {
    c->cls = c->density = c->fill = c->fragile = c->container = c->graspable = c->stack_on = -1;
    struct { const char *name; int *col; } known[] = {
        { "class", &c->cls }, { "density_kg_m3", &c->density }, { "fill_factor", &c->fill },
        { "fragile", &c->fragile }, { "container", &c->container },
        { "graspable", &c->graspable }, { "stack_on", &c->stack_on },
    };
    for (int i = 0; i < nf; i++) {
        for (size_t k = 0; k < sizeof known / sizeof known[0]; k++) {
            if (!field_is(f[i], known[k].name)) {
                continue;
            }
            if (*known[k].col >= 0) {
                return -1;
            }
            *known[k].col = i;
        }
    }
    return (c->cls < 0 || c->density < 0 || c->fill < 0 || c->fragile < 0) ? -1 : 0;
}

static int same_class(const char *a, const char *b) {
    for (; *a != '\0' && *b != '\0'; a++, b++) {
        if (ascii_lower(*a) != ascii_lower(*b)) {
            return 0;
        }
    }
    return *a == *b;
}

static const wfs_class_row_t *find_row(const wfs_class_table_t *t, const char *name) {
    for (uint32_t i = 0; t != NULL && i < t->n_rows; i++) {
        if (same_class(t->rows[i].name, name)) {
            return &t->rows[i];
        }
    }
    return NULL;
}

/* A class is what sanitize_label makes of a model's label: [a-z0-9]+(-[a-z0-9]+)*, at most
 * WFS_LABEL_MAX characters. A row named anything else could never be found by a lookup, and a
 * NUL inside a name would end it early ("unknown\0zz" would read as "unknown"). */
static int class_name_ok(field_t name) {
    if (name.n == 0 || name.n > WFS_LABEL_MAX) {
        return 0;
    }
    for (size_t i = 0; i < name.n; i++) {
        char c = name.p[i];
        int alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!alnum && !(c == '-' && i > 0 && i + 1 < name.n && name.p[i + 1] != '-')) {
            return 0;
        }
    }
    return 1;
}

/* One data line into a row. Returns 0 if the line is usable. */
static int read_row(const columns_t *c, field_t *f, int nf, wfs_class_row_t *r) {
    int need = c->cls > c->density ? c->cls : c->density;
    need = need > c->fill ? need : c->fill;
    need = need > c->fragile ? need : c->fragile;   /* a row without its fragile cell is bad */
    if (nf <= need) {
        return -1;
    }
    field_t name = trim(f[c->cls]);
    if (!class_name_ok(name)) {
        return -1;
    }
    memset(r, 0, sizeof *r);
    memcpy(r->name, name.p, name.n);
    if (parse_double(f[c->density], &r->density_kg_m3) != 0 ||
        !(r->density_kg_m3 >= WFS_MASS_DENSITY_MIN_KG_M3 &&
          r->density_kg_m3 <= WFS_MASS_DENSITY_MAX_KG_M3) ||
        parse_double(f[c->fill], &r->fill_factor) != 0 ||
        !(r->fill_factor >= WFS_MASS_FILL_MIN && r->fill_factor <= WFS_MASS_FILL_MAX)) {
        return -1;
    }
    r->graspable = 1;   /* default when the column is absent */
    struct { int col; uint8_t *dst; } flags[4] = {
        { c->fragile, &r->fragile }, { c->container, &r->container },
        { c->graspable, &r->graspable }, { c->stack_on, &r->stack_on },
    };
    for (int i = 0; i < 4; i++) {
        int col = flags[i].col;
        if (col >= 0 && col < nf && parse_flag(f[col], flags[i].dst) != 0) {
            return -1;
        }
    }
    return 0;
}

/* 0 if the line became a row; -1 if it is malformed, a duplicate or the table is full. */
static int add_row(wfs_class_table_t *t, const columns_t *c, field_t *f, int nf) {
    wfs_class_row_t r;
    if (read_row(c, f, nf, &r) != 0 || find_row(t, r.name) != NULL ||
        t->n_rows >= WFS_CLASS_TABLE_MAX) {
        return -1;
    }
    t->rows[t->n_rows++] = r;
    return 0;
}

/* The verdict once every line is read. A table with a bad line, with no row, or with no
 * "unknown" row is refused whole and left empty: loading the good rows and skipping the bad one
 * would give that class the unknown row's density without a word. */
static int finish_table(wfs_class_table_t *t, int have_header) {
    if (!have_header || t->n_bad > 0 || t->n_rows == 0 || find_row(t, "unknown") == NULL) {
        memset(t->rows, 0, sizeof t->rows);
        t->n_rows = 0;
        return -1;
    }
    return (int)t->n_rows;
}

int mass_parse_table(wfs_class_table_t *t, const char *text, size_t len) {
    columns_t cols;
    int have_header = 0;
    uint32_t line_no = 0;   /* 1-based, blank and comment lines counted: what an editor shows */
    memset(t, 0, sizeof *t);
    if (len >= 3 && memcmp(text, "\xEF\xBB\xBF", 3) == 0) {   /* editors on Windows add a BOM */
        text += 3;
        len -= 3;
    }
    for (size_t pos = 0; pos < len;) {
        size_t end = pos;
        while (end < len && text[end] != '\n') {
            end++;
        }
        field_t line = trim((field_t){ text + pos, end - pos });
        pos = end + 1;
        line_no++;
        if (line.n == 0 || line.p[0] == '#') {
            continue;
        }
        field_t f[WFS_MASS_HEADER_MAX_FIELDS];
        int nf_all = split_line(line.p, line.n, f);
        int nf = nf_all < WFS_MASS_HEADER_MAX_FIELDS ? nf_all : WFS_MASS_HEADER_MAX_FIELDS;
        if (!have_header) {
            /* A header wider than WFS_MASS_HEADER_MAX_FIELDS has columns this reader never
             * sees: a fragile column at 17 looked absent. Refuse it, not half-read it. */
            if (nf_all > WFS_MASS_HEADER_MAX_FIELDS || read_header(f, nf, &cols) != 0) {
                t->first_bad_line = line_no;
                return finish_table(t, 0);
            }
            have_header = 1;
        } else if (add_row(t, &cols, f, nf) != 0) {
            t->n_bad++;
            t->first_bad_line = t->first_bad_line != 0 ? t->first_bad_line : line_no;
        }
    }
    return finish_table(t, have_header);
}

int mass_lookup_class(const wfs_class_table_t *t, const char *cls, wfs_class_row_t *out) {
    const wfs_class_row_t *r = (cls != NULL && cls[0] != '\0') ? find_row(t, cls) : NULL;
    if (r != NULL) {
        *out = *r;
        return 1;
    }
    r = find_row(t, "unknown");
    if (r != NULL) {
        *out = *r;
        return 0;
    }
    memset(out, 0, sizeof *out);
    memcpy(out->name, "unknown", sizeof "unknown");
    out->density_kg_m3 = WFS_MASS_UNKNOWN_DENSITY;
    out->fill_factor = WFS_MASS_UNKNOWN_FILL;
    out->fragile = WFS_MASS_UNKNOWN_FRAGILE;
    out->graspable = 1;
    return 0;
}

double mass_volume_m3(uint32_t shape, const double size[3]) {
    const double pi = 3.14159265358979323846;
    for (int k = 0; k < 3; k++) {
        if (!isfinite(size[k]) || size[k] < 0.0) {
            return 0.0;
        }
    }
    double v;
    switch (shape) {
    case SHAPE_BOX:      v = size[0] * size[1] * size[2]; break;
    case SHAPE_CYLINDER: v = pi * size[0] * size[0] * size[2]; break;
    case SHAPE_SPHERE:   v = 4.0 / 3.0 * pi * size[0] * size[0] * size[0]; break;
    default:             return 0.0;
    }
    return isfinite(v) ? v : 0.0;   /* finite sizes can still overflow the product */
}

double mass_prior_kg(const wfs_class_row_t *row, uint32_t shape, const double size[3]) {
    double m = mass_volume_m3(shape, size) * row->density_kg_m3 * row->fill_factor;
    return isfinite(m) ? m : 0.0;
}
