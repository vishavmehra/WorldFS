/* qnx/find/find_table.c -- the meaning table reader and the query reader. See find.h. */
#include "find.h"

#include <string.h>

#define HEADER_MAX 12   /* widest header read; later columns (notes) are ignored */

typedef struct { const char *p; size_t n; } span_t;

typedef struct {
    int aff, phrases, classes, needs, prop;
} columns_t;

static char lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int is_alnum(char c) { return is_digit(c) || (c >= 'a' && c <= 'z'); }

static span_t trim(span_t f) {
    while (f.n > 0 && (f.p[0] == ' ' || f.p[0] == '\t')) {
        f.p++; f.n--;
    }
    while (f.n > 0 && (f.p[f.n - 1] == ' ' || f.p[f.n - 1] == '\t' || f.p[f.n - 1] == '\r')) {
        f.n--;
    }
    return f;
}

static int span_is(span_t f, const char *s) {
    f = trim(f);
    return f.n == strlen(s) && memcmp(f.p, s, f.n) == 0;
}

/* ---- words -------------------------------------------------------------------------------- */

size_t find_stem(char *w) {
    size_t n = strlen(w);
    for (size_t i = 0; i < n; i++) {
        w[i] = lower(w[i]);
    }
    if (n > 5 && w[n - 3] == 'i' && w[n - 2] == 'n' && w[n - 1] == 'g') {
        n -= 3;                                   /* drinking -> drink, cutting -> cutt */
        if (n >= 3 && w[n - 1] == w[n - 2] && !strchr("lsz", w[n - 1])) {
            n--;                                  /* cutt -> cut, sipp -> sip */
        }
    } else if (n > 4 && w[n - 1] == 's' && w[n - 2] == 'e' &&
               (w[n - 3] == 's' || w[n - 3] == 'x' || (w[n - 3] == 'h' && n > 5))) {
        n -= 2;                                   /* glasses -> glass, boxes -> box, dishes */
    } else if (n > 3 && w[n - 1] == 's' && w[n - 2] != 's' && w[n - 2] != 'u') {
        n--;                                      /* cups -> cup; glass, bus, gas stay */
    }
    w[n] = '\0';
    return n;
}

