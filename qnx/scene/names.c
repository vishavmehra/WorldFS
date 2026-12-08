/* qnx/scene/names.c -- the persistent name table (see names.h). Plain C stdio. */
#include "names.h"

#include <stdio.h>
#include <string.h>

#include "../eyes/sanitize.h"

#define HEADER "# id  name       class     uid  gid  mode  user_named\n"
#define LINE_MAX_BYTES 255
#define FIELDS 7

void names_init(wfs_name_table_t *t) {
    memset(t, 0, sizeof *t);
}

const wfs_name_entry_t *names_find(const wfs_name_table_t *t, uint32_t id) {
    for (uint32_t i = 0; id != 0 && i < t->n; i++) {
        if (t->e[i].id == id) {
            return &t->e[i];
        }
    }
    return NULL;
}

/* A hostile or damaged entry never gets in: same rules for a line and for names_set. The name
 * pattern (FS-6) already refuses empty, "." and ".." and any name that starts with '.' (FS-10);
 * the names the tree keeps for itself at the top level (FS-5) are refused here. */
static int entry_ok(const wfs_name_entry_t *e) {
    return e->id != 0 && sanitize_name_ok(e->name, WFS_NAME_LEN - 1)
           && !sanitize_is_reserved(e->name) && sanitize_name_ok(e->cls, WFS_CLASS_LEN - 1)
           && e->mode <= 07777u && e->user_named <= 1;
}

/* 1 if an identity other than id holds name. Names are unique in the whole world (FS-7). */
static int name_taken(const wfs_name_table_t *t, const char *name, uint32_t id) {
    for (uint32_t i = 0; i < t->n; i++) {
        if (t->e[i].id != id && strcmp(t->e[i].name, name) == 0) {
            return 1;
        }
    }
    return 0;
}

int names_set(wfs_name_table_t *t, const wfs_name_entry_t *e) {
    uint32_t i;

    if (t == NULL || e == NULL || !entry_ok(e)) {
        return NAMES_E_PARSE;
    }
    if (name_taken(t, e->name, e->id)) {
        return NAMES_E_DUP;
    }
    for (i = 0; i < t->n; i++) {
        if (t->e[i].id == e->id) {
            t->e[i] = *e;
            return NAMES_OK;
        }
    }
    if (t->n == WFS_NAMES_MAX) {
        for (i = 0; i < t->n && t->e[i].user_named; i++) {
        }
        if (i == t->n) {
            return NAMES_E_FULL;
        }
        memmove(&t->e[i], &t->e[i + 1], (t->n - i - 1) * sizeof t->e[0]);
        t->n--;
    }
    t->e[t->n++] = *e;
    return NAMES_OK;
}

/* ---- parse ------------------------------------------------------------------------------ */

/* Digits in the given base only, no sign, no overflow past max. */
static int parse_num(const char *s, unsigned base, uint32_t max, uint32_t *out) {
    uint64_t v = 0;

    if (*s == '\0') {
        return 0;
    }
    for (; *s != '\0'; s++) {
        unsigned d = (unsigned)(*s - '0');
        if (*s < '0' || d >= base) {
            return 0;
        }
        v = v * base + d;
        if (v > max) {
            return 0;
        }
    }
    *out = (uint32_t)v;
    return 1;
}

static size_t copy_str(char *dst, size_t cap, const char *src) {
    size_t n = strlen(src);
    if (n >= cap) {
        return 0;
    }
    memcpy(dst, src, n + 1);
    return n;
}

static int parse_line(char *line, wfs_name_entry_t *e) {
    char *tok[FIELDS + 1];
    int n = 0;
    uint32_t v;

    for (char *p = line; *p != '\0';) {
        while (*p == ' ' || *p == '\t' || *p == '\r') {
            *p++ = '\0';
        }
        if (*p == '\0') {
            break;
        }
        if (n == FIELDS) {
            return 0;                         /* too many fields */
        }
        tok[n++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r') {
            p++;
        }
    }
    if (n != FIELDS) {
        return 0;
    }
    memset(e, 0, sizeof *e);
    if (!parse_num(tok[0], 10, UINT32_MAX, &e->id) || !parse_num(tok[3], 10, UINT32_MAX, &e->uid)
        || !parse_num(tok[4], 10, UINT32_MAX, &e->gid) || !parse_num(tok[5], 8, 07777u, &e->mode)
        || !parse_num(tok[6], 10, 1, &v)) {
        return 0;
    }
    e->user_named = (uint8_t)v;
    if (copy_str(e->name, sizeof e->name, tok[1]) == 0
        || copy_str(e->cls, sizeof e->cls, tok[2]) == 0) {
        return 0;
    }
    return entry_ok(e);
}

