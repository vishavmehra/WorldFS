/* qnx/tree/tree.h -- declarations shared by wfs-tree's four glue files (main.c, io.c, connect.c,
 * queue.c): the only files of this folder that include a QNX header.
 *
 * wfs-tree is the filesystem the user sees: a QNX resource manager attached at /world. The
 * decisions (what a path means, who may do what, the order of waiting moves) are pure modules and
 * the glue only translates between QNX's resource-manager messages and those modules, and talks
 * to the other processes. The state and the calls the pure files share are in tree_ctx.h, which
 * has no QNX type; this header adds the two that do (the mount attribute and the OCB).
 *
 * Threads: a pool serves requests at the caller's priority (FS-82). A rename blocks its thread
 * until the arm has finished and the camera has confirmed (FS-48), so the pool is sized for that.
 */
#ifndef WFS_TREE_H
#define WFS_TREE_H

struct tree_mount;               /* named in the iofunc prototypes once the macros are set */
struct wfs_ocb;

// QNX 8.0 headers: RESMGR_HANDLE_T sys/resmgr.h:147; IOFUNC_ATTR_T sys/iofunc.h:199 (built with qcc, not run). these three macros extend the resource-manager attribute, handle and OCB
// types; they must precede the includes, and the extended structs must start with the base ones.
#define RESMGR_HANDLE_T struct tree_mount
#define IOFUNC_ATTR_T   struct tree_mount
#define IOFUNC_OCB_T    struct wfs_ocb
// iofunc.h first: it defines RESMGR_OCB_T from IOFUNC_OCB_T, and <sys/resmgr.h> (pulled in by
// <sys/dispatch.h>) would otherwise default it to void, so no handler would match its slot.
// THREAD_POOL_PARAM_T: the pool then passes dispatch_context_t, as dispatch_context_alloc and
// dispatch_block return it (<sys/resmgr.h> defaults it to resmgr_context_t).
#define THREAD_POOL_PARAM_T dispatch_context_t
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/resmgr.h>

#include "shm_glue.h"
#include "tree_ctx.h"

struct tree_mount {
    iofunc_attr_t attr;                  /* must be first */
    tree_ctx_t *ctx;
    int view;                            /* TV_LIVE for /world; TV_WHATIF, TV_PAST (tl_view.h) */
};

struct wfs_ocb {
    iofunc_ocb_t base;                   /* must be first */
    tree_open_t o;                       /* the part that holds no QNX type (tree_ctx.h) */
};
typedef struct wfs_ocb wfs_ocb_t;

/* The OCB that holds this open (stream.c hands back the tree_open_t). */
static inline wfs_ocb_t *tree_ocb_of(tree_open_t *op) {
    return (wfs_ocb_t *)((char *)op - offsetof(wfs_ocb_t, o));
}

/* ---- main.c ----------------------------------------------------------------------------- */
/* Real uid, gid and supplementary groups of the request's sender, never effective ids (FS-46). */
int  tree_cred_from_ctp(resmgr_context_t *ctp, tl_cred_t *out);
/* A client parked on a streaming file is answered: MsgReply with its bytes (stream.c calls it). */
void tree_stream_reply(int rcvid, tree_open_t *op, const char *data, size_t n, void *arg);

/* ---- connect.c, io.c -------------------------------------------------------------------- */
void tree_connect_init(resmgr_connect_funcs_t *funcs);
void tree_io_init(resmgr_io_funcs_t *funcs);
extern iofunc_funcs_t tree_ocb_funcs;      /* ocb_calloc / ocb_free: frees snap and val */
extern const resmgr_io_funcs_t *tree_io_table;
/* One look at every streaming file somebody polls; those whose value changed wake their pollers
 * (FS-79). Called from the timer pulse of main.c. */
void tree_io_poll_wake(tree_ctx_t *c);

/* ---- queue.c ---------------------------------------------------------------------------- */
/* The EXEC_DONE pulse handler (installed by main.c with pulse_attach). */
int  tree_on_exec_done(message_context_t *mctp, int code, unsigned flags, void *handle);
/* The client of a blocked rename went away or was interrupted (FS-119): its job goes on, its reply
 * is dropped. 1 if rcvid was a blocked move, else 0 (connect.c's unblock handler asks). */
int  tree_move_unblock(tree_ctx_t *c, int rcvid);

#endif /* WFS_TREE_H */
