/* qnx/tree/zones.c -- zones: mkdir and rmdir inside a surface (pure; see zones.h). */
#include "zones.h"

#include <errno.h>
#include <math.h>
#include <string.h>

#include "views_logic.h"
#include "../eyes/sanitize.h"

#define EPS 1e-9                                  /* metres: closer than this is the same edge */
#define OBST_MAX (WFS_MAX_PLACES + WFS_MAX_OBJECTS)

typedef struct {
    double x0, x1, y0, y1;
} rect_t;

static int np(const wfs_scene_t *sc) {
    return sc->n_places > WFS_MAX_PLACES ? WFS_MAX_PLACES : (int)sc->n_places;
}

static int no(const wfs_scene_t *sc) {
    return sc->n_objects > WFS_MAX_OBJECTS ? WFS_MAX_OBJECTS : (int)sc->n_objects;
}

static const wfs_place_t *place_by_id(const wfs_scene_t *sc, uint32_t id) {
    for (int i = 0; id != 0 && i < np(sc); i++) {
        if (sc->places[i].id == id) {
            return &sc->places[i];
        }
    }
    return NULL;
}

static perm_owner_t owner_of(const wfs_place_t *p) {
    perm_owner_t o = { p->uid, p->gid, p->mode & 07777u };
    return o;
}

/* ---- the largest free rectangle (FS-24) ------------------------------------------------- */

/* Adds the rectangle centred at (cx, cy) with half sizes (hx, hy), cut to the box. A rectangle
 * with a NaN or infinite value covers the whole box: unknown means blocked. One outside the box,
 * or thinner than EPS, blocks nothing. */
static int add_obstacle(rect_t *obs, int n, const rect_t *box, double cx, double cy, double hx,
                        double hy) {
    rect_t r;

    if (!isfinite(cx) || !isfinite(cy) || !isfinite(hx) || !isfinite(hy)) {
        r = *box;                                   /* unknown: the whole surface is blocked */
        obs[n] = r;
        return n + 1;
    }
    r.x0 = fmax(cx - hx, box->x0);
    r.x1 = fmin(cx + hx, box->x1);
    r.y0 = fmax(cy - hy, box->y0);
    r.y1 = fmin(cy + hy, box->y1);
    if (!(r.x1 > r.x0 + EPS) || !(r.y1 > r.y0 + EPS)) {
        return n;
    }
    obs[n] = r;
    return n + 1;
}

/* Everything on the parent's surface: the places and zones directly below it, and the objects
 * resting on it (their footprints as relations.c reads them: a box w by d, else a circle). */
static int collect(const wfs_scene_t *sc, const wfs_place_t *par, const rect_t *box, rect_t *obs) {
    int n = 0;

    for (int i = 0; i < np(sc); i++) {
        const wfs_place_t *p = &sc->places[i];
        if (p->parent_id == par->id && p->extent[0] > 0.0 && p->extent[1] > 0.0) {
            n = add_obstacle(obs, n, box, p->pose.p[0], p->pose.p[1], 0.5 * p->extent[0],
                             0.5 * p->extent[1]);
        }
    }
    for (int i = 0; i < no(sc); i++) {
        const wfs_object_t *o = &sc->objects[i];
        double hx = o->shape == SHAPE_BOX ? 0.5 * o->size[0] : o->size[0];
        double hy = o->shape == SHAPE_BOX ? 0.5 * o->size[1] : o->size[0];
        if (o->state != ST_LOST && o->parent_id == par->id) {
            n = add_obstacle(obs, n, box, o->pose.p[0], o->pose.p[1], hx, hy);
        }
    }
    return n;
}

static void sort_by_y0(rect_t *o, int n) {
    for (int i = 1; i < n; i++) {
        rect_t key = o[i];
        int j = i - 1;
        while (j >= 0 && o[j].y0 > key.y0) {
            o[j + 1] = o[j];
            j--;
        }
        o[j + 1] = key;
    }
}

