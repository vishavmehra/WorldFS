/* qnx/tree/tl_whatif.c -- /whatif: the caller's copy of the world, and mv inside it (pure).
 *
 * The overlay set (qnx/whatif/whatif.h, one overlay per user id) is static here. Reading it never
 * takes a slot: a user with no moves of their own sees the live scene. A mv takes one, runs the
 * same checks in the same order as a rename in /world (connect.c: FS-47) against the copy, and
 * hands the physical question to the real referee (whatif_judge_move). Nothing is queued, nothing
 * is sent to another process, nothing is written to the audit log or the event stream: the world
 * was not asked for anything. A refusal sets the caller's why text, which is read from
 * /world/.wfs/why as always (FS-83).
 *
 * Locks: set_lock guards the overlay set and the judge's work area; the tree lock (c->lock) is
 * only ever taken inside it, never the other way round.
 */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tl_log.h"
#include "tl_view.h"
#include "../referee/why.h"
#include "../whatif/whatif.h"

/* PLACEHOLDER: content.md 4.2 has no row for these; qnx/referee/why.c should own the sentences. */
#define WFS_WHATIF_WHY_VIEW_RO  "Views are read-only. The objects they list are moved by " \
                                "their own path.\n"
#define WFS_WHATIF_WHY_BAD_NAME "The new name is not valid. Names are lower case letters, " \
                                "digits, '-', '_' and '.', and do not start with a dot.\n"
#define WFS_WHATIF_WHY_FULL     "Every staging tree is in use. Put your objects back, or run " \
                                "wfs commit, and try again.\n"

/* Zero is an empty set, which is all whatif_set_init() makes; no call is needed. */
static pthread_mutex_t set_lock = PTHREAD_MUTEX_INITIALIZER;
static wfs_whatif_set_t wset;
static placement_grid_t grid;
static wfs_scene_t judge_view;
static wfs_rules_t rules;

static wfs_whatif_t *find_overlay(uint32_t uid) {
    for (int i = 0; i < WFS_WHATIF_USERS; i++) {
        if (wset.slot[i].in_use && wset.slot[i].uid == uid) return &wset.slot[i];
    }
    return NULL;
}

int tw_scene(tree_ctx_t *c, uint32_t uid, wfs_scene_t *out) {
    wfs_scene_t *live = malloc(sizeof *live);
    if (live == NULL) return ENOMEM;
    if (tree_snapshot(c, live) != 0) { free(live); return EAGAIN; }
    pthread_mutex_lock(&set_lock);
    wfs_whatif_t *w = find_overlay(uid);
    if (w != NULL) {
        (void)whatif_prune(w, live);                 /* what the world has caught up with goes */
        if (whatif_count(w) == 0) { whatif_set_release(&wset, uid); w = NULL; }
    }
    if (w != NULL) (void)whatif_view(w, live, out); else memcpy(out, live, sizeof *out);
    pthread_mutex_unlock(&set_lock);
    free(live);
    return 0;
}

/* ---- the words of a refusal ------------------------------------------------------------- */

static int deny(tree_ctx_t *c, const tl_cred_t *cr, int err, const char *why) {
    tree_why_set(c, cr->uid, why);
    return err;
}

static void name_of(char *out, size_t cap, uint32_t id, int is_group) {
    int rc = is_group ? tree_group_name(id, out, cap) : tree_user_name(id, out, cap);
    if (rc != 0) snprintf(out, cap, "%s%u", is_group ? "gid" : "uid", (unsigned)id);
}

/* The caller's groups by name, comma-separated, primary group first (as connect.c words it). */
static void groups_of(char *out, size_t cap, const tl_cred_t *cr) {
    char one[64];
    name_of(out, cap, cr->gid, 1);
    for (uint32_t i = 0; i < cr->ngroups && i < WFS_IPC_MAX_GROUPS; i++) {
        if (cr->groups[i] == cr->gid) continue;
        name_of(one, sizeof one, cr->groups[i], 1);
        size_t n = strlen(out);
        if (n + strlen(one) + 2 >= cap) break;
        snprintf(out + n, cap - n, ",%s", one);
    }
}

/* EACCES: the owner and mode of the object, or of the place it goes into or leaves. */
static void perm_why(tree_ctx_t *c, const tl_cred_t *cr, const tl_node_t *n, const char *path,
                     int is_place) {
    char why[WFS_WHY_LEN], owner[64], group[64], user[64], groups[128];
    name_of(owner, sizeof owner, n->uid, 0);
    name_of(group, sizeof group, n->gid, 1);
    name_of(user, sizeof user, cr->uid, 0);
    groups_of(groups, sizeof groups, cr);
    if (is_place) {
        why_format_perm_dest(why, sizeof why, path, owner, group, user, groups);
    } else {
        why_format_perm_object(why, sizeof why, path, owner, group, n->mode, user, groups);
    }
    tree_why_set(c, cr->uid, why);
}

