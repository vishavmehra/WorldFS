/* qnx/tree/links_io.c -- the link table as text, for the restart (pure; see links.h, FS-118). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links.h"
#include "../eyes/sanitize.h"

#define LINK_LINE_MAX (WFS_LINKS_PATH_MAX + 160)   /* the head of a line is at most 140 bytes */
#define TOK_MAX       7                            /* link <name> dir target uid gid path     */
#define NUM_MAX       32

enum { K_DIR = 1, K_TARGET = 2, K_UID = 4, K_GID = 8, K_PATH = 16 };

typedef struct {
    const char *s;
    size_t      n;
} tok_t;

static int is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

/* Words of one line; a '#' at the start of a word starts a comment. -1 for more than max. */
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

static int parse_uint(const tok_t *t, uint32_t *out) {
    char buf[NUM_MAX], *end = NULL;
    unsigned long long v;      /* 64 bits everywhere: unsigned long is 32 on some hosts */

    if (t->n == 0 || t->n >= sizeof buf || t->s[0] < '0' || t->s[0] > '9') {
        return 0;                                          /* no sign, no space */
    }
    memcpy(buf, t->s, t->n);
    buf[t->n] = '\0';
    v = strtoull(buf, &end, 10);
    *out = (uint32_t)v;
    return end == buf + t->n && v <= UINT32_MAX;
}

static int name_ok(const char *name, size_t len) {
    char buf[WFS_NAME_LEN];

    if (len == 0 || len >= sizeof buf) {
        return 0;
    }
    memcpy(buf, name, len);
    buf[len] = '\0';
    return sanitize_name_ok(buf, sizeof buf - 1);
}

/* "/world/" then FS-6 names joined by one "/"; the first may be lost+found (links_target_path
 * gives that for an object nothing supports). */
static int path_ok(const char *p, size_t len) {
    static const char top[] = "/world/", lost[] = "lost+found/";
    size_t i = sizeof top - 1;

    if (len >= WFS_LINKS_PATH_MAX || len <= i || p[len - 1] == '/' || memcmp(p, top, i) != 0) {
        return 0;
    }
    if (len > i + sizeof lost - 1 && memcmp(p + i, lost, sizeof lost - 1) == 0) {
        i += sizeof lost - 1;
    }
    while (i < len) {
        size_t j = i;
        while (j < len && p[j] != '/') {
            j++;
        }
        if (!name_ok(p + i, j - i)) {
            return 0;
        }
        i = j + 1;
    }
    return 1;
}

/* ---- parse ------------------------------------------------------------------------------ */

static const char *apply_key(wfs_link_t *l, unsigned *seen, const tok_t *kv) {
    const char *eq = memchr(kv->s, '=', kv->n);
    tok_t key, val;
    uint32_t *num = NULL;
    unsigned bit;

    if (eq == NULL) {
        return "expected key=value";
    }
    key.s = kv->s, key.n = (size_t)(eq - kv->s);
    val.s = eq + 1, val.n = kv->n - key.n - 1;
    if (tok_is(&key, "dir")) {
        bit = K_DIR, num = &l->dir_id;
    } else if (tok_is(&key, "target")) {
        bit = K_TARGET, num = &l->target_id;
    } else if (tok_is(&key, "uid")) {
        bit = K_UID, num = &l->uid;
    } else if (tok_is(&key, "gid")) {
        bit = K_GID, num = &l->gid;
    } else if (tok_is(&key, "path")) {
        bit = K_PATH;
    } else {
        return "unknown key";
    }
    if ((*seen & bit) != 0) {
        return "a key is repeated";
    }
    *seen |= bit;
    if (num != NULL) {
        return parse_uint(&val, num) ? NULL : "a number is bad";
    }
    if (!path_ok(val.s, val.n)) {
        return "the path is bad";
    }
    memcpy(l->last_path, val.s, val.n);
    l->last_path[val.n] = '\0';
    return NULL;
}

