/* qnx/tree/tree_ctx.h -- the state of wfs-tree and the calls its pure files share (no QNX header).
 *
 * wfs-tree is the filesystem the user sees. What a path means, who may do what and the order of
 * waiting moves are pure modules (resolve, perm_logic, control_logic, queue_logic, ...). The files
 * that touch QNX are main.c, io.c, connect.c and queue.c, and their declarations are tree.h. The
 * files that only hold this process's own logic (ctx.c, control.c, stream.c, state.c, views.c)
 * include this header instead, so they build and are tested on the host (c_pure_files).
 *
 * Calls that need the OS (a clock, a message to another process, the user table) are declared
 * here and defined in main.c: the pure files call them, and a host test supplies its own.
 *
 * Threads: a pool serves requests at the caller's priority (FS-82). A rename blocks its thread
 * until the arm has finished and the camera has confirmed (FS-48), so the pool is sized for that.
 * `lock` guards mode, queue, events, texts, waiters, the link, lock and property tables and the
 * exec result; `audit_lock` guards the audit file.
 */
#ifndef WFS_TREE_CTX_H
#define WFS_TREE_CTX_H

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

#include "audit_seal.h"
#include "ipc.h"
#include "logring.h"
#include "seqlock.h"
#include "shm.h"
#include "../ctrl/timing.h"
#include "control_logic.h"
#include "links.h"
#include "locks.h"
#include "props_obj.h"
#include "props_place.h"
#include "tree_api.h"

#define WFS_TREE_MOUNT        "/world"
#define WFS_TREE_THREADS_LO   4        /* CONFIG-REQUEST: move to config.h */
#define WFS_TREE_THREADS_HI   16       /* CONFIG-REQUEST: a blocked rename holds one */
/* largest rendered file: the rules text (WFS_RULES_MAX_BYTES) or a full .history */
#define WFS_TREE_VAL_MAX      (PROPS_HISTORY_TEXT_MAX > 16384u ? PROPS_HISTORY_TEXT_MAX : 16384u)
#define WFS_TREE_WAITERS      32       /* blocked streaming reads (FS-77) */
#define WFS_TREE_WATCHES      16       /* CONFIG-REQUEST: streaming files with a poll()er at once */
#define WFS_TREE_STREAM_MS    50       /* how often the watcher looks for changes, CONFIG-REQUEST */
#define WFS_TREE_QUEUE_MAX_WAITING 8   /* CONFIG-REQUEST: content.md "Queue full ... limit {max}" */
#define WFS_TREE_EXEC_SLACK_S 10.0     /* CONFIG-REQUEST: time allowed beyond the planned duration */
#define WFS_TREE_AUDIT_PATH_MAX 128

enum { TREE_MODE_OBSERVE = 0, TREE_MODE_SIMULATE = 1, TREE_MODE_ACT = 2 };

/* Pulse codes private to wfs-tree (user range). */
#define WFS_TREE_PULSE_STREAM     21

/* The half of an open (an OCB) that holds no QNX type, so stream.c can read it. */
typedef struct {
    tl_node_t node;                      /* what was opened */
    tl_cred_t cred;                      /* the opener's real credentials (FS-46) */
    char     path[TL_MAX_PATH];          /* the path it was opened by, clean, for the audit line */
    wfs_scene_t *snap;                   /* directories: one snapshot per open (FS-18) */
    char    *val;                        /* files: the value taken at the first read (FS-75) */
    size_t   val_len;
    int      val_taken;
    uint32_t cursor;                     /* events: next line to deliver */
    uint64_t seen_hash;                  /* streaming files: value last delivered */
    int      watch;                      /* poll(): slot + 1 in ctx->watches while one waits, else 0 */
    int      lock_kind;                  /* advisory lock held through this open (FS-70) */
    int      returned_eof;               /* OP-2: a plain cat sees one EOF, tail -f blocks after */
    char    *wbuf;                       /* a property write collects here until close (props_place.h) */
    size_t   wlen;
    int      wdirty;
    int      view;                       /* TV_LIVE (0) for /world, else the mount (tl_view.h) */
    int64_t  view_t_s;                   /* /past: wall-clock second of the snapshot this open shows */
} tree_open_t;

typedef struct {
    int      rcvid;                      /* blocked client; 0 = slot free */
    tree_open_t *op;
    size_t   nbytes;
} tree_waiter_t;

