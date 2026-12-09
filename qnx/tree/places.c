/* qnx/tree/places.c -- the places file (pure; see places.h). */
#include "places.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../eyes/sanitize.h"

#define TOK_MAX 16            /* "place name parent kind" plus up to twelve key=value */
#define NUM_MAX 64            /* longest number text that is looked at */

typedef struct {
    const char *s;
    size_t      n;
} tok_t;

/* The keys a place must have (K_ALL), and open=, which only a container has. */
enum { K_X = 1, K_Y = 2, K_Z = 4, K_W = 8, K_D = 16, K_OPEN = 32,
       K_ALL = K_X | K_Y | K_Z | K_W | K_D };

static int is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

/* Splits one line into words; a '#' at the start of a word starts a comment. Returns the number
 * of words, or -1 for more than max. */
static int split_line(const char *line, size_t n, tok_t *tok, int max) {
    int k = 0;
    size_t i = 0;

    while (i < n) {
        while (i < n && is_ws(line[i])) {
            i++;
        }
        if (i >= n || line[i] == '#') {
            break;
        }
        if (k == max) {
            return -1;
        }
        tok[k].s = line + i;
        while (i < n && !is_ws(line[i])) {
            i++;
        }
        tok[k].n = (size_t)(line + i - tok[k].s);
        k++;
    }
    return k;
}

static int tok_is(const tok_t *t, const char *lit) {
    return strlen(lit) == t->n && memcmp(lit, t->s, t->n) == 0;
}

/* A decimal number, plain: no hex, no "nan", no "inf", nothing after it. */
static int parse_double(const tok_t *t, double *out) {
    char buf[NUM_MAX], *end = NULL;

    if (t->n == 0 || t->n >= sizeof buf) {
        return 0;
    }
    for (size_t i = 0; i < t->n; i++) {
        if (strchr("0123456789+-.eE", t->s[i]) == NULL) {
            return 0;
        }
    }
    memcpy(buf, t->s, t->n);
    buf[t->n] = '\0';
    *out = strtod(buf, &end);
    return end == buf + t->n && isfinite(*out);
}

static int parse_uint(const tok_t *t, int base, uint32_t *out) {
    char buf[NUM_MAX], *end = NULL;
    unsigned long long v;   /* 64 bits everywhere: unsigned long is 32 on some hosts */

    if (t->n == 0 || t->n >= sizeof buf || t->s[0] < '0' || t->s[0] > '9') {
        return 0;                                      /* no sign, no space */
    }
    memcpy(buf, t->s, t->n);
    buf[t->n] = '\0';
    v = strtoull(buf, &end, base);
    *out = (uint32_t)v;
    return end == buf + t->n && v <= UINT32_MAX;
}

/* open=<w>,<d>,<h> */
static int parse_opening(const tok_t *t, double o[3]) {
    size_t at = 0;

    for (int k = 0; k < 3; k++) {
        tok_t part = { t->s + at, 0 };
        while (at + part.n < t->n && t->s[at + part.n] != ',') {
            part.n++;
        }
        int comma_follows = at + part.n < t->n;      /* two commas in all: after k = 0 and 1 */
        if (comma_follows == (k == 2) || !parse_double(&part, &o[k]) || !(o[k] > 0.0)) {
            return 0;
        }
        at += part.n + 1;
    }
    return 1;
}

/* The id of the place at the end of a "-" or "a/b/c" path; *id is 0 for "-". Returns 0 if some
 * name on the way was not declared above. */
static int find_parent(const wfs_place_t *pl, int n, const tok_t *path, uint32_t *id) {
    size_t at = 0;

    *id = 0;
    if (tok_is(path, "-")) {
        return 1;
    }
    while (at < path->n) {
        size_t len = 0;
        int hit = 0;
        while (at + len < path->n && path->s[at + len] != '/') {
            len++;
        }
        for (int i = 0; len > 0 && len < WFS_NAME_LEN && i < n && !hit; i++) {
            if (pl[i].parent_id == *id && strlen(pl[i].name) == len
                && memcmp(pl[i].name, path->s + at, len) == 0) {
                *id = pl[i].id;
                hit = 1;
            }
        }
        if (!hit) {
            return 0;
        }
        at += len + 1;
    }
    return 1;
}

static const wfs_place_t *by_id(const wfs_place_t *pl, int n, uint32_t id) {
    for (int i = 0; i < n; i++) {
        if (pl[i].id == id) {
            return &pl[i];
        }
    }
    return NULL;
}

/* The number a key names: where it goes and which "seen" bit it sets (0 for an optional key).
 * NULL for a key that is not a number. */
static double *num_slot(wfs_place_t *p, const tok_t *key, unsigned *bit) {
    static const struct { const char *name; unsigned bit; } k[] = {
        { "x", K_X }, { "y", K_Y }, { "z", K_Z }, { "w", K_W }, { "d", K_D }, { "load", 0 } };
    double *slot[] = { &p->pose.p[0], &p->pose.p[1], &p->pose.p[2], &p->extent[0],
                       &p->extent[1], &p->load_limit_kg };

    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
        if (tok_is(key, k[i].name)) {
            *bit = k[i].bit;
            return slot[i];
        }
    }
    return NULL;
}

