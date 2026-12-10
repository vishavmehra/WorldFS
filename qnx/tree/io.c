/* qnx/tree/io.c -- requests on an open node: read, write, stat, chmod, chown, utime, notify.
 *
 * Reads are served from a snapshot and never wait for a move (FS-113). A property's value is
 * taken at the first read and kept for the open (FS-75); a directory listing is taken from one
 * snapshot per open (FS-18). Writes go through the same permission and mode checks as rename.
 * What a node's text is, and what a write to it does, is in the pure files (tl_render_node,
 * tree_control_*); this file only moves bytes between them and the client.
 */
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "tree.h"

#define WFS_TREE_DIR_BUF_BYTES 4096              /* pure array size: one readdir reply buffer */
#define WFS_TREE_NS_PER_S      1000000000ULL     /* pure unit constant */
#define WFS_TREE_TOUCH_POLL_MS 10                /* touch: how often it looks for a new frame */

/* The poll() and select() lists of the mount: one for every live file (FS-79). */
static iofunc_notify_t poll_nop[3];

/* ---- OCB life --------------------------------------------------------------------------- */

static wfs_ocb_t *ocb_calloc(resmgr_context_t *ctp, struct tree_mount *attr) {
    (void)ctp; (void)attr;
    return calloc(1, sizeof(wfs_ocb_t));
}

static void ocb_free(wfs_ocb_t *ocb) {
    if (ocb->base.attr != NULL) tree_stream_forget(ocb->base.attr->ctx, &ocb->o);
    free(ocb->o.snap);
    free(ocb->o.val);
    free(ocb->o.wbuf);
    free(ocb);
}

// QNX 8.0 headers: iofunc_funcs_t sys/iofunc.h:86 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_mount_t.html] iofunc_funcs_t is {nfuncs, ocb_calloc, ocb_free, attr_lock, attr_unlock, attr_trylock} (sys/iofunc.h:293-301); the three lock entries stay NULL
iofunc_funcs_t tree_ocb_funcs = { _IOFUNC_NFUNCS, ocb_calloc, ocb_free, NULL, NULL, NULL };

/* ---- the value of a file ---------------------------------------------------------------- */

static int render_value(tree_ctx_t *c, wfs_ocb_t *ocb) {
    tree_open_t *o = &ocb->o;
    free(o->val);
    o->val = malloc(WFS_TREE_VAL_MAX);
    if (o->val == NULL) return ENOMEM;
    if (o->node.kind == TK_CTRL_FILE) {
        o->val_len = tree_control_render(c, &o->node, o->cred.uid, &o->cursor, o->val,
                                         WFS_TREE_VAL_MAX);
    } else {
        wfs_scene_t *snap = malloc(sizeof *snap);
        if (snap == NULL) return ENOMEM;
        if (tree_snapshot(c, snap) != 0) { free(snap); return EAGAIN; }
        int err = tl_refresh(snap, &o->node);
        if (err == 0 && tree_prop_is_ours(&o->node)) {
            err = tree_prop_render(c, snap, &o->node, o->val, WFS_TREE_VAL_MAX, &o->val_len);
        } else if (err == 0) {
            o->val_len = tl_render_node(snap, &o->node, o->val, WFS_TREE_VAL_MAX);
        }
        free(snap);
        if (err) return err;
    }
    o->val_taken = 1;
    return 0;
}

static int reply_bytes(resmgr_context_t *ctp, const void *data, size_t n) {
    // QNX 8.0 headers: resmgr_msgwrite sys/resmgr.h:263 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/r/resmgr_msgwrite.html] resmgr_msgwrite(ctp, buf, size, offset) copies into the client's buffer
    if (n > 0 && resmgr_msgwrite(ctp, data, n, 0) != (ssize_t)n) return EIO;
    // QNX 8.0 headers: _IO_SET_READ_NBYTES sys/iomsg.h:480; _RESMGR_NPARTS sys/resmgr.h:214 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/read_write_RETURNandREPLY.html] _IO_SET_READ_NBYTES and _RESMGR_NPARTS(0) report the bytes read
    _IO_SET_READ_NBYTES(ctp, n);
    return _RESMGR_NPARTS(0);
}

