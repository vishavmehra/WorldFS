/* qnx/tree/connect.c -- path-level requests: open, unlink, rename, mknod, link, readlink, unblock.
 * PROTECTED (tree/connect.c, constraints.md section 1).
 *
 * rename is the heart of WorldFS: `mv /world/shelf/gear /world/orders/1042/` arrives here as one
 * _IO_CONNECT_RENAME message (filesystem-spec 4.1). The order of checks is the order of FS-47 and
 * FS-110: the first check to fail decides the errno. Every refusal sets the caller's why text,
 * emits a refused event and is audit-logged (FS-66, FS-111, FS-120). The sentences are the table
 * of content.md 4.2, built by qnx/referee/why.c.
 *
 * A rename blocks this thread until the move is verified (FS-48, queue.c). If the client is
 * interrupted meanwhile, tree_conn_unblock answers it and the move goes on without a reply.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tl_log.h"
#include "tree.h"
#include "../referee/why.h"

/* ---- the words of a refusal ------------------------------------------------------------- */

static void ids_text(char *out, size_t cap, uint32_t id, int is_group) {
    char name[64];
    int rc = is_group ? tree_group_name(id, name, sizeof name) : tree_user_name(id, name, sizeof name);
    if (rc != 0) snprintf(name, sizeof name, "%s%u", is_group ? "gid" : "uid", (unsigned)id);
    snprintf(out, cap, "%s", name);
}

/* The caller's own groups, by name, comma-separated, primary group first. */
static void groups_text(char *out, size_t cap, const tl_cred_t *cr) {
    char one[64];
    out[0] = '\0';
    ids_text(one, sizeof one, cr->gid, 1);
    snprintf(out, cap, "%s", one);
    for (uint32_t i = 0; i < cr->ngroups && i < WFS_IPC_MAX_GROUPS; i++) {
        if (cr->groups[i] == cr->gid) continue;
        ids_text(one, sizeof one, cr->groups[i], 1);
        size_t n = strlen(out);
        if (n + strlen(one) + 2 >= cap) break;
        snprintf(out + n, cap - n, ",%s", one);
    }
}

/* EACCES, content.md 4.2 rows "Not permitted": the object's owner and mode, or the place's. */
static void why_perm(tree_ctx_t *c, const tl_cred_t *cr, const tl_node_t *n, const char *path,
                     int is_place) {
    char why[WFS_WHY_LEN], owner[64], group[64], user[64], groups[128];
    ids_text(owner, sizeof owner, n->uid, 0);
    ids_text(group, sizeof group, n->gid, 1);
    ids_text(user, sizeof user, cr->uid, 0);
    groups_text(groups, sizeof groups, cr);
    if (is_place) {
        why_format_perm_dest(why, sizeof why, path, owner, group, user, groups);
    } else {
        why_format_perm_object(why, sizeof why, path, owner, group, n->mode, user, groups);
    }
    tree_why_set(c, cr->uid, why);
}

/* The record of a refusal (FS-111, FS-120): why is already set by the caller. A refused move,
 * rename or discard is also the last operation shown in .wfs/status. */
static int refused(tree_ctx_t *c, const tl_cred_t *cr, const char *op, const char *src,
                   const char *dst, int err) {
    tree_event_refused(c, err, src);
    tree_audit(c, cr, op, src, dst, err, NULL, 0);
    if (strcmp(op, "mv") == 0 || strcmp(op, "rename") == 0 || strcmp(op, "unlink") == 0) {
        tree_last_set(c, cr, op, src, dst, err, 0);
    }
    return err;
}

static int refuse(tree_ctx_t *c, const tl_cred_t *cr, const char *op, const char *src,
                  const char *dst, int err, const char *why) {
    tree_why_set(c, cr->uid, why);
    return refused(c, cr, op, src, dst, err);
}

/* PLACEHOLDER: content.md 4.2 has no row for a write into a view or a bad new name; the tree's
 * own words stand until qnx/referee/why.c owns them. */
#define WFS_TREE_WHY_VIEW_RO  "Views are read-only. The objects they list are moved by their own path.\n"
#define WFS_TREE_WHY_BAD_NAME "The new name is not valid. Names are lower case letters, digits, " \
                              "'-', '_' and '.', and do not start with a dot.\n"

