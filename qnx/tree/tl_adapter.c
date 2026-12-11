/* qnx/tree/tl_adapter.c -- the tl_* calls of the tree glue (connect.c, io.c, control.c, queue.c,
 * stream.c, views.c), answered by the pure modules resolve, perm_logic, props, views_logic. No
 * QNX call and no clock in this file, so it builds and is tested on the host
 * (tests/unit/test_tl_adapter.c). The move queue is tl_queue.c, the paths tl_path.c, the event
 * ring and the audit line, which need the wall clock and the user table, tl_log.c.
 *
 * The real modules take other types (wfs_resolved_t, wfs_cred_t, perm_owner_t) than the glue
 * speaks in (tree_api.h); this file converts and adds what no module provides: the attributes of
 * a node (filesystem-spec 3.1) and the entries of a directory.
 *
 * The place properties .picklist, .status and .min render through props_place.c; the glue keeps
 * their state (io.c), so a node here only says that they exist and whether they are writable.
 */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "tree_api.h"
#include "../eyes/sanitize.h"
#include "perm_logic.h"
#include "props.h"
#include "resolve.h"
#include "views_logic.h"

#define MODE_DIR_OPEN   0755u   /* /world, .wfs, lost+found: PLACEHOLDER, no mode in the spec     */
#define MODE_DIR_VIEW   0555u   /* by-class, by-color and their groups: read only (FS-86..FS-93)  */
#define MODE_LINK       0777u
#define PROP_TEXT_MAX   256     /* longest property text: .history and .image are not formatted here */

static int np(const wfs_scene_t *s) {
    return s->n_places > WFS_MAX_PLACES ? WFS_MAX_PLACES : (int)s->n_places;
}

static int no(const wfs_scene_t *s) {
    return s->n_objects > WFS_MAX_OBJECTS ? WFS_MAX_OBJECTS : (int)s->n_objects;
}

static int find_place(const wfs_scene_t *s, uint32_t id) {
    for (int i = 0; id != 0 && i < np(s); i++) {
        if (s->places[i].id == id) return i;
    }
    return -1;
}

/* A lost object is not there to find (resolve.c does the same). */
static int find_object(const wfs_scene_t *s, uint32_t id) {
    for (int i = 0; id != 0 && i < no(s); i++) {
        if (s->objects[i].id == id && s->objects[i].state != ST_LOST) return i;
    }
    return -1;
}

void tl_to_cred(const tl_cred_t *c, wfs_cred_t *w) {
    memset(w, 0, sizeof *w);
    if (c == NULL) return;
    w->uid = c->uid;
    w->gid = c->gid;
    w->ngroups = c->ngroups > WFS_IPC_MAX_GROUPS ? WFS_IPC_MAX_GROUPS : c->ngroups;
    memcpy(w->groups, c->groups, w->ngroups * sizeof w->groups[0]);
}

static perm_owner_t owner_of(const tl_node_t *n) {
    perm_owner_t o = { n->uid, n->gid, n->mode & 07777u };
    return o;
}

/* ---- node attributes (filesystem-spec 3.1) ------------------------------------------------ */

static void set_owner(tl_node_t *n, uint32_t uid, uint32_t gid, uint32_t mode) {
    n->uid = uid;
    n->gid = gid;
    n->mode = mode & 07777u;
}

static void synth(tl_node_t *n, tl_kind_e kind, uint32_t mode, int is_dir) {
    memset(n, 0, sizeof *n);
    n->kind = kind;
    n->is_dir = is_dir;
    set_owner(n, 0, 0, mode);
}

static void fill_object(const wfs_scene_t *s, int i, tl_node_t *n) {
    const wfs_object_t *o = &s->objects[i];
    memset(n, 0, sizeof *n);
    n->kind = TK_OBJECT;
    n->id = o->id;
    n->parent_id = o->parent_id;
    n->is_dir = 1;
    set_owner(n, o->uid, o->gid, o->mode);
    n->size = o->mass_kg > 0.0 ? (uint64_t)llround(o->mass_kg * 1000.0) : 0u;      /* FS-30 */
    n->mtime_ns = o->t_moved_ns;                                                   /* FS-31 */
    n->atime_ns = o->t_seen_ns;                                                    /* FS-32 */
    n->ctime_ns = o->t_first_ns;
}

