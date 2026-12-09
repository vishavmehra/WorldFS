/* qnx/referee/rules.c -- site rules parser and boot loader. Pure: text in, table out. The matcher
 * is in rules_match.c. */
#include "rules.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"

_Static_assert(WFS_RULE_TEXT_LEN > WFS_RULE_LINE_MAX, "a rule text must hold any accepted line");

/* ---- Parsing helpers --------------------------------------------------------------------- */

static int val_ok(const char *v) {
    size_t n = strlen(v);
    if (n == 0 || n >= WFS_RULE_VAL_LEN) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)v[i];
        if (!(isalnum(c) || c == '-' || c == '_' || c == '.' || c == '/' || c == ':')) {
            return 0;
        }
    }
    return 1;
}

/* SEC-04: a value written in a form that parses but can never match is refused at load, so a
 * typo is an error with a line number and not a rule that silently does nothing. Lower case only;
 * no trailing '/', no "//", no "." or ".." component. A path (zone, on=) may start with one '/'
 * but not with the /world prefix; class= and name= hold no '/'. v is 1..47 characters (val_ok). */
static int form_ok(const char *v, int is_path) {
    size_t n = strlen(v);
    for (size_t i = 0; i < n; i++) {
        if (v[i] >= 'A' && v[i] <= 'Z') {
            return 0;
        }
    }
    if (n == 0 || v[n - 1] == '/' || strstr(v, "//") != NULL) {
        return 0;
    }
    if (!is_path) {
        return strchr(v, '/') == NULL && strcmp(v, ".") != 0 && strcmp(v, "..") != 0;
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

/* SEC-05: all digits, and the whole value fits uint32_t. strtoul would saturate or wrap
 * (uid=4294967296 became root on LP64), so strtoull with every outcome checked. */
static int parse_u32(const char *v, uint32_t *out) {
    char *end = NULL;
    if (!isdigit((unsigned char)v[0])) {
        return -1;
    }
    errno = 0;
    unsigned long long x = strtoull(v, &end, 10);
    if (end == v || *end != '\0' || errno == ERANGE || x > UINT32_MAX) {
        return -1;
    }
    *out = (uint32_t)x;
    return 0;
}

static int all_digits(const char *v) {
    if (*v == '\0') {
        return 0;
    }
    for (; *v; v++) {
        if (!isdigit((unsigned char)*v)) {
            return 0;
        }
    }
    return 1;
}

/* "key<=number" -> *num. The number must fill the rest of the word. */
static int parse_le(const char *tok, const char *key, double *num, int *code) {
    size_t kl = strlen(key);
    if (strncmp(tok, key, kl) != 0 || tok[kl] != '<' || tok[kl + 1] != '=') {
        *code = RULES_ERR_SYNTAX;
        return -1;
    }
    char *end = NULL;
    double v = strtod(tok + kl + 2, &end);
    if (end == tok + kl + 2 || *end != '\0' || !isfinite(v)) {
        *code = RULES_ERR_NUMBER;
        return -1;
    }
    *num = v;
    return 0;
}

/* <subject> or <cond>. allow_on admits the on=<path> form that only `limit` uses. */
static int parse_cond(const char *tok, wfs_rule_cond_t *c, int allow_on, int *code) {
    memset(c, 0, sizeof *c);
    if (strcmp(tok, "any") == 0) {
        c->key = RULE_KEY_ANY;
        return 0;
    }
    const char *eq = strchr(tok, '=');
    if (eq == NULL) {
        *code = RULES_ERR_COND;
        return -1;
    }
    char key[12];
    size_t kl = (size_t)(eq - tok);
    if (kl == 0 || kl >= sizeof key) {
        *code = RULES_ERR_COND;
        return -1;
    }
    memcpy(key, tok, kl);
    key[kl] = '\0';
    const char *v = eq + 1;
    if (!val_ok(v)) {
        *code = RULES_ERR_COND;
        return -1;
    }
    if (strcmp(key, "class") == 0) {
        c->key = RULE_KEY_CLASS;
    } else if (strcmp(key, "name") == 0) {
        c->key = RULE_KEY_NAME;
    } else if (allow_on && strcmp(key, "on") == 0) {
        c->key = RULE_KEY_ON;
    } else if (strcmp(key, "fragile") == 0 || strcmp(key, "container") == 0) {
        if (strcmp(v, "0") != 0 && strcmp(v, "1") != 0) {
            *code = RULES_ERR_COND;
            return -1;
        }
        c->key = (key[0] == 'f') ? RULE_KEY_FRAGILE : RULE_KEY_CONTAINER;
        c->num = (uint8_t)(v[0] - '0');
        return 0;
    } else {
        *code = RULES_ERR_COND;
        return -1;
    }
    if (!form_ok(v, c->key == RULE_KEY_ON)) {
        *code = RULES_ERR_FORM;
        return -1;
    }
    memcpy(c->val, v, strlen(v) + 1);
    return 0;
}

static int parse_unless(const char *tok, wfs_rule_t *r, int *code) {
    const char *v = strchr(tok, '=');
    if (v == NULL || !val_ok(v + 1)) {
        *code = RULES_ERR_COND;
        return -1;
    }
    size_t kl = (size_t)(v - tok);
    v++;
    if (kl == 5 && strncmp(tok, "group", 5) == 0) {
        r->unless_kind = RULE_UNLESS_GROUP;
    } else if (kl == 3 && strncmp(tok, "uid", 3) == 0 && all_digits(v)) {
        r->unless_kind = RULE_UNLESS_UID;
    } else {
        *code = RULES_ERR_COND;
        return -1;
    }
    if (all_digits(v)) {
        r->unless_is_num = 1;
        if (parse_u32(v, &r->unless_num) != 0) {
            *code = RULES_ERR_RANGE;
            return -1;
        }
    } else {
        memcpy(r->unless_val, v, strlen(v) + 1);
    }
    return 0;
}

/* deny move|place <subject> [on <cond>] [unless <exc>] */
static int parse_deny(char **t, int n, wfs_rule_t *r, int *code) {
    if (n < 3) {
        *code = RULES_ERR_SYNTAX;
        return -1;
    }
    if (strcmp(t[1], "move") == 0) {
        r->op = RULE_OP_MOVE;
    } else if (strcmp(t[1], "place") == 0) {
        r->op = RULE_OP_PLACE;
    } else {
        *code = RULES_ERR_OP;
        return -1;
    }
    if (parse_cond(t[2], &r->subject, 0, code) != 0) {
        return -1;
    }
    int i = 3;
    if (i < n && strcmp(t[i], "on") == 0) {
        if (i + 1 >= n || parse_cond(t[i + 1], &r->dest, 0, code) != 0) {
            *code = (*code == RULES_OK) ? RULES_ERR_SYNTAX : *code;
            return -1;
        }
        i += 2;
    }
    if (i < n && strcmp(t[i], "unless") == 0) {
        if (i + 1 >= n || parse_unless(t[i + 1], r, code) != 0) {
            *code = (*code == RULES_OK) ? RULES_ERR_SYNTAX : *code;
            return -1;
        }
        i += 2;
    }
    if (i != n) {
        *code = RULES_ERR_SYNTAX;
        return -1;
    }
    return 0;
}

/* limit place on=<path> load<=<grams> */
static int parse_limit(char **t, int n, wfs_rule_t *r, int *code) {
    double grams;
    if (n != 4) {
        *code = RULES_ERR_SYNTAX;
        return -1;
    }
    if (strcmp(t[1], "place") != 0) {
        *code = RULES_ERR_OP;
        return -1;
    }
    if (parse_cond(t[2], &r->dest, 1, code) != 0) {
        return -1;                       /* parse_cond's own reason stands */
    }
    if (r->dest.key != RULE_KEY_ON) {
        *code = RULES_ERR_COND;
        return -1;
    }
    if (parse_le(t[3], "load", &grams, code) != 0) {
        return -1;
    }
    if (grams <= 0.0 || grams > 1.0e6) {
        *code = RULES_ERR_RANGE;
        return -1;
    }
    r->value = grams / 1000.0;     /* grams in the file (st_size convention), kg inside */
    return 0;
}

/* keep <subject> upright   |   slow <subject> speed<=<f> */
static int parse_keep_slow(char **t, int n, wfs_rule_t *r, int *code) {
    if (n != 3) {
        *code = RULES_ERR_SYNTAX;
        return -1;
    }
    if (parse_cond(t[1], &r->subject, 0, code) != 0) {
        return -1;
    }
    if (r->verb == RULE_KEEP) {
        if (strcmp(t[2], "upright") != 0) {
            *code = RULES_ERR_SYNTAX;
            return -1;
        }
        r->upright = 1;
        return 0;
    }
    double f;
    if (parse_le(t[2], "speed", &f, code) != 0) {
        return -1;
    }
    if (f <= 0.0 || f > 1.0) {
        *code = RULES_ERR_RANGE;
        return -1;
    }
    r->value = f;
    return 0;
}

/* zone <path> closed [when hand_present] */
static int parse_zone(char **t, int n, wfs_rule_t *r, int *code) {
    if ((n != 3 && n != 5) || strcmp(t[2], "closed") != 0) {
        *code = RULES_ERR_SYNTAX;
        return -1;
    }
    if (!val_ok(t[1])) {
        *code = RULES_ERR_COND;
        return -1;
    }
    if (!form_ok(t[1], 1)) {
        *code = RULES_ERR_FORM;
        return -1;
    }
    memcpy(r->zone, t[1], strlen(t[1]) + 1);
    if (n == 5) {
        if (strcmp(t[3], "when") != 0 || strcmp(t[4], "hand_present") != 0) {
            *code = RULES_ERR_SYNTAX;
            return -1;
        }
        r->when_hand = 1;
    }
    return 0;
}

typedef int (*parse_fn)(char **t, int n, wfs_rule_t *r, int *code);

static const struct { const char *word; uint8_t verb; parse_fn parse; } verbs[] = {
    {"deny", RULE_DENY, parse_deny}, {"limit", RULE_LIMIT, parse_limit},
    {"keep", RULE_KEEP, parse_keep_slow}, {"slow", RULE_SLOW, parse_keep_slow},
    {"zone", RULE_ZONE, parse_zone}};

/* One line, already cut at '#'. Appends a rule to out on success; blank lines add nothing. */
static int parse_line(const char *s, size_t n, uint32_t lineno, wfs_rules_t *out) {
    char buf[WFS_RULE_LINE_MAX + 1];
    char *tok[WFS_RULE_TOKENS_MAX + 1];
    int nt = 0;
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) {
        n--;
    }
    if (n > WFS_RULE_LINE_MAX) {
        return RULES_ERR_TOO_LONG;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c != '\t' && (c < 0x20 || c > 0x7E)) {
            return RULES_ERR_CHAR;
        }
        buf[i] = (char)((c == '\t') ? ' ' : c);
    }
    buf[n] = '\0';
    for (char *p = buf; *p; ) {
        while (*p == ' ') {
            *p++ = '\0';
        }
        if (*p == '\0') {
            break;
        }
        if (nt >= WFS_RULE_TOKENS_MAX) {
            return RULES_ERR_SYNTAX;
        }
        tok[nt++] = p;
        while (*p && *p != ' ') {
            p++;
        }
    }
    if (nt == 0) {
        return RULES_OK;
    }
    if (out->n >= WFS_RULES_MAX) {
        return RULES_ERR_TOO_MANY;
    }
    wfs_rule_t *r = &out->r[out->n];
    memset(r, 0, sizeof *r);
    r->line = lineno;
    int code = RULES_OK;
    int rc = -1;
    code = RULES_ERR_VERB;
    for (size_t v = 0; v < sizeof verbs / sizeof verbs[0]; v++) {
        if (strcmp(tok[0], verbs[v].word) == 0) {
            r->verb = verbs[v].verb;
            code = RULES_OK;
            rc = verbs[v].parse(tok, nt, r, &code);
            break;
        }
    }
    if (rc != 0) {
        return code;
    }
    size_t used = 0;     /* the line again with single spaces, for the why sentence */
    for (int i = 0; i < nt; i++) {
        size_t tl = strlen(tok[i]);
        if (used + (i > 0 ? 1u : 0u) + tl >= sizeof r->text) {     /* room for the NUL */
            return RULES_ERR_TOO_LONG;
        }
        if (i > 0) {
            r->text[used++] = ' ';
        }
        memcpy(r->text + used, tok[i], tl);
        used += tl;
    }
    r->text[used] = '\0';
    out->n++;
    return RULES_OK;
}

