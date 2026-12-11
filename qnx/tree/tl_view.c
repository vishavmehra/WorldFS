/* qnx/tree/tl_view.c -- what /whatif and /past are made of, as seen by the glue (pure).
 *
 * Opening, resolving and refusing on the two extra mounts, and the choice of scene for an open
 * (tl_view.h). The scenes themselves come from tl_whatif.c (the caller's copy) and tl_past.c
 * (the snapshots); everything else about a path is the resolver's, as in /world.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tl_view.h"

/* PLACEHOLDER: content.md 4.2 has no row for these; qnx/referee/why.c should own the sentences. */
#define WFS_VIEW_WHY_WHATIF_RO "/whatif is a copy of the world. Only mv works in it.\n"
#define WFS_VIEW_WHY_PAST_RO   "/past shows what was. It cannot be changed.\n"

static const char *ro_text(int mount) {
    return mount == TV_WHATIF ? WFS_VIEW_WHY_WHATIF_RO : WFS_VIEW_WHY_PAST_RO;
}

static const char *plan_name(int view) {
    return view == TV_WHATIF ? "commit" : "restore";
}

static void plan_node(tl_node_t *n) {
    memset(n, 0, sizeof *n);
    n->kind = TK_CTRL_FILE;
    n->sel = TC_VIEW_PLAN;
    n->mode = 0444;
    n->gid = WFS_GID_OPERATOR;                     /* as the files of /world/.wfs */
    n->atime_ns = n->mtime_ns = n->ctime_ns = tree_now_ns();
}

/* The scene a path of the mount is read from, copied into *vs, and the part of the path inside it.
 * /whatif: the caller's copy. /past: the snapshot the first component names; for /past itself
 * *root is 1 and *vs is not written. */
static int locate(tree_ctx_t *c, int mount, uint32_t uid, const char *path, wfs_scene_t *vs,
                  const char **rest, int64_t *t_s, int *root) {
    *root = 0;
    *t_s = 0;
    *rest = path;
    if (mount == TV_WHATIF) return tw_scene(c, uid, vs);
    if (path[0] == '\0') {
        *root = 1;
        return 0;
    }
    char word[TL_MAX_PATH];
    const char *slash = strchr(path, '/');
    size_t n = slash != NULL ? (size_t)(slash - path) : strlen(path);
    if (n >= sizeof word) return ENOENT;
    memcpy(word, path, n);
    word[n] = '\0';
    *rest = slash != NULL ? slash + 1 : path + n;
    return tp_find(word, vs, t_s);
}

/* A path below the scene root. The files of /world/.wfs are not here: one plan file takes their
 * place, and a write to any of them is read-only rather than missing. */
static int find_node(int mount, const tl_cred_t *cr, const wfs_scene_t *vs, const char *rest,
                     int want, tl_node_t *node) {
    if (strncmp(rest, ".wfs/", 5) == 0) {
        if (strcmp(rest + 5, plan_name(mount)) == 0) {
            plan_node(node);
            return 0;
        }
        return (want & TL_W) ? EROFS : ENOENT;
    }
    return tl_resolve(vs, cr, rest, node);
}

int tv_open(tree_ctx_t *c, int mount, const tl_cred_t *cr, const char *path, int want, int creat,
            tree_open_t *o) {
    wfs_scene_t *vs = malloc(sizeof *vs);
    const char *rest;
    int64_t t_s;
    int root;
    tl_node_t node;
    if (vs == NULL) return ENOMEM;
    memset(&node, 0, sizeof node);
    int err = locate(c, mount, cr->uid, path, vs, &rest, &t_s, &root);
    if (err == 0 && root) tp_root_node(&node);
    else if (err == 0) err = find_node(mount, cr, vs, rest, want, &node);
    if (err == ENOENT && creat) err = EROFS;                         /* FS-63, FS-89 */
    if (err == 0 && (want & TL_W)) err = node.is_dir ? EISDIR : EROFS;
    if (err == 0) err = tl_check_access(cr, &node, want);
    /* NOT DRAFTED: following a link, as in connect.c (FS-23, FS-86). */
    if (err == 0 && (node.kind == TK_USER_LINK || node.kind == TK_VIEW_LINK)) err = ENOSYS;
    if (err != 0) {
        free(vs);
        if (err == EROFS) tree_why_set(c, cr->uid, ro_text(mount));
        return err;
    }
    o->node = node;
    o->node.streaming = 0;      /* a streaming file is the live one's (stream.c reads /world) */
    o->cred = *cr;
    snprintf(o->path, sizeof o->path, "%s", path);
    o->view = root ? TV_PAST_ROOT : mount;
    o->view_t_s = t_s;
    if (node.is_dir && !root) o->snap = vs; else free(vs);           /* FS-18: one per open */
    return 0;
}

int tv_rename(tree_ctx_t *c, int mount, const tl_cred_t *cr, const char *from, const char *to) {
    if (mount != TV_WHATIF) return tv_refuse(c, mount, cr);
    return tw_rename(c, cr, from, to);
}

int tv_refuse(tree_ctx_t *c, int mount, const tl_cred_t *cr) {
    tree_why_set(c, cr->uid, ro_text(mount));
    return EROFS;
}

int tv_readlink(tree_ctx_t *c, int mount, const tl_cred_t *cr, const char *path, char *target,
                size_t cap, size_t *len) {
    wfs_scene_t *vs = malloc(sizeof *vs);
    const char *rest;
    int64_t t_s;
    int root;
    tl_node_t n;
    if (vs == NULL) return ENOMEM;
    int err = locate(c, mount, cr->uid, path, vs, &rest, &t_s, &root);
    if (err == 0 && root) err = EINVAL;
    if (err == 0) err = tl_resolve(vs, cr, rest, &n);
    if (err == 0) err = tree_readlink_node(vs, &n, target, cap, len);
    free(vs);
    return err;
}

int tv_snapshot(tree_ctx_t *c, const tree_open_t *o, wfs_scene_t *out) {
    if (o->view == TV_WHATIF) return tw_scene(c, o->cred.uid, out);
    if (o->view == TV_PAST) return tp_scene(o->view_t_s, out);
    return tree_snapshot(c, out) == 0 ? 0 : EAGAIN;                  /* /world and /past itself */
}

int tv_dir_entry(const tree_open_t *o, uint32_t index, char *name, size_t name_cap,
                 tl_node_t *entry) {
    if (o->view == TV_PAST_ROOT) return tp_root_entry(index, name, name_cap, entry);
    if (o->view != TV_LIVE && o->node.kind == TK_CTRL_DIR) {     /* .wfs: the plan only */
        if (index != 0) return 0;
        snprintf(name, name_cap, "%s", plan_name(o->view));
        plan_node(entry);
        return 1;
    }
    return tl_dir_entry(o->snap, &o->node, index, name, name_cap, entry);
}

long tv_plan_read(tree_ctx_t *c, tree_open_t *o, char *buf, size_t cap) {
    wfs_scene_t *target = malloc(sizeof *target);
    size_t n = 0;
    if (target == NULL) return -ENOMEM;
    int err = tv_snapshot(c, o, target);          /* the scene this open shows is what to match */
    if (err == 0) err = tv_plan(c, &o->cred, target, plan_name(o->view), buf, cap, &n);
    free(target);
    return err != 0 ? -(long)err : (long)n;
}
