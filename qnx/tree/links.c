/* qnx/tree/links.c -- user symbolic links inside /world (pure; see links.h). */
#include "links.h"

#include <errno.h>
#include <string.h>

#include "views_logic.h"
#include "../eyes/sanitize.h"

/* ---- the scene, with its counts clamped (they come from shared memory) ------------------- */

static int np(const wfs_scene_t *sc) {
    return sc->n_places > WFS_MAX_PLACES ? WFS_MAX_PLACES : (int)sc->n_places;
}

static int no(const wfs_scene_t *sc) {
    return sc->n_objects > WFS_MAX_OBJECTS ? WFS_MAX_OBJECTS : (int)sc->n_objects;
}

/* Index of the object the tree still shows (not lost), or -1. */
static int object_index(const wfs_scene_t *sc, uint32_t id) {
    for (int i = 0; id != 0 && i < no(sc); i++) {
        if (sc->objects[i].id == id) {
            return sc->objects[i].state == ST_LOST ? -1 : i;
        }
    }
    return -1;
}

static const wfs_place_t *place_by_id(const wfs_scene_t *sc, uint32_t id) {
    for (int i = 0; id != 0 && i < np(sc); i++) {
        if (sc->places[i].id == id) {
            return &sc->places[i];
        }
    }
    return NULL;
}

static perm_owner_t place_owner(const wfs_place_t *p) {
    perm_owner_t o = { p->uid, p->gid, p->mode & 07777u };
    return o;
}

/* ---- the table -------------------------------------------------------------------------- */

void links_init(wfs_links_t *lk) {
    if (lk != NULL) {
        memset(lk, 0, sizeof *lk);
    }
}

static int same_name(const char *a, const char *b) {
    return strncmp(a, b, WFS_NAME_LEN) == 0;
}

int links_lookup(const wfs_links_t *lk, uint32_t dir_id, const char *name) {
    for (int i = 0; lk != NULL && name != NULL && dir_id != 0 && i < WFS_LINKS_MAX; i++) {
        if (lk->e[i].dir_id == dir_id && same_name(lk->e[i].name, name)) {
            return i;
        }
    }
    return -1;
}