static void fill_place(const wfs_scene_t *s, int i, tl_node_t *n) {
    const wfs_place_t *p = &s->places[i];
    double kg = 0.0;
    for (int k = 0; k < no(s); k++) {
        if (s->objects[k].state != ST_LOST && s->objects[k].parent_id == p->id) {
            kg += s->objects[k].mass_kg;
        }
    }
    memset(n, 0, sizeof *n);
    n->kind = p->is_zone ? TK_ZONE : TK_PLACE;
    n->id = p->id;
    n->parent_id = p->parent_id;
    n->is_dir = 1;
    set_owner(n, p->uid, p->gid, p->mode);
    n->size = kg > 0.0 ? (uint64_t)llround(kg * 1000.0) : 0u;   /* direct children only */
    n->mtime_ns = n->atime_ns = n->ctime_ns = p->t_changed_ns;   /* places keep one stamp */
}

/* .door and .power (RES_SEL_*): a property of a place whose text is the plant's state, so there is
 * no size here (the glue renders it) and the node is writable for whoever has the w bit. */
static void fill_act_prop(const wfs_scene_t *s, int sel, uint32_t owner_id, tl_node_t *n) {
    int i = find_place(s, owner_id);
    tl_node_t own;
    memset(n, 0, sizeof *n);
    if (i < 0 || (sel == RES_SEL_DOOR && !s->places[i].is_container)) return;
    fill_place(s, i, &own);
    n->kind = TK_PROPERTY;
    n->id = n->parent_id = owner_id;
    n->sel = (uint32_t)sel;
    set_owner(n, own.uid, own.gid, 0664u);
    n->writable = 1;
    n->mtime_ns = own.mtime_ns;
    n->atime_ns = own.atime_ns;
    n->ctime_ns = own.ctime_ns;
}

/* The property dot-file prop of the object or place that owns it. */
static void fill_prop(const wfs_scene_t *s, prop_id_e prop, uint32_t owner_id, tl_node_t *n) {
    const prop_info_t *pi = props_info(prop);
    tl_node_t own;
    if ((int)prop == RES_SEL_DOOR || (int)prop == RES_SEL_POWER) {
        fill_act_prop(s, (int)prop, owner_id, n);
        return;
    }
    int i = pi != NULL && pi->scope == PROP_ON_PLACE ? find_place(s, owner_id)
                                                     : find_object(s, owner_id);
    memset(n, 0, sizeof *n);
    if (pi == NULL || i < 0) return;
    if (pi->scope == PROP_ON_PLACE) fill_place(s, i, &own); else fill_object(s, i, &own);
    n->kind = TK_PROPERTY;
    n->id = n->parent_id = owner_id;
    n->sel = (uint32_t)prop;
    set_owner(n, own.uid, own.gid, pi->writable ? 0664u : 0444u);   /* spec 3.1: 0444 or 0664 */
    n->writable = pi->writable;
    n->streaming = prop == PROP_POSE || prop == PROP_STATE;         /* FS-77 */
    n->mtime_ns = own.mtime_ns;
    n->atime_ns = own.atime_ns;
    n->ctime_ns = own.ctime_ns;
    if (pi->scope == PROP_ON_OBJECT) {
        char tmp[PROP_TEXT_MAX];
        int len = props_format(prop, &s->objects[i], s->t_frame_ns, tmp, sizeof tmp);
        n->size = len > 0 ? (uint64_t)len : 0u;
    }
}

static void fill_link(const wfs_scene_t *s, uint32_t object_id, int view, tl_node_t *n) {
    char target[256];
    int i = find_object(s, object_id);
    synth(n, TK_VIEW_LINK, MODE_LINK, 0);
    n->id = object_id;
    n->sel = (uint32_t)view;
    if (i >= 0) {
        int len = views_target(s, i, target, sizeof target);
        n->size = len > 0 ? (uint64_t)len : 0u;
        n->parent_id = s->objects[i].parent_id;
        n->mtime_ns = s->objects[i].t_moved_ns;
        n->atime_ns = s->objects[i].t_seen_ns;
        n->ctime_ns = s->objects[i].t_first_ns;
    }
}