int names_parse(wfs_name_table_t *t, const char *text, size_t len, int *err_line) {
    size_t pos = 0;
    int lineno = 0;

    if (t == NULL || (text == NULL && len > 0)) {
        return NAMES_E_ARG;
    }
    names_init(t);
    while (pos < len) {
        char line[LINE_MAX_BYTES + 1];
        size_t end = pos, n;
        wfs_name_entry_t e;

        while (end < len && text[end] != '\n') {
            end++;
        }
        n = end - pos;
        lineno++;
        if (n > LINE_MAX_BYTES) {
            goto bad;
        }
        memcpy(line, text + pos, n);
        line[n] = '\0';
        pos = end < len ? end + 1 : end;
        if (memchr(line, '\0', n) != NULL) {
            goto bad;                         /* a NUL inside a line */
        }
        char *p = line;
        while (*p == ' ' || *p == '\t' || *p == '\r') {
            p++;
        }
        if (*p == '\0' || *p == '#') {
            continue;
        }
        if (!parse_line(line, &e) || names_find(t, e.id) != NULL || name_taken(t, e.name, e.id)
            || t->n == WFS_NAMES_MAX) {
            goto bad;               /* malformed, a repeated id or name, or too many */
        }
        t->e[t->n++] = e;
    }
    return (int)t->n;
bad:
    names_init(t);
    if (err_line != NULL) {
        *err_line = lineno;
    }
    return NAMES_E_PARSE;
}

int names_make_name(const wfs_name_table_t *t, uint32_t id, const char *label, size_t label_len,
                    const char *cls, char *out) {
    const char *held[WFS_NAMES_MAX];
    size_t n = 0;

    if (t == NULL || out == NULL || t->n > WFS_NAMES_MAX) {
        return NAMES_E_ARG;
    }
    for (uint32_t i = 0; i < t->n; i++) {
        if (t->e[i].id != id) {
            held[n++] = t->e[i].name;
        }
    }
    return sanitize_make_name(label, label_len, cls, held, n, out) == 0 ? NAMES_OK : NAMES_E_ARG;
}

/* ---- format, save, load ------------------------------------------------------------------ */

int names_format(const wfs_name_table_t *t, char *buf, size_t n) {
    size_t used = sizeof HEADER - 1;

    if (t == NULL || buf == NULL || n < used + 1) {
        return -1;
    }
    memcpy(buf, HEADER, used + 1);
    for (uint32_t i = 0; i < t->n; i++) {
        const wfs_name_entry_t *e = &t->e[i];
        int k = snprintf(buf + used, n - used, "%-5u %-10s %-9s %-4u %-4u %04o  %d\n",
                         (unsigned)e->id, e->name, e->cls, (unsigned)e->uid, (unsigned)e->gid,
                         (unsigned)e->mode, e->user_named);
        if (k < 0 || (size_t)k >= n - used) {
            buf[0] = '\0';
            return -1;
        }
        used += (size_t)k;
    }
    return (int)used;
}

int names_save(const wfs_name_table_t *t, const char *path) {
    char text[WFS_NAMES_FILE_MAX];
    char tmp[512];
    int len;
    FILE *f;

    if (t == NULL || path == NULL || strlen(path) + 5 > sizeof tmp) {
        return NAMES_E_ARG;
    }
    len = names_format(t, text, sizeof text);
    if (len < 0) {
        return NAMES_E_ARG;
    }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = fopen(tmp, "wb");
    if (f == NULL) {
        return NAMES_E_IO;
    }
    /* ponytail: no fsync; the table is rewritten every WFS_NAMETABLE_SAVE_S anyway. */
    if (fwrite(text, 1, (size_t)len, f) != (size_t)len || fflush(f) != 0 || fclose(f) != 0) {
        remove(tmp);
        return NAMES_E_IO;
    }
#ifdef _WIN32
    remove(path);       /* host-only, not atomic: rename() onto an existing file fails here */
#endif
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return NAMES_E_IO;
    }
    return NAMES_OK;
}

int names_load(wfs_name_table_t *t, const char *path, int *err_line) {
    char text[WFS_NAMES_FILE_MAX];
    size_t n;
    FILE *f;
    int rc;

    if (t == NULL || path == NULL) {
        return NAMES_E_ARG;
    }
    names_init(t);
    f = fopen(path, "rb");
    if (f == NULL) {
        return NAMES_NOFILE;
    }
    n = fread(text, 1, sizeof text, f);
    rc = ferror(f) ? NAMES_E_IO : (n == sizeof text && fgetc(f) != EOF ? NAMES_E_ARG : NAMES_OK);
    fclose(f);
    if (rc != NAMES_OK) {
        return rc;
    }
    rc = names_parse(t, text, n, err_line);
    return rc < 0 ? rc : NAMES_OK;
}
