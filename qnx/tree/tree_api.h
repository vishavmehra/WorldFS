/* qnx/tree/tree_api.h -- the tl_* calls of the tree glue (pure, no QNX header).
 *
 * The glue (main.c, io.c, connect.c, queue.c) and the pure files beside it (control.c, stream.c,
 * views.c, ctx.c) speak in these types: a credential, a node with its attributes, a queue ticket.
 * tl_adapter.c answers them from the pure modules resolve, perm_logic, props, views_logic and
 * queue_logic; tl_log.c answers the event ring and the audit line. Names follow glossary 12.
 *
 * It began as scratch/placeholder/tree_api.h of the draft, written before those modules could be
 * read; the calls were reconciled with them in tl_adapter.c, and this copy now lives with them.
 */
#ifndef WFS_TREE_API_H
#define WFS_TREE_API_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "ipc.h"
#include "shm.h"
#include "perm_logic.h"
#include "queue_logic.h"

#define TL_MAX_PATH  256
#define TL_EVENT_LINE 160
#define TL_R 4
#define TL_W 2
#define TL_X 1

typedef struct {
    uint32_t uid, gid, pid;
    uint32_t ngroups;
    uint32_t groups[WFS_IPC_MAX_GROUPS];
    int      prio;                 /* the caller's priority, for queue order (FS-115) */
} tl_cred_t;

typedef enum {
    TK_NONE = 0, TK_ROOT, TK_PLACE, TK_ZONE, TK_OBJECT, TK_PROPERTY, TK_LOSTFOUND,
    TK_VIEW_ROOT, TK_VIEW_DIR, TK_VIEW_LINK, TK_CTRL_DIR, TK_CTRL_FILE, TK_USER_LINK
} tl_kind_e;

/* tl_node_t.sel of a TK_CTRL_FILE (the files of /world/.wfs, filesystem-spec 6). */
enum { TC_STATUS = 1, TC_MODE, TC_ESTOP, TC_WHY, TC_PLAN, TC_RULES, TC_EVENTS, TC_LOG,
       TC_TIMING, TC_VERSION };

typedef struct {
    tl_kind_e kind;
    uint32_t  id;          /* object or place id (the owner, for a property), else 0 */
    uint32_t  parent_id;
    uint32_t  sel;         /* property, control file or view selector */
    char      group[WFS_CLASS_LEN];   /* TK_VIEW_DIR: the class or colour it lists */
    uint32_t  uid, gid, mode;
    uint64_t  size;
    uint64_t  atime_ns, mtime_ns, ctime_ns;
    int       is_dir;
    int       streaming;   /* .pose, .state, .wfs/events: FS-77 */
    int       writable;    /* a write is ever accepted */
} tl_node_t;

/* Path (no leading slash, relative to /world) to a node. 0 or errno (ENOENT, EACCES, ENOTDIR). */
int  tl_resolve(const wfs_scene_t *s, const tl_cred_t *c, const char *path, tl_node_t *out);
/* The parent directory node of path and its last component. */
int  tl_resolve_parent(const wfs_scene_t *s, const tl_cred_t *c, const char *path,
                       tl_node_t *parent, char *leaf, size_t leaf_cap);
/* want = TL_R | TL_W | TL_X. 0 or EACCES. */
int  tl_check_access(const tl_cred_t *c, const tl_node_t *n, int want);
/* FS-43/44: w on object, source parent and destination parent; sticky bit. 0 or EACCES. */
int  tl_check_move(const tl_cred_t *c, const tl_node_t *obj, const tl_node_t *src_parent,
                   const tl_node_t *dst_parent);
/* FS-34 / FS-38. 0 or EPERM. */
int  tl_check_chmod(const tl_cred_t *c, const tl_node_t *n);
int  tl_check_chown(const tl_cred_t *c, const tl_node_t *n);
/* Entry number index of a directory, in name order; 1 = filled, 0 = past the end. */
int  tl_dir_entry(const wfs_scene_t *s, const tl_node_t *dir, uint32_t index, char *name,
                  size_t name_cap, tl_node_t *entry);