static void fill_ctl(res_ctl_e ctl, tl_node_t *n) {
    synth(n, TK_CTRL_FILE, resolve_ctl_mode(ctl), 0);
    n->gid = WFS_GID_OPERATOR;                          /* spec 3.1: root / operator */
    n->sel = (uint32_t)ctl + TC_STATUS;                 /* TC_* run in the order of CTL_* */
    n->writable = (n->mode & 0222u) != 0;
    n->streaming = ctl == CTL_EVENTS;
}

static void from_resolved(const wfs_scene_t *s, const wfs_resolved_t *r, tl_node_t *n) {
    switch (r->kind) {
    case RES_ROOT:        synth(n, TK_ROOT, MODE_DIR_OPEN, 1); break;
    case RES_PLACE:       fill_place(s, r->idx, n); break;
    case RES_OBJECT:      fill_object(s, r->idx, n); break;
    case RES_PROPERTY:    fill_prop(s, r->prop, r->id, n); break;
    case RES_LOSTFOUND:   synth(n, TK_LOSTFOUND, MODE_DIR_OPEN, 1); break;
    case RES_VIEW_ROOT:   synth(n, TK_VIEW_ROOT, MODE_DIR_VIEW, 1); n->sel = (uint32_t)r->view; break;
    case RES_VIEW_GROUP:
        synth(n, TK_VIEW_DIR, MODE_DIR_VIEW, 1);
        n->sel = (uint32_t)r->view;
        snprintf(n->group, sizeof n->group, "%s", r->group);
        break;
    case RES_VIEW_ENTRY:  fill_link(s, r->id, r->view, n); break;
    case RES_CONTROL_DIR: synth(n, TK_CTRL_DIR, MODE_DIR_OPEN, 1); n->gid = WFS_GID_OPERATOR; break;
    case RES_CONTROL_FILE: fill_ctl(r->ctl, n); break;
    default:              memset(n, 0, sizeof *n); break;
    }
}

/* ---- resolving ---------------------------------------------------------------------------- */

int tl_resolve(const wfs_scene_t *s, const tl_cred_t *c, const char *path, tl_node_t *out) {
    wfs_cred_t w;
    wfs_resolved_t r;
    tl_to_cred(c, &w);
    int err = resolve_path(s, path, &w, &r);
    if (err == 0) from_resolved(s, &r, out);
    return err;
}

int tl_resolve_parent(const wfs_scene_t *s, const tl_cred_t *c, const char *path,
                      tl_node_t *parent, char *leaf, size_t leaf_cap) {
    wfs_cred_t w;
    wfs_resolved_t r;
    tl_to_cred(c, &w);
    int err = resolve_split(s, path, &w, &r, leaf, leaf_cap);
    if (err == 0) from_resolved(s, &r, parent);
    return err;
}

int tl_refresh(const wfs_scene_t *s, tl_node_t *n) {
    int i;
    switch (n->kind) {
    case TK_OBJECT:
        if ((i = find_object(s, n->id)) < 0) return ENOENT;
        fill_object(s, i, n);
        return 0;
    case TK_PLACE:
    case TK_ZONE:
        if ((i = find_place(s, n->id)) < 0) return ENOENT;
        fill_place(s, i, n);
        return 0;
    case TK_PROPERTY: {
        tl_node_t fresh;
        fill_prop(s, (prop_id_e)n->sel, n->id, &fresh);
        if (fresh.kind != TK_PROPERTY) return ENOENT;
        *n = fresh;
        return 0;
    }
    case TK_VIEW_LINK:
        if (find_object(s, n->id) < 0) return ENOENT;     /* FS-69: the object has gone */
        fill_link(s, n->id, (int)n->sel, n);
        return 0;
    default:
        return 0;                                          /* synthetic nodes do not change */
    }
}

int tl_is_inside(const wfs_scene_t *s, uint32_t ancestor, uint32_t id) {
    /* The depth bound stops a loop in a corrupt block; a real chain is far shorter. */
    for (int depth = 0; depth < WFS_MAX_OBJECTS + WFS_MAX_PLACES && id != 0; depth++) {
        if (id == ancestor) return 1;
        uint32_t parent = 0;
        for (int i = 0; i < no(s); i++) {
            if (s->objects[i].id == id) parent = s->objects[i].parent_id;
        }
        for (int i = 0; i < np(s); i++) {
            if (s->places[i].id == id) parent = s->places[i].parent_id;
        }
        id = parent;
    }
    return 0;
}