/* A snapshot of the scene for this request, or an errno. */
static int take_snap(tree_ctx_t *c, wfs_scene_t **out) {
    wfs_scene_t *snap = malloc(sizeof *snap);
    if (snap == NULL) return ENOMEM;
    if (tree_snapshot(c, snap) != 0) { free(snap); return EAGAIN; }
    *out = snap;
    return 0;
}

static int is_view_kind(tl_kind_e k) {
    return k == TK_VIEW_ROOT || k == TK_VIEW_DIR || k == TK_VIEW_LINK;
}

/* ---- open ------------------------------------------------------------------------------- */

static int open_flags_to_access(uint32_t ioflag) {
    int want = 0;
    // VERIFY IN QNX 8.0: msg->connect.ioflag carries _IO_FLAG_RD / _IO_FLAG_WR (O_* access + 1)
    if (ioflag & _IO_FLAG_RD) want |= TL_R;
    if (ioflag & _IO_FLAG_WR) want |= TL_W;
    return want;
}

/* FS-63: create by writing is refused; FS-89: nothing is created inside a view. */
static int open_create_refused(tree_ctx_t *c, const wfs_scene_t *snap, const tl_cred_t *cred,
                               const char *path) {
    tl_node_t parent;
    char leaf[WFS_NAME_LEN + 16], why[WFS_WHY_LEN];
    int err = tl_resolve_parent(snap, cred, path, &parent, leaf, sizeof leaf);
    if (err) return err;                                   /* the folder is not there either */
    if (is_view_kind(parent.kind)) return refuse(c, cred, "create", path, "", EROFS, WFS_TREE_WHY_VIEW_RO);
    why_format_no_create(why, sizeof why);
    return refuse(c, cred, "create", path, "", EPERM, why);
}

static int tree_open(resmgr_context_t *ctp, io_open_t *msg, struct tree_mount *h, void *extra) {
    (void)extra;
    tree_ctx_t *c = h->ctx;
    tl_cred_t cred;
    char path[TL_MAX_PATH];
    int err = tree_cred_from_ctp(ctp, &cred);
    if (err) return err;

    // VERIFY IN QNX 8.0: msg->connect.path is relative to the attach point, no leading slash
    if (tl_path_clean(msg->connect.path, path, sizeof path) != 0) return EINVAL;
    wfs_scene_t *snap;
    if ((err = take_snap(c, &snap)) != 0) return err;

    tl_node_t node;
    err = tl_resolve(snap, &cred, path, &node);
    uint32_t ioflag = msg->connect.ioflag;
    if (err == ENOENT && (ioflag & O_CREAT)) err = open_create_refused(c, snap, &cred, path);
    if (err == 0 && (ioflag & O_CREAT) && (ioflag & O_EXCL)) err = EEXIST;
    if (err == 0 && node.is_dir && (ioflag & _IO_FLAG_WR)) err = EISDIR;
    if (err == 0) err = tl_check_access(&cred, &node, open_flags_to_access(ioflag));
    if (err == 0 && (node.kind == TK_USER_LINK || node.kind == TK_VIEW_LINK)) {
        // NOT DRAFTED: following a symlink (FS-23, FS-86) needs the link reply of the open
        // message (struct _io_connect_link_reply). Until then opening through a link fails.
        err = ENOSYS;
    }
    if (err) { free(snap); return err; }

    wfs_ocb_t *ocb = calloc(1, sizeof *ocb);
    if (ocb == NULL) { free(snap); return ENOMEM; }
    ocb->o.node = node;
    ocb->o.cred = cred;
    snprintf(ocb->o.path, sizeof ocb->o.path, "%s", path);
    if (node.is_dir) ocb->o.snap = snap; else free(snap);               /* FS-18: one per open */

    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_ocb_attach.html): iofunc_ocb_attach(ctp, msg, ocb, attr, io_funcs) with our own OCB;
    // skipping iofunc_open() because permissions were decided above from L6's rules, not from
    // attr->mode
    err = iofunc_ocb_attach(ctp, msg, &ocb->base, &h->attr, tree_io_table);
    if (err != EOK) {
        free(ocb->o.snap);
        free(ocb);
        return err;
    }
    return EOK;
}

/* ---- rename ----------------------------------------------------------------------------- */

typedef enum { REN_MOVE, REN_RELABEL, REN_NOTHING } ren_kind_e;

