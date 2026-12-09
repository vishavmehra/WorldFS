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
 * the names the tree keeps for itself at the top level (FS-5) are refused here. A class is a
 * sanitised label, at most WFS_LABEL_MAX characters, though cls has room for a few more. */
static int entry_ok(const wfs_name_entry_t *e) {
    return e->id != 0 && sanitize_name_ok(e->name, WFS_NAME_LEN - 1)
           && !sanitize_is_reserved(e->name) && sanitize_name_ok(e->cls, WFS_LABEL_MAX)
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

static int is_live(const uint32_t *live, size_t n_live, uint32_t id) {
    for (size_t i = 0; live != NULL && i < n_live; i++) {
        if (live[i] == id) {
            return 1;
        }
    }
    return 0;
}

/* may_evict: a full table may drop the oldest entry that is neither user-named (FS-9) nor in
 * live[0..n_live), the ids in the scene now (FS-8: a live object keeps its name). */
static int set_entry(wfs_name_table_t *t, const wfs_name_entry_t *e, const uint32_t *live,
                     size_t n_live, int may_evict) {
    uint32_t i;

    if (t == NULL || e == NULL || !entry_ok(e)) {
        return NAMES_E_PARSE;
    }
    for (i = 0; i < t->n; i++) {
        if (t->e[i].id == e->id) {
            break;
        }
    }
    if (i < t->n && t->e[i].user_named && !e->user_named) {
        return NAMES_E_USERNAMED;              /* a model never overwrites what a person chose */
    }
    if (name_taken(t, e->name, e->id)) {
        return NAMES_E_DUP;
    }
    if (i < t->n) {
        t->e[i] = *e;
        return NAMES_OK;
    }
    if (t->n == WFS_NAMES_MAX) {
        if (!may_evict) {
            return NAMES_E_FULL;
        }
        for (i = 0; i < t->n && (t->e[i].user_named || is_live(live, n_live, t->e[i].id)); i++) {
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

int names_set(wfs_name_table_t *t, const wfs_name_entry_t *e) {
    return set_entry(t, e, NULL, 0, 0);
}

int names_set_live(wfs_name_table_t *t, const wfs_name_entry_t *e, const uint32_t *live,
                   size_t n_live) {
    return set_entry(t, e, live, n_live, 1);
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

int names_make_name_in(const wfs_name_table_t *t, uint32_t id, const char *label,
                       size_t label_len, const char *cls, const wfs_place_t *places,
                       uint32_t n_places, uint32_t parent_id, char *out) {
    const char *held[WFS_NAMES_MAX + WFS_MAX_PLACES];
    size_t n = 0;

    if (t == NULL || out == NULL || t->n > WFS_NAMES_MAX) {
        return NAMES_E_ARG;
    }
    for (uint32_t i = 0; i < t->n; i++) {
        if (t->e[i].id != id) {
            held[n++] = t->e[i].name;
        }
    }
    /* resolve lets a place or zone beat an object of the same name in one directory (SEC-81), so
     * such a name is as good as taken. The shared block is not trusted to end a name with NUL. */
    for (uint32_t i = 0; places != NULL && i < n_places && i < WFS_MAX_PLACES; i++) {
        if (places[i].parent_id == parent_id
            && memchr(places[i].name, '\0', WFS_NAME_LEN) != NULL) {
            held[n++] = places[i].name;
        }
    }
    return sanitize_make_name(label, label_len, cls, held, n, out) == 0 ? NAMES_OK : NAMES_E_ARG;
}

int names_make_name(const wfs_name_table_t *t, uint32_t id, const char *label, size_t label_len,
                    const char *cls, char *out) {
    return names_make_name_in(t, id, label, label_len, cls, NULL, 0, 0, out);
}

/* ---- deterministic names at boot --------------------------------------------------------- */

uint32_t names_place_rank(const wfs_place_t *places, uint32_t n, uint32_t parent_id) {
    for (uint32_t i = 0; places != NULL && parent_id != 0 && i < n; i++) {
        if (places[i].id == parent_id) {
            return i;
        }
    }
    return NAMES_NO_PLACE;
}

/* The row of a y: floor(y / WFS_NAMES_ROW_M), clamped, NaN last. No libm. */
static int64_t row_of(double y) {
    if (y != y) {
        return INT64_MAX;
    }
    y = y > 1e6 ? 1e6 : (y < -1e6 ? -1e6 : y);
    double q = y / WFS_NAMES_ROW_M;
    int64_t r = (int64_t)q;
    return (double)r > q ? r - 1 : r;
}

static double x_key(double x) {
    return x != x ? 1e300 : x;
}

/* a comes before b in the boot batch: place, row, x, id. */
static int batch_before(const names_cand_t *a, const names_cand_t *b) {
    int64_t ra = row_of(a->y), rb = row_of(b->y);

    if (a->place_rank != b->place_rank) {
        return a->place_rank < b->place_rank;
    }
    if (ra != rb) {
        return ra < rb;
    }
    if (x_key(a->x) != x_key(b->x)) {
        return x_key(a->x) < x_key(b->x);
    }
    return a->id < b->id;
}

/* a comes before b among the late ones: confirmation order, then id. */
static int late_before(const names_cand_t *a, const names_cand_t *b) {
    return a->confirmed_ns != b->confirmed_ns ? a->confirmed_ns < b->confirmed_ns : a->id < b->id;
}

static int name_one(wfs_name_table_t *t, const names_cand_t *c, const wfs_place_t *places,
                    uint32_t n_places, const uint32_t *live, size_t n_live, uint32_t uid,
                    uint32_t gid, uint32_t mode) {
    wfs_name_entry_t e;
    const char *cls = c->cls != NULL ? c->cls : "";
    uint32_t parent = places != NULL && c->place_rank < n_places ? places[c->place_rank].id : 0;

    memset(&e, 0, sizeof e);
    e.id = c->id;
    e.uid = uid;
    e.gid = gid;
    e.mode = mode;
    if (names_make_name_in(t, c->id, cls, strlen(cls), NULL, places, n_places, parent, e.name)
        != NAMES_OK) {
        return NAMES_E_ARG;
    }
    if (sanitize_label(cls, strlen(cls), e.cls, sizeof e.cls) == 0) {
        snprintf(e.cls, sizeof e.cls, "unknown");
    }
    return names_set_live(t, &e, live, n_live);
}

int names_assign(wfs_name_table_t *t, const names_cand_t *c, size_t n, const wfs_place_t *places,
                 uint32_t n_places, uint64_t start_ns, uint64_t now_ns, uint32_t uid,
                 uint32_t gid, uint32_t mode) {
    uint8_t done[WFS_MAX_OBJECTS];
    uint32_t live[WFS_MAX_OBJECTS];
    uint64_t span = (uint64_t)WFS_NAMES_SETTLE_MS * 1000000ULL;
    uint64_t end = start_ns > UINT64_MAX - span ? UINT64_MAX : start_ns + span;
    int named = 0;

    if (t == NULL || (c == NULL && n > 0) || n > WFS_MAX_OBJECTS) {
        return NAMES_E_ARG;
    }
    for (size_t i = 0; i < n; i++) {
        done[i] = names_find(t, c[i].id) != NULL;
        live[i] = c[i].id;
    }
    for (int late = 0; late < 2; late++) {
        if (!late && now_ns < end) {
            continue;                           /* the boot batch waits for its window */
        }
        for (;;) {
            size_t best = n;

            for (size_t i = 0; i < n; i++) {
                if (done[i] || c[i].confirmed_ns > now_ns ||
                    (c[i].confirmed_ns >= end) != (late != 0)) {
                    continue;
                }
                if (best == n || (late ? late_before(&c[i], &c[best])
                                       : batch_before(&c[i], &c[best]))) {
                    best = i;
                }
            }
            if (best == n) {
                break;
            }
            done[best] = 1;
            int rc = name_one(t, &c[best], places, n_places, live, n, uid, gid, mode);
            if (rc != NAMES_OK) {
                return rc;
            }
            named++;
        }
    }
    return named;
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
