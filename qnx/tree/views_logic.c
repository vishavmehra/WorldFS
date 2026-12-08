/* qnx/tree/views_logic.c -- by-class and by-color views (pure; see views_logic.h). */
#include "views_logic.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../eyes/sanitize.h"

#define CHAIN_MAX 16   /* deepest nesting a path may have; the scene holds 96 nodes in all */

const char *const views_color_words[VIEWS_N_COLORS] = {
    "black", "white", "grey", "red", "orange", "yellow", "green", "blue", "purple", "pink", "brown",
};

int views_color_ok(const char *word) {
    for (int i = 0; word != NULL && i < VIEWS_N_COLORS; i++) {
        if (strcmp(word, views_color_words[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Table of refusals. FS-89 says create, rename and unlink inside a view fail with EROFS; FS-25,
 * FS-29, FS-37 and FS-62 name mkdir, rmdir, chmod and unlink-of-a-view-entry and say EPERM.
 * The spec contradicts itself on unlink and mkdir. Rule used: the clause that names the exact
 * call wins, FS-89 covers the rest. Flip one row to change it. */
static const int op_errno[VOP_COUNT] = {
    [VOP_CREATE]      = EROFS,   /* FS-89 (over FS-63, FS-64: those speak of /world in general) */
    [VOP_SYMLINK]     = EROFS,   /* FS-89 (FS-67 allows links only where the caller can write)  */
    [VOP_MKDIR]       = EPERM,   /* FS-25; contradicts FS-89 */
    [VOP_RMDIR]       = EPERM,   /* FS-29 */
    [VOP_LINK]        = EMLINK,  /* FS-65, FS-93: no hard link anywhere */
    [VOP_RENAME_FROM] = EROFS,   /* FS-89 */
    [VOP_RENAME_INTO] = EROFS,   /* FS-89 (over FS-54, which would say ENOTDIR) */
    [VOP_UNLINK]      = EPERM,   /* FS-62; contradicts FS-89 */
    [VOP_CHMOD]       = EPERM,   /* FS-37 */
    [VOP_CHOWN]       = EPERM,   /* spec silent: chown on a view; FS-38's EPERM used */
};

int views_op_errno(views_op_e op) {
    return (unsigned)op < VOP_COUNT ? op_errno[op] : EINVAL;
}

/* ---- membership ------------------------------------------------------------------------- */

static int count_of(const wfs_scene_t *sc) {
    return sc->n_objects > WFS_MAX_OBJECTS ? WFS_MAX_OBJECTS : (int)sc->n_objects;
}

static int is_view(int view) {
    return view == RES_VIEW_CLASS || view == RES_VIEW_COLOR;
}

/* The group object i is in, or NULL if it is in none (lost, or a word that is not safe). */
static const char *group_of(const wfs_scene_t *sc, int i, int view, const char *const *colors) {
    const wfs_object_t *o = &sc->objects[i];

    if (o->state == ST_LOST) {
        return NULL;
    }
    if (view == RES_VIEW_CLASS) {
        return sanitize_name_ok(o->cls, WFS_CLASS_LEN - 1) ? o->cls : NULL;
    }
    return colors != NULL && views_color_ok(colors[i]) ? colors[i] : NULL;
}

int views_groups(const wfs_scene_t *sc, int view, const char *const *colors,
                 const char **out, int max) {
    int n = 0;

    if (sc == NULL || out == NULL || max < 0 || !is_view(view)) {
        return -1;
    }
    for (int i = 0; i < count_of(sc); i++) {
        const char *g = group_of(sc, i, view, colors);
        int at = 0;

        while (g != NULL && at < n && strcmp(out[at], g) < 0) {
            at++;
        }
        if (g == NULL || (at < n && strcmp(out[at], g) == 0)) {
            continue;                       /* none, or a repeat */
        }
        if (n == max) {                     /* full: keep the first max in sorted order */
            if (at >= n) {
                continue;
            }
            n--;
        }
        memmove(&out[at + 1], &out[at], (size_t)(n - at) * sizeof out[0]);
        out[at] = g;
        n++;
    }
    return n;
}

int views_entries(const wfs_scene_t *sc, int view, const char *group, const char *const *colors,
                  int *idx_out, int max) {
    int n = 0;

    if (sc == NULL || group == NULL || idx_out == NULL || max < 0 || !is_view(view)) {
        return -1;
    }
    for (int i = 0; i < count_of(sc); i++) {
        const char *g = group_of(sc, i, view, colors);
        const wfs_object_t *o = &sc->objects[i];
        int at = 0;

        if (g == NULL || strcmp(g, group) != 0 || !sanitize_name_ok(o->name, WFS_NAME_LEN - 1)) {
            continue;
        }
        for (; at < n; at++) {              /* by name; the id breaks a tie so order is fixed */
            const wfs_object_t *p = &sc->objects[idx_out[at]];
            int c = strcmp(p->name, o->name);
            if (c > 0 || (c == 0 && p->id > o->id)) {
                break;
            }
        }
        if (n == max) {                     /* full: keep the first max in sorted order */
            if (at >= n) {
                continue;
            }
            n--;
        }
        memmove(&idx_out[at + 1], &idx_out[at], (size_t)(n - at) * sizeof idx_out[0]);
        idx_out[at] = i;
        n++;
    }
    return n;
}

/* ---- the link target -------------------------------------------------------------------- */

typedef struct {
    const char *name;
    uint32_t    up;         /* id of what holds it; 0 = the root            */
    int         is_place;
    int         lost;       /* an object the tree has dropped               */
} holder_t;

/* The place or object with this id. Returns 1 if there is one. */
static int find_holder(const wfs_scene_t *sc, uint32_t id, holder_t *h) {
    for (uint32_t i = 0; i < sc->n_places && i < WFS_MAX_PLACES; i++) {
        if (sc->places[i].id == id) {
            h->name = sc->places[i].name;
            h->up = sc->places[i].parent_id;
            h->is_place = 1;
            h->lost = 0;
            return 1;
        }
    }
    for (int i = 0; i < count_of(sc); i++) {
        if (sc->objects[i].id == id) {
            h->name = sc->objects[i].name;
            h->up = sc->objects[i].parent_id;
            h->is_place = 0;
            h->lost = sc->objects[i].state == ST_LOST;
            return 1;
        }
    }
    return 0;
}

/* Appends "/" and name; 0 if it does not fit. */
static int append(char *out, size_t n, size_t *used, const char *name) {
    int k = snprintf(out + *used, n - *used, "/%s", name);
    if (k < 0 || (size_t)k >= n - *used) {
        return 0;
    }
    *used += (size_t)k;
    return 1;
}

int views_target(const wfs_scene_t *sc, int idx, char *out, size_t n) {
    const char *chain[CHAIN_MAX];
    int depth = 0, in_lostfound = 0, is_object = 1;
    uint32_t up;
    size_t used = 0;

    if (out == NULL || n == 0) {
        return -1;
    }
    out[0] = '\0';
    if (sc == NULL || idx < 0 || idx >= count_of(sc) || sc->objects[idx].state == ST_LOST) {
        return -1;
    }
    chain[depth++] = sc->objects[idx].name;
    up = sc->objects[idx].parent_id;
    for (;;) {                              /* climb until something has no known holder */
        holder_t h;

        if (up == 0 || !find_holder(sc, up, &h)) {
            if (up != 0 && !is_object) {
                return -1;                  /* a place whose holder is unknown is unreachable */
            }
            in_lostfound = is_object;       /* an object nothing supports (resolve_in_lostfound) */
            break;
        }
        if (h.lost || depth == CHAIN_MAX) {
            return -1;                      /* a lost container, a loop, or too deep */
        }
        chain[depth++] = h.name;
        up = h.up;
        is_object = !h.is_place;
    }
    used = (size_t)snprintf(out, n, "/world");
    if (used >= n || (in_lostfound && !append(out, n, &used, "lost+found"))) {
        out[0] = '\0';
        return -1;
    }
    for (int i = depth - 1; i >= 0; i--) {
        /* nothing with a '/' or ".." in it may reach a link target */
        if (!sanitize_name_ok(chain[i], WFS_NAME_LEN - 1) || !append(out, n, &used, chain[i])) {
            out[0] = '\0';
            return -1;
        }
    }
    return (int)used;
}
