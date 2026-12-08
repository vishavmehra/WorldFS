/* qnx/eyes/coproc_proto.c -- coprocessor line protocol, QNX side. Pure logic; see the header.
 *
 * Parsing rule: look at a reply only through (pointer, length) pairs. No strtok, no strtod on
 * the caller's bytes (a number is copied into a small buffer that this file terminates), no
 * reply byte ever reaches a format string. The C locale is assumed for "%.3f" and strtod, which
 * is what a QNX process has unless it calls setlocale(). */
#include "coproc_proto.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shm.h"

#define MAX_FIELDS  10     /* more than any reply has (a DET line has 9); more is "extra" */
#define NUM_TOK_MAX  24     /* longest number token looked at: "%.2f" is 4, "1e309" is 5 */
#define ID_DIGITS    9      /* WFS_COPROC_ID_MAX has 9 digits */
#define VER_DIGITS   6

typedef struct { const char *p; size_t n; } tok_t;

static int tok_is(const tok_t *t, const char *word) {
    size_t n = strlen(word);
    return t->n == n && memcmp(t->p, word, n) == 0;
}

/* The line without its one optional terminator. -1 if it is empty, longer than the parser will
 * look at, or has a byte outside printable ASCII (that rules out NUL, tab, a stray CR). */
static int line_body(const char *line, size_t len, size_t *body_len) {
    size_t n = len;

    if (line == NULL || len == 0 || len > WFS_COPROC_REPLY_MAX) {
        return -1;
    }
    if (line[n - 1] == '\n') {
        n--;
        if (n > 0 && line[n - 1] == '\r') {
            n--;
        }
    }
    if (n == 0) {
        return -1;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)line[i];
        if (c < 0x20 || c > 0x7E) {
            return -1;
        }
    }
    *body_len = n;
    return 0;
}

/* Fields separated by exactly one space. Returns the count, or -1 for an empty field (leading,
 * trailing or doubled space) or more than max fields. */
static int split_fields(const char *s, size_t n, tok_t *t, int max) {
    int k = 0;
    size_t start = 0;

    for (size_t i = 0; i <= n; i++) {
        if (i == n || s[i] == ' ') {
            if (i == start || k == max) {
                return -1;
            }
            t[k].p = s + start;
            t[k].n = i - start;
            k++;
            start = i + 1;
        }
    }
    return k;
}

/* Canonical decimal id: 1..9 digits, no sign, no leading zero. */
static int parse_id(const tok_t *t, uint32_t *id) {
    uint32_t v = 0;

    if (t->n == 0 || t->n > ID_DIGITS || (t->n > 1 && t->p[0] == '0')) {
        return -1;
    }
    for (size_t i = 0; i < t->n; i++) {
        if (t->p[i] < '0' || t->p[i] > '9') {
            return -1;
        }
        v = v * 10u + (uint32_t)(t->p[i] - '0');
    }
    *id = v;
    return 0;
}

/* A finite number from digits, '.', 'e', 'E', '+', '-' only. That rules out "nan", "inf" and
 * hex floats before strtod sees them; a value that overflows to infinity ("1e309") is caught by
 * isfinite(). The token is copied into a buffer this function terminates. */