/* Text of a property, symlink target or view link into buf. Returns the length. */
size_t tl_render_node(const wfs_scene_t *s, const tl_node_t *n, char *buf, size_t cap);
/* FS-45: bit i set when places[i] lacks x for the caller, so the planner must keep out of it. */
uint32_t tl_keepout_mask(const wfs_scene_t *s, const tl_cred_t *c);
/* Re-read the attributes of an already resolved node from a fresh snapshot (stat after open).
 * 0 or ENOENT when it has gone. */
int  tl_refresh(const wfs_scene_t *s, tl_node_t *n);
/* Name check of FS-6 and FS-10. 0 or EINVAL. */
int  tl_valid_name(const char *name);
/* FS-54: may objects be moved into this node? A place, a zone, or an object that is a container. */
int  tl_is_destination(const wfs_scene_t *s, const tl_node_t *n);
/* True when node id is ancestor itself or sits anywhere below it (FS-55: not into itself or its
 * contents). Ids are object or place ids; 0 is the root and is below nothing. */
int  tl_is_inside(const wfs_scene_t *s, uint32_t ancestor, uint32_t id);

/* The credential record the pure modules take. */
void tl_to_cred(const tl_cred_t *c, wfs_cred_t *w);

/* The path as the glue keeps it for the audit line and .history: no leading or trailing slash,
 * no "." or empty component, ".." taken out with the component before it. out is "" for the
 * root. 0, or EINVAL (it does not fit, or ".." above the root). */
int  tl_path_clean(const char *path, char *out, size_t cap);
/* Splits a clean path into the place it is in and its last component; parent is "" at the top.
 * 0, or EINVAL (the root has no last component, or a part does not fit). */
int  tl_path_split(const char *clean, char *parent, size_t pcap, char *leaf, size_t lcap);

/* Waiting moves ordered by priority, then arrival (FS-115); one runs at a time (FS-114). A
 * ticket is the job id of queue_logic.c; 0 means "none". A job walks parked, planning, moving,
 * verifying and ends once (I-10): tl_queue_end says whether the caller is still there to be
 * answered. The caller serialises access (the tree context lock). */
typedef struct { wfs_queue_t q; } tl_queue_t;
void     tl_queue_init(tl_queue_t *q);
/* client is the blocked client's receive id (0 in tests). 0 back when the queue is full. */
uint32_t tl_queue_enter(tl_queue_t *q, int prio, uint32_t object_id, int64_t client);
int      tl_queue_is_next(const tl_queue_t *q, uint32_t ticket);
/* One forward step of the job: 0, or the QUEUE_E_* of queue_advance. */
int      tl_queue_step(tl_queue_t *q, uint32_t ticket, job_state_e to);
/* Ends the job. err 0 is done (from verifying only); otherwise terminal is JOB_REFUSED (no
 * motion happened), JOB_FAILED or JOB_CANCELLED. QUEUE_REPLY: answer the client with the
 * handler's return value. QUEUE_NO_REPLY: the client was released already. Else a QUEUE_E_*. */
int      tl_queue_end(tl_queue_t *q, uint32_t ticket, job_state_e terminal, int err);
/* The client was released by the unblock handler: its job goes on (FS-119). 1 if a live job of
 * that client was found, else 0. */
int      tl_queue_orphan_client(tl_queue_t *q, int64_t client);
int      tl_queue_is_orphan(const tl_queue_t *q, uint32_t ticket);
/* Jobs parked behind the one that runs. */
uint32_t tl_queue_length(const tl_queue_t *q);

/* Event ring (filesystem-spec 6.2) and audit line (10). */
typedef struct { uint32_t head; char line[WFS_EVENT_RING][TL_EVENT_LINE]; } tl_events_t;
void     tl_events_init(tl_events_t *e);
void     tl_events_push(tl_events_t *e, uint64_t t_ns, const char *type, const char *path,
                        const char *detail);
/* Lines at or after *cursor, joined, into buf; advances *cursor. Returns bytes. */
size_t   tl_events_read(const tl_events_t *e, uint32_t *cursor, char *buf, size_t cap);
size_t   tl_audit_format(char *buf, size_t cap, uint64_t t_ns, const tl_cred_t *c, const char *op,
                         const char *src, const char *dst, int verdict, const char *rule,
                         uint32_t dur_ms);
/* The result word of an outcome: "ok", "refused" or "failed" (content.md 7.2). */
const char *tl_result_word(int verdict);

#endif /* WFS_TREE_API_H */
