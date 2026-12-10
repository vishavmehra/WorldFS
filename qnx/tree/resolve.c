/* qnx/tree/resolve.c -- path to typed node over one scene snapshot (pure; see resolve.h). */
#include "resolve.h"

#include <errno.h>
#include <string.h>

#include "../eyes/color.h"

#define DEPTH_MAX 64    /* a path can only go as deep as the scene's 96 nodes allow */

typedef struct {
    res_kind_e kind;
    uint32_t   id;
    uint32_t   parent_id;
    int        idx;
    int        is_place;
    int        sub;            /* prop_id_e or res_ctl_e */
    int        view;
    char       group[WFS_CLASS_LEN];
} node_t;

static const struct { const char *name; uint32_t mode; } ctl_table[CTL_COUNT] = {
    [CTL_STATUS] = { "status", 0444 }, [CTL_MODE]   = { "mode",   0664 },
    [CTL_ESTOP]  = { "estop",  0666 }, [CTL_WHY]    = { "why",    0444 },
    [CTL_PLAN]   = { "plan",   0666 }, [CTL_RULES]  = { "rules",  0664 },
    [CTL_EVENTS] = { "events", 0444 }, [CTL_LOG]    = { "log",    0440 },
    [CTL_TIMING] = { "timing", 0444 }, [CTL_VERSION] = { "version", 0444 },
};

const char *resolve_ctl_name(res_ctl_e ctl) {
    return (unsigned)ctl < CTL_COUNT ? ctl_table[ctl].name : NULL;
}

uint32_t resolve_ctl_mode(res_ctl_e ctl) {
    return (unsigned)ctl < CTL_COUNT ? ctl_table[ctl].mode : 0;
}

/* ---- scene access: counts come from shared memory, so clamp them ------------------------- */

static int np(const wfs_scene_t *sc) {
    return sc->n_places > WFS_MAX_PLACES ? WFS_MAX_PLACES : (int)sc->n_places;
}

static int no(const wfs_scene_t *sc) {
    return sc->n_objects > WFS_MAX_OBJECTS ? WFS_MAX_OBJECTS : (int)sc->n_objects;
}

static size_t len_upto(const char *s, size_t max) {
    size_t n = 0;
    while (n < max && s[n] != '\0') {
        n++;
    }
    return n;
}

static int stored_is(const char *stored, size_t cap, const char *c, size_t len) {
    return len_upto(stored, cap) == len && memcmp(stored, c, len) == 0;
}

static int lit_is(const char *lit, const char *c, size_t len) {
    return strlen(lit) == len && memcmp(lit, c, len) == 0;
}

/* Objects the tree has dropped (state lost) are not there to look up. */
static int visible(const wfs_object_t *o) {
    return o->state != ST_LOST;
}

static int known_id(const wfs_scene_t *sc, uint32_t id) {
    for (int i = 0; id != 0 && i < np(sc); i++) {
        if (sc->places[i].id == id) {
            return 1;
        }
    }
    for (int i = 0; id != 0 && i < no(sc); i++) {
        if (sc->objects[i].id == id) {
            return 1;
        }
    }
    return 0;
}

int resolve_in_lostfound(const wfs_scene_t *sc, int i) {
    return i >= 0 && i < no(sc) && !known_id(sc, sc->objects[i].parent_id);
}

static node_t place_node(const wfs_scene_t *sc, int i) {
    node_t n;
    memset(&n, 0, sizeof n);
    n.kind = RES_PLACE;
    n.id = sc->places[i].id;
    n.parent_id = sc->places[i].parent_id;
    n.idx = i;
    n.is_place = 1;
    return n;
}

static node_t object_node(const wfs_scene_t *sc, int i) {
    node_t n;
    memset(&n, 0, sizeof n);
    n.kind = RES_OBJECT;
    n.id = sc->objects[i].id;
    n.parent_id = sc->objects[i].parent_id;
    n.idx = i;
    return n;
}