/* The sentence for a refused name: whatif_name_check's errnos have no text of their own. */
static int name_why(tree_ctx_t *c, const tl_cred_t *cr, int err, const char *to) {
    char why[WFS_WHY_LEN];
    if (err == EEXIST) {
        snprintf(why, sizeof why, "%.100s is already there. Names are not overwritten.\n", to);
        return deny(c, cr, err, why);
    }
    return deny(c, cr, err, err == EINVAL ? WFS_WHATIF_WHY_BAD_NAME
                                          : "The object is not in the copy.\n");
}

/* ---- mv ---------------------------------------------------------------------------------- */

typedef enum { VR_MOVE, VR_RELABEL, VR_NOTHING } vr_kind_e;

typedef struct {
    tl_node_t obj, src_parent, dst_parent;
    char src_leaf[WFS_NAME_LEN + 16], dst_leaf[WFS_NAME_LEN + 16];
} vren_t;

static int is_view_kind(tl_kind_e k) {
    return k == TK_VIEW_ROOT || k == TK_VIEW_DIR || k == TK_VIEW_LINK;
}

/* connect.c's rename_decide, on the copy: what the paths mean, up to the permission check. */
static int decide(tree_ctx_t *c, const tl_cred_t *cr, const wfs_scene_t *v, const char *from,
                  const char *to, vren_t *r, vr_kind_e *kind) {
    tl_node_t existing;
    char why[WFS_WHY_LEN];
    int err = tl_resolve(v, cr, from, &r->obj);
    if (err == 0) {
        err = tl_resolve_parent(v, cr, from, &r->src_parent, r->src_leaf, sizeof r->src_leaf);
    }
    if (err == 0) {
        err = tl_resolve_parent(v, cr, to, &r->dst_parent, r->dst_leaf, sizeof r->dst_leaf);
    }
    if (err) return err;

    if (is_view_kind(r->obj.kind) || is_view_kind(r->dst_parent.kind)) {
        return deny(c, cr, EROFS, WFS_WHATIF_WHY_VIEW_RO);
    }
    if (r->obj.kind == TK_PLACE || r->obj.kind == TK_ZONE) {                        /* FS-29 */
        why_format_fixed_place(why, sizeof why, from);
        return deny(c, cr, EPERM, why);
    }
    if (r->obj.kind != TK_OBJECT) {
        return deny(c, cr, EPERM, "Only objects can be renamed or moved.\n");
    }
    *kind = VR_NOTHING;
    if (tl_resolve(v, cr, to, &existing) == 0) {                                    /* FS-53 */
        if (existing.kind == TK_OBJECT && existing.id == r->obj.id) return 0;
        return name_why(c, cr, EEXIST, to);
    }
    if (strcmp(r->src_leaf, r->dst_leaf) != 0 && tl_valid_name(r->dst_leaf) != 0) { /* FS-6, 10 */
        return name_why(c, cr, EINVAL, to);
    }
    if (r->src_parent.kind == r->dst_parent.kind && r->src_parent.id == r->dst_parent.id) {
        *kind = VR_RELABEL;                                                         /* FS-56 */
        return 0;
    }
    if (tl_is_inside(v, r->obj.id, r->dst_parent.id)) {                             /* FS-55 */
        return deny(c, cr, EINVAL, "An object cannot be moved into itself.\n");
    }
    if (!tl_is_destination(v, &r->dst_parent)) {                                    /* FS-54 */
        char parent[TL_MAX_PATH], leaf[WFS_NAME_LEN + 16];
        (void)tl_path_split(to, parent, sizeof parent, leaf, sizeof leaf);
        why_format_not_place(why, sizeof why, parent[0] != '\0' ? parent : "/world");
        return deny(c, cr, ENOTDIR, why);
    }
    *kind = VR_MOVE;
    return 0;
}

/* FS-43, FS-44: w on the object, on the place it leaves and on the place it enters, then the
 * sticky bit; the sentence names whichever failed first. */
static int permit(tree_ctx_t *c, const tl_cred_t *cr, const vren_t *r, const char *from,
                  const char *to) {
    char parent[TL_MAX_PATH], leaf[WFS_NAME_LEN + 16];
    if (tl_check_move(cr, &r->obj, &r->src_parent, &r->dst_parent) == 0) return 0;
    if (tl_check_access(cr, &r->obj, TL_W) != 0) {
        perm_why(c, cr, &r->obj, from, 0);
    } else if (tl_check_access(cr, &r->dst_parent, TL_W) != 0) {
        (void)tl_path_split(to, parent, sizeof parent, leaf, sizeof leaf);
        perm_why(c, cr, &r->dst_parent, parent, 1);
    } else {
        (void)tl_path_split(from, parent, sizeof parent, leaf, sizeof leaf);
        perm_why(c, cr, &r->src_parent, parent, 1);
    }
    return EACCES;
}