/* A streaming file somebody poll()s: what it held when poll() last looked (stream.c). */
typedef struct {
    int         refs;                    /* opens waiting on it; 0 = free slot */
    tl_node_t   node;
    tl_cred_t   cred;
    uint64_t    seen;                    /* hash of the value poll() last saw */
    uint32_t    cursor;                  /* events: next line, for the watch's own look */
} tree_watch_t;

/* Per-place state of the property files (.picklist, .status, .min): found by place id. */
typedef struct {
    uint32_t     place_id;               /* 0 = free slot */
    wfs_order_t  order;
    wfs_stock_t  stock;
} tree_place_state_t;

typedef struct tree_ctx {
    void *dpp;                           /* dispatch_t *, used by the glue only */
    const wfs_scene_t *scene;            /* wfs-scene's block, mapped read-only */
    wfs_scene_gate_t scene_gate;         /* seqlock.h: healthy = 0 shows in .wfs/status (3.4) */
    const wfs_timing_t *timing;          /* wfs-ctrl's lateness ring */
    const void *safety;                  /* wfs-safety's latch mirror; only main.c reads it */
    const wfs_thumb_block_t *thumb;      /* wfs-eyes's pictures; NULL while it has none (.image.jpg) */
    int referee_coid, plan_coid, ctrl_coid, scene_coid, safety_coid;

    pthread_mutex_t lock;
    pthread_cond_t  cv;
    pthread_mutex_t audit_lock;
    uint32_t mode;
    tl_queue_t queue;
    tl_events_t events;
    ctl_texts_t texts;                   /* why and plan per caller (FS-83) */
    tree_waiter_t waiters[WFS_TREE_WAITERS];
    tree_open_t *scan_op;                /* the open tree_stream_scan is reading (stream.c) */
    tree_watch_t watches[WFS_TREE_WATCHES];
    uint32_t exec_seq;                   /* bumped by every EXEC_DONE pulse */
    int      exec_result;                /* WFS_EXEC_* of the latest */
    uint32_t exec_job;                   /* the ticket whose trajectory runs now, 0 if none (FS-114) */
    FILE    *audit_fp;
    audit_seal_t seal;                   /* chains each audit line and keeps the last tag (P1-23) */
    char     audit_path[WFS_TREE_AUDIT_PATH_MAX];
    int      audit_degraded;             /* FS-123 */
    char    *rules_text;                 /* the rules text the referee runs, for .wfs/rules */
    size_t   rules_len;
    char     last_line[160];             /* last move, for .wfs/status */
    uint32_t spec_version;

    wfs_links_t links;                   /* user symbolic links (FS-67) */
    wfs_locks_t locks;                   /* advisory locks (FS-70) */
    uint32_t hist_obj[WFS_MAX_OBJECTS];  /* object id of each .history ring; 0 = free */
    logring_t hist[WFS_MAX_OBJECTS];
    char     hist_store[WFS_MAX_OBJECTS][PROPS_HISTORY_STORE_BYTES];
    tree_place_state_t pstate[WFS_MAX_PLACES];
    struct tree_actuate *actuate;        /* the link to the plant's doors and switches (actuate_net.c) */
} tree_ctx_t;

/* ---- defined in main.c (the OS) ---------------------------------------------------------- */
uint64_t tree_now_ns(void);                  /* wall clock, for the audit and event stamps */
uint64_t tree_mono_ns(void);                 /* CLOCK_MONOTONIC, for ages and timeouts */
/* One blocking request to a peer; the reply lands in rep. 0 or an errno. */
int  tree_send(int coid, const void *msg, size_t n, void *rep, size_t rep_cap);
/* The same for the rules reload: the header and then the text, as one message. */
int  tree_send_rules(int coid, const wfs_msg_rules_reload_req_t *hdr, const char *text,
                     size_t len, wfs_msg_rules_reload_reply_t *rep);
/* wfs-safety's stop latch (its status block is read in main.c only): 1 while the stop is set, and
 * the wall-clock time of the latest stop in ns (0 if there was none). */
int      tree_stop_latched(const tree_ctx_t *ctx);
uint64_t tree_stop_wall_ns(const tree_ctx_t *ctx);

/* ---- ctx.c ------------------------------------------------------------------------------ */
/* Copy of the scene under its sequence lock and version gate (seqlock.h). 0 on success; else
 * out is not valid (WFS_SEQLOCK_ETORN or _EVERSION). Staleness is the caller's check. The gate
 * is shared by all threads and only ever moves between two flag states, so no lock. */
