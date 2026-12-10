/* qnx/whatif/commit_text.c -- a commit plan as the text of .wfs/commit and .wfs/restore (see
 * commit.h). Pure logic. */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "commit.h"

typedef struct {
    char   *buf;
    size_t  n;
    size_t  len;
    int     bad;                    /* something did not fit */
} out_t;

static void put(out_t *o, const char *fmt, ...) {
    va_list ap;
    int w;
    if (o->bad) {
        return;
    }
    va_start(ap, fmt);
    w = vsnprintf(o->buf + o->len, o->n - o->len, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= o->n - o->len) {
        o->bad = 1;
        return;
    }
    o->len += (size_t)w;
}

/* The standard text of the errnos a plan can end in. PLACEHOLDER: the glibc wording, which is also
 * the one content.md 6.5 shows for EFBIG; the QNX libc's wording is not checked. A shared table
 * belongs next to wfs_errno_name() in errmap.h. */
static const char *errno_text(int err) {
    static const struct { int v; const char *t; } tab[] = {
        {EPERM, "Operation not permitted"}, {ENOENT, "No such file or directory"},
        {EIO, "Input/output error"}, {EACCES, "Permission denied"},
        {EBUSY, "Device or resource busy"}, {EEXIST, "File exists"},
        {EINVAL, "Invalid argument"}, {EFBIG, "File too large"},
        {ENOSPC, "No space left on device"}, {EROFS, "Read-only file system"},
        {ERANGE, "Numerical result out of range"}, {ENOTEMPTY, "Directory not empty"},
        {EHOSTUNREACH, "No route to host"}, {ESTALE, "Stale file handle"},
        {ECANCELED, "Operation canceled"}};
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        if (tab[i].v == err) {
            return tab[i].t;
        }
    }
    return "Unknown error";
}

static void put_header(out_t *o, const wfs_commit_plan_t *p, const char *title) {
    if (p->n_wanted == 0) {
        put(o, "%s: nothing to do\n", title);
    } else {
        put(o, "%s: %u %s\n", title, (unsigned)p->n_wanted, p->n_wanted == 1 ? "move" : "moves");
    }
}

static void put_skipped(out_t *o, const wfs_commit_plan_t *p) {
    if (p->n_missing > 0) {
        put(o, "skipped   %u %s no longer in the world\n", (unsigned)p->n_missing,
            p->n_missing == 1 ? "object" : "objects");
    }
    if (p->n_no_place > 0) {
        put(o, "skipped   %u %s whose place is gone\n", (unsigned)p->n_no_place,
            p->n_no_place == 1 ? "object" : "objects");
    }
}

int commit_format(const wfs_commit_plan_t *p, const char *title, char *buf, size_t n) {
    out_t o = {buf, n, 0, 0};
    if (p == NULL || title == NULL || buf == NULL || n == 0) {
        return -1;
    }
    buf[0] = '\0';
    put_header(&o, p, title);
    for (uint32_t i = 0; i < p->n_steps && i < WFS_COMMIT_MAX_STEPS; i++) {
        put(&o, "%u. mv %s %s\n", (unsigned)(i + 1), p->step[i].src, p->step[i].dst);
    }
    put_skipped(&o, p);
    if (p->err == 0) {
        put(&o, "would succeed\n");
        if (p->duration_s > 0.0) {
            put(&o, "duration  about %.1f s\n", p->duration_s);
        }
    } else {
        put(&o, "would be refused: %s\n", errno_text(p->err));
        if (p->why[0] != '\0') {                          /* its own newline, content.md 4.1 */
            size_t wl = strnlen(p->why, sizeof p->why);
            put(&o, "%s%s", p->why, p->why[wl - 1] == '\n' ? "" : "\n");
        }
    }
    if (o.bad) {
        return -1;
    }
    return (int)o.len;
}