int rules_parse(const char *text, size_t len, wfs_rules_t *out, wfs_rules_error_t *err) {
    memset(out, 0, sizeof *out);
    if (err != NULL) {
        err->line = 0;
        err->code = RULES_OK;
    }
    int code = RULES_OK;
    uint32_t lineno = 0;
    if (len > WFS_RULES_MAX_BYTES) {
        code = RULES_ERR_TOO_BIG;
    } else if (text == NULL && len > 0) {
        code = RULES_ERR_SYNTAX;
    }
    size_t pos = 0;
    while (code == RULES_OK && pos < len) {
        size_t end = pos;
        while (end < len && text[end] != '\n') {
            end++;
        }
        lineno++;
        size_t code_end = pos;       /* a '#' starts a comment that runs to the line end */
        while (code_end < end && text[code_end] != '#') {
            code_end++;
        }
        code = parse_line(text + pos, code_end - pos, lineno, out);
        pos = end + 1;
    }
    /* SEC-64: a file with no rule in it (empty, blank, or only comments) is how a file cut short or
     * emptied by a failed write looks, and "no rules" would let a solvent move go. It is not a
     * valid rule set: fail closed, the whole file at fault (line 0). */
    if (code == RULES_OK && out->n == 0) {
        code = RULES_ERR_EMPTY;
    }
    if (code != RULES_OK) {
        uint32_t bad_line = (code == RULES_ERR_TOO_BIG || code == RULES_ERR_EMPTY) ? 0 : lineno;
        if (err != NULL) {
            err->line = bad_line;
            err->code = code;
        }
        memset(out, 0, sizeof *out);     /* nothing half-loaded; failed, never "no rules" */
        out->failed = 1;
        out->fail_line = bad_line;
        out->fail_code = code;
        return -1;
    }
    return 0;
}