int  tree_snapshot(tree_ctx_t *ctx, wfs_scene_t *out);
/* Frame older than WFS_STALE_LIMIT_NS (FS-117)? */
int  tree_scene_stale(const wfs_scene_t *s);
/* Audit line to the log file; a failed write sets the degraded flag and nothing else (FS-123). */
void tree_audit(tree_ctx_t *ctx, const tl_cred_t *c, const char *op, const char *src,
                const char *dst, int verdict, const char *rule, uint32_t dur_ms);
void tree_event(tree_ctx_t *ctx, const char *type, const char *path, const char *detail);
/* An event of the form "<kind> <from> -> <to>" (moved, renamed; content.md 7.1). */
void tree_event_to(tree_ctx_t *ctx, const char *type, const char *from, const char *to);
void tree_why_set(tree_ctx_t *ctx, uint32_t uid, const char *text);
void tree_why_get(tree_ctx_t *ctx, uint32_t uid, char *out, size_t cap);
void tree_plan_set(tree_ctx_t *ctx, uint32_t uid, const char *text);
void tree_plan_get(tree_ctx_t *ctx, uint32_t uid, char *out, size_t cap);
void tree_why_clear(tree_ctx_t *ctx, uint32_t uid);
/* The refused event of FS-111: "<time> refused <path> <ERRNAME>". */
void tree_event_refused(tree_ctx_t *ctx, int err, const char *path);
/* The "last" line of .wfs/status (content.md 6.1): time, result word, op, paths, duration, user.
 * The result word follows the verdict (tl_result_word). Control bytes in the paths become '?'. */
void tree_last_set(tree_ctx_t *ctx, const tl_cred_t *c, const char *op, const char *src,
                   const char *dst, int verdict, uint32_t dur_ms);
void tree_ctx_init(tree_ctx_t *ctx);

/* ---- control.c -------------------------------------------------------------------------- */
/* Text of a control file. cursor: the open's event position (events only, else NULL). */
size_t tree_control_render(tree_ctx_t *ctx, const tl_node_t *n, uint32_t uid, uint32_t *cursor,
                           char *buf, size_t cap);
/* Read the rules file and hand it to the referee, so both hold the same text. */
void tree_control_init(tree_ctx_t *ctx, const char *rules_path);
int  tree_control_write(tree_ctx_t *ctx, const tl_node_t *n, const tl_cred_t *c,
                        const char *data, size_t len);

/* ---- queue.c (the move pipeline, glue) ---------------------------------------------------- */
/* A physical move of object obj_id into place dst_id, optionally also renamed (FS-52). src and
 * dst are the paths the caller named, below /world, for the audit line and .history. */
typedef struct {
    uint32_t    obj_id, dst_id;
    const char *new_name;                /* NULL: keep the name */
    const char *src, *dst;               /* clean paths below /world (tl_path_clean) */
    int         dry_run;                 /* stop after planning (FS-47 plan), nothing is queued */
    int         rcvid;                   /* the blocked client; 0 for a dry run */
} tree_move_req_t;
/* tree_move returns this instead of an errno when the client was released while it waited (FS-119):
 * its reply is gone, the glue answers nothing (exactly one reply per request, I-10). */
#define TREE_MOVE_NOREPLY (-1)
/* Runs the fixed sequence of FS-47 and blocks until the outcome is known. Returns 0 or an errno;
 * on a refusal the why text is set for the caller. */
int  tree_move(tree_ctx_t *ctx, const tl_cred_t *c, const tree_move_req_t *req);

/* ---- stream.c --------------------------------------------------------------------------- */
/* Parks a client that read at the end of a streaming file. 0, or EAGAIN when the table is full. */
int  tree_stream_add(tree_ctx_t *ctx, int rcvid, tree_open_t *op, size_t nbytes);
/* Takes the client with this receive id out of the table. 1 if it was there. */
int  tree_stream_drop(tree_ctx_t *ctx, int rcvid);
void tree_stream_forget(tree_ctx_t *ctx, tree_open_t *op);   /* the open is going away */
/* One look at every parked client; each whose file changed is taken out, its open updated, and
 * reply(rcvid, op, data, n, arg) called with the new text (at most the bytes it asked for). Returns
 * how many it released. */
typedef void (*tree_stream_reply_fn)(int rcvid, tree_open_t *op, const char *data, size_t n,
                                    void *arg);
int  tree_stream_scan(tree_ctx_t *ctx, tree_stream_reply_fn reply, void *arg);

/* poll() and select() on a streaming file (A1). An open that would block registers here; one scan
 * per tick renders each watched file and calls fire(slot, arg) only for those whose text changed
 * (for .wfs/events: that has new lines), so a client is woken on a change and not on every tick.
 * tree_watch_add returns slot + 1 (opens of the same file share a slot) or 0 when the table is
 * full; tree_watch_drop gives one reference back. */