int tl_is_destination(const wfs_scene_t *s, const tl_node_t *n) {
    int i;
    switch (n->kind) {
    case TK_PLACE:
    case TK_ZONE:
        return 1;
    case TK_OBJECT:
        return (i = find_object(s, n->id)) >= 0 && s->objects[i].container != 0;
    default:
        return 0;
    }
}

int tl_valid_name(const char *name) {
    return name != NULL && sanitize_name_ok(name, WFS_NAME_LEN - 1) && !sanitize_is_reserved(name)
               ? 0 : EINVAL;
}

/* ---- permissions -------------------------------------------------------------------------- */

int tl_check_access(const tl_cred_t *c, const tl_node_t *n, int want) {
    wfs_cred_t w;
    perm_owner_t o = owner_of(n);
    tl_to_cred(c, &w);
    return perm_check_cred(&w, &o, (unsigned)want);
}

int tl_check_move(const tl_cred_t *c, const tl_node_t *obj, const tl_node_t *src_parent,
                  const tl_node_t *dst_parent) {
    wfs_cred_t w;
    perm_owner_t o = owner_of(obj), sp = owner_of(src_parent), dp = owner_of(dst_parent);
    tl_to_cred(c, &w);
    return perm_check_move(&w, &o, &sp, &dp, WFS_GID_OPERATOR);
}

int tl_check_chmod(const tl_cred_t *c, const tl_node_t *n) {
    wfs_cred_t w;
    perm_owner_t o = owner_of(n);
    tl_to_cred(c, &w);
    return perm_check_chmod(&w, &o, WFS_GID_OPERATOR);
}

int tl_check_chown(const tl_cred_t *c, const tl_node_t *n) {
    wfs_cred_t w;
    (void)n;
    tl_to_cred(c, &w);
    return perm_check_chown(&w, WFS_GID_OPERATOR);
}

uint32_t tl_keepout_mask(const wfs_scene_t *s, const tl_cred_t *c) {
    wfs_cred_t w;
    uint32_t mask = 0;
    tl_to_cred(c, &w);
    for (int i = 0; i < np(s); i++) {
        perm_owner_t o = { s->places[i].uid, s->places[i].gid, s->places[i].mode & 07777u };
        if (perm_check_cred(&w, &o, PERM_X) != 0) mask |= 1u << i;
    }
    return mask;
}

/* ---- directory entries -------------------------------------------------------------------- */

/* Counts the entries of one directory in a fixed order (what a scene snapshot gives is stable for
 * the life of a directory open, FS-18) and stops at `index`. */
typedef struct {
    const wfs_scene_t *s;
    uint32_t want, seen;
    char *name;
    size_t cap;
    tl_node_t *entry;
} walk_t;

static int hit(walk_t *w, const char *name) {
    if (w->seen++ != w->want) return 0;
    snprintf(w->name, w->cap, "%s", name);
    return 1;
}

static int walk_props(walk_t *w, unsigned scope, uint32_t owner_id) {
    for (int p = PROP_NONE + 1; p < PROP_COUNT; p++) {
        const prop_info_t *pi = props_info((prop_id_e)p);
        if (pi == NULL || pi->scope != scope) continue;
        if (hit(w, pi->name)) {
            fill_prop(w->s, (prop_id_e)p, owner_id, w->entry);
            return 1;
        }
    }
    return 0;
}

static int walk_children(walk_t *w, uint32_t parent_id, int with_places) {
    const wfs_scene_t *s = w->s;
    for (int i = 0; with_places && i < np(s); i++) {
        if (s->places[i].parent_id == parent_id && hit(w, s->places[i].name)) {
            fill_place(s, i, w->entry);
            return 1;
        }
    }
    for (int i = 0; i < no(s); i++) {
        if (s->objects[i].state != ST_LOST && s->objects[i].parent_id == parent_id &&
            hit(w, s->objects[i].name)) {
            fill_object(s, i, w->entry);
            return 1;
        }
    }
    return 0;
}