typedef struct {
    ren_kind_e kind;
    tl_node_t obj, src_parent, dst_parent;
    char src_leaf[WFS_NAME_LEN + 16], dst_leaf[WFS_NAME_LEN + 16];
} ren_t;

/* The physical-move or relabel decision of FS-47 up to the permission check: resolve, then the
 * structure of the names, then permission. 0 and r->kind, or the errno (already recorded). */
static int rename_decide(tree_ctx_t *c, const tl_cred_t *cr, const wfs_scene_t *snap,
                         const char *from, const char *to, ren_t *r) {
    tl_node_t existing;
    char why[WFS_WHY_LEN];
    int err = tl_resolve(snap, cr, from, &r->obj);
    if (err == 0) err = tl_resolve_parent(snap, cr, from, &r->src_parent, r->src_leaf, sizeof r->src_leaf);
    if (err == 0) err = tl_resolve_parent(snap, cr, to, &r->dst_parent, r->dst_leaf, sizeof r->dst_leaf);
    if (err) return err;

    if (is_view_kind(r->obj.kind) || is_view_kind(r->dst_parent.kind)) {           /* FS-54, D-96 */
        return refuse(c, cr, "rename", from, to, EROFS, WFS_TREE_WHY_VIEW_RO);
    }
    if (r->obj.kind == TK_PLACE || r->obj.kind == TK_ZONE) {                       /* FS-29 */
        why_format_fixed_place(why, sizeof why, from);
        return refuse(c, cr, "rename", from, to, EPERM, why);
    }
    if (r->obj.kind != TK_OBJECT) {
        return refuse(c, cr, "rename", from, to, EPERM,
                      "Only objects can be renamed or moved.\n");                   /* PLACEHOLDER */
    }
    if (tl_resolve(snap, cr, to, &existing) == 0) {                                /* FS-53 */
        if (existing.kind == TK_OBJECT && existing.id == r->obj.id) {
            r->kind = REN_NOTHING;                              /* mv gear gear: nothing to do */
            return 0;
        }
        /* PLACEHOLDER: no sentence in content.md 4.2 for EEXIST. */
        snprintf(why, sizeof why, "%.100s is already there. Names are not overwritten.\n", to);
        return refuse(c, cr, "mv", from, to, EEXIST, why);
    }
    if (strcmp(r->src_leaf, r->dst_leaf) != 0 && tl_valid_name(r->dst_leaf) != 0) { /* FS-6, FS-10 */
        return refuse(c, cr, "rename", from, to, EINVAL, WFS_TREE_WHY_BAD_NAME);
    }
    if (r->src_parent.kind == r->dst_parent.kind && r->src_parent.id == r->dst_parent.id) {
        r->kind = REN_RELABEL;                                                      /* FS-56 */
        return 0;
    }
    if (tl_is_inside(snap, r->obj.id, r->dst_parent.id)) {                         /* FS-55 first */
        return refuse(c, cr, "mv", from, to, EINVAL,
                      "An object cannot be moved into itself.\n");                  /* PLACEHOLDER */
    }
    if (!tl_is_destination(snap, &r->dst_parent)) {                                /* FS-54 */
        char parent[TL_MAX_PATH], leaf[WFS_NAME_LEN + 16];
        (void)tl_path_split(to, parent, sizeof parent, leaf, sizeof leaf);
        why_format_not_place(why, sizeof why, parent[0] != '\0' ? parent : "/world");
        return refuse(c, cr, "mv", from, to, ENOTDIR, why);
    }
    r->kind = REN_MOVE;
    return 0;
}

/* FS-43, FS-44: w on the object, on the place it leaves and on the place it enters, then the sticky
 * bit. The sentence names whichever failed first. 0 or EACCES (recorded). */
static int rename_permit(tree_ctx_t *c, const tl_cred_t *cr, const ren_t *r, const char *from,
                         const char *to) {
    char parent[TL_MAX_PATH], leaf[WFS_NAME_LEN + 16];
    if (tl_check_move(cr, &r->obj, &r->src_parent, &r->dst_parent) == 0) return 0;
    if (tl_check_access(cr, &r->obj, TL_W) != 0) {
        why_perm(c, cr, &r->obj, from, 0);
    } else if (tl_check_access(cr, &r->dst_parent, TL_W) != 0) {
        (void)tl_path_split(to, parent, sizeof parent, leaf, sizeof leaf);
        why_perm(c, cr, &r->dst_parent, parent, 1);
    } else {
        (void)tl_path_split(from, parent, sizeof parent, leaf, sizeof leaf);
        why_perm(c, cr, &r->src_parent, parent, 1);          /* the source place, or its sticky bit */
    }
    return refused(c, cr, "mv", from, to, EACCES);
}

