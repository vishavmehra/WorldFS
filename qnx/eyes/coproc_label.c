/* qnx/eyes/coproc_label.c -- the LABEL and PING verbs of the coprocessor line protocol, QNX side:
 * the request formatters, the OK/NONE/ERR and PONG reply parsers, and the size convention. Pure
 * logic; see coproc_proto.h. Shared line helpers are in coproc_common.c. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "coproc_common.h"
#include "coproc_proto.h"
#include "shm.h"

#define VER_DIGITS   6

static int parse_ok_fields(const tok_t *t, int k, uint32_t want_id, wfs_coproc_label_t *tmp) {
    double mass;

    if (k != 6 || coproc_parse_id(&t[1], &tmp->id) != 0 || tmp->id != want_id) {
        return -1;
    }
    if (t[2].n > WFS_LABEL_MAX) {
        return -1;
    }
    memcpy(tmp->label, t[2].p, t[2].n);
    tmp->label[t[2].n] = '\0';
    if (coproc_parse_number(&t[3], &tmp->conf) != 0) {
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
    if (coproc_tok_is(&t[5], "-")) {
        tmp->has_mass = 0;
        tmp->mass_kg = 0.0;
        return 0;
    }
    if (coproc_parse_number(&t[5], &mass) != 0 || !(mass > 0.0) || mass > WFS_COPROC_MASS_MAX_KG) {
        return -1;
    }
    tmp->has_mass = 1;
    tmp->mass_kg = mass;
    return 0;
}

int coproc_parse_label_reply(const char *line, size_t len, uint32_t want_id,
                             wfs_coproc_label_t *out) {
    wfs_coproc_label_t tmp;
    tok_t t[COPROC_MAX_FIELDS];
    size_t n = 0;
    int k, err;

    if (out == NULL) {
        return WFS_COPROC_KIND_BAD;
    }
    memset(out, 0, sizeof *out);
    memset(&tmp, 0, sizeof tmp);
    if (coproc_line_body(line, len, &n) != 0) {
        return WFS_COPROC_KIND_BAD;
    }
    /* ERR carries free text after the keyword, so it is handled before the field split. */
    err = coproc_take_err(line, n, out->label);
    if (err != 0) {
        out->kind = err > 0 ? WFS_COPROC_KIND_ERR : WFS_COPROC_KIND_BAD;
        return out->kind;
    }
    k = coproc_split_fields(line, n, t, COPROC_MAX_FIELDS);
    if (k < 2) {
        return WFS_COPROC_KIND_BAD;
    }
    if (coproc_tok_is(&t[0], "NONE")) {
        if (k != 2 || coproc_parse_id(&t[1], &tmp.id) != 0 || tmp.id != want_id) {
            return WFS_COPROC_KIND_BAD;
        }
        tmp.kind = WFS_COPROC_KIND_NONE;
    } else if (coproc_tok_is(&t[0], "OK")) {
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
    tok_t t[COPROC_MAX_FIELDS];
    const char *p;
    const char *end;
    size_t n = 0;

    if (out == NULL) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    memset(&tmp, 0, sizeof tmp);
    if (coproc_line_body(line, len, &n) != 0
        || coproc_split_fields(line, n, t, COPROC_MAX_FIELDS) != 3
        || !coproc_tok_is(&t[0], "PONG") || t[1].n > WFS_COPROC_MODE_MAX) {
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

int coproc_sizes_from_shape(uint32_t shape, const double size[3], double out[3]) {
    double s[3], r[3];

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
    r[0] = shape == SHAPE_BOX ? s[0] : 2.0 * s[0];
    r[1] = shape == SHAPE_BOX ? s[1] : 2.0 * s[1];
    r[2] = shape == SHAPE_SPHERE ? 2.0 * s[2] : s[2];
    for (int i = 0; i < 3; i++) {   /* a radius above DBL_MAX / 2 doubles to infinity */
        if (!isfinite(r[i])) {
            out[0] = out[1] = out[2] = 0.0;
            return -1;
        }
    }
    out[0] = r[0];
    out[1] = r[1];
    out[2] = r[2];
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
