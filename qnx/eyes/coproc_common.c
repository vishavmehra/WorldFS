/* qnx/eyes/coproc_common.c -- what every coprocessor reply parser shares: looking at a line
 * through (pointer, length) pairs, the field split, ids, numbers and the ERR line. Pure logic.
 *
 * Parsing rule: look at a reply only through (pointer, length) pairs. No strtok, no strtod on
 * the caller's bytes (a number is copied into a small buffer that this file terminates), no
 * reply byte ever reaches a format string. The C locale is assumed for strtod, which is what a
 * QNX process has unless it calls setlocale(). */
#include "coproc_common.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "shm.h"

#define NUM_TOK_MAX  24     /* longest number token looked at: "%.2f" is 4, "1e309" is 5 */
#define ID_DIGITS    9      /* WFS_COPROC_ID_MAX has 9 digits */

int coproc_tok_is(const tok_t *t, const char *word) {
    size_t n = strlen(word);
    return t->n == n && memcmp(t->p, word, n) == 0;
}

/* The line without its one optional terminator. -1 if it is empty, longer than the parser will
 * look at, or has a byte outside printable ASCII (that rules out NUL, tab, a stray CR). */
int coproc_line_body(const char *line, size_t len, size_t *body_len) {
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
int coproc_split_fields(const char *s, size_t n, tok_t *t, int max) {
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
int coproc_parse_id(const tok_t *t, uint32_t *id) {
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
int coproc_parse_number(const tok_t *t, double *v) {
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
int coproc_take_err(const char *line, size_t n, char *dst) {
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