/* Every x where an edge can start or end, ascending, each once. Returns the count. */
static int collect_xs(const rect_t *box, const rect_t *obs, int n, double *xs) {
    int k = 0;

    for (int i = -1; i < n; i++) {
        double v[2] = { i < 0 ? box->x0 : obs[i].x0, i < 0 ? box->x1 : obs[i].x1 };
        for (int s = 0; s < 2; s++) {
            int at = k;
            while (at > 0 && xs[at - 1] > v[s]) {
                at--;
            }
            if ((at > 0 && v[s] - xs[at - 1] <= EPS) || (at < k && xs[at] - v[s] <= EPS)) {
                continue;                                   /* already there */
            }
            memmove(&xs[at + 1], &xs[at], (size_t)(k - at) * sizeof xs[0]);
            xs[at] = v[s];
            k++;
        }
    }
    return k;
}

/* Of the strip xa..xb, the tallest run no obstacle crosses. *lo is where it starts. */
static double best_gap(const rect_t *box, const rect_t *obs, int n, double xa, double xb,
                       double *lo) {
    double cursor = box->y0, best = 0.0;

    *lo = box->y0;
    for (int i = 0; i < n; i++) {                           /* obs is sorted by y0 */
        if (obs[i].x1 <= xa + EPS || obs[i].x0 >= xb - EPS) {
            continue;                                       /* beside the strip */
        }
        if (obs[i].y0 - cursor > best + EPS) {
            best = obs[i].y0 - cursor;
            *lo = cursor;
        }
        cursor = fmax(cursor, obs[i].y1);
    }
    if (box->y1 - cursor > best + EPS) {
        best = box->y1 - cursor;
        *lo = cursor;
    }
    return best;
}

int zones_find_region(const wfs_scene_t *sc, const wfs_place_t *parent, zone_region_t *out) {
    rect_t box, obs[OBST_MAX];
    double xs[2 * OBST_MAX + 2], best = 0.0;
    int n, nx;

    if (sc == NULL || parent == NULL || out == NULL) {
        return EINVAL;
    }
    box.x0 = parent->pose.p[0] - 0.5 * parent->extent[0];
    box.x1 = parent->pose.p[0] + 0.5 * parent->extent[0];
    box.y0 = parent->pose.p[1] - 0.5 * parent->extent[1];
    box.y1 = parent->pose.p[1] + 0.5 * parent->extent[1];
    if (!(parent->extent[0] > 0.0) || !(parent->extent[1] > 0.0) || !isfinite(box.x0)
        || !isfinite(box.x1) || !isfinite(box.y0) || !isfinite(box.y1)) {
        return ENOSPC;
    }
    n = collect(sc, parent, &box, obs);
    sort_by_y0(obs, n);
    nx = collect_xs(&box, obs, n, xs);
    for (int i = 0; i < nx; i++) {
        for (int j = i + 1; j < nx; j++) {
            double lo, w = xs[j] - xs[i], d;
            if (w < WFS_OBJ_MIN_M) {
                continue;
            }
            d = best_gap(&box, obs, n, xs[i], xs[j], &lo);
            if (d >= WFS_OBJ_MIN_M && w * d > best + 1e-12) {
                best = w * d;
                out->cx = 0.5 * (xs[i] + xs[j]);
                out->cy = lo + 0.5 * d;
                out->w = w;
                out->d = d;
            }
        }
    }
    return best > 0.0 ? 0 : ENOSPC;
}

/* ---- mkdir (FS-24 to FS-26, FS-64) ------------------------------------------------------ */

/* The surface a zone would go on, or why it cannot: FS-25 and FS-64, D-96. */
static int parent_errno(const wfs_scene_t *sc, const wfs_resolved_t *p, int is_dir,
                        const wfs_place_t **dir) {
    switch (p->kind) {
    case RES_VIEW_ROOT:
    case RES_VIEW_GROUP:
    case RES_VIEW_ENTRY:
        return views_op_errno(is_dir ? VOP_MKDIR : VOP_CREATE);
    case RES_PROPERTY:
    case RES_CONTROL_FILE:
        return ENOTDIR;
    case RES_PLACE:
        break;
    default:
        return EPERM;             /* the root (FS-4), an object, lost+found, .wfs */
    }
    if (!p->is_place || p->idx < 0 || p->idx >= np(sc)) {
        return EINVAL;
    }
    *dir = &sc->places[p->idx];
    return (*dir)->is_container || !is_dir ? EPERM : 0;
}