/* FS-56 to FS-58: a rename inside one parent changes the name only (no referee, no motion). */
static int do_relabel(tree_ctx_t *c, const tl_cred_t *cr, const ren_t *r, const char *from,
                      const char *to) {
    wfs_msg_rename_req_t req;
    wfs_msg_status_t rep;
    if (tl_check_access(cr, &r->obj, TL_W) != 0) {                                 /* FS-57 */
        why_perm(c, cr, &r->obj, from, 0);
        return refused(c, cr, "rename", from, to, EACCES);
    }
    if (tl_check_access(cr, &r->dst_parent, TL_W) != 0) {
        char parent[TL_MAX_PATH], leaf[WFS_NAME_LEN + 16];
        (void)tl_path_split(to, parent, sizeof parent, leaf, sizeof leaf);
        why_perm(c, cr, &r->dst_parent, parent, 1);
        return refused(c, cr, "rename", from, to, EACCES);
    }
    memset(&req, 0, sizeof req);
    wfs_hdr_init(&req.hdr, WFS_MSG_RENAME_REQ, 0);
    req.object_id = r->obj.id;
    req.user_named = 1;                                                            /* FS-58 */
    /* tl_valid_name has limited the leaf to a name that fits; req was zeroed, so it stays NUL-ended. */
    memcpy(req.name, r->dst_leaf, strnlen(r->dst_leaf, sizeof req.name - 1));
    int err = tree_send(c->scene_coid, &req, sizeof req, &rep, sizeof rep);
    if (err == 0) err = rep.err;
    tree_audit(c, cr, "rename", from, to, err, NULL, 0);
    tree_last_set(c, cr, "rename", from, to, err, 0);
    if (err == 0) {
        tree_event_to(c, "renamed", from, to);
        tree_why_clear(c, cr->uid);
    } else {
        tree_event_refused(c, err, from);
    }
    return err;
}

static int tree_rename(resmgr_context_t *ctp, io_rename_t *msg, struct tree_mount *h,
                       io_rename_extra_t *extra) {
    tree_ctx_t *c = h->ctx;
    tl_cred_t cr;
    char from[TL_MAX_PATH], to[TL_MAX_PATH];
    int err = tree_cred_from_ctp(ctp, &cr);
    if (err) return err;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.getting_started/topic/s1_resmgr_io_rename.html)
    // Docs: "given the new name in path and the original name in the path member of the passed
    // extra parameter". The first draft had the two the wrong way round.
    // VERIFY IN QNX 8.0: is extra->path relative to the attach point, like connect.path?
    if (tl_path_clean(extra->path, from, sizeof from) != 0 ||
        tl_path_clean(msg->connect.path, to, sizeof to) != 0) {
        return EINVAL;
    }

    wfs_scene_t *snap;
    if ((err = take_snap(c, &snap)) != 0) return err;
    ren_t r;
    memset(&r, 0, sizeof r);
    err = rename_decide(c, &cr, snap, from, to, &r);
    free(snap);
    if (err != 0 || r.kind == REN_NOTHING) return err;
    if (r.kind == REN_RELABEL) return do_relabel(c, &cr, &r, from, to);
    if ((err = rename_permit(c, &cr, &r, from, to)) != 0) return err;

    /* FS-52: the destination's last component renames the object too, when it differs. */
    tree_move_req_t rq = { r.obj.id, r.dst_parent.id,
                           strcmp(r.src_leaf, r.dst_leaf) != 0 ? r.dst_leaf : NULL,
                           from, to, 0, ctp->rcvid };
    err = tree_move(c, &cr, &rq);                                      /* blocks (FS-48) */
    return err == TREE_MOVE_NOREPLY ? _RESMGR_NOREPLY : err;
}

/* ---- unlink, mknod, link, readlink ------------------------------------------------------ */

