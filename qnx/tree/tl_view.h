/* qnx/tree/tl_view.h -- /whatif and /past, the two extra mounts of wfs-tree (pure, no QNX header).
 *
 * /whatif is a private, simulated copy of the world: a user's moves in it are judged by the real
 * referee against the copy and only recorded (qnx/whatif/whatif.h). /past/<time>/ shows the scene
 * as it was (qnx/whatif/past.h). Both are served with the code that serves /world: a path is
 * resolved, listed, stat-ed and read against a scene block, and these two mounts only choose WHICH
 * block: the live one, the caller's overlay laid on it, or a stored snapshot.
 *
 * The glue (main.c) attaches the two mounts and hands each request to the functions below, which
 * make the OCB's tree_open_t (so io.c serves the open as it serves every other) or decide a
 * rename. io.c asks tv_snapshot() for the scene of an open and tv_dir_entry() for a listing, so
 * one open keeps showing the scene it was made from. What is not a read is refused: /past
 * answers every change with EROFS, /whatif takes mv and nothing else.
 *
 * The files of .wfs are not shown here: each mount has one, the plan (/whatif/.wfs/commit and
 * /past/<time>/.wfs/restore, mode 0444). Its text is made at the first read of an open, so one open
 * reads one plan (the planner's search is seeded, but the clock it is given is not).
 */
#ifndef WFS_TL_VIEW_H
#define WFS_TL_VIEW_H

#include <stddef.h>
#include <stdint.h>

#include "tree_ctx.h"
#include "../referee/rules.h"

#define WFS_WHATIF_MOUNT "/whatif"
#define WFS_PAST_MOUNT   "/past"

/* tree_open_t.view: which scene an open shows. TV_LIVE (0) is every open of /world. */
enum { TV_LIVE = 0, TV_WHATIF = 1, TV_PAST = 2, TV_PAST_ROOT = 3 };

/* tl_node_t.sel of the plan file (tl_kind_e's TC_* stop at TC_VERSION). */
#define TC_VIEW_PLAN 100

/* CONFIG-REQUEST: move to config.h. How often the scene is looked at for /past, in seconds. A
 * snapshot is stored only when the arrangement changed and no move is running. */
#define WFS_PAST_TICK_S 1

/* ---- requests (tl_view.c) ---------------------------------------------------------------- */
/* An open of path (clean, below the mount; tl_path_clean) on mount TV_WHATIF or TV_PAST. want is
 * TL_R | TL_W, creat is 1 for O_CREAT. On 0, *o holds the node, the credentials, the path and
 * the scene a directory is read from (o->snap, malloc), and o->view and o->view_t_s; the caller
 * owns what *o points to as it does for an open of /world. Else an errno, with the caller's why
 * text set where there is a sentence. */
int tv_open(tree_ctx_t *c, int mount, const tl_cred_t *cr, const char *path, int want, int creat,
            tree_open_t *o);

/* mv from to inside the mount (paths clean, below it). /past: EROFS. /whatif: the move is judged
 * against the caller's copy and recorded, or refused with a why text; nothing in /world changes
 * and nothing is queued, so it returns at once. 0 or an errno. */
int tv_rename(tree_ctx_t *c, int mount, const tl_cred_t *cr, const char *from, const char *to);

/* unlink, mknod and link on a mount: always refused, with EROFS and a sentence in the caller's why
 * text. No audit line is written and no event is pushed: nothing in the world was asked for. */
int tv_refuse(tree_ctx_t *c, int mount, const tl_cred_t *cr);

/* readlink of a view link inside the mount. 0, *len bytes in target, or an errno. */
int tv_readlink(tree_ctx_t *c, int mount, const tl_cred_t *cr, const char *path, char *target,
                size_t cap, size_t *len);

/* ---- what io.c asks (tl_view.c) ---------------------------------------------------------- */
/* The scene this open shows, copied into *out: the live one for /world. 0, or an errno (EAGAIN
 * when the live block is being written, ESTALE when the snapshot was overwritten). */
int tv_snapshot(tree_ctx_t *c, const tree_open_t *o, wfs_scene_t *out);

/* Entry number index of the directory this open holds; the same contract as tl_dir_entry. For an
 * open of /world it is tl_dir_entry itself. */
int tv_dir_entry(const tree_open_t *o, uint32_t index, char *name, size_t name_cap,
                 tl_node_t *entry);

/* The plan file's text for an open that has none yet, into buf (cap bytes). The length, or a
 * negative errno. */
long tv_plan_read(tree_ctx_t *c, tree_open_t *o, char *buf, size_t cap);

/* Once per timer tick (50 ms): stores a snapshot for /past when it is time and the scene has
 * changed. Cheap when it is not. */
void tv_tick(tree_ctx_t *c);

/* ---- between the view files (tl_whatif.c, tl_past.c, tl_plan.c) --------------------------- */
/* The caller's /whatif scene: the live one with the caller's moves laid over it. */
int tw_scene(tree_ctx_t *c, uint32_t uid, wfs_scene_t *out);
int tw_rename(tree_ctx_t *c, const tl_cred_t *cr, const char *from, const char *to);

/* A name or time word of /past: the snapshot it shows, copied to *out, and its time. 0, or ENOENT
 * when no snapshot is at or before it. */
int tp_find(const char *word, wfs_scene_t *out, int64_t *t_s);
/* The snapshot taken at exactly t_s (the one an open holds), copied to *out. ESTALE if gone. */
int tp_scene(int64_t t_s, wfs_scene_t *out);
/* Entry number index of /past: a directory named after a snapshot, oldest first. */
int tp_root_entry(uint32_t index, char *name, size_t name_cap, tl_node_t *entry);
/* The directory node of /past itself. */
void tp_root_node(tl_node_t *n);

/* The plan that would make the live scene match target, as text. title is the first word of its
 * first line ("commit", "restore"). *len gets the bytes. 0, or an errno. */
int tv_plan(tree_ctx_t *c, const tl_cred_t *cr, const wfs_scene_t *target, const char *title,
            char *buf, size_t cap, size_t *len);
/* The rules the referee runs, as the tree last gave them to it, parsed into *out; NULL when the
 * tree holds no rules text. */
const wfs_rules_t *tv_rules(tree_ctx_t *c, wfs_rules_t *out);

#endif /* WFS_TL_VIEW_H */