/* One line into lk->e[*n]. NULL if fine (a blank line adds nothing), else why not. */
static const char *parse_line(const char *line, size_t len, wfs_links_t *lk, int *n) {
    tok_t tok[TOK_MAX];
    wfs_link_t l;
    unsigned seen = 0;
    const char *e;
    int k = split_line(line, len, tok, TOK_MAX);

    if (k == 0) {
        return NULL;
    }
    if (k < 4 || !tok_is(&tok[0], "link")) {
        return "expected: link <name> dir=<id> target=<id>";
    }
    memset(&l, 0, sizeof l);
    if (!name_ok(tok[1].s, tok[1].n)) {
        return "the link name is not a valid name";
    }
    memcpy(l.name, tok[1].s, tok[1].n);
    for (int i = 2; i < k; i++) {
        if ((e = apply_key(&l, &seen, &tok[i])) != NULL) {
            return e;
        }
    }
    if ((seen & (K_DIR | K_TARGET)) != (K_DIR | K_TARGET) || l.dir_id == 0 || l.target_id == 0) {
        return "dir= and target= are required and above 0";
    }
    for (int i = 0; i < *n; i++) {
        if (lk->e[i].dir_id == l.dir_id && strcmp(lk->e[i].name, l.name) == 0) {
            return "the same link twice";
        }
    }
    if (*n == WFS_LINKS_MAX) {
        return "too many links";
    }
    lk->e[(*n)++] = l;
    return NULL;
}

static int fault(wfs_links_t *lk, char *err, size_t err_sz, int lineno, const char *what) {
    links_init(lk);
    if (err != NULL && err_sz > 0) {
        if (lineno > 0) {
            snprintf(err, err_sz, "line %d: %s", lineno, what);
        } else {
            snprintf(err, err_sz, "%s", what);
        }
    }
    return -1;
}

int links_parse(const char *text, size_t len, wfs_links_t *lk, char *err, size_t err_sz) {
    int n = 0, lineno = 0;
    size_t pos = 0;

    if (err != NULL && err_sz > 0) {
        err[0] = '\0';
    }
    if (lk == NULL || (text == NULL && len > 0)) {
        return -1;
    }
    links_init(lk);
    if (len > 0 && memchr(text, '\0', len) != NULL) {
        return fault(lk, err, err_sz, 0, "the file holds a NUL byte");
    }
    while (pos < len) {
        size_t eol = pos;
        const char *e;

        while (eol < len && text[eol] != '\n') {
            eol++;
        }
        lineno++;
        if (eol - pos > LINK_LINE_MAX) {
            return fault(lk, err, err_sz, lineno, "the line is too long");
        }
        e = parse_line(text + pos, eol - pos, lk, &n);
        if (e != NULL) {
            return fault(lk, err, err_sz, lineno, e);
        }
        pos = eol + 1;
    }
    return n;
}

/* ---- format ----------------------------------------------------------------------------- */

/* 1 if the slot would read back the same: clean name and path, ids above 0. */
static int slot_ok(const wfs_link_t *l) {
    const char *nul = memchr(l->name, '\0', sizeof l->name);
    const char *pnul = memchr(l->last_path, '\0', sizeof l->last_path);

    if (nul == NULL || pnul == NULL || l->target_id == 0) {
        return 0;
    }
    return name_ok(l->name, (size_t)(nul - l->name))
           && (pnul == l->last_path || path_ok(l->last_path, (size_t)(pnul - l->last_path)));
}

int links_format(const wfs_links_t *lk, char *buf, size_t cap) {
    size_t used = 0;

    if (lk == NULL || buf == NULL || cap == 0) {
        return -1;
    }
    buf[0] = '\0';
    for (int i = 0; i < WFS_LINKS_MAX; i++) {
        const wfs_link_t *l = &lk->e[i];
        int w;

        if (l->dir_id == 0) {
            continue;
        }
        w = -1;
        if (slot_ok(l)) {
            w = snprintf(buf + used, cap - used, "link %s dir=%u target=%u uid=%u gid=%u%s%s\n",
                         l->name, (unsigned)l->dir_id, (unsigned)l->target_id,
                         (unsigned)l->uid, (unsigned)l->gid,
                         l->last_path[0] != '\0' ? " path=" : "", l->last_path);
        }
        if (w < 0 || (size_t)w >= cap - used) {
            buf[0] = '\0';
            return -1;
        }
        used += (size_t)w;
    }
    return (int)used;
}
