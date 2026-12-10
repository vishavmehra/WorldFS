/* qnx/tree/stream.c -- the table of clients parked on the live files (pure: no QNX header).
 *
 * FS-77: a read at end of file on .pose, .state or .wfs/events, by a descriptor opened without
 * O_NONBLOCK, waits for the value to change. The glue parks the client (io.c returns
 * _RESMGR_NOREPLY and keeps the receive id); this file keeps the table and, once every
 * WFS_TREE_STREAM_MS, looks at each parked client's file and says which ones to answer with the
 * new text (tree_stream_scan; main.c does the MsgReply). FS-80: an interrupted or dying client is
 * taken out through tree_stream_drop. The waking of poll() and select() is main.c's.
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "tree_ctx.h"
#include "events.h"
#include "props.h"
#include "../scene/scene_diff.h"

static uint64_t fnv1a(const char *s, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)s[i]) * 1099511628211ULL;
    return h;
}

static size_t render_now(tree_ctx_t *c, tree_open_t *op, char *buf, size_t cap) {
    if (op->node.kind == TK_CTRL_FILE) {
        return tree_control_render(c, &op->node, op->cred.uid, &op->cursor, buf, cap);
    }
    wfs_scene_t *snap = malloc(sizeof *snap);
    size_t n = 0;
    if (snap != NULL && tree_snapshot(c, snap) == 0 && tl_refresh(snap, &op->node) == 0) {
        n = tl_render_node(snap, &op->node, buf, cap);
    }
    free(snap);
    return n;
}

int tree_stream_add(tree_ctx_t *c, int rcvid, tree_open_t *op, size_t nbytes) {
    int err = EAGAIN;
    pthread_mutex_lock(&c->lock);
    for (int i = 0; i < WFS_TREE_WAITERS; i++) {
        if (c->waiters[i].rcvid == 0) {
            c->waiters[i].rcvid = rcvid;
            c->waiters[i].op = op;
            c->waiters[i].nbytes = nbytes;
            err = 0;
            break;
        }
    }
    pthread_mutex_unlock(&c->lock);
    if (err == 0) op->seen_hash = fnv1a(op->val, op->val_len);
    return err;
}

int tree_stream_drop(tree_ctx_t *c, int rcvid) {
    int found = 0;
    pthread_mutex_lock(&c->lock);
    for (int i = 0; i < WFS_TREE_WAITERS; i++) {
        if (c->waiters[i].rcvid == rcvid) {
            memset(&c->waiters[i], 0, sizeof c->waiters[i]);
            found = 1;
        }
    }
    pthread_mutex_unlock(&c->lock);
    return found;
}

void tree_stream_forget(tree_ctx_t *c, tree_open_t *op) {
    pthread_mutex_lock(&c->lock);
    for (int i = 0; i < WFS_TREE_WAITERS; i++) {
        if (c->waiters[i].op == op) memset(&c->waiters[i], 0, sizeof c->waiters[i]);
    }
    /* The timer thread may be reading this open right now (tree_stream_scan copied the waiter
     * before the lock was released): wait until it has finished, then the open can be freed. */
    while (c->scan_op == op) pthread_cond_wait(&c->cv, &c->lock);
    pthread_mutex_unlock(&c->lock);
}

/* One parked client: is its file different from what it last saw? If so it is taken out of the
 * table, its open gets the new text and reply() is called. 1 if released. */
static int scan_one(tree_ctx_t *c, int i, tree_waiter_t w, char *buf, tree_stream_reply_fn reply,
                    void *arg) {
    size_t n = render_now(c, w.op, buf, WFS_TREE_VAL_MAX);
    int changed = w.op->node.kind == TK_CTRL_FILE && w.op->node.sel == TC_EVENTS
                      ? n > 0 : (n > 0 && fnv1a(buf, n) != w.op->seen_hash);
    if (!changed) return 0;

    pthread_mutex_lock(&c->lock);
    int still = c->waiters[i].rcvid == w.rcvid;               /* not released meanwhile */
    if (still) memset(&c->waiters[i], 0, sizeof c->waiters[i]);
    pthread_mutex_unlock(&c->lock);
    if (!still) return 0;

    if (n > w.nbytes) n = w.nbytes;
    memcpy(w.op->val, buf, n);                                /* the new value is this open's now */
    w.op->val_len = n;
    reply(w.rcvid, w.op, buf, n, arg);
    return 1;
}

/* ---- scene events (scene_diff.h): appear, vanish, nudged, moved, state --------------------- */

static void say_scene_event(tree_ctx_t *c, const sdiff_event_t *e) {
    char d[32];
    switch (e->kind) {
    case SDIFF_APPEAR: tree_event(c, "appear", e->path, ""); break;
    case SDIFF_VANISH: tree_event(c, "vanish", e->path, ""); break;
    case SDIFF_NUDGED:
        (void)events_detail_nudge(d, sizeof d, e->dist_m);
        tree_event(c, "nudged", e->path, d);
        break;
    case SDIFF_MOVED:  tree_event_to(c, "moved", e->path, e->to_path); break;
    case SDIFF_STATE:  tree_event(c, "state", e->path, props_state_word(e->state)); break;
    }
}