static int tree_unlink(resmgr_context_t *ctp, io_unlink_t *msg, struct tree_mount *h,
                       void *reserved) {
    (void)reserved;
    tree_ctx_t *c = h->ctx;
    tl_cred_t cr;
    char path[TL_MAX_PATH], why[WFS_WHY_LEN];
    int err = tree_cred_from_ctp(ctp, &cr);
    if (err) return err;
    if (tl_path_clean(msg->connect.path, path, sizeof path) != 0) return EINVAL;
    wfs_scene_t *snap;
    if ((err = take_snap(c, &snap)) != 0) return err;

    tl_node_t n, bin;
    err = tl_resolve(snap, &cr, path, &n);
    // VERIFY IN QNX 8.0: rmdir() marks its unlink with S_IFDIR in msg->connect.mode. If it does,
    // rmdir on an object is refused here (FS-29, D-116), so `rm -r` can never bin objects one by one.
    if (err == 0 && n.kind == TK_OBJECT && S_ISDIR(msg->connect.mode)) {
        free(snap);
        why_format_no_delete(why, sizeof why);
        return refuse(c, &cr, "rmdir", path, "", EPERM, why);
    }
    if (err == 0 && n.kind == TK_OBJECT) {                             /* FS-59: a move to bin */
        int have_bin = tl_resolve(snap, &cr, "bin", &bin) == 0 && bin.kind == TK_PLACE;
        tl_node_t src_parent;
        char leaf[WFS_NAME_LEN + 16];
        if (have_bin) err = tl_resolve_parent(snap, &cr, path, &src_parent, leaf, sizeof leaf);
        free(snap);
        if (!have_bin) {                                               /* FS-60 */
            why_format_no_delete(why, sizeof why);
            return refuse(c, &cr, "unlink", path, "", EROFS, why);
        }
        if (err) return err;
        if (tl_check_move(&cr, &n, &src_parent, &bin) != 0) {
            why_perm(c, &cr, &n, path, 0);
            return refused(c, &cr, "unlink", path, "bin", EACCES);
        }
        tree_move_req_t rq = { n.id, bin.id, NULL, path, "bin", 0, ctp->rcvid };
        err = tree_move(c, &cr, &rq);
        return err == TREE_MOVE_NOREPLY ? _RESMGR_NOREPLY : err;
    }
    free(snap);
    if (err) return err;
    // VERIFY IN QNX 8.0: rmdir() arrives here, as _IO_CONNECT_UNLINK, like unlink(); nothing in
    // sys/iomsg.h tells them apart. A zone is the only directory either may remove (FS-27).
    if (n.kind == TK_ZONE) return tree_zone_rmdir(c, &cr, path);
    if (n.kind == TK_USER_LINK) return ENOSYS;   /* NOT DRAFTED: user symlinks (FS-61) */
    if (is_view_kind(n.kind)) return refuse(c, &cr, "unlink", path, "", EROFS, WFS_TREE_WHY_VIEW_RO);
    why_format_no_delete(why, sizeof why);
    return refuse(c, &cr, "unlink", path, "", EPERM, why);
}

static int tree_mknod(resmgr_context_t *ctp, io_mknod_t *msg, struct tree_mount *h,
                      void *reserved) {
    (void)reserved;
    tl_cred_t cr;
    char path[TL_MAX_PATH], why[WFS_WHY_LEN];
    int err = tree_cred_from_ctp(ctp, &cr);
    if (err) return err;
    // VERIFY IN QNX 8.0: mkdir() and mknod() both arrive as _IO_CONNECT_MKNOD; the type bits are
    // in msg->connect.mode
    if (tl_path_clean(msg->connect.path, path, sizeof path) != 0) return EINVAL;
    if (S_ISDIR(msg->connect.mode)) {         /* FS-24 to FS-26: tl_zone.c judges and asks wfs-scene */
        return tree_zone_mkdir(h->ctx, &cr, path, (uint32_t)(msg->connect.mode & 07777));
    }
    why_format_no_create(why, sizeof why);
    return refuse(h->ctx, &cr, "mknod", path, "", EPERM, why);          /* FS-64 */
}

