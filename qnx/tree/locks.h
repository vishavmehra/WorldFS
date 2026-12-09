/* qnx/tree/locks.h -- advisory locks on object directories (pure; FS-70, FS-71, FS-72).
 *
 * A lock belongs to an OPEN (the resource manager's OCB), not to a process: it ends on an
 * explicit unlock or when that open is closed for the last time (FS-71). A client that dies has
 * its opens closed by the system, so close_ocb frees the lock; locks_release_pid is the backstop
 * for a death notice that arrives first. The caller's thread layer serialises access (the tree
 * context lock); nothing here blocks or allocates.
 *
 *   exclusive lock on object X  ->  rename and unlink of X by any OTHER process fail EBUSY
 *   shared lock                 ->  no effect on moves (FS-72)
 *
 * "Other" is the process: the process that holds the exclusive lock may still move its own
 * object. The object is "carried" too: a container with a locked object inside cannot be moved
 * either, because moving it would move the locked one (pass the scene to see this).
 * Lock conflicts between two opens follow flock(): a second exclusive lock, or a shared lock next
 * to an exclusive one, is refused with EAGAIN (a blocking waiter is the glue's business).
 */
#ifndef WFS_LOCKS_H
#define WFS_LOCKS_H

#include <stdint.h>

#include "shm.h"

#define WFS_LOCKS_MAX 64   /* CONFIG-REQUEST: move to config.h (open locks held at once) */

typedef enum { LOCK_SHARED = 1, LOCK_EXCLUSIVE = 2 } lock_kind_e;

typedef struct {
    uint32_t object_id;    /* 0 = free slot                                                  */
    uint32_t pid;          /* the process that took it, for status and for FS-70's "other"   */
    uint64_t holder;       /* the open that owns it: the OCB's address, never 0               */
    uint32_t kind;         /* lock_kind_e                                                    */
    uint32_t _pad0;
} wfs_lock_t;

typedef struct {
    wfs_lock_t e[WFS_LOCKS_MAX];
} wfs_locks_t;

void locks_init(wfs_locks_t *t);

/* Takes, upgrades or downgrades the lock of one open on one object. Returns 0, EAGAIN (another
 * open holds a conflicting lock), ENOLCK (the table is full) or EINVAL (bad argument). Asking
 * again for what the open already holds is a no-op. An upgrade is refused while another open
 * also holds the object. */
int locks_acquire(wfs_locks_t *t, uint32_t object_id, uint64_t holder, uint32_t pid,
                  lock_kind_e kind);

/* Unlock: frees the lock this open holds on the object. Returns how many it freed (0 or 1);
 * unlocking what is not locked is not an error (flock behaves so). */
int locks_release(wfs_locks_t *t, uint32_t object_id, uint64_t holder);

/* Last close of an open (FS-71): frees every lock it holds. Returns the count freed. */
int locks_release_holder(wfs_locks_t *t, uint64_t holder);

/* The holder died (FS-71): frees every lock taken by this process. Returns the count freed. */
int locks_release_pid(wfs_locks_t *t, uint32_t pid);

/* FS-70: 0 if caller_pid may move or discard the object, EBUSY if another process holds an
 * exclusive lock on it. sc may be NULL; with it, an exclusive lock on an object the object
 * carries (anything below it in the support chain) counts too. */
int locks_check_move(const wfs_locks_t *t, const wfs_scene_t *sc, uint32_t object_id,
                     uint32_t caller_pid);

/* The pid that holds an exclusive lock on the object, or 0 if none (for locked_by_pid). */
uint32_t locks_get_exclusive_pid(const wfs_locks_t *t, uint32_t object_id);

#endif /* WFS_LOCKS_H */