int links_list(const wfs_links_t *lk, uint32_t dir_id, int *idx_out, int max) {
    int n = 0;

    for (int i = 0; lk != NULL && idx_out != NULL && dir_id != 0 && i < WFS_LINKS_MAX; i++) {
        int at = 0;
        if (lk->e[i].dir_id != dir_id) {
            continue;
        }
        while (at < n && strncmp(lk->e[idx_out[at]].name, lk->e[i].name, WFS_NAME_LEN) < 0) {
            at++;
        }
        if (n == max) {                      /* full: keep the first max in sorted order */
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

int links_count_in(const wfs_links_t *lk, uint32_t dir_id) {
    int n = 0;

    for (int i = 0; lk != NULL && dir_id != 0 && i < WFS_LINKS_MAX; i++) {
        n += lk->e[i].dir_id == dir_id;
    }
    return n;
}

int links_drop_dir(wfs_links_t *lk, uint32_t dir_id) {
    int n = 0;

    for (int i = 0; lk != NULL && dir_id != 0 && i < WFS_LINKS_MAX; i++) {
        if (lk->e[i].dir_id == dir_id) {
            memset(&lk->e[i], 0, sizeof lk->e[i]);
            n++;
        }
    }
    return n;
}

int links_prune(wfs_links_t *lk, const wfs_scene_t *sc) {
    int dropped = 0;

    for (int i = 0; lk != NULL && sc != NULL && i < WFS_LINKS_MAX; i++) {
        if (lk->e[i].dir_id != 0 && place_by_id(sc, lk->e[i].dir_id) == NULL) {
            memset(&lk->e[i], 0, sizeof lk->e[i]);
            dropped++;
        }
    }
    return dropped;
}

int links_name_taken(const wfs_scene_t *sc, const wfs_links_t *lk, uint32_t dir_id,
                     const char *name) {
    if (sc == NULL || name == NULL) {
        return 0;
    }
    for (int i = 0; i < np(sc); i++) {
        if (sc->places[i].parent_id == dir_id && same_name(sc->places[i].name, name)) {
            return 1;
        }
    }
    for (int i = 0; i < no(sc); i++) {
        const wfs_object_t *o = &sc->objects[i];
        if (o->state != ST_LOST && o->parent_id == dir_id && same_name(o->name, name)) {
            return 1;
        }
    }
    return links_lookup(lk, dir_id, name) >= 0;
}

/* ---- targets ---------------------------------------------------------------------------- */

int links_target_path(const wfs_scene_t *sc, uint32_t object_id, char *out, size_t n) {
    int i;

    if (out == NULL || n == 0) {
        return -1;
    }
    out[0] = '\0';
    i = sc != NULL ? object_index(sc, object_id) : -1;
    return i < 0 ? -1 : views_target(sc, i, out, n);
}

int links_read(wfs_links_t *lk, const wfs_scene_t *sc, int idx, char *out, size_t n,
               size_t *len) {
    char now[WFS_LINKS_PATH_MAX];
    const char *src;
    size_t k;

    if (lk == NULL || sc == NULL || out == NULL || len == NULL || idx < 0
        || idx >= WFS_LINKS_MAX || lk->e[idx].dir_id == 0) {
        return ENOENT;
    }
    if (links_target_path(sc, lk->e[idx].target_id, now, sizeof now) >= 0) {
        memcpy(lk->e[idx].last_path, now, strlen(now) + 1);
    }
    src = lk->e[idx].last_path;                      /* FS-69: lost, so the last known one */
    k = strlen(src);
    if (k == 0) {
        return ENOENT;
    }
    if (k >= n) {
        return ENAMETOOLONG;
    }
    memcpy(out, src, k + 1);
    *len = k;
    return 0;
}

void links_refresh(wfs_links_t *lk, const wfs_scene_t *sc) {
    char now[WFS_LINKS_PATH_MAX];

    for (int i = 0; lk != NULL && sc != NULL && i < WFS_LINKS_MAX; i++) {
        if (lk->e[i].dir_id != 0
            && links_target_path(sc, lk->e[i].target_id, now, sizeof now) >= 0) {
            memcpy(lk->e[i].last_path, now, strlen(now) + 1);
        }
    }
}

/* ---- create and remove ------------------------------------------------------------------ */

/* The place that would hold the link, or why it cannot hold one. */
static int holder_of(const wfs_scene_t *sc, const wfs_resolved_t *parent, const wfs_place_t **dir) {
    switch (parent->kind) {
    case RES_VIEW_ROOT:
    case RES_VIEW_GROUP:
    case RES_VIEW_ENTRY:
        return views_op_errno(VOP_SYMLINK);          /* D-96 */
    case RES_PLACE:
        break;
    default:
        return EPERM;                                /* root, object, lost+found, .wfs */
    }
    if (!parent->is_place || parent->idx < 0 || parent->idx >= np(sc)) {
        return EINVAL;
    }
    *dir = &sc->places[parent->idx];
    return 0;
}

/* The absolute text to resolve for the link text `target` of the link at link_path. */
static int target_abs(const char *link_path, const char *target, char *out, size_t n) {
    size_t tl = strlen(target), dl = strlen(link_path);

    if (tl == 0) {
        return ENOENT;
    }
    if (target[0] == '/') {                          /* only /world is ours */
        if (strncmp(target, "/world", 6) != 0 || (target[6] != '/' && target[6] != '\0')) {
            return EPERM;
        }
        dl = 0;
    } else {
        while (dl > 0 && link_path[dl - 1] == '/') {
            dl--;
        }
        while (dl > 0 && link_path[dl - 1] != '/') {
            dl--;                                    /* keeps the slash: the link's directory */
        }
    }
    if (dl + tl >= n) {
        return ENAMETOOLONG;
    }
    memcpy(out, link_path, dl);
    memcpy(out + dl, target, tl + 1);
    return 0;
}

/* The object a resolved target is, by id, or 0. A view entry counts; a path that goes on
 * through one (rest_off) is something inside the object, not the object. */
static uint32_t object_of(const wfs_resolved_t *n) {
    if (n->kind == RES_OBJECT || (n->kind == RES_VIEW_ENTRY && n->rest_off == 0)) {
        return n->id;
    }
    return 0;
}

int links_create(const wfs_scene_t *sc, wfs_links_t *lk, const wfs_resolved_t *parent,
                 const char *leaf, const char *link_path, const char *target,
                 const wfs_cred_t *cred, int *idx_out) {
    const wfs_place_t *dir = NULL;
    char abs[WFS_LINKS_PATH_MAX];
    perm_owner_t ow;
    links_res_t r;
    uint32_t obj;
    int slot = 0, rc;

    if (sc == NULL || lk == NULL || parent == NULL || leaf == NULL || link_path == NULL
        || target == NULL || cred == NULL || idx_out == NULL) {
        return EINVAL;
    }
    if ((rc = holder_of(sc, parent, &dir)) != 0) {
        return rc;
    }
    if (!sanitize_name_ok(leaf, WFS_NAME_LEN - 1)) {
        return EINVAL;                               /* FS-6, FS-10 */
    }
    if (links_name_taken(sc, lk, dir->id, leaf)) {
        return EEXIST;
    }
    ow = place_owner(dir);
    if ((rc = perm_check_cred(cred, &ow, PERM_W)) != 0) {
        return rc;                                   /* FS-67: a place the caller can write */
    }
    while (slot < WFS_LINKS_MAX && lk->e[slot].dir_id != 0) {
        slot++;
    }
    if (slot == WFS_LINKS_MAX) {
        return ENOSPC;
    }
    if ((rc = target_abs(link_path, target, abs, sizeof abs)) != 0
        || (rc = links_resolve(sc, lk, abs, cred, 1, &r)) != 0) {
        return rc;
    }
    if ((obj = object_of(&r.node)) == 0) {
        return EPERM;                                /* FS-67: the target is an object */
    }
    memset(&lk->e[slot], 0, sizeof lk->e[slot]);
    lk->e[slot].dir_id = dir->id;
    lk->e[slot].target_id = obj;
    lk->e[slot].uid = cred->uid;
    lk->e[slot].gid = cred->gid;
    memcpy(lk->e[slot].name, leaf, strlen(leaf) + 1);
    links_target_path(sc, obj, lk->e[slot].last_path, sizeof lk->e[slot].last_path);
    *idx_out = slot;
    return 0;
}

int links_remove(wfs_links_t *lk, const wfs_scene_t *sc, int idx, const wfs_cred_t *cred) {
    const wfs_place_t *dir;
    perm_owner_t me, ow;
    int rc;

    if (lk == NULL || sc == NULL || cred == NULL || idx < 0 || idx >= WFS_LINKS_MAX
        || lk->e[idx].dir_id == 0) {
        return ENOENT;
    }
    me.uid = lk->e[idx].uid;
    me.gid = lk->e[idx].gid;
    me.mode = 0777;
    dir = place_by_id(sc, lk->e[idx].dir_id);
    if (dir == NULL) {                               /* the holder is gone: owner or operator */
        rc = cred->uid == me.uid || perm_is_operator(cred, WFS_GID_OPERATOR) ? 0 : EACCES;
    } else {
        ow = place_owner(dir);
        rc = perm_check_cred(cred, &ow, PERM_W);
        if (rc == 0) {
            rc = perm_check_sticky(cred, &me, &ow, WFS_GID_OPERATOR);
        }
    }
    if (rc == 0) {
        memset(&lk->e[idx], 0, sizeof lk->e[idx]);   /* FS-61: the link only */
    }
    return rc;
}

/* ---- FS-23: a path through links -------------------------------------------------------- */

typedef struct {
    const wfs_scene_t *sc;
    const wfs_links_t *lk;
    const wfs_cred_t  *cred;
    int                follow_last;
    int                hops;
    int                link_idx;
    wfs_resolved_t     node;                         /* what cur is                       */
    char               cur[WFS_LINKS_PATH_MAX];      /* link-free path below /world       */
} walk_t;

/* cur becomes path, and node what it names. */
static int set_cur(walk_t *w, const char *path) {
    int rc = resolve_path(w->sc, path, w->cred, &w->node);

    if (rc == 0) {
        memcpy(w->cur, path, strlen(path) + 1);
    }
    return rc;
}

static int step_dotdot(walk_t *w) {
    char up[WFS_LINKS_PATH_MAX];
    size_t k = strlen(w->cur);

    while (k > 0 && w->cur[k - 1] != '/') {
        k--;
    }
    if (k > 0) {
        k--;                                         /* the slash too */
    }
    memcpy(up, w->cur, k);
    up[k] = '\0';
    return set_cur(w, up);
}

/* One name below cur. A real node wins; only when there is none is a link looked for. */
static int step_name(walk_t *w, const char *comp, size_t len, int last) {
    char cand[WFS_LINKS_PATH_MAX + WFS_NAME_LEN + 2], name[WFS_NAME_LEN], tgt[WFS_LINKS_PATH_MAX];
    size_t cl = strlen(w->cur);
    wfs_resolved_t next;
    int rc, idx = -1;

    if (len >= WFS_NAME_LEN) {
        return ENOENT;                               /* no name is that long */
    }
    if (cl + 1 + len >= WFS_LINKS_PATH_MAX) {
        return ENAMETOOLONG;
    }
    memcpy(cand, w->cur, cl);
    cand[cl] = '/';
    memcpy(cand + cl + 1, comp, len);
    cand[cl + 1 + len] = '\0';
    rc = resolve_path(w->sc, cand, w->cred, &next);
    if (rc == 0) {
        w->node = next;
        memcpy(w->cur, cand, cl + 2 + len);
        return 0;
    }
    memcpy(name, comp, len);
    name[len] = '\0';
    if (rc != ENOENT || w->node.kind != RES_PLACE
        || (idx = links_lookup(w->lk, w->node.id, name)) < 0) {
        return rc;
    }
    if (last && !w->follow_last) {
        w->link_idx = idx;                           /* stay at the holder */
        return 0;
    }
    if (++w->hops > WFS_LINKS_HOP_MAX) {
        return ELOOP;
    }
    if (links_target_path(w->sc, w->lk->e[idx].target_id, tgt, sizeof tgt) < 0) {
        return ENOENT;                               /* FS-69: opening through it fails */
    }
    return set_cur(w, tgt + 6);                      /* skip "/world" */
}

int links_resolve(const wfs_scene_t *sc, const wfs_links_t *lk, const char *path,
                  const wfs_cred_t *cred, int follow_last, links_res_t *out) {
    walk_t w;
    const char *p = path;
    int rc;

    if (sc == NULL || path == NULL || out == NULL) {
        return EINVAL;
    }
    memset(out, 0, sizeof *out);
    out->link_idx = -1;
    memset(&w, 0, sizeof w);
    w.sc = sc;
    w.lk = lk;
    w.cred = cred;
    w.follow_last = follow_last;
    w.link_idx = -1;
    if (strncmp(p, "/world", 6) == 0 && (p[6] == '/' || p[6] == '\0')) {
        p += 6;
    }
    if ((rc = set_cur(&w, "")) != 0) {
        return rc;
    }
    for (;;) {
        const char *q;
        size_t len;

        while (*p == '/') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        for (q = p; *q != '\0' && *q != '/'; q++) {
        }
        len = (size_t)(q - p);
        if (len == 1 && p[0] == '.') {
            rc = 0;
        } else if (len == 2 && p[0] == '.' && p[1] == '.') {
            rc = step_dotdot(&w);
        } else {
            rc = step_name(&w, p, len, *q == '\0');     /* "link/" is followed, as in POSIX */
        }
        if (rc != 0) {
            return rc;
        }
        p = q;
    }
    out->node = w.node;
    out->link_idx = w.link_idx;
    out->hops = w.hops;
    memcpy(out->path, w.cur, strlen(w.cur) + 1);
    return 0;
}
