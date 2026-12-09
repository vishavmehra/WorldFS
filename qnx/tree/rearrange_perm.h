/* qnx/tree/rearrange_perm.h -- may this caller shift that blocker? (P1-20, pure).
 *
 * The rearrangement planner (qnx/referee/rearrange.h) asks one question per candidate shift:
 * may the person who made the request move this object, which they did not name, to this place.
 * The answer is the ordinary move permission of FS-43 and FS-44, with the access control lists of
 * P1-11 added (acl_check_move): w on the object, w on the place it is on, w on the place it goes
 * to, and the sticky rule. Nothing here is new policy; a blocker a caller could not move by hand
 * is never moved for them.
 *
 * The owner of a node is read from the scene (uid, gid, mode of the object or place). The
 * object's parent is a place or, for a stacked object, another object; an id that is neither
 * refuses (EACCES from the caller's point of view: the planner just skips it).
 */
#ifndef WFS_REARRANGE_PERM_H
#define WFS_REARRANGE_PERM_H

#include <stdint.h>

#include "acl.h"
#include "perm_logic.h"
#include "shm.h"

typedef struct {
    const wfs_scene_t *scene;   /* where the owners are read from; the real scene is fine, since
                                 * the owners of nodes do not change during a plan             */
    wfs_cred_t         cred;    /* the caller of the original request                           */
    const acl_table_t *acl;     /* may be NULL: plain P0 permissions                            */
    uint32_t           operator_gid;
} rearrange_perm_t;

/* The hook for rearrange_hooks_t.may_move: 1 if the caller may move blocker to the place
 * park_id, 0 if not (or on any NULL argument or unknown id). ctx is a rearrange_perm_t *. */
int rearrange_perm_may_move(void *ctx, const wfs_object_t *blocker, uint32_t park_id);

#endif /* WFS_REARRANGE_PERM_H */