/* mode= uid= gid= id=. *hit says whether the key was one of them; the return is an error
 * sentence or NULL. */
static const char *apply_uint_key(wfs_place_t *p, const tok_t *key, const tok_t *val, int *hit) {
    uint32_t u;

    *hit = tok_is(key, "mode") || tok_is(key, "uid") || tok_is(key, "gid") || tok_is(key, "id");
    if (!*hit) {
        return NULL;
    }
    if (!parse_uint(val, tok_is(key, "mode") ? 8 : 10, &u)) {
        return "mode=, uid=, gid= and id= need a whole number";
    }
    if ((tok_is(key, "mode") && u > 07777u) || (tok_is(key, "id") && u == 0)) {
        return "mode= is at most 7777 and id= is at least 1";
    }
    if (tok_is(key, "mode")) {
        p->mode = u;
    } else if (tok_is(key, "uid")) {
        p->uid = u;
    } else if (tok_is(key, "gid")) {
        p->gid = u;
    } else {
        p->id = u;
    }
    return NULL;
}

/* One key=value. Returns an error sentence, or NULL; *seen collects the required keys. */
static const char *apply_key(wfs_place_t *p, unsigned *seen, const tok_t *kv) {
    const char *eq = memchr(kv->s, '=', kv->n);
    tok_t key, val;
    unsigned bit = 0;
    double *slot;
    const char *e;
    int hit;

    if (eq == NULL) {
        return "a word after the kind is not key=value";
    }
    key.s = kv->s;
    key.n = (size_t)(eq - kv->s);
    val.s = eq + 1;
    val.n = kv->n - key.n - 1;
    if (tok_is(&key, "open")) {
        *seen |= K_OPEN;
        return parse_opening(&val, p->opening) ? NULL : "open= needs three numbers above 0";
    }
    e = apply_uint_key(p, &key, &val, &hit);
    if (hit) {
        return e;
    }
    slot = num_slot(p, &key, &bit);
    if (slot == NULL) {
        return "unknown key";
    }
    *seen |= bit;
    return parse_double(&val, slot) ? NULL : "a number is not a plain decimal number";
}

/* The words 1..3 of a place line: name, parent, kind. */
static const char *apply_head(wfs_place_t *p, const wfs_place_t *done, int n, const tok_t *tok) {
    uint32_t parent;
    const wfs_place_t *up;
    char name[WFS_NAME_LEN];

    if (tok[1].n >= sizeof name) {
        return "the name is too long";
    }
    memcpy(name, tok[1].s, tok[1].n);
    name[tok[1].n] = '\0';
    if (!sanitize_name_ok(name, WFS_NAME_LEN - 1) || sanitize_is_reserved(name)) {
        return "the name is not a valid place name";
    }
    if (!find_parent(done, n, &tok[2], &parent)) {
        return "the parent is not declared on an earlier line";
    }
    for (int i = 0; i < n; i++) {
        if (done[i].parent_id == parent && strcmp(done[i].name, name) == 0) {
            return "the name is used twice in one parent";
        }
    }
    memcpy(p->name, name, tok[1].n + 1);
    p->parent_id = parent;
    up = by_id(done, n, parent);
    if (tok_is(&tok[3], "container")) {
        p->is_container = 1;
    } else if (tok_is(&tok[3], "zone")) {
        p->is_zone = 1;
    } else if (!tok_is(&tok[3], "surface")) {
        return "the kind is surface, container or zone";
    }
    if (p->is_zone && (up == NULL || up->is_container)) {
        return "a zone goes inside a surface or another zone";    /* FS-24, FS-25 */
    }
    return NULL;
}

/* One line. Returns an error sentence, or NULL; *n grows by one if the line held a place. */
static const char *parse_line(const char *line, size_t len, const places_defaults_t *def,
                              wfs_place_t *out, int *n, int cap) {
    tok_t tok[TOK_MAX];
    wfs_place_t p;
    unsigned seen = 0;
    const char *e;
    int k = split_line(line, len, tok, TOK_MAX);

    if (k == 0) {
        return NULL;
    }
    if (k < 4 || !tok_is(&tok[0], "place")) {
        return k < 0 ? "too many words on the line" : "a line is \"place name parent kind ...\"";
    }
    if (*n >= cap) {
        return "more places than the scene block holds";
    }
    memset(&p, 0, sizeof p);
    p.pose.q[0] = 1.0;
    p.uid = def != NULL ? def->uid : 0;
    p.gid = def != NULL ? def->gid : 0;
    p.mode = def != NULL ? def->mode : 0775u;
    if ((e = apply_head(&p, out, *n, tok)) != NULL) {
        return e;
    }
    for (int i = 4; i < k; i++) {
        if ((e = apply_key(&p, &seen, &tok[i])) != NULL) {
            return e;
        }
    }
    if ((seen & K_ALL) != K_ALL || !(p.extent[0] > 0.0) || !(p.extent[1] > 0.0)) {
        return "x, y, z, w and d are required, and w and d are above 0";
    }
    if (p.is_container != ((seen & K_OPEN) != 0)) {
        return "open= belongs to containers only, and a container needs it";
    }
    if (p.load_limit_kg < 0.0) {
        return "load= is not below 0";
    }
    p.id = p.id != 0 ? p.id : (uint32_t)*n + 1u;
    if (by_id(out, *n, p.id) != NULL) {
        return "the id is used twice";
    }
    out[(*n)++] = p;
    return NULL;
}