static int is_stop(const wfs_find_table_t *t, const char *stem) {
    for (uint32_t i = 0; t != NULL && i < t->n_stop; i++) {
        if (strcmp(t->stop[i], stem) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Copies span s, which must be letters and digits only and short enough, as a stem into out. */
static int read_word(span_t s, char out[WFS_FIND_WORD_MAX]) {
    if (s.n == 0 || s.n >= WFS_FIND_WORD_MAX) {
        return -1;
    }
    for (size_t i = 0; i < s.n; i++) {
        out[i] = lower(s.p[i]);
        if (!is_alnum(out[i])) {
            return -1;
        }
    }
    out[s.n] = '\0';
    find_stem(out);
    return out[0] != '\0' ? 0 : -1;
}

/* ---- fields ------------------------------------------------------------------------------- */

/* [a-z0-9]+(-[a-z0-9]+)* of at most max characters. */
static int is_name(span_t f, size_t max) {
    if (f.n == 0 || f.n > max || f.p[0] == '-' || f.p[f.n - 1] == '-') {
        return 0;
    }
    for (size_t i = 0; i < f.n; i++) {
        if (!is_alnum(f.p[i]) && !(f.p[i] == '-' && i + 1 < f.n && f.p[i + 1] != '-')) {
            return 0;
        }
    }
    return 1;
}

/* "0", "1", "0.35", "1.0": 0 to 1 with at most three decimals. The result is in thousandths. */
static int parse_weight(span_t f, int *milli) {
    f = trim(f);
    if (f.n == 0 || (f.p[0] != '0' && f.p[0] != '1')) {
        return -1;
    }
    int v = (f.p[0] - '0') * 1000;
    if (f.n == 1) {
        *milli = v;
        return 0;
    }
    if (f.p[1] != '.' || f.n == 2 || f.n > 5) {
        return -1;
    }
    int scale = 100;
    for (size_t i = 2; i < f.n; i++, scale /= 10) {
        if (!is_digit(f.p[i])) {
            return -1;
        }
        v += (f.p[i] - '0') * scale;
    }
    if (v > 1000) {
        return -1;
    }
    *milli = v;
    return 0;
}

/* Next piece of s up to sep, advancing s past it. Returns 0 when s is used up. */
static int next_piece(span_t *s, char sep, span_t *piece) {
    if (s->p == NULL) {
        return 0;
    }
    size_t i = 0;
    while (i < s->n && s->p[i] != sep) {
        i++;
    }
    piece->p = s->p;
    piece->n = i;
    if (i < s->n) {
        s->p += i + 1;
        s->n -= i + 1;
    } else {
        s->p = NULL;
    }
    return 1;
}

static int parse_phrase(span_t s, wfs_find_phrase_t *ph) {
    span_t w;
    s = trim(s);
    ph->n = 0;
    while (next_piece(&s, ' ', &w)) {
        if (w.n == 0) {
            return -1;                 /* two spaces in a row, or a trailing one */
        }
        if (ph->n == WFS_FIND_PHRASE_WORDS_MAX || read_word(w, ph->w[ph->n]) != 0) {
            return -1;
        }
        ph->n++;
    }
    return ph->n > 0 ? 0 : -1;
}

static int parse_phrases(span_t f, wfs_find_row_t *r) {
    span_t s = trim(f), piece;
    while (next_piece(&s, '|', &piece)) {
        if (r->n_phrase == WFS_FIND_PHRASES_MAX || parse_phrase(piece, &r->phrase[r->n_phrase]) != 0) {
            return -1;
        }
        r->n_phrase++;
    }
    return r->n_phrase > 0 ? 0 : -1;
}

static int parse_classes(span_t f, wfs_find_row_t *r) {
    span_t s = trim(f), piece;
    if (s.n == 0) {
        return 0;
    }
    while (next_piece(&s, '|', &piece)) {
        span_t nm = trim(piece), w = { NULL, 0 };
        size_t colon = 0;
        while (colon < nm.n && nm.p[colon] != ':') {
            colon++;
        }
        int milli = 1000;
        if (colon < nm.n) {
            w.p = nm.p + colon + 1;
            w.n = nm.n - colon - 1;
            nm.n = colon;
            if (parse_weight(w, &milli) != 0) {
                return -1;
            }
        }
        if (r->n_cls == WFS_FIND_CLASSES_MAX || !is_name(nm, WFS_LABEL_MAX)) {
            return -1;
        }
        memcpy(r->cls[r->n_cls].name, nm.p, nm.n);
        r->cls[r->n_cls].name[nm.n] = '\0';
        r->cls[r->n_cls].weight_milli = milli;
        r->n_cls++;
    }
    return 0;
}

static int need_code(span_t s) {
    static const char *const names[FIND_NEED_COUNT] = {
        "container", "fragile", "graspable", "stackable", "box", "cylinder", "sphere", "heavy",
        "light",
    };
    for (int i = 0; i < FIND_NEED_COUNT; i++) {
        if (span_is(s, names[i])) {
            return i;
        }
    }
    return -1;
}

static int parse_needs(span_t f, wfs_find_row_t *r) {
    span_t s = trim(f), piece;
    if (s.n == 0) {
        return 0;
    }
    while (next_piece(&s, '|', &piece)) {
        piece = trim(piece);
        int negate = piece.n > 0 && piece.p[0] == '!';
        if (negate) {
            piece.p++; piece.n--;
        }
        int code = need_code(piece);
        if (code < 0 || r->n_need == WFS_FIND_NEEDS_MAX) {
            return -1;
        }
        for (int i = 0; i < r->n_need; i++) {
            if (r->need[i] == code) {
                return -1;             /* a property twice, or "x" together with "!x" */
            }
        }
        r->need[r->n_need] = (uint8_t)code;
        r->need_not[r->n_need++] = (uint8_t)negate;
    }
    return 0;
}

/* ---- the table ---------------------------------------------------------------------------- */

static int split_line(const char *line, size_t n, span_t out[HEADER_MAX]) {
    int k = 0;
    size_t start = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || line[i] == ',') {
            if (k < HEADER_MAX) {
                out[k].p = line + start;
                out[k].n = i - start;
            }
            k++;
            start = i + 1;
        }
    }
    return k;
}

static int read_header(const span_t *f, int nf, columns_t *c) {
    c->aff = c->phrases = c->classes = c->needs = c->prop = -1;
    struct { const char *name; int *col; } known[] = {
        { "affordance", &c->aff }, { "phrases", &c->phrases }, { "classes", &c->classes },
        { "needs", &c->needs }, { "prop_weight", &c->prop },
    };
    for (int i = 0; i < nf && i < HEADER_MAX; i++) {
        for (size_t k = 0; k < sizeof known / sizeof known[0]; k++) {
            if (span_is(f[i], known[k].name)) {
                if (*known[k].col >= 0) {
                    return -1;
                }
                *known[k].col = i;
            }
        }
    }
    return (c->aff < 0 || c->phrases < 0) ? -1 : 0;
}

static span_t field(const span_t *f, int nf, int col) {
    span_t none = { NULL, 0 };
    return (col >= 0 && col < nf && col < HEADER_MAX) ? f[col] : none;
}

static int name_taken(const wfs_find_table_t *t, const char *name) {
    for (uint32_t i = 0; i < t->n_rows; i++) {
        if (strcmp(t->rows[i].name, name) == 0) {
            return 1;
        }
    }
    return 0;
}

/* The filler-words row: single words, kept in t->stop (a word twice is kept once). */
static int add_stop_words(wfs_find_table_t *t, span_t phrases) {
    span_t s = trim(phrases), piece;
    while (next_piece(&s, '|', &piece)) {
        char w[WFS_FIND_WORD_MAX] = { 0 };
        if (read_word(trim(piece), w) != 0) {
            return -1;
        }
        if (is_stop(t, w)) {
            continue;
        }
        if (t->n_stop == WFS_FIND_STOP_MAX) {
            return -1;
        }
        memcpy(t->stop[t->n_stop++], w, sizeof w);
    }
    return 0;
}

static int add_row(wfs_find_table_t *t, const columns_t *c, const span_t *f, int nf) {
    span_t nm = trim(field(f, nf, c->aff));
    if (!is_name(nm, WFS_FIND_NAME_MAX - 1)) {
        return -1;
    }
    char name[WFS_FIND_NAME_MAX];
    memcpy(name, nm.p, nm.n);
    name[nm.n] = '\0';
    if (strcmp(name, WFS_FIND_STOP_ROW) == 0) {
        return add_stop_words(t, field(f, nf, c->phrases));
    }
    if (t->n_rows == WFS_FIND_ROWS_MAX || name_taken(t, name)) {
        return -1;
    }
    wfs_find_row_t *r = &t->rows[t->n_rows];
    memset(r, 0, sizeof *r);
    memcpy(r->name, name, sizeof name);
    r->prop_milli = WFS_FIND_PROP_DEFAULT_MILLI;
    span_t pw = trim(field(f, nf, c->prop));
    if (parse_phrases(field(f, nf, c->phrases), r) != 0 ||
        parse_classes(field(f, nf, c->classes), r) != 0 ||
        parse_needs(field(f, nf, c->needs), r) != 0 ||
        (pw.n > 0 && parse_weight(pw, &r->prop_milli) != 0)) {
        return -1;
    }
    t->n_rows++;
    return 0;
}

/* A phrase made only of filler words would never be asked for by anything else: refuse it. */
static int phrases_have_content(const wfs_find_table_t *t) {
    for (uint32_t i = 0; i < t->n_rows; i++) {
        for (int p = 0; p < t->rows[i].n_phrase; p++) {
            const wfs_find_phrase_t *ph = &t->rows[i].phrase[p];
            int content = 0;
            for (int w = 0; w < ph->n; w++) {
                content += !is_stop(t, ph->w[w]);
            }
            if (content == 0) {
                return 0;
            }
        }
    }
    return 1;
}

static void note_bad(wfs_find_table_t *t, uint32_t line) {
    t->n_bad++;
    if (t->first_bad_line == 0) {
        t->first_bad_line = line;
    }
}

static int fail(wfs_find_table_t *t, int append, uint32_t keep_rows, uint32_t keep_stop) {
    t->n_rows = append ? keep_rows : 0;
    t->n_stop = append ? keep_stop : 0;
    return -1;
}

int find_parse_table(wfs_find_table_t *t, const char *text, size_t len, int append) {
    if (t == NULL || (text == NULL && len > 0)) {
        return -1;
    }
    uint32_t keep_rows = append ? t->n_rows : 0, keep_stop = append ? t->n_stop : 0;
    t->n_rows = keep_rows;
    t->n_stop = keep_stop;
    t->n_bad = 0;
    t->first_bad_line = 0;
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF) {
        text += 3;
        len -= 3;
    }
    columns_t c = { -1, -1, -1, -1, -1 };
    int have_header = 0;
    uint32_t lineno = 0;
    for (size_t pos = 0; pos < len;) {
        size_t end = pos;
        while (end < len && text[end] != '\n') {
            end++;
        }
        const char *line = text + pos;
        size_t n = end - pos;
        pos = end + 1;
        lineno++;
        span_t whole = trim((span_t){ line, n });
        if (whole.n == 0 || whole.p[0] == '#') {
            continue;
        }
        span_t f[HEADER_MAX];
        int nf = split_line(whole.p, whole.n, f);
        if (!have_header) {
            have_header = 1;
            if (read_header(f, nf, &c) != 0) {
                note_bad(t, lineno);
                return fail(t, append, keep_rows, keep_stop);
            }
        } else if (add_row(t, &c, f, nf) != 0) {
            note_bad(t, lineno);
        }
    }
    if (!have_header || t->n_bad > 0 || !phrases_have_content(t)) {
        return fail(t, append, keep_rows, keep_stop);
    }
    return (int)(t->n_rows - keep_rows);
}