static node_t plain_node(res_kind_e kind) {
    node_t n;
    memset(&n, 0, sizeof n);
    n.kind = kind;
    n.idx = -1;
    return n;
}

static perm_owner_t owner_of(const wfs_scene_t *sc, const node_t *n) {
    perm_owner_t o;
    if (n->is_place) {
        o.uid = sc->places[n->idx].uid;
        o.gid = sc->places[n->idx].gid;
        o.mode = sc->places[n->idx].mode & 07777u;
    } else {
        o.uid = sc->objects[n->idx].uid;
        o.gid = sc->objects[n->idx].gid;
        o.mode = sc->objects[n->idx].mode & 07777u;
    }
    return o;
}

/* ---- one step down ---------------------------------------------------------------------- */

static int lookup_in_dir(const wfs_scene_t *sc, const node_t *cur, const char *c, size_t len,
                         node_t *out) {
    if (c[0] == '.' && cur->is_place && cur->idx >= 0 &&
        ((lit_is(".door", c, len) && sc->places[cur->idx].is_container) ||
         lit_is(".power", c, len))) {
        *out = *cur;                                     /* P1-6, P1-7: see RES_SEL_DOOR */
        out->kind = RES_PROPERTY;
        out->parent_id = cur->id;
        out->sub = c[1] == 'd' ? RES_SEL_DOOR : RES_SEL_POWER;
        return 0;
    }
    if (c[0] == '.') {                                   /* FS-10: only properties start so */
        const prop_info_t *p = props_find(c, len);
        unsigned want = cur->is_place ? PROP_ON_PLACE : PROP_ON_OBJECT;
        if (p == NULL || p->scope != want) {
            return ENOENT;
        }
        *out = *cur;
        out->kind = RES_PROPERTY;
        out->parent_id = cur->id;
        out->sub = (int)p->id;
        return 0;
    }
    for (int i = 0; i < np(sc); i++) {
        if (sc->places[i].parent_id == cur->id
            && stored_is(sc->places[i].name, WFS_NAME_LEN, c, len)) {
            *out = place_node(sc, i);
            return 0;
        }
    }
    for (int i = 0; i < no(sc); i++) {
        const wfs_object_t *o = &sc->objects[i];
        if (visible(o) && o->parent_id == cur->id && stored_is(o->name, WFS_NAME_LEN, c, len)) {
            *out = object_node(sc, i);
            return 0;
        }
    }
    return ENOENT;
}

static int lookup_root(const wfs_scene_t *sc, const char *c, size_t len, node_t *out) {
    if (lit_is(".wfs", c, len)) {
        *out = plain_node(RES_CONTROL_DIR);
        return 0;
    }
    if (lit_is("lost+found", c, len)) {
        *out = plain_node(RES_LOSTFOUND);
        return 0;
    }
    if (lit_is("by-class", c, len) || lit_is("by-color", c, len)) {
        *out = plain_node(RES_VIEW_ROOT);
        out->view = c[3] == 'c' && c[4] == 'l' ? RES_VIEW_CLASS : RES_VIEW_COLOR;
        return 0;
    }
    for (int i = 0; i < np(sc); i++) {
        if (sc->places[i].parent_id == 0
            && stored_is(sc->places[i].name, WFS_NAME_LEN, c, len)) {
            *out = place_node(sc, i);
            return 0;
        }
    }
    return ENOENT;
}

static int in_group(const wfs_object_t *o, int view, const char *g, size_t len) {
    if (view == RES_VIEW_CLASS) {
        return stored_is(o->cls, WFS_CLASS_LEN, g, len);
    }
    const char *colour = color_name_rgb(o->color_rgb);
    return strlen(colour) == len && memcmp(colour, g, len) == 0;
}