static int fault(char *err, size_t err_sz, int lineno, const char *what) {
    if (err != NULL && err_sz > 0) {
        if (lineno > 0) {
            snprintf(err, err_sz, "line %d: %s", lineno, what);
        } else {
            snprintf(err, err_sz, "%s", what);
        }
    }
    return -1;
}

int places_parse(const char *text, size_t len, const places_defaults_t *def, wfs_place_t *out,
                 int max, char *err, size_t err_sz) {
    int n = 0, lineno = 0, cap = max < WFS_MAX_PLACES ? max : WFS_MAX_PLACES;
    size_t pos = 0;

    if (err != NULL && err_sz > 0) {
        err[0] = '\0';
    }
    if ((text == NULL && len > 0) || out == NULL || max < 0) {
        return fault(err, err_sz, 0, "bad argument");
    }
    if (len > 0 && memchr(text, '\0', len) != NULL) {
        return fault(err, err_sz, 0, "the file holds a NUL byte");
    }
    while (pos < len) {
        size_t eol = pos;
        const char *e;
        while (eol < len && text[eol] != '\n') {
            eol++;
        }
        lineno++;
        if (eol - pos > WFS_PLACES_LINE_MAX) {
            return fault(err, err_sz, lineno, "the line is too long");
        }
        e = parse_line(text + pos, eol - pos, def, out, &n, cap);
        if (e != NULL) {
            return fault(err, err_sz, lineno, e);
        }
        pos = eol + 1;
    }
    return n;
}

/* ---- the other direction ---------------------------------------------------------------- */

/* "-" or "a/b" for the parent of places[i], looking only at places[0..i). 0 if it is missing. */
static int parent_path(const wfs_place_t *pl, int i, char *out, size_t cap) {
    const char *chain[WFS_MAX_PLACES];
    int depth = 0;
    uint32_t up = pl[i].parent_id;
    size_t used = 0;

    while (up != 0) {
        int j = i - 1;
        while (j >= 0 && pl[j].id != up) {
            j--;
        }
        if (j < 0 || depth == WFS_MAX_PLACES) {
            return 0;
        }
        chain[depth++] = pl[j].name;
        up = pl[j].parent_id;
    }
    if (depth == 0) {
        if (cap < 2) {
            return 0;
        }
        memcpy(out, "-", 2);
        return 1;
    }
    for (int d = depth - 1; d >= 0; d--) {
        int k = snprintf(out + used, cap - used, d == depth - 1 ? "%s" : "/%s", chain[d]);
        if (k < 0 || (size_t)k >= cap - used) {
            return 0;
        }
        used += (size_t)k;
    }
    return 1;
}

int places_format(const wfs_place_t *places, int n, char *buf, size_t cap) {
    size_t used = 0;

    if (buf == NULL || cap == 0 || n < 0 || (n > 0 && places == NULL)) {
        return -1;
    }
    buf[0] = '\0';
    for (int i = 0; i < n; i++) {
        const wfs_place_t *p = &places[i];
        char par[WFS_NAME_LEN * 4], open[160] = "";
        int k;

        if (!parent_path(places, i, par, sizeof par)) {
            return -1;
        }
        if (p->is_container) {
            snprintf(open, sizeof open, " open=%.17g,%.17g,%.17g", p->opening[0], p->opening[1],
                     p->opening[2]);
        }
        k = snprintf(buf + used, cap - used,
                     "place %s %s %s x=%.17g y=%.17g z=%.17g w=%.17g d=%.17g load=%.17g%s "
                     "mode=%o uid=%u gid=%u id=%u\n",
                     p->name, par, p->is_container ? "container" : p->is_zone ? "zone" : "surface",
                     p->pose.p[0], p->pose.p[1], p->pose.p[2], p->extent[0], p->extent[1],
                     p->load_limit_kg, open, (unsigned)p->mode, (unsigned)p->uid,
                     (unsigned)p->gid, (unsigned)p->id);
        if (k < 0 || (size_t)k >= cap - used) {
            buf[used] = '\0';
            return -1;
        }
        used += (size_t)k;
    }
    return (int)used;
}