static void set_file(wfs_rules_t *out, const char *file) {
    size_t n = (file != NULL) ? strlen(file) : 0;
    if (n >= sizeof out->fail_file) {
        n = sizeof out->fail_file - 1;
    }
    if (n > 0) {
        memcpy(out->fail_file, file, n);
    }
    out->fail_file[n] = '\0';
}

int rules_load(const char *file, const char *text, size_t len, wfs_rules_t *out) {
    if (out == NULL) {
        return -1;
    }
    int rc = rules_parse(text, len, out, NULL);
    set_file(out, file);
    return rc;
}

void rules_load_unreadable(const char *file, wfs_rules_t *out) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    out->failed = 1;
    out->fail_code = RULES_ERR_UNREADABLE;
    set_file(out, file);
}

const char *rules_error_text(int code) {
    switch (code) {
    case RULES_OK:            return "ok";
    case RULES_ERR_VERB:      return "unknown rule word; use deny, limit, keep, slow or zone";
    case RULES_ERR_OP:        return "expected move or place";
    case RULES_ERR_COND:      return "bad condition or value";
    case RULES_ERR_SYNTAX:    return "missing or extra words";
    case RULES_ERR_NUMBER:    return "not a number";
    case RULES_ERR_RANGE:     return "number out of range";
    case RULES_ERR_TOO_LONG:  return "line too long";
    case RULES_ERR_TOO_MANY:  return "too many rules";
    case RULES_ERR_CHAR:      return "unexpected character";
    case RULES_ERR_TOO_BIG:   return "rules text too big";
    case RULES_ERR_FORM:      return "value can never match; write it like bench/left";
    case RULES_ERR_UNREADABLE: return "the file could not be read";
    case RULES_ERR_EMPTY:     return "the file holds no rules, so it may have been cut short";
    default:                  return "unknown error";
    }
}

const wfs_rule_t *rules_find_line(const wfs_rules_t *t, uint32_t line) {
    for (uint32_t i = 0; t != NULL && i < t->n; i++) {
        if (t->r[i].line == line) {
            return &t->r[i];
        }
    }
    return NULL;
}