int zones_plan_mkdir(const wfs_scene_t *sc, const wfs_links_t *lk, const wfs_resolved_t *parent,
                     const char *leaf, const wfs_cred_t *cred, uint32_t req_mode, int is_dir,
                     wfs_place_t *out) {
    const wfs_place_t *par = NULL;
    zone_region_t reg;
    perm_owner_t ow;
    int rc;

    if (sc == NULL || parent == NULL || leaf == NULL || cred == NULL || out == NULL) {
        return EINVAL;
    }
    if ((rc = parent_errno(sc, parent, is_dir, &par)) != 0) {
        return rc;
    }
    if (!sanitize_name_ok(leaf, WFS_NAME_LEN - 1)) {
        return EINVAL;                                      /* FS-6, FS-10 */
    }
    if (links_name_taken(sc, lk, par->id, leaf)) {
        return EEXIST;
    }
    ow = owner_of(par);
    if ((rc = perm_check_cred(cred, &ow, PERM_W)) != 0) {
        return rc;                                          /* FS-26 */
    }
    if (np(sc) >= WFS_MAX_PLACES || (rc = zones_find_region(sc, par, &reg)) != 0) {
        return ENOSPC;
    }
    memset(out, 0, sizeof *out);
    out->parent_id = par->id;
    memcpy(out->name, leaf, strlen(leaf) + 1);
    out->pose = par->pose;                                  /* the parent's height and tilt */
    out->pose.p[0] = reg.cx;
    out->pose.p[1] = reg.cy;
    out->extent[0] = reg.w;
    out->extent[1] = reg.d;
    out->load_limit_kg = par->load_limit_kg;
    out->is_zone = 1;
    out->uid = cred->uid;
    out->gid = cred->gid;
    out->mode = req_mode & WFS_ZONE_MODE_MASK;
    return 0;
}

/* ---- rmdir (FS-27, FS-28, FS-29) -------------------------------------------------------- */

/* The zone a node is, or why it is not one that rmdir may name. */
static int zone_errno(const wfs_scene_t *sc, const wfs_resolved_t *n, const wfs_place_t **z) {
    switch (n->kind) {
    case RES_VIEW_GROUP:
    case RES_VIEW_ENTRY:
        return views_op_errno(VOP_RMDIR);                   /* D-96: below a view */
    case RES_PROPERTY:
    case RES_CONTROL_FILE:
        return ENOTDIR;
    case RES_PLACE:
        break;
    default:
        return EPERM;      /* root, object, lost+found, a view directory, .wfs: FS-29 */
    }
    if (!n->is_place || n->idx < 0 || n->idx >= np(sc)) {
        return EINVAL;
    }
    *z = &sc->places[n->idx];
    return (*z)->is_zone ? 0 : EPERM;                       /* a configured place or container */
}

static int has_content(const wfs_scene_t *sc, const wfs_links_t *lk, uint32_t id) {
    for (int i = 0; i < np(sc); i++) {
        if (sc->places[i].parent_id == id) {
            return 1;
        }
    }
    for (int i = 0; i < no(sc); i++) {
        if (sc->objects[i].state != ST_LOST && sc->objects[i].parent_id == id) {
            return 1;                                       /* a lost object is not shown */
        }
    }
    return links_count_in(lk, id) > 0;
}

int zones_check_rmdir(const wfs_scene_t *sc, const wfs_links_t *lk, const wfs_resolved_t *node,
                      const wfs_cred_t *cred, uint32_t *zone_id) {
    const wfs_place_t *z = NULL, *up;
    perm_owner_t ow, me;
    int rc;

    if (sc == NULL || node == NULL || cred == NULL || zone_id == NULL) {
        return EINVAL;
    }
    *zone_id = 0;
    if ((rc = zone_errno(sc, node, &z)) != 0) {
        return rc;
    }
    if ((up = place_by_id(sc, z->parent_id)) == NULL) {
        return EPERM;                                       /* a zone with no surface is not ours */
    }
    ow = owner_of(up);
    me = owner_of(z);
    if ((rc = perm_check_cred(cred, &ow, PERM_W)) != 0
        || (rc = perm_check_sticky(cred, &me, &ow, WFS_GID_OPERATOR)) != 0) {
        return rc;                                          /* FS-26 */
    }
    if (has_content(sc, lk, z->id)) {
        return ENOTEMPTY;                                   /* FS-28 */
    }
    *zone_id = z->id;
    return 0;
}
