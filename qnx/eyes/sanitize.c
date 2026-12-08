/* qnx/eyes/sanitize.c -- model label -> safe file name (pure; see sanitize.h).
 * PROTECTED: keep it short and obvious. Opus reviews every line. */
#include "sanitize.h"

#include <stdio.h>
#include <string.h>

/* Length of s, looking at no more than max bytes. */
static size_t len_upto(const char *s, size_t max) {
    size_t n = 0;
    while (n < max && s[n] != '\0') {
        n++;
    }
    return n;
}

size_t sanitize_label(const char *in, size_t in_len, char *out, size_t out_sz) {
    size_t cap, n = 0;

    if (out == NULL || out_sz == 0) {
        return 0;
    }
    out[0] = '\0';
    if (in == NULL) {
        return 0;
    }
    cap = out_sz - 1 < WFS_LABEL_MAX ? out_sz - 1 : WFS_LABEL_MAX;
    for (size_t i = 0; i < in_len && n < cap; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c >= 'A' && c <= 'Z') {
            c = (unsigned char)(c - 'A' + 'a');
        }
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) {
            c = '-';
        }
        if (c == '-' && (n == 0 || out[n - 1] == '-')) {
            continue;                       /* no leading hyphen, no repeated hyphen */
        }
        out[n++] = (char)c;
    }
    while (n > 0 && out[n - 1] == '-') {    /* the cap may have cut just after a hyphen */
        n--;
    }
    out[n] = '\0';
    return n;
}

int sanitize_name_ok(const char *name, size_t max_len) {
    size_t n;

    if (name == NULL) {
        return 0;
    }
    n = len_upto(name, max_len + 1);
    if (n == 0 || n > max_len) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        int alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!(alnum || (i > 0 && (c == '.' || c == '-')))) {
            return 0;
        }
    }
    return 1;
}

int sanitize_is_reserved(const char *name) {
    return name != NULL && (strcmp(name, "by-class") == 0 || strcmp(name, "by-color") == 0);
}

static int is_taken(const char *cand, const char *const *existing, size_t n_existing) {
    if (sanitize_is_reserved(cand)) {
        return 1;
    }
    for (size_t i = 0; i < n_existing; i++) {
        if (existing[i] != NULL && strcmp(existing[i], cand) == 0) {
            return 1;
        }
    }
    return 0;
}

int sanitize_make_name(const char *label, size_t label_len, const char *cls,
                       const char *const *existing, size_t n_existing, char *out) {
    char base[WFS_NAME_LEN];
    size_t n;

    if (out == NULL) {
        return -1;
    }
    n = sanitize_label(label, label_len, base, sizeof base);
    if (n == 0 && cls != NULL) {
        n = sanitize_label(cls, len_upto(cls, WFS_CLASS_LEN), base, sizeof base);
    }
    if (n == 0) {
        snprintf(base, sizeof base, "unknown");
    }
    /* Ends by k = n_existing + 3: each k gives a different string and at most n_existing + 2
     * strings are taken. The suffix is at most 10 digits (see the _Static_assert). */
    for (unsigned long k = 1;; k++) {
        if (k == 1) {
            snprintf(out, WFS_NAME_LEN, "%s", base);
        } else {
            snprintf(out, WFS_NAME_LEN, "%s%c%lu", base, WFS_NAME_SUFFIX_SEP, k);
        }
        if (!is_taken(out, existing, n_existing)) {
            return 0;
        }
    }
}