static int read_file(resmgr_context_t *ctp, io_read_t *msg, wfs_ocb_t *ocb) {
    tree_ctx_t *c = ocb->base.attr->ctx;
    tree_open_t *o = &ocb->o;
    if (!o->val_taken) {
        int err = render_value(c, ocb);
        if (err) return err;
    }
    size_t off = (size_t)ocb->base.offset;
    if (off >= o->val_len) {
        if (!o->node.streaming) return reply_bytes(ctp, NULL, 0);        /* FS-74: EOF */
        if (!o->returned_eof) {                      /* OP-2: a plain cat sees one EOF ... */
            o->returned_eof = 1;
            return reply_bytes(ctp, NULL, 0);
        }
        /* ... a tail -f then blocks (FS-77): park the client; main.c answers it when the file
         * changes. A descriptor opened without blocking gets EAGAIN instead (FS-78). */
        if (ocb->base.ioflag & O_NONBLOCK) return EAGAIN;
        // VERIFY IN QNX 8.0: ctp->rcvid stays valid after the handler returns _RESMGR_NOREPLY
        int err = tree_stream_add(c, ctp->rcvid, o, msg->i.nbytes);
        return err ? err : _RESMGR_NOREPLY;
    }
    size_t n = o->val_len - off;
    if (n > msg->i.nbytes) n = msg->i.nbytes;
    int r = reply_bytes(ctp, o->val + off, n);
    ocb->base.offset += (off64_t)n;
    return r;
}

static int read_dir(resmgr_context_t *ctp, io_read_t *msg, wfs_ocb_t *ocb) {
    char buf[WFS_TREE_DIR_BUF_BYTES];
    size_t used = 0, want = msg->i.nbytes < sizeof buf ? msg->i.nbytes : sizeof buf;
    // VERIFY IN QNX 8.0: for a directory the OCB offset counts entries, as this code uses it
    uint32_t index = (uint32_t)ocb->base.offset;
    char name[WFS_NAME_LEN + 8];
    tl_node_t entry;
    while (tl_dir_entry(ocb->o.snap, &ocb->o.node, index, name, sizeof name, &entry)) {
        size_t nlen = strlen(name);
        // QNX 8.0 headers: d_offset dirent.h:59; d_namelen dirent.h:78 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/d/dirent.html] struct dirent has d_ino, d_offset, d_reclen, d_namelen, d_name[]
        size_t reclen = (offsetof(struct dirent, d_name) + nlen + 1 + 7) & ~(size_t)7;
        if (used + reclen > want) break;
        struct dirent *d = (struct dirent *)(buf + used);
        memset(d, 0, reclen);
        d->d_ino = entry.id;
        d->d_offset = (off_t)(index + 1);
        d->d_reclen = (int16_t)reclen;
        d->d_namelen = (int16_t)nlen;
        memcpy(d->d_name, name, nlen + 1);
        used += reclen;
        index++;
    }
    if (used == 0 && tl_dir_entry(ocb->o.snap, &ocb->o.node, index, name, sizeof name, &entry)) {
        return EINVAL;                                  /* one entry larger than the request */
    }
    ocb->base.offset = (off64_t)index;
    return reply_bytes(ctp, buf, used);
}

static int tree_read(resmgr_context_t *ctp, io_read_t *msg, wfs_ocb_t *ocb) {
    // QNX 8.0 headers: iofunc_read_verify sys/iofunc.h:529 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_read_verify.html] iofunc_read_verify(ctp, msg, ocb, &nonblock) signature and its checks
    int err = iofunc_read_verify(ctp, msg, &ocb->base, NULL);
    if (err != EOK) return err;
    // QNX 8.0 headers: _IO_XTYPE_MASK sys/iomsg.h:132; _IO_XTYPE_NONE sys/iomsg.h:122 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/read_write_Sample_IO_READ.html] _IO_XTYPE_MASK / _IO_XTYPE_NONE names for rejecting extended reads
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    return ocb->o.node.is_dir ? read_dir(ctp, msg, ocb) : read_file(ctp, msg, ocb);
}