static int do_move(tree_ctx_t *c, const tl_cred_t *cr, wfs_whatif_t *w, const wfs_scene_t *live,
                   const vren_t *r, const char *from, const char *to) {
    int err = permit(c, cr, r, from, to);
    if (err) return err;
    referee_request_t rq;
    referee_verdict_t v;
    memset(&rq, 0, sizeof rq);
    wfs_hdr_init(&rq.msg.hdr, WFS_MSG_JUDGE_REQ, 0);
    rq.msg.object_id = r->obj.id;
    rq.msg.dst_id = r->dst_parent.id;
    rq.msg.uid = cr->uid;
    rq.msg.gid = cr->gid;
    rq.msg.caller_pid = cr->pid;
    rq.msg.ngroups = cr->ngroups < WFS_IPC_MAX_GROUPS ? cr->ngroups : WFS_IPC_MAX_GROUPS;
    memcpy(rq.msg.groups, cr->groups, rq.msg.ngroups * sizeof rq.msg.groups[0]);
    /* FS-52: the destination's last component renames the object too, when it differs. */
    const char *name = strcmp(r->src_leaf, r->dst_leaf) != 0 ? r->dst_leaf : NULL;
    err = whatif_judge_move(w, live, tree_mono_ns(), &rq, tv_rules(c, &rules), &grid, name,
                            &judge_view, &v);
    if (err == 0) return 0;
    if (v.why[0] != '\0') return deny(c, cr, err, v.why);
    return name_why(c, cr, err, to);                  /* the name check speaks before the referee */
}

static int do_relabel(tree_ctx_t *c, const tl_cred_t *cr, wfs_whatif_t *w, const wfs_scene_t *view,
                      const vren_t *r, const char *from, const char *to) {
    if (tl_check_access(cr, &r->obj, TL_W) != 0) {                                  /* FS-57 */
        perm_why(c, cr, &r->obj, from, 0);
        return EACCES;
    }
    if (tl_check_access(cr, &r->dst_parent, TL_W) != 0) {
        char parent[TL_MAX_PATH], leaf[WFS_NAME_LEN + 16];
        (void)tl_path_split(to, parent, sizeof parent, leaf, sizeof leaf);
        perm_why(c, cr, &r->dst_parent, parent, 1);
        return EACCES;
    }
    int err = whatif_set_name(w, view, r->obj.id, r->dst_leaf);
    return err == 0 ? 0 : name_why(c, cr, err, to);
}

/* A copy the world has caught up with is empty and gives its slot back; only its owner's own
 * reads did that so far. Called when a user finds every slot taken. */
static void reclaim(const wfs_scene_t *live) {
    for (int i = 0; i < WFS_WHATIF_USERS; i++) {
        wfs_whatif_t *s = &wset.slot[i];
        if (!s->in_use) continue;
        (void)whatif_prune(s, live);
        if (whatif_count(s) == 0) whatif_set_release(&wset, s->uid);
    }
}

static int rename_locked(tree_ctx_t *c, const tl_cred_t *cr, const wfs_scene_t *live,
                         wfs_scene_t *view, const char *from, const char *to) {
    int err = 0;
    pthread_mutex_lock(&set_lock);
    wfs_whatif_t *w = whatif_set_get(&wset, cr->uid);
    if (w == NULL) {
        reclaim(live);
        w = whatif_set_get(&wset, cr->uid);
    }
    if (w == NULL) {
        err = deny(c, cr, EBUSY, WFS_WHATIF_WHY_FULL);
    } else {
        vren_t r;
        vr_kind_e kind = VR_NOTHING;
        (void)whatif_prune(w, live);
        (void)whatif_view(w, live, view);
        memset(&r, 0, sizeof r);
        err = decide(c, cr, view, from, to, &r, &kind);
        if (err == 0 && kind == VR_MOVE) err = do_move(c, cr, w, live, &r, from, to);
        if (err == 0 && kind == VR_RELABEL) err = do_relabel(c, cr, w, view, &r, from, to);
        if (err == 0 && kind != VR_NOTHING) tree_why_clear(c, cr->uid);   /* content.md 4.4 */
        if (whatif_count(w) == 0) whatif_set_release(&wset, cr->uid);
    }
    pthread_mutex_unlock(&set_lock);
    return err;
}

int tw_rename(tree_ctx_t *c, const tl_cred_t *cr, const char *from, const char *to) {
    wfs_scene_t *live = malloc(sizeof *live);
    wfs_scene_t *view = malloc(sizeof *view);
    int err;
    if (live == NULL || view == NULL) err = ENOMEM;
    else if (tree_snapshot(c, live) != 0) err = EAGAIN;
    else err = rename_locked(c, cr, live, view, from, to);
    free(live);
    free(view);
    return err;
}
