/* qnx/common/conf.c -- "key value" settings from a buffer (see conf.h). */
#include "conf.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *key;
    size_t      key_len;
    const char *val;
    size_t      val_len;
} conf_line_t;

static int is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

static int is_key_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
           || c == '_' || c == '.' || c == '-';
}

/* 1 if the line holds a setting, 0 if it is blank, a comment or malformed. */
static int parse_line(const char *s, size_t n, conf_line_t *c) {
    size_t i = 0, j;

    if (memchr(s, '\0', n) != NULL) {
        return 0;
    }
    while (i < n && is_ws(s[i])) {
        i++;
    }
    c->key = s + i;
    while (i < n && is_key_char(s[i])) {
        i++;
    }
    c->key_len = (size_t)(s + i - c->key);
    if (c->key_len == 0 || (i < n && !is_ws(s[i]) && s[i] != '=')) {
        return 0;                                  /* blank, '#' comment, or junk after key */
    }
    while (i < n && is_ws(s[i])) {
        i++;
    }
    if (i < n && s[i] == '=') {
        i++;
        while (i < n && is_ws(s[i])) {
            i++;
        }
    }
    c->val = s + i;
    c->val_len = 0;
    for (j = i; j < n; j++) {
        if (s[j] == '#' && (j == i || is_ws(s[j - 1]))) {
            break;                                 /* the rest is a comment */
        }
        if (!is_ws(s[j])) {
            c->val_len = j + 1 - i;                /* trailing white space stays out */
        }
    }
    return 1;
}

int conf_get(const char *buf, size_t len, const char *key, char *out, size_t out_sz) {
    conf_line_t c;
    size_t klen, pos = 0;

    if (buf == NULL || key == NULL || out == NULL || out_sz == 0) {
        return CONF_E_ARG;
    }
    out[0] = '\0';
    klen = strlen(key);
    while (pos < len) {
        size_t end = pos;
        while (end < len && buf[end] != '\n') {
            end++;
        }
        if (parse_line(buf + pos, end - pos, &c) && c.key_len == klen
            && memcmp(c.key, key, klen) == 0) {
            if (c.val_len >= out_sz) {
                return CONF_E_SIZE;
            }
            memcpy(out, c.val, c.val_len);
            out[c.val_len] = '\0';
            return CONF_OK;
        }
        pos = end + 1;
    }
    return CONF_NOKEY;
}

int conf_get_int(const char *buf, size_t len, const char *key, long *out) {
    char text[48];
    const char *p = text;
    int neg = 0, rc;
    unsigned long v = 0;

    if (out == NULL) {
        return CONF_E_ARG;
    }
    rc = conf_get(buf, len, key, text, sizeof text);
    if (rc != CONF_OK) {
        return rc == CONF_E_SIZE ? CONF_E_SYNTAX : rc;
    }
    if (*p == '-' || *p == '+') {
        neg = *p++ == '-';
    }
    if (*p == '\0') {
        return CONF_E_SYNTAX;
    }
    for (; *p != '\0'; p++) {
        unsigned d = (unsigned)(*p - '0');
        if (*p < '0' || d > 9 || v > (ULONG_MAX - d) / 10) {
            return CONF_E_SYNTAX;
        }
        v = v * 10 + d;
    }
    if (v > (neg ? (unsigned long)LONG_MAX + 1ul : (unsigned long)LONG_MAX)) {
        return CONF_E_SYNTAX;
    }
    *out = neg ? (long)(0ul - v) : (long)v;
    return CONF_OK;
}

long conf_read_file(const char *path, char *buf, size_t buf_sz) {
    FILE *f;
    size_t n;
    int too_big;

    if (path == NULL || buf == NULL || buf_sz == 0 || (f = fopen(path, "rb")) == NULL) {
        return -1;
    }
    n = fread(buf, 1, buf_sz, f);
    too_big = ferror(f) || (n == buf_sz && fgetc(f) != EOF);
    fclose(f);
    return too_big ? -1 : (long)n;
}