static int parse_number(const tok_t *t, double *v) {
    char buf[NUM_TOK_MAX + 1];
    char *end;
    double x;

    if (t->n == 0 || t->n > NUM_TOK_MAX) {
        return -1;
    }
    for (size_t i = 0; i < t->n; i++) {
        char c = t->p[i];
        if (!((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-')) {
            return -1;
        }
    }
    memcpy(buf, t->p, t->n);
    buf[t->n] = '\0';
    x = strtod(buf, &end);
    if (end != buf + t->n || !isfinite(x)) {
        return -1;
    }
    *v = x;
    return 0;
}

/* "ERR <reason>": 1 and the start of the reason copied to dst (WFS_LABEL_MAX + 1 bytes) for an
 * ERR line; -1 for the keyword with no usable reason; 0 if the line is not an ERR line. */
static int take_err(const char *line, size_t n, char *dst) {
    size_t r;

    if (!(n >= 3 && memcmp(line, "ERR", 3) == 0 && (n == 3 || line[3] == ' '))) {
        return 0;
    }
    r = n >= 5 && line[4] != ' ' ? n - 4 : 0;
    if (r == 0) {
        return -1;
    }
    r = r > WFS_LABEL_MAX ? WFS_LABEL_MAX : r;
    memcpy(dst, line + 4, r);
    return 1;
}

static int parse_ok_fields(const tok_t *t, int k, uint32_t want_id, wfs_coproc_label_t *tmp) {
    double mass;

    if (k != 6 || parse_id(&t[1], &tmp->id) != 0 || tmp->id != want_id) {
        return -1;
    }
    if (t[2].n > WFS_LABEL_MAX) {
        return -1;
    }
    memcpy(tmp->label, t[2].p, t[2].n);
    tmp->label[t[2].n] = '\0';
    if (parse_number(&t[3], &tmp->conf) != 0) {
        return -1;
    }
    if (!(tmp->conf > 0.0)) {
        tmp->conf = 0.0;                    /* also turns -0 into 0 */
    } else if (tmp->conf > 1.0) {
        tmp->conf = 1.0;
    }
    if (t[4].n != 1 || (t[4].p[0] != '0' && t[4].p[0] != '1')) {
        return -1;
    }
    tmp->fragile = t[4].p[0] - '0';
    if (tok_is(&t[5], "-")) {
        tmp->has_mass = 0;
        tmp->mass_kg = 0.0;
        return 0;
    }
    if (parse_number(&t[5], &mass) != 0 || !(mass > 0.0) || mass > WFS_COPROC_MASS_MAX_KG) {
        return -1;
    }
    tmp->has_mass = 1;
    tmp->mass_kg = mass;
    return 0;
}

int coproc_parse_label_reply(const char *line, size_t len, uint32_t want_id,
                             wfs_coproc_label_t *out) {
    wfs_coproc_label_t tmp;
    tok_t t[MAX_FIELDS];
    size_t n = 0;
    int k, err;

    if (out == NULL) {
        return WFS_COPROC_KIND_BAD;
    }
    memset(out, 0, sizeof *out);
    memset(&tmp, 0, sizeof tmp);
    if (line_body(line, len, &n) != 0) {
        return WFS_COPROC_KIND_BAD;
    }
    /* ERR carries free text after the keyword, so it is handled before the field split. */
    err = take_err(line, n, out->label);
    if (err != 0) {
        out->kind = err > 0 ? WFS_COPROC_KIND_ERR : WFS_COPROC_KIND_BAD;
        return out->kind;
    }
    k = split_fields(line, n, t, MAX_FIELDS);
    if (k < 2) {
        return WFS_COPROC_KIND_BAD;
    }
    if (tok_is(&t[0], "NONE")) {
        if (k != 2 || parse_id(&t[1], &tmp.id) != 0 || tmp.id != want_id) {
            return WFS_COPROC_KIND_BAD;
        }
        tmp.kind = WFS_COPROC_KIND_NONE;
    } else if (tok_is(&t[0], "OK")) {
        if (parse_ok_fields(t, k, want_id, &tmp) != 0) {
            return WFS_COPROC_KIND_BAD;
        }
        tmp.kind = WFS_COPROC_KIND_OK;
    } else {
        return WFS_COPROC_KIND_BAD;
    }
    *out = tmp;
    return out->kind;
}

/* ---- DETECT: the replies ------------------------------------------------------------------ */

int coproc_parse_dets_head(const char *line, size_t len, uint32_t want_id,
                           wfs_coproc_dets_t *out) {
    wfs_coproc_dets_t tmp;
    tok_t t[MAX_FIELDS];
    uint32_t v;
    size_t n = 0;
    int kf, err;

    if (out == NULL) {
        return WFS_COPROC_KIND_BAD;
    }
    memset(out, 0, sizeof *out);
    memset(&tmp, 0, sizeof tmp);
    if (line_body(line, len, &n) != 0) {
        return WFS_COPROC_KIND_BAD;
    }
    err = take_err(line, n, out->reason);
    if (err != 0) {
        out->kind = err > 0 ? WFS_COPROC_KIND_ERR : WFS_COPROC_KIND_BAD;
        return out->kind;
    }
    kf = split_fields(line, n, t, MAX_FIELDS);
    if (kf < 2 || parse_id(&t[1], &tmp.id) != 0 || tmp.id != want_id) {
        return WFS_COPROC_KIND_BAD;
    }
    if (tok_is(&t[0], "NONE") && kf == 2) {
        tmp.kind = WFS_COPROC_KIND_NONE;
    } else if (tok_is(&t[0], "DETS") && kf == 3 && parse_id(&t[2], &v) == 0
               && v <= (uint32_t)WFS_COPROC_DET_MAX) {
        tmp.kind = WFS_COPROC_KIND_OK;
        tmp.k = (int)v;
    } else {
        return WFS_COPROC_KIND_BAD;
    }
    *out = tmp;
    return out->kind;
}

/* One coordinate: a canonical decimal in 0..limit. */
static int parse_coord(const tok_t *t, int limit, int *v) {
    uint32_t x;

    if (parse_id(t, &x) != 0 || x > (uint32_t)limit) {
        return -1;
    }
    *v = (int)x;
    return 0;
}

static int parse_det_fields(const tok_t *t, uint32_t want_id, uint32_t want_i, int w, int h,
                            wfs_coproc_det_t *tmp) {
    uint32_t id, i;

    if (parse_id(&t[1], &id) != 0 || id != want_id || parse_id(&t[2], &i) != 0 || i != want_i
        || i >= (uint32_t)WFS_COPROC_DET_MAX || t[3].n > WFS_LABEL_MAX) {
        return -1;
    }
    tmp->id = id;
    tmp->index = (int)i;
    memcpy(tmp->label, t[3].p, t[3].n);
    tmp->label[t[3].n] = '\0';
    if (parse_number(&t[4], &tmp->conf) != 0 || !(tmp->conf >= 0.0 && tmp->conf <= 1.0)) {
        return -1;
    }
    if (tmp->conf == 0.0) {
        tmp->conf = 0.0;                    /* -0 becomes +0 */
    }
    if (parse_coord(&t[5], w, &tmp->x0) != 0 || parse_coord(&t[6], h, &tmp->y0) != 0
        || parse_coord(&t[7], w, &tmp->x1) != 0 || parse_coord(&t[8], h, &tmp->y1) != 0
        || tmp->x0 >= tmp->x1 || tmp->y0 >= tmp->y1) {
        return -1;
    }
    return 0;
}

int coproc_parse_det_line(const char *line, size_t len, uint32_t want_id, uint32_t want_i,
                          int w, int h, wfs_coproc_det_t *out) {
    wfs_coproc_det_t tmp;
    tok_t t[MAX_FIELDS];
    size_t n = 0;

    if (out == NULL) {
        return WFS_COPROC_KIND_BAD;
    }
    memset(out, 0, sizeof *out);
    memset(&tmp, 0, sizeof tmp);
    if (w < 1 || w > WFS_COPROC_FRAME_MAX || h < 1 || h > WFS_COPROC_FRAME_MAX
        || line_body(line, len, &n) != 0 || split_fields(line, n, t, MAX_FIELDS) != 9
        || !tok_is(&t[0], "DET") || parse_det_fields(t, want_id, want_i, w, h, &tmp) != 0) {
        return WFS_COPROC_KIND_BAD;
    }
    tmp.kind = WFS_COPROC_KIND_OK;
    *out = tmp;
    return out->kind;
}

/* "rp1=<n>,": the key (with its '='), 1..6 digits above zero without a leading zero, then the
 * comma unless this is the last key. */
static int take_version(const char **p, const char *end, const char *key, int last, int *out) {
    size_t kl = strlen(key);
    long v = 0;
    int digits = 0;

    if ((size_t)(end - *p) < kl || memcmp(*p, key, kl) != 0) {
        return -1;
    }
    *p += kl;
    if (*p < end && **p == '0') {
        return -1;
    }
    while (*p < end && **p >= '0' && **p <= '9') {
        v = v * 10 + (**p - '0');
        (*p)++;
        if (++digits > VER_DIGITS) {
            return -1;
        }
    }
    if (digits == 0) {
        return -1;
    }
    *out = (int)v;
    if (!last) {
        if (*p >= end || **p != ',') {
            return -1;
        }
        (*p)++;
    }
    return 0;
}

int coproc_parse_pong(const char *line, size_t len, wfs_coproc_pong_t *out) {
    wfs_coproc_pong_t tmp;
    tok_t t[MAX_FIELDS];
    const char *p;
    const char *end;
    size_t n = 0;

    if (out == NULL) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    memset(&tmp, 0, sizeof tmp);
    if (line_body(line, len, &n) != 0 || split_fields(line, n, t, MAX_FIELDS) != 3
        || !tok_is(&t[0], "PONG") || t[1].n > WFS_COPROC_MODE_MAX) {
        return -1;
    }
    for (size_t i = 0; i < t[1].n; i++) {
        if (t[1].p[i] < 'a' || t[1].p[i] > 'z') {
            return -1;
        }
    }
    p = t[2].p;
    end = t[2].p + t[2].n;
    if (take_version(&p, end, "rp1=", 0, &tmp.rp1) != 0
        || take_version(&p, end, "rp3=", 0, &tmp.rp3) != 0
        || take_version(&p, end, "rp4=", 1, &tmp.rp4) != 0 || p != end) {
        return -1;
    }
    memcpy(tmp.mode, t[1].p, t[1].n);
    *out = tmp;
    return 0;
}

int coproc_label_usable(const wfs_coproc_label_t *l) {
    return l != NULL && l->kind == WFS_COPROC_KIND_OK && l->conf >= WFS_LABEL_CONF_MIN;
}

/* ---- requests ---------------------------------------------------------------------------- */

int coproc_format_ping(char *out, size_t out_sz) {
    static const char req[] = "PING\n";

    if (out == NULL || out_sz < sizeof req) {
        return -1;
    }
    memcpy(out, req, sizeof req);
    return (int)(sizeof req - 1);
}

/* The shape words wfs-eyes sends and server.py accepts (its SHAPES). */
static int is_shape_word(const char *s) {
    return strcmp(s, "box") == 0 || strcmp(s, "cylinder") == 0 || strcmp(s, "sphere") == 0
           || strcmp(s, "other") == 0;
}

static int is_colour_word(const char *s) {
    size_t n = strlen(s);

    if (n == 0 || n > WFS_COPROC_COLOR_MAX) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
            return 0;
        }
    }
    return 1;
}

