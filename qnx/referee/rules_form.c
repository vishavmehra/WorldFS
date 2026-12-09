/* qnx/referee/rules_form.c -- the forms a rule value may take. Pure. See rules_form.h. */
#include "rules_form.h"

#include <string.h>

#include "config.h"
#include "shm.h"

static int is_alnum_lc(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

int rules_label_ok(const char *s) {
    size_t n = 0;
    while (n <= WFS_LABEL_MAX && s[n] != '\0') {
        n++;
    }
    if (n == 0 || n > WFS_LABEL_MAX) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (!is_alnum_lc(s[i]) && (s[i] != '-' || i == 0 || i == n - 1 || s[i + 1] == '-')) {
            return 0;                   /* a hyphen only between two others, once */
        }
    }
    return 1;
}

int rules_name_ok(const char *s) {
    size_t n = 0;
    while (n < WFS_NAME_LEN && s[n] != '\0') {
        n++;
    }
    if (n == 0 || n > WFS_NAME_LEN - 1 || !is_alnum_lc(s[0])) {
        return 0;
    }
    for (size_t i = 1; i < n; i++) {
        if (!is_alnum_lc(s[i]) && s[i] != '.' && s[i] != '-') {
            return 0;
        }
    }
    return 1;
}

/* A path (zone, on=): lower case, no trailing '/', no "//", no "." or ".." component, no /world
 * prefix. One leading '/' is allowed and ignored by the matcher. */
static int path_ok(const char *v) {
    size_t n = strlen(v);
    for (size_t i = 0; i < n; i++) {
        if (v[i] >= 'A' && v[i] <= 'Z') {
            return 0;
        }
    }
    if (n == 0 || v[n - 1] == '/' || strstr(v, "//") != NULL) {
        return 0;
    }
    const char *c = (v[0] == '/') ? v + 1 : v;
    for (int first = 1; *c != '\0'; first = 0) {
        const char *e = strchr(c, '/');
        size_t cl = (e != NULL) ? (size_t)(e - c) : strlen(c);
        if ((cl == 1 && c[0] == '.') || (cl == 2 && c[0] == '.' && c[1] == '.') ||
            (first && cl == 5 && memcmp(c, "world", 5) == 0)) {
            return 0;
        }
        c += cl;
        if (*c == '/') {
            c++;
        }
    }
    return 1;
}

int rules_form_ok(int key, const char *v) {
    if (key == RULE_KEY_CLASS) {
        return rules_label_ok(v);
    }
    return key == RULE_KEY_NAME ? rules_name_ok(v) : path_ok(v);
}