/* ---- the query ---------------------------------------------------------------------------- */

int find_query_valid(const char *name) {
    if (name == NULL) {
        return 0;
    }
    size_t n = strlen(name);
    if (n == 0 || n >= WFS_FIND_QUERY_MAX || name[0] == ' ' || name[n - 1] == ' ') {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = lower(name[i]);
        if (!is_alnum(c) && c != ' ' && c != '-' && c != '\'') {
            return 0;
        }
    }
    return 1;
}

static void add_query_word(const wfs_find_table_t *t, wfs_find_query_t *q, const char *raw,
                           size_t n) {
    char w[WFS_FIND_WORD_MAX] = { 0 };
    if (n == 0 || n >= sizeof w) {
        return;
    }
    memcpy(w, raw, n);
    w[n] = '\0';
    find_stem(w);
    if (w[0] == '\0' || is_stop(t, w) || q->n == WFS_FIND_WORDS_MAX) {
        return;
    }
    for (int i = 0; i < q->n; i++) {
        if (strcmp(q->word[i], w) == 0) {
            return;
        }
    }
    memcpy(q->word[q->n++], w, sizeof w);
}

int find_query_parse(const wfs_find_table_t *t, const char *name, wfs_find_query_t *q) {
    if (q == NULL || !find_query_valid(name)) {
        return -1;
    }
    q->n = 0;
    char raw[WFS_FIND_QUERY_MAX];
    size_t k = 0;
    for (const char *p = name;; p++) {
        if (*p == '\'') {
            continue;                  /* "don't" is one word, "dont" */
        }
        if (*p == ' ' || *p == '-' || *p == '\0') {
            add_query_word(t, q, raw, k);
            k = 0;
            if (*p == '\0') {
                break;
            }
        } else {
            raw[k++] = *p;             /* at most WFS_FIND_QUERY_MAX - 1 characters: it fits */
        }
    }
    return q->n;
}