/* ---- write ------------------------------------------------------------------------------ */

/* A write to .picklist or .min replaces the whole file (props_place.h). The bytes of this open
 * are kept together and the whole text is handed over after every write, so a bad text is refused
 * to the writer's own write() and the old one stands; a text of several writes is judged whole once
 * the last one is in. */
static int write_place_prop(tree_ctx_t *c, wfs_ocb_t *ocb, const char *data, size_t n) {
    tree_open_t *o = &ocb->o;
    size_t off = (size_t)ocb->base.offset;
    if (off > o->wlen) return EINVAL;                       /* a gap: the file is never sparse */
    if (off + n > (size_t)WFS_PICKLIST_BYTES_MAX + 1u) return EFBIG;
    char *nb = realloc(o->wbuf, off + n + 1);
    if (nb == NULL) return ENOMEM;
    memcpy(nb + off, data, n);
    nb[off + n] = '\0';
    o->wbuf = nb;
    o->wlen = off + n;
    return tree_prop_write(c, &o->node, o->wbuf, o->wlen);
}

static int tree_write(resmgr_context_t *ctp, io_write_t *msg, wfs_ocb_t *ocb) {
    tree_ctx_t *c = ocb->base.attr->ctx;
    tree_open_t *o = &ocb->o;
    // QNX 8.0 headers: iofunc_write_verify sys/iofunc.h:532 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_write_verify.html] iofunc_write_verify(ctp, msg, ocb, NULL) signature
    int err = iofunc_write_verify(ctp, msg, &ocb->base, NULL);
    if (err != EOK) return err;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (o->node.is_dir || !o->node.writable) return EACCES;                  /* FS-76 */
    size_t n = msg->i.nbytes;
    if (n > WFS_RULES_MAX_BYTES) return EFBIG;
    char *data = malloc(n + 1);
    if (data == NULL) return ENOMEM;
    // QNX 8.0 headers: resmgr_msgread sys/resmgr.h:265 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/r/resmgr_msgread.html] resmgr_msgread(ctp, buf, size, offset) with offset past the header
    if (resmgr_msgread(ctp, data, n, sizeof msg->i) != (ssize_t)n) { free(data); return EIO; }
    data[n] = '\0';

    if (o->node.kind == TK_CTRL_FILE) {
        err = tree_control_write(c, &o->node, &o->cred, data, n);
    } else if (o->node.kind == TK_PROPERTY && tree_prop_is_ours(&o->node)) {
        err = write_place_prop(c, ocb, data, n);                          /* .picklist, .min */
    } else {
        // IPC-REQUEST: .class, .mass and .fragile (FS-76, SEC-03) change the scene, and ipc.h has no
        // message for it (only RENAME_REQ and SETATTR_REQ go to wfs-scene). Refused until it has.
        err = ENOSYS;
    }
    free(data);
    if (err) return err;
    ocb->base.offset += (off64_t)n;
    // QNX 8.0 headers: _IO_SET_WRITE_NBYTES sys/iomsg.h:446; _RESMGR_NPARTS sys/resmgr.h:214 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/read_write_Sample_IO_WRITE.html] _IO_SET_WRITE_NBYTES(ctp, n) then _RESMGR_NPARTS(0)
    _IO_SET_WRITE_NBYTES(ctp, n);
    return _RESMGR_NPARTS(0);
}

/* ---- stat and attribute changes --------------------------------------------------------- */

