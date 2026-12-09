/* qnx/whatif/whatif.h -- /whatif: a private, simulated copy of the world (feature P1-1; pure
 * logic, no OS call, no allocation).
 *
 * The staging tree is a copy-on-write overlay on the live scene. It stores only the EDITS the
 * caller made: for an object, where it should be (parent and the resting pose the referee gave it)
 * and what it should be called. Every object without an edit follows the live scene as it is
 * now, so the copy never goes stale in the parts nobody touched. whatif_view() lays the edits
 * over a scene block in caller memory; the tree serves /whatif from that block with the same code
 * it uses for /world.
 *
 * Nothing in here moves matter. A move in /whatif is judged by the real referee against the
 * viewed scene (whatif_judge_move) and is then only a new edit. Making /world match /whatif is
 * commit.h.
 *
 * One overlay per user id (wfs_whatif_set_t), as the why and plan texts are per caller (FS-83).
 * A caller with no overlay and no free slot gets NULL from whatif_set_get; the glue answers
 * EBUSY. A slot is never taken from another user.
 */
#ifndef WFS_WHATIF_H
#define WFS_WHATIF_H

#include <stddef.h>
#include <stdint.h>

#include "shm.h"
#include "../referee/checks.h"

#define WFS_WHATIF_MAX_EDITS  WFS_MAX_OBJECTS   /* one edit per object at most */
#define WFS_WHATIF_USERS      4                 /* CONFIG-REQUEST: move to config.h. Overlays. */

typedef struct {
    uint32_t   object_id;
    uint32_t   parent_id;            /* the new parent; 0 = the parent is not edited */
    wfs_pose_t pose;                 /* where it rests there (valid when parent_id != 0) */
    char       name[WFS_NAME_LEN];   /* the new name; "" = the name is not edited */
} wfs_whatif_edit_t;

typedef struct {
    uint32_t          uid;
    uint32_t          in_use;
    uint32_t          n_edits;
    uint32_t          _pad0;
    wfs_whatif_edit_t edit[WFS_WHATIF_MAX_EDITS];
} wfs_whatif_t;

typedef struct {
    wfs_whatif_t slot[WFS_WHATIF_USERS];
} wfs_whatif_set_t;

/* ---- Overlays and the per-user set ---------------------------------------------------------- */

void whatif_init(wfs_whatif_t *w, uint32_t uid);     /* in use, no edits */
void whatif_reset(wfs_whatif_t *w);                  /* drops every edit, keeps the owner */
uint32_t whatif_count(const wfs_whatif_t *w);        /* edits held */
const wfs_whatif_edit_t *whatif_edit_of(const wfs_whatif_t *w, uint32_t object_id);

void whatif_set_init(wfs_whatif_set_t *s);
/* uid's overlay; a fresh one when it has none. NULL when it has none and every slot is taken. */
wfs_whatif_t *whatif_set_get(wfs_whatif_set_t *s, uint32_t uid);
void whatif_set_release(wfs_whatif_set_t *s, uint32_t uid);

/* 1 if id is a place, or a container object: somewhere an object can be moved into. */
int whatif_can_hold(const wfs_scene_t *sc, uint32_t id);

/* ---- The view ------------------------------------------------------------------------------- */

/* Writes the scene as the overlay sees it into *out (fully overwritten; seq = 0): base with every
 * edit applied. An edit whose object has left the scene, or whose new parent has, is skipped.
 * Returns how many edits were skipped (0 when all applied), or -1 for a NULL argument. */
int whatif_view(const wfs_whatif_t *w, const wfs_scene_t *base, wfs_scene_t *out);

/* Drops edits the live scene has caught up with (the object already has that parent, that name)
 * and edits whose object or new parent is gone. Returns how many edits were removed whole. */
int whatif_prune(wfs_whatif_t *w, const wfs_scene_t *base);

/* ---- Editing -------------------------------------------------------------------------------- */

/* FS-6, FS-10, FS-53 for a name: 0 if object_id may be called name under parent_id in view, else
 * EINVAL (not a name, or starts with a dot) or EEXIST (a sibling has it) or ENOENT (no such
 * object). parent_id 0 means the object's parent in view. */
int whatif_name_check(const wfs_scene_t *view, uint32_t object_id, uint32_t parent_id,
                      const char *name);

/* Records "object_id is at dst_id, resting at *pose", and called name if name is not NULL or "".
 * No judgement and no name check: whatif_judge_move() is the checked way in. Returns 0, or EINVAL
 * for a NULL argument, an id of 0 or a name that does not fit. */
int whatif_set_move(wfs_whatif_t *w, uint32_t object_id, uint32_t dst_id, const wfs_pose_t *pose,
                    const char *name);

/* Relabels an object in the overlay (FS-56, FS-57: no referee, no motion). The name is checked
 * against view, which must be whatif_view() of the same overlay. Returns 0 or the errno of
 * whatif_name_check. */
int whatif_set_name(wfs_whatif_t *w, const wfs_scene_t *view, uint32_t object_id,
                    const char *name);

/* A move in /whatif (the rename handler, same sequence as FS-47 up to the referee). base is the
 * live scene; view_buf is scratch of one scene block that receives whatif_view(). new_name may be
 * NULL or "" (FS-52 gives the destination's last component here when it differs).
 *   1. new_name, if given, is checked (FS-6, FS-10, FS-53), before the referee.
 *   2. The referee judges rq against the VIEW, with the world flags forced to "moves allowed,
 *      not stopped, nothing busy": a copy that moves nothing is not held back by observe mode or
 *      the stop latch. Freshness, availability, rules, payload ... all apply as they do live.
 *   3. If approved and rq->msg.flags has no WFS_REQ_F_DRY_RUN: the overlay takes the edit.
 * Returns v->err (0 approved). *v is filled in either case. grid is the referee's work space. */
int whatif_judge_move(wfs_whatif_t *w, const wfs_scene_t *base, uint64_t now_ns,
                      const referee_request_t *rq, const wfs_rules_t *rules,
                      placement_grid_t *grid, const char *new_name, wfs_scene_t *view_buf,
                      referee_verdict_t *v);

#endif /* WFS_WHATIF_H */