static int lookup_view(const wfs_scene_t *sc, const node_t *cur, const char *c, size_t len,
                       node_t *out) {
    if (cur->kind == RES_VIEW_ROOT) {                    /* a group exists if an object is in it */
        for (int i = 0; len < WFS_CLASS_LEN && i < no(sc); i++) {
            if (visible(&sc->objects[i]) && in_group(&sc->objects[i], cur->view, c, len)) {
                *out = plain_node(RES_VIEW_GROUP);
                out->view = cur->view;
                memcpy(out->group, c, len);
                out->group[len] = '\0';
                return 0;
            }
        }
        return ENOENT;
    }
    for (int i = 0; i < no(sc); i++) {                   /* RES_VIEW_GROUP: the links */
        const wfs_object_t *o = &sc->objects[i];
        if (visible(o) && stored_is(o->name, WFS_NAME_LEN, c, len)
            && in_group(o, cur->view, cur->group, strlen(cur->group))) {
            *out = object_node(sc, i);
            out->kind = RES_VIEW_ENTRY;
            out->parent_id = 0;
            out->view = cur->view;
            memcpy(out->group, cur->group, sizeof out->group);
            return 0;
        }
    }
    return ENOENT;
}

static int lookup(const wfs_scene_t *sc, const node_t *cur, const char *c, size_t len,
                  node_t *out) {
    switch (cur->kind) {
    case RES_ROOT:
        return lookup_root(sc, c, len, out);
    case RES_PLACE:
    case RES_OBJECT:
        return lookup_in_dir(sc, cur, c, len, out);
    case RES_LOSTFOUND:
        for (int i = 0; i < no(sc); i++) {
            if (visible(&sc->objects[i]) && resolve_in_lostfound(sc, i)
                && stored_is(sc->objects[i].name, WFS_NAME_LEN, c, len)) {
                *out = object_node(sc, i);
                return 0;
            }
        }
        return ENOENT;
    case RES_CONTROL_DIR:
        for (int k = 0; k < CTL_COUNT; k++) {
            if (lit_is(ctl_table[k].name, c, len)) {
                *out = plain_node(RES_CONTROL_FILE);
                out->sub = k;
                return 0;
            }
        }
        return ENOENT;
    case RES_VIEW_ROOT:
    case RES_VIEW_GROUP:
        return lookup_view(sc, cur, c, len, out);
    default:
        return ENOTDIR;                                  /* a property or a control file */
    }
}

/* ---- the walk --------------------------------------------------------------------------- */

static int is_file(res_kind_e k) {
    return k == RES_PROPERTY || k == RES_CONTROL_FILE;
}

static void fill(const node_t *n, wfs_resolved_t *out) {
    memset(out, 0, sizeof *out);
    out->kind = n->kind;
    out->idx = n->idx;
    out->is_place = n->is_place;
    out->view = n->view;
    memcpy(out->group, n->group, sizeof out->group);
    if (n->kind == RES_PLACE || n->kind == RES_OBJECT || n->kind == RES_PROPERTY
        || n->kind == RES_VIEW_ENTRY) {
        out->id = n->id;
        out->parent_id = n->parent_id;
    }
    if (n->kind == RES_PROPERTY) {
        out->prop = (prop_id_e)n->sub;
    } else if (n->kind == RES_CONTROL_FILE) {
        out->ctl = (res_ctl_e)n->sub;
    }
}

/* Start of the last component of path, for resolve_split when a link is in the way. */
static int last_component(const char *path, const char **c, size_t *len) {
    size_t n = strlen(path);
    while (n > 0 && path[n - 1] == '/') {
        n--;
    }
    size_t s = n;
    while (s > 0 && path[s - 1] != '/') {
        s--;
    }
    *c = path + s;
    *len = n - s;
    return *len > 0;
}

