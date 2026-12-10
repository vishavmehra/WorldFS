/* qnx/tree/tl_lock.c -- advisory locks on object directories, on top of locks.c (pure; FS-70 to
 * FS-72). The glue (io.c) turns flock()/fcntl() into tree_lock_apply, and calls tree_lock_close
 * from the close handler; the move's precheck asks tree_lock_check_move. */
#include <errno.h>

#include "tree_ctx.h"

int tree_lock_apply(tree_ctx_t *c, tree_open_t *op, uint64_t holder, uint32_t pid,
                    tree_lock_action_e what) {
    if (op->node.kind != TK_OBJECT || holder == 0) return EINVAL;   /* only objects have locks */
    int err = 0;
    pthread_mutex_lock(&c->lock);
    switch (what) {
    case TREE_LOCK_SHARED:
        err = locks_acquire(&c->locks, op->node.id, holder, pid, LOCK_SHARED);
        if (err == 0) op->lock_kind = LOCK_SHARED;
        break;
    case TREE_LOCK_EXCLUSIVE:
        err = locks_acquire(&c->locks, op->node.id, holder, pid, LOCK_EXCLUSIVE);
        if (err == 0) op->lock_kind = LOCK_EXCLUSIVE;
        break;
    case TREE_LOCK_UNLOCK:
        locks_release(&c->locks, op->node.id, holder);          /* unlocking nothing is not an error */
        op->lock_kind = 0;
        break;
    default:
        err = EINVAL;
    }
    pthread_mutex_unlock(&c->lock);
    return err;
}

void tree_lock_close(tree_ctx_t *c, uint64_t holder) {
    if (holder == 0) return;
    pthread_mutex_lock(&c->lock);
    locks_release_holder(&c->locks, holder);
    pthread_mutex_unlock(&c->lock);
}

int tree_lock_check_move(tree_ctx_t *c, const wfs_scene_t *snap, uint32_t object_id,
                         uint32_t caller_pid, uint32_t *holder_pid) {
    pthread_mutex_lock(&c->lock);
    int err = locks_check_move(&c->locks, snap, object_id, caller_pid);
    uint32_t pid = 0;
    if (err != 0) {
        pid = locks_get_exclusive_pid(&c->locks, object_id);
        for (int i = 0; pid == 0 && i < WFS_LOCKS_MAX; i++) {   /* a lock on something it carries */
            const wfs_lock_t *e = &c->locks.e[i];
            if (e->object_id != 0 && e->kind == LOCK_EXCLUSIVE && e->pid != caller_pid) pid = e->pid;
        }
    }
    pthread_mutex_unlock(&c->lock);
    if (holder_pid != NULL) *holder_pid = pid;
    return err;
}