static int tree_stat(resmgr_context_t *ctp, io_stat_t *msg, wfs_ocb_t *ocb) {
    tree_ctx_t *c = ocb->base.attr->ctx;
    wfs_scene_t *snap = malloc(sizeof *snap);
    if (snap == NULL) return ENOMEM;
    if (tree_snapshot(c, snap) != 0) { free(snap); return EAGAIN; }
    int err = ocb->o.node.kind == TK_CTRL_FILE || ocb->o.node.kind == TK_CTRL_DIR
                  ? 0 : tl_refresh(snap, &ocb->o.node);
    if (err == 0 && tree_prop_is_ours(&ocb->o.node)) {      /* st_size of .history, .image.jpg, ... */
        char *tmp = malloc(WFS_TREE_VAL_MAX);
        size_t len = 0;
        if (tmp != NULL && tree_prop_render(c, snap, &ocb->o.node, tmp, WFS_TREE_VAL_MAX, &len) == 0) {
            ocb->o.node.size = len;
        }
        free(tmp);
    }
    free(snap);
    if (err) return err;

    const tl_node_t *n = &ocb->o.node;
    struct stat *st = &msg->o;
    memset(st, 0, sizeof *st);
    st->st_ino = n->id;                                                      /* FS-12 */
    st->st_mode = (mode_t)(n->mode & 07777);
    st->st_mode |= n->is_dir ? S_IFDIR
                             : (n->kind == TK_USER_LINK || n->kind == TK_VIEW_LINK ? S_IFLNK
                                                                                   : S_IFREG);
    st->st_nlink = n->is_dir ? 2 : 1;
    st->st_uid = n->uid;
    st->st_gid = n->gid;
    st->st_size = (off_t)n->size;                                            /* FS-30 */
    st->st_atime = (time_t)(n->atime_ns / WFS_TREE_NS_PER_S);                         /* FS-32 */
    st->st_mtime = (time_t)(n->mtime_ns / WFS_TREE_NS_PER_S);                         /* FS-31 */
    st->st_ctime = (time_t)(n->ctime_ns / WFS_TREE_NS_PER_S);
    // QNX 8.0 headers: _RESMGR_PTR sys/resmgr.h:216 (built with qcc, not run). replying with the stat struct in msg->o via _RESMGR_PTR
    return _RESMGR_PTR(ctp, st, sizeof *st);
}

static int set_attr(tree_ctx_t *c, wfs_ocb_t *ocb, uint32_t which, uint32_t uid, uint32_t gid,
                    uint32_t mode, const char *op) {
    wfs_msg_setattr_req_t req;
    wfs_msg_status_t rep;
    memset(&req, 0, sizeof req);
    wfs_hdr_init(&req.hdr, WFS_MSG_SETATTR_REQ, 0);
    req.object_id = ocb->o.node.id;
    req.which = which;
    req.uid = uid;
    req.gid = gid;
    req.mode = mode;
    int err = tree_send(c->scene_coid, &req, sizeof req, &rep, sizeof rep);
    if (err == 0) err = rep.err;
    tree_audit(c, &ocb->o.cred, op, ocb->o.path, "", err, NULL, 0);          /* FS-120 */
    return err;
}

static int tree_chmod(resmgr_context_t *ctp, io_chmod_t *msg, wfs_ocb_t *ocb) {
    (void)ctp;
    tree_ctx_t *c = ocb->base.attr->ctx;
    const tl_node_t *n = &ocb->o.node;
    if (n->kind != TK_OBJECT && n->kind != TK_PLACE && n->kind != TK_ZONE) return EPERM;   /* FS-37 */
    int err = tl_check_chmod(&ocb->o.cred, n);
    if (err) { tree_audit(c, &ocb->o.cred, "chmod", ocb->o.path, "", err, NULL, 0); return err; }
    return set_attr(c, ocb, WFS_ATTR_MODE, 0, 0, (uint32_t)(msg->i.mode & 07777), "chmod");
}

static int tree_chown(resmgr_context_t *ctp, io_chown_t *msg, wfs_ocb_t *ocb) {
    (void)ctp;
    tree_ctx_t *c = ocb->base.attr->ctx;
    const tl_node_t *n = &ocb->o.node;
    if (n->kind != TK_OBJECT && n->kind != TK_PLACE && n->kind != TK_ZONE) return EPERM;
    int err = tl_check_chown(&ocb->o.cred, n);                               /* FS-38 */
    if (err) { tree_audit(c, &ocb->o.cred, "chown", ocb->o.path, "", err, NULL, 0); return err; }
    uint32_t which = 0;
    // QNX 8.0 headers: io_chown_t sys/iomsg.h:674 (built with qcc, not run). io_chown_t carries i.uid and i.gid, with (uid_t)-1 meaning "leave"
    if (msg->i.uid != (uid_t)-1) which |= WFS_ATTR_UID;
    if (msg->i.gid != (gid_t)-1) which |= WFS_ATTR_GID;
    return set_attr(c, ocb, which, (uint32_t)msg->i.uid, (uint32_t)msg->i.gid, 0, "chown");
}

