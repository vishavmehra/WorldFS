/* qnx/tree/props_set.c -- the text of a write to .class, .mass or .fragile (pure; see props_set.h). */
#include "props_set.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../eyes/sanitize.h"

#define NUM_CHARS_MAX 24          /* digits and the dot of a mass: far more than a gram needs */

static int is_blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

/* Does s[0..n) equal word, ASCII case-insensitively? */
static int word_is(const char *s, size_t n, const char *word) {
    if (strlen(word) != n) return 0;
    for (size_t i = 0; i < n; i++) {
        if (tolower((unsigned char)s[i]) != word[i]) return 0;
    }
    return 1;
}

static int parse_fragile(const char *s, size_t n, props_set_t *out) {
    out->which = WFS_PROPSET_FRAGILE;
    if (word_is(s, n, "yes") || word_is(s, n, "true") || word_is(s, n, "1")) out->fragile = 1;
    else if (word_is(s, n, "no") || word_is(s, n, "false") || word_is(s, n, "0")) out->fragile = 0;
    else return EINVAL;
    return 0;
}

/* The number by hand: strtod reads the locale, "inf", "nan", an exponent and a hex float. */
static int parse_number(const char *s, size_t n, double *v) {
    double ip = 0.0, fp = 0.0, scale = 1.0;
    int dot = 0, digits = 0;
    if (n == 0 || n > NUM_CHARS_MAX) return EINVAL;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '.') {
            if (dot) return EINVAL;
            dot = 1;
        } else if (s[i] >= '0' && s[i] <= '9') {
            digits++;
            if (dot) { scale /= 10.0; fp += (double)(s[i] - '0') * scale; }
            else ip = ip * 10.0 + (double)(s[i] - '0');
        } else {
            return EINVAL;
        }
    }
    if (digits == 0) return EINVAL;
    *v = ip + fp;
    return 0;
}

static int parse_mass(const char *s, size_t n, int is_operator, props_set_t *out) {
    size_t i = 0;
    int explicit_src = 0;                                     /* 0 none, 1 estimated, 2 measured */
    out->which = WFS_PROPSET_MASS;
    while (i < n && (isdigit((unsigned char)s[i]) || s[i] == '.')) i++;
    if (parse_number(s, i, &out->mass_kg) != 0) return EINVAL;
    while (i < n && is_blank(s[i])) i++;
    if (i + 2 <= n && tolower((unsigned char)s[i]) == 'k' && tolower((unsigned char)s[i + 1]) == 'g') {
        i += 2;
        while (i < n && is_blank(s[i])) i++;
    }
    if (i < n) {
        if (s[i] != '(' || s[n - 1] != ')') return EINVAL;
        if (word_is(s + i, n - i, "(estimated)")) explicit_src = 1;
        else if (word_is(s + i, n - i, "(measured)")) explicit_src = 2;
        else return EINVAL;
    }
    if (!(out->mass_kg > 0.0) || out->mass_kg > WFS_PROPS_MASS_MAX_KG) return EINVAL;
    if (explicit_src == 2 && !is_operator) return EACCES;
    if (explicit_src == 2 || (explicit_src == 0 && is_operator)) out->flags |= WFS_PROPSET_F_MEASURED;
    return 0;
}

int props_set_parse(prop_id_e id, const char *text, size_t len, int is_operator,
                    props_set_t *out) {
    memset(out, 0, sizeof *out);
    if (text == NULL || memchr(text, '\0', len) != NULL) return EINVAL;
    while (len > 0 && is_blank(text[len - 1])) len--;         /* the newline echo adds */
    while (len > 0 && (text[0] == ' ' || text[0] == '\t')) { text++; len--; }
    switch (id) {
    case PROP_CLASS:
        out->which = WFS_PROPSET_CLASS;
        return sanitize_label(text, len, out->cls, sizeof out->cls) > 0 ? 0 : EINVAL;
    case PROP_FRAGILE:
        return parse_fragile(text, len, out);
    case PROP_MASS:
        return parse_mass(text, len, is_operator, out);
    default:
        return EINVAL;
    }
}

void props_set_describe(const props_set_t *s, char *buf, size_t n) {
    switch (s->which) {
    case WFS_PROPSET_CLASS:
        snprintf(buf, n, "%s", s->cls);
        break;
    case WFS_PROPSET_FRAGILE:
        snprintf(buf, n, "%s", s->fragile ? "yes" : "no");
        break;
    case WFS_PROPSET_MASS:
        snprintf(buf, n, "%.3f kg (%s)", s->mass_kg,
                 (s->flags & WFS_PROPSET_F_MEASURED) ? "measured" : "estimated");
        break;
    default:
        snprintf(buf, n, "?");
        break;
    }
}