static int tree_link(resmgr_context_t *ctp, io_link_t *msg, struct tree_mount *h,
                     io_link_extra_t *extra) {
    (void)extra;
    tl_cred_t cr;
    char path[TL_MAX_PATH], parent[TL_MAX_PATH], leaf[WFS_NAME_LEN + 16], why[WFS_WHY_LEN];
    int err = tree_cred_from_ctp(ctp, &cr);
    if (err) return err;
    // VERIFY IN QNX 8.0: link() and symlink() both reach this handler; connect.extra_type tells
    // them apart (_IO_CONNECT_EXTRA_SYMLINK for symlink)
    if (msg->connect.extra_type == _IO_CONNECT_EXTRA_SYMLINK) {
        return ENOSYS;                                              /* NOT DRAFTED, FS-67 */
    }
    if (tl_path_clean(msg->connect.path, path, sizeof path) != 0) return EINVAL;
    // VERIFY IN QNX 8.0: for link() the existing file is in extra->path; until that is confirmed
    // the sentence names the new name, which is the only one this handler is sure of.
    (void)tl_path_split(path, parent, sizeof parent, leaf, sizeof leaf);
    why_format_no_copy(why, sizeof why, leaf);
    return refuse(h->ctx, &cr, "link", path, "", EMLINK, why);          /* FS-65 */
}

static int tree_readlink(resmgr_context_t *ctp, io_readlink_t *msg, struct tree_mount *h,
                         void *reserved) {
    (void)reserved;
    tree_ctx_t *c = h->ctx;
    tl_cred_t cr;
    char path[TL_MAX_PATH];
    int err = tree_cred_from_ctp(ctp, &cr);
    if (err) return err;
    if (tl_path_clean(msg->connect.path, path, sizeof path) != 0) return EINVAL;
    wfs_scene_t *snap;
    if ((err = take_snap(c, &snap)) != 0) return err;
    tl_node_t n;
    /* Outlives this function: the reply is built after the handler returns. One request at a
     * time per thread, so a thread-local buffer is enough. */
    // VERIFY IN QNX 8.0: __thread storage under qcc
    static __thread char target[TL_MAX_PATH];
    size_t len = 0;
    err = tl_resolve(snap, &cr, path, &n);
    if (err == 0) err = tree_readlink_node(snap, &n, target, sizeof target, &len);
    free(snap);
    if (err) return err;
    // VERIFY IN QNX 8.0: a readlink reply is the target text in the reply data (not NUL-ended),
    // returned with _RESMGR_PTR after setting the byte count in msg->link_reply
    SETIOV(ctp->iov, target, len);
    return _RESMGR_NPARTS(1);
}

/* ---- the client of a blocked rename goes away (FS-119) ---------------------------------- */

/* The kernel delivers an unblock pulse for a client that was interrupted or killed while its
 * connect message waits for a reply: here, a rename or discard blocked in tree_move. The move is
 * not stopped (FS-119: it ends with the object put down safely); only the reply is dropped. The
 * client gets its EINTR now, and the thread that serves it returns _RESMGR_NOREPLY later, so the
 * request is answered exactly once (I-10). */
static int tree_conn_unblock(resmgr_context_t *ctp, io_pulse_t *msg, struct tree_mount *h,
                             void *reserved) {
    (void)msg; (void)reserved;
    // VERIFY IN QNX 8.0 (sys/resmgr.h:162): connect_funcs.unblock(ctp, msg, handle, reserved), and
    // that ctp->rcvid is the rcvid of the client being unblocked (it is for iofunc_unblock_default)
    int found = tree_move_unblock(h->ctx, ctp->rcvid);
    /* Only a job the queue holds is answered here; its handler then sends nothing (finish returns
     * NOREPLY). A request still being judged, or one already answered, is not in the queue: its own
     * handler answers it, exactly once (I-10), and a reply from here could reach a reused rcvid. */
    // VERIFY IN QNX 8.0: MsgError() on the rcvid of the unblocked client is the reply the
    // library's own default handler sends
    if (found) (void)MsgError(ctp->rcvid, EINTR);        /* -1 only when the client is gone */
    return _RESMGR_NOREPLY;
}

void tree_connect_init(resmgr_connect_funcs_t *f) {
    f->open = tree_open;
    f->rename = tree_rename;
    f->unlink = tree_unlink;
    f->mknod = tree_mknod;
    f->link = tree_link;
    f->readlink = tree_readlink;
    f->unblock = tree_conn_unblock;
}