static int walk(const wfs_scene_t *sc, const char *path, const wfs_cred_t *cred, int split,
                node_t *result, size_t *rest_off, char *leaf, size_t leaf_sz) {
    node_t st[DEPTH_MAX];
    size_t depth = 1;
    const char *p = path;

    st[0] = plain_node(RES_ROOT);
    *rest_off = 0;
    if (strncmp(p, "/world", 6) == 0 && (p[6] == '/' || p[6] == '\0')) {
        p += 6;
    }
    for (;;) {
        while (*p == '/') {
            p++;
        }
        node_t *cur = &st[depth - 1];
        if (*p == '\0') {
            if (cur->kind == RES_VIEW_ENTRY && p > path && p[-1] == '/') {
                *rest_off = (size_t)(p - path);          /* "link/": the caller follows it */
            } else if (is_file(cur->kind) && !split && p > path && p[-1] == '/') {
                return ENOTDIR;
            }
            break;
        }
        const char *q = p;
        while (*q != '\0' && *q != '/') {
            q++;
        }
        size_t len = (size_t)(q - p);
        int last = 1;
        for (const char *a = q; *a != '\0'; a++) {
            last &= *a == '/';
        }
        if (cur->kind == RES_VIEW_ENTRY) {               /* a link with more path behind it */
            const char *lc;
            size_t ll;
            *rest_off = (size_t)(p - path);
            if (split && last_component(path, &lc, &ll) && ll < leaf_sz) {
                memcpy(leaf, lc, ll);
                leaf[ll] = '\0';
            }
            break;
        }
        int dots = (len == 1 && p[0] == '.') || (len == 2 && p[0] == '.' && p[1] == '.');
        if (split && last) {
            if (dots || len >= leaf_sz) {
                return EINVAL;
            }
            memcpy(leaf, p, len);
            leaf[len] = '\0';
            break;
        }
        if (dots) {
            if (is_file(cur->kind)) {
                return ENOTDIR;
            }
            if (len == 2 && depth > 1) {
                depth--;
            }
            p = q;
            continue;
        }
        if (cred != NULL && (cur->kind == RES_PLACE || cur->kind == RES_OBJECT)) {
            perm_owner_t ow = owner_of(sc, cur);
            int rc = perm_check_cred(cred, &ow, PERM_X);            /* FS-22 */
            if (rc != 0) {
                return rc;
            }
        }
        node_t next;
        int rc = lookup(sc, cur, p, len, &next);
        if (rc != 0 || depth == DEPTH_MAX) {
            return rc != 0 ? rc : ENOENT;
        }
        st[depth++] = next;
        p = q;
    }
    *result = st[depth - 1];
    if (split && is_file(result->kind)) {
        return ENOTDIR;
    }
    if (split && cred != NULL && (result->kind == RES_PLACE || result->kind == RES_OBJECT)) {
        perm_owner_t ow = owner_of(sc, result);
        return perm_check_cred(cred, &ow, PERM_X);   /* the leaf is looked up in the parent */
    }
    return 0;
}

int resolve_path(const wfs_scene_t *sc, const char *path, const wfs_cred_t *cred,
                 wfs_resolved_t *out) {
    node_t n;
    size_t rest = 0;
    int rc;

    if (sc == NULL || path == NULL || out == NULL) {
        return EINVAL;
    }
    rc = walk(sc, path, cred, 0, &n, &rest, NULL, 0);
    if (rc == 0) {
        fill(&n, out);
        out->rest_off = rest;
    }
    return rc;
}

int resolve_split(const wfs_scene_t *sc, const char *path, const wfs_cred_t *cred,
                  wfs_resolved_t *parent, char *leaf, size_t leaf_sz) {
    node_t n;
    size_t rest = 0;
    int rc;

    if (sc == NULL || path == NULL || parent == NULL || leaf == NULL || leaf_sz == 0) {
        return EINVAL;
    }
    leaf[0] = '\0';
    rc = walk(sc, path, cred, 1, &n, &rest, leaf, leaf_sz);
    if (rc == 0 && leaf[0] == '\0') {
        rc = EINVAL;                       /* root, or only dots: no last component */
    }
    if (rc == 0) {
        fill(&n, parent);
        parent->rest_off = rest;
    }
    return rc;
}