/* One look at the scene per timer pass, before the parked clients are looked at, so a client
 * waiting on .wfs/events gets the line in the same pass. A scene that is stale or of another
 * layout starts the next look from a new baseline (nothing is said about what changed meanwhile).
 * The state is one table for the process; it follows the ctx it was last used with. */
static void scene_events_tick(tree_ctx_t *c) {
    static scene_diff_t *sd;
    static const tree_ctx_t *owner;
    sdiff_event_t ev[SDIFF_EVENTS_MAX];
    if (c->scene == NULL) return;
    if (sd == NULL && (sd = calloc(1, sizeof *sd)) == NULL) return;
    if (owner != c) {
        sdiff_reset(sd);
        owner = c;
    }
    if (tree_snapshot(c, &sd->cur) != 0 || tree_scene_stale(&sd->cur)) {
        sdiff_reset(sd);
        return;
    }
    int n = sdiff_step(sd, &sd->cur, tree_mono_ns(), ev, SDIFF_EVENTS_MAX);
    for (int i = 0; i < n; i++) say_scene_event(c, &ev[i]);
}

int tree_stream_scan(tree_ctx_t *c, tree_stream_reply_fn reply, void *arg) {
    int released = 0;
    scene_events_tick(c);
    char *buf = malloc(WFS_TREE_VAL_MAX);
    if (buf == NULL) return 0;

    for (int i = 0; i < WFS_TREE_WAITERS; i++) {
        pthread_mutex_lock(&c->lock);
        tree_waiter_t w = c->waiters[i];
        if (w.rcvid != 0) c->scan_op = w.op;                  /* tree_stream_forget waits for this */
        pthread_mutex_unlock(&c->lock);
        if (w.rcvid == 0) continue;

        released += scan_one(c, i, w, buf, reply, arg);

        pthread_mutex_lock(&c->lock);
        c->scan_op = NULL;
        pthread_cond_broadcast(&c->cv);
        pthread_mutex_unlock(&c->lock);
    }
    free(buf);
    return released;
}

/* ---- poll() and select() (A1) ------------------------------------------------------------ */

int tree_watch_add(tree_ctx_t *c, tree_open_t *op) {
    int slot = -1;
    pthread_mutex_lock(&c->lock);
    for (int i = 0; i < WFS_TREE_WATCHES && slot < 0; i++) {
        const tree_watch_t *w = &c->watches[i];
        if (w->refs > 0 && w->node.kind == op->node.kind && w->node.sel == op->node.sel &&
            w->node.id == op->node.id) {
            slot = i;                                         /* the same file: share its look */
        }
    }
    for (int i = 0; i < WFS_TREE_WATCHES && slot < 0; i++) {
        if (c->watches[i].refs == 0) {
            tree_watch_t *w = &c->watches[i];
            w->node = op->node;
            w->cred = op->cred;
            w->seen = fnv1a(op->val, op->val_len);            /* what this open has already read */
            w->cursor = op->cursor;
            slot = i;
        }
    }
    if (slot >= 0) c->watches[slot].refs++;
    pthread_mutex_unlock(&c->lock);
    return slot + 1;
}

void tree_watch_drop(tree_ctx_t *c, int slot_plus_one) {
    if (slot_plus_one < 1 || slot_plus_one > WFS_TREE_WATCHES) return;
    pthread_mutex_lock(&c->lock);
    tree_watch_t *w = &c->watches[slot_plus_one - 1];
    if (w->refs > 0 && --w->refs == 0) memset(w, 0, sizeof *w);
    pthread_mutex_unlock(&c->lock);
}

int tree_watch_scan(tree_ctx_t *c, tree_watch_fire_fn fire, void *arg) {
    int fired = 0;
    char *buf = malloc(WFS_TREE_VAL_MAX);
    if (buf == NULL) return 0;

    for (int i = 0; i < WFS_TREE_WATCHES; i++) {
        pthread_mutex_lock(&c->lock);
        tree_watch_t w = c->watches[i];
        pthread_mutex_unlock(&c->lock);
        if (w.refs <= 0) continue;

        tree_open_t look;                                     /* the watch reads like an open would */
        memset(&look, 0, sizeof look);
        look.node = w.node;
        look.cred = w.cred;
        look.cursor = w.cursor;
        size_t n = render_now(c, &look, buf, WFS_TREE_VAL_MAX);
        uint64_t h = fnv1a(buf, n);
        int events = w.node.kind == TK_CTRL_FILE && w.node.sel == TC_EVENTS;
        if (n == 0 || (!events && h == w.seen)) continue;     /* nothing new: nobody wakes */

        pthread_mutex_lock(&c->lock);
        int same = c->watches[i].refs > 0 && c->watches[i].node.sel == w.node.sel &&
                   c->watches[i].node.id == w.node.id && c->watches[i].node.kind == w.node.kind;
        if (same) {
            c->watches[i].seen = h;
            c->watches[i].cursor = look.cursor;
        }
        pthread_mutex_unlock(&c->lock);
        if (!same) continue;
        fire(i, arg);
        fired++;
    }
    free(buf);
    return fired;
}