int  tree_watch_add(tree_ctx_t *ctx, tree_open_t *op);
void tree_watch_drop(tree_ctx_t *ctx, int slot_plus_one);
typedef void (*tree_watch_fire_fn)(int slot, void *arg);
int  tree_watch_scan(tree_ctx_t *ctx, tree_watch_fire_fn fire, void *arg);

/* ---- tl_lock.c: advisory locks of the opens (FS-70 to FS-72) ------------------------------ */
typedef enum { TREE_LOCK_SHARED = 1, TREE_LOCK_EXCLUSIVE = 2, TREE_LOCK_UNLOCK = 3 } tree_lock_action_e;
/* holder is the open (the OCB's address): the lock belongs to it, not to the process. 0, EAGAIN (a
 * conflicting lock of another open), ENOLCK (table full) or EINVAL (not an object directory). */
int  tree_lock_apply(tree_ctx_t *ctx, tree_open_t *op, uint64_t holder, uint32_t pid,
                     tree_lock_action_e what);
/* The last close of an open (FS-71). */
void tree_lock_close(tree_ctx_t *ctx, uint64_t holder);
/* FS-70: 0, or EBUSY when another process holds an exclusive lock on the object or on one it
 * carries; *holder_pid then names that process (0 if it cannot be told). */
int  tree_lock_check_move(tree_ctx_t *ctx, const wfs_scene_t *snap, uint32_t object_id,
                          uint32_t caller_pid, uint32_t *holder_pid);

/* ---- tl_props.c: the property files that need the tree's own state ------------------------ */
/* .history, .image.jpg, and a place's .picklist, .status and .min. The text of every other
 * property is tl_render_node's. */
int  tree_prop_is_ours(const tl_node_t *n);
/* The file's bytes into buf (cap bytes; WFS_TREE_VAL_MAX suffices). 0 and *len, or an errno:
 * ENOENT (no picture yet), EAGAIN (the picture is being written), EIO (not a picture), EFBIG. */
int  tree_prop_render(tree_ctx_t *ctx, const wfs_scene_t *snap, const tl_node_t *n, char *buf,
                      size_t cap, size_t *len);
/* The whole new text of .picklist or .min. 0, EINVAL (malformed: the old text stands) or EACCES. */
int  tree_prop_write(tree_ctx_t *ctx, const tl_node_t *n, const char *data, size_t len);
/* ---- tl_propset.c: .class, .mass and .fragile (C7, filesystem-spec 5.2) --------------------- */
/* Is n a property whose write changes the scene through wfs-scene? */
int  tree_prop_is_set(const tl_node_t *n);
/* A write of data to such a property by cred; path is the file's path for the audit line. Who
 * may (SEC-03), what the text means (props_set.h), then WFS_MSG_PROPSET_REQ to wfs-scene. 0, or
 * EACCES (why set for the caller), EINVAL, ENOENT (the object has gone), or a send error. */
int  tree_prop_set(tree_ctx_t *ctx, const tl_node_t *n, const tl_cred_t *cred, const char *path,
                   const char *data, size_t len);
/* ---- tl_zone.c: mkdir and rmdir of a zone (FS-24 to FS-29) ---------------------------------- */
/* path is clean (tl_path_clean). mkdir: the zone's mode is req_mode masked by 0775 (FS-24). Both
 * judge the request on one snapshot (zones.h), ask wfs-scene (ZONE_CREATE, ZONE_REMOVE), and write
 * the refusal's why text, refused event and audit line themselves. 0, or the errno to reply. */
int  tree_zone_mkdir(tree_ctx_t *ctx, const tl_cred_t *cred, const char *path, uint32_t req_mode);
int  tree_zone_rmdir(tree_ctx_t *ctx, const tl_cred_t *cred, const char *path);
/* A move of object obj_id from src to dst (paths below /world) by uid into its .history; the line
 * names the places each path is in, not the object (filesystem-spec 5.2). */
void tree_history_push(tree_ctx_t *ctx, uint32_t obj_id, const char *src, const char *dst,
                       uint32_t uid);
/* One look at the scene for the "low" and "short" events (called on every timer pass). */
void tree_props_tick(tree_ctx_t *ctx);

/* ---- views.c ---------------------------------------------------------------------------- */
int  tree_readlink_node(const wfs_scene_t *snap, const tl_node_t *n, char *buf, size_t cap,
                        size_t *len);

#endif /* WFS_TREE_CTX_H */