/* touch: wait for the next camera confirmation of the object (FS-40, FS-41). The eyes run
 * continuously; there is no "look now" message in ipc.h, so this only waits for it. */
static int tree_utime(resmgr_context_t *ctp, io_utime_t *msg, wfs_ocb_t *ocb) {
    (void)ctp; (void)msg;
    tree_ctx_t *c = ocb->base.attr->ctx;
    if (ocb->o.node.kind != TK_OBJECT) return EPERM;
    wfs_scene_t *snap = malloc(sizeof *snap);
    if (snap == NULL) return ENOMEM;
    uint64_t start = tree_mono_ns();
    int err = ESTALE;
    while (tree_mono_ns() < start + (uint64_t)WFS_VERIFY_TIMEOUT_MS * 1000000ULL) {
        if (tree_snapshot(c, snap) != 0) break;
        for (uint32_t i = 0; i < snap->n_objects; i++) {
            if (snap->objects[i].id == ocb->o.node.id && snap->objects[i].t_seen_ns >= start) err = 0;
        }
        if (err == 0) break;
        struct timespec ts = { 0, WFS_TREE_TOUCH_POLL_MS * 1000000L };
        nanosleep(&ts, NULL);
    }
    free(snap);
    return err;
}

/* ---- poll, select, and the unblock of a parked read ---------------------------------------- */

static int tree_notify(resmgr_context_t *ctp, io_notify_t *msg, wfs_ocb_t *ocb) {
    const tree_open_t *o = &ocb->o;
    int trig = _NOTIFY_COND_OUTPUT;                       /* writable when the node allows it */
    if (!o->node.streaming || (size_t)ocb->base.offset < o->val_len || !o->val_taken) {
        trig |= _NOTIFY_COND_INPUT;                       /* a read would not block */
    }
    // QNX 8.0 headers: iofunc_notify sys/iofunc.h:574 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_notify.html] iofunc_notify(ctp, msg, nop, trig, notifycounts, armed) signature
    return iofunc_notify(ctp, msg, poll_nop, trig, NULL, NULL);
}

void tree_io_poll_wake(tree_ctx_t *c) {
    (void)c;
    // QNX 8.0 headers: iofunc_notify_trigger sys/iofunc.h:577 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_notify_trigger.html] iofunc_notify_trigger(nop, count, index) wakes poll()/select() clients
    iofunc_notify_trigger(poll_nop, 1, IOFUNC_NOTIFY_INPUT);
}

/* FS-80: a client killed or interrupted while parked on a live file is taken out of the table and
 * released with EINTR. */
static int tree_io_unblock(resmgr_context_t *ctp, io_pulse_t *msg, wfs_ocb_t *ocb) {
    tree_ctx_t *c = ocb->base.attr->ctx;
    if (tree_stream_drop(c, ctp->rcvid)) {
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgerror.html): MsgError(rcvid, errno) releases a reply-blocked client with EINTR
        MsgError(ctp->rcvid, EINTR);
        return _RESMGR_NOREPLY;
    }
    // QNX 8.0 headers: iofunc_unblock_default sys/iofunc.h:487 (built with qcc, not run). iofunc_unblock_default(ctp, msg, ocb) signature and what it replies
    return iofunc_unblock_default(ctp, msg, &ocb->base);
}

void tree_io_init(resmgr_io_funcs_t *f) {
    IOFUNC_NOTIFY_INIT(poll_nop);               /* iofunc.h:375: every list starts disarmed */
    f->read = tree_read;
    f->write = tree_write;
    f->stat = tree_stat;
    f->chmod = tree_chmod;
    f->chown = tree_chown;
    f->utime = tree_utime;
    f->notify = tree_notify;
    f->unblock = tree_io_unblock;
    // NOT WIRED YET: f->lock (advisory locks on object directories, FS-70 to FS-72), step 4.
}