int tl_dir_entry(const wfs_scene_t *s, const tl_node_t *dir, uint32_t index, char *name,
                 size_t name_cap, tl_node_t *entry) {
    walk_t w = { s, index, 0, name, name_cap, entry };
    switch (dir->kind) {
    case TK_ROOT:
        if (hit(&w, ".wfs")) { synth(entry, TK_CTRL_DIR, MODE_DIR_OPEN, 1); entry->gid = WFS_GID_OPERATOR; return 1; }
        if (hit(&w, "lost+found")) { synth(entry, TK_LOSTFOUND, MODE_DIR_OPEN, 1); return 1; }
        if (hit(&w, "by-class")) { synth(entry, TK_VIEW_ROOT, MODE_DIR_VIEW, 1); entry->sel = RES_VIEW_CLASS; return 1; }
        if (hit(&w, "by-color")) { synth(entry, TK_VIEW_ROOT, MODE_DIR_VIEW, 1); entry->sel = RES_VIEW_COLOR; return 1; }
        for (int i = 0; i < np(s); i++) {
            if (s->places[i].parent_id == 0 && hit(&w, s->places[i].name)) {
                fill_place(s, i, entry);
                return 1;
            }
        }
        return 0;
    case TK_PLACE:
    case TK_ZONE:
        return walk_children(&w, dir->id, 1) || walk_props(&w, PROP_ON_PLACE, dir->id);
    case TK_OBJECT:
        return walk_children(&w, dir->id, 0) || walk_props(&w, PROP_ON_OBJECT, dir->id);
    case TK_LOSTFOUND:
        for (int i = 0; i < no(s); i++) {
            if (s->objects[i].state != ST_LOST && resolve_in_lostfound(s, i) &&
                hit(&w, s->objects[i].name)) {
                fill_object(s, i, entry);
                return 1;
            }
        }
        return 0;
    case TK_VIEW_ROOT: {
        const char *groups[WFS_MAX_OBJECTS];
        int n = views_groups(s, (int)dir->sel, groups, WFS_MAX_OBJECTS);
        for (int i = 0; i < n; i++) {
            if (hit(&w, groups[i])) {
                synth(entry, TK_VIEW_DIR, MODE_DIR_VIEW, 1);
                entry->sel = dir->sel;
                snprintf(entry->group, sizeof entry->group, "%s", groups[i]);
                return 1;
            }
        }
        return 0;
    }
    case TK_VIEW_DIR: {
        int idx[WFS_MAX_OBJECTS];
        int n = views_entries(s, (int)dir->sel, dir->group, idx, WFS_MAX_OBJECTS);
        for (int i = 0; i < n; i++) {
            if (hit(&w, s->objects[idx[i]].name)) {
                fill_link(s, s->objects[idx[i]].id, (int)dir->sel, entry);
                return 1;
            }
        }
        return 0;
    }
    case TK_CTRL_DIR:
        for (int c = 0; c < CTL_COUNT; c++) {
            if (hit(&w, resolve_ctl_name((res_ctl_e)c))) { fill_ctl((res_ctl_e)c, entry); return 1; }
        }
        return 0;
    default:
        return 0;
    }
}

size_t tl_render_node(const wfs_scene_t *s, const tl_node_t *n, char *buf, size_t cap) {
    if (cap == 0) return 0;
    buf[0] = '\0';
    if (n->kind == TK_PROPERTY) {
        const prop_info_t *pi = props_info((prop_id_e)n->sel);
        int i = pi != NULL && pi->scope == PROP_ON_OBJECT ? find_object(s, n->id) : -1;
        int len = i < 0 ? -1 : props_format((prop_id_e)n->sel, &s->objects[i], s->t_frame_ns, buf, cap);
        if (len < 0) { buf[0] = '\0'; return 0; }
        return (size_t)len;
    }
    if (n->kind == TK_VIEW_LINK) {
        int i = find_object(s, n->id);
        int len = i < 0 ? -1 : views_target(s, i, buf, cap);
        return len < 0 ? 0 : (size_t)len;
    }
    return 0;                       /* control files are rendered by control.c */
}