int coproc_format_detect(char *buf, size_t cap, uint32_t id, int w, int h, uint32_t n) {
    int len;

    if (buf == NULL || cap == 0) {
        return -1;
    }
    buf[0] = '\0';
    if (id > WFS_COPROC_ID_MAX || w < 1 || w > WFS_COPROC_FRAME_MAX || h < 1
        || h > WFS_COPROC_FRAME_MAX || n < 1 || n > WFS_COPROC_JPEG_MAX) {
        return -1;
    }
    len = snprintf(buf, cap, "DETECT %lu %d %d %lu\n", (unsigned long)id, w, h,
                   (unsigned long)n);
    if (len < 0 || (size_t)len >= cap) {
        buf[0] = '\0';
        return -1;
    }
    return len;
}

int coproc_sizes_from_shape(uint32_t shape, const double size[3], double out[3]) {
    double s[3];

    if (out == NULL) {
        return -1;
    }
    for (int i = 0; i < 3; i++) {   /* copy first: out may alias size */
        s[i] = size != NULL ? size[i] : -1.0;
    }
    for (int i = 0; i < 3; i++) {
        if (shape > SHAPE_SPHERE || !isfinite(s[i]) || s[i] < 0.0) {
            out[0] = out[1] = out[2] = 0.0;
            return -1;
        }
    }
    /* Radii become diameters; a cylinder's third number is already its full height. */
    out[0] = shape == SHAPE_BOX ? s[0] : 2.0 * s[0];
    out[1] = shape == SHAPE_BOX ? s[1] : 2.0 * s[1];
    out[2] = shape == SHAPE_SPHERE ? 2.0 * s[2] : s[2];
    return 0;
}

int coproc_format_label(char *out, size_t out_sz, uint32_t id, const char *cls,
                        const double size_m[3], const char *color, size_t png_len) {
    double s[3];
    int n;

    if (out == NULL || out_sz == 0) {
        return -1;
    }
    out[0] = '\0';
    if (cls == NULL || color == NULL || size_m == NULL || id > WFS_COPROC_ID_MAX
        || png_len > WFS_COPROC_PNG_MAX || !is_shape_word(cls) || !is_colour_word(color)) {
        return -1;
    }
    for (int i = 0; i < 3; i++) {
        if (!isfinite(size_m[i]) || size_m[i] < 0.0) {
            return -1;
        }
        s[i] = size_m[i] == 0.0 ? 0.0 : size_m[i];     /* never print "-0.000" */
    }
    /* cls and color are checked words, copied by %s; nothing here is a format string. */
    n = snprintf(out, out_sz, "LABEL %lu %s %.3f %.3f %.3f %s %lu\n", (unsigned long)id, cls,
                 s[0], s[1], s[2], color, (unsigned long)png_len);
    if (n < 0 || (size_t)n >= out_sz || (size_t)n > WFS_COPROC_REQ_MAX) {
        out[0] = '\0';
        return -1;
    }
    return n;
}
