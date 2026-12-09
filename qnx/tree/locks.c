/* qnx/tree/locks.c -- advisory locks on object directories (pure; see locks.h). */
#include "locks.h"

#include <errno.h>
#include <string.h>

void locks_init(wfs_locks_t *t) {
    if (t != NULL) {
        memset(t, 0, sizeof *t);
    }
}

int locks_acquire(wfs_locks_t *t, uint32_t object_id, uint64_t holder, uint32_t pid,
                  lock_kind_e kind) {
    wfs_lock_t *mine = NULL, *spare = NULL;
    int others = 0, other_excl = 0;

    if (t == NULL || object_id == 0 || holder == 0
        || (kind != LOCK_SHARED && kind != LOCK_EXCLUSIVE)) {
        return EINVAL;
    }
    for (int i = 0; i < WFS_LOCKS_MAX; i++) {
        wfs_lock_t *e = &t->e[i];
        if (e->object_id == 0) {
            spare = spare != NULL ? spare : e;
        } else if (e->object_id == object_id && e->holder == holder) {
            mine = e;
        } else if (e->object_id == object_id) {
            others++;
            other_excl |= e->kind == LOCK_EXCLUSIVE;
        }
    }
    if (other_excl || (kind == LOCK_EXCLUSIVE && others > 0)) {
        return EAGAIN;
    }
    if (mine == NULL) {
        mine = spare;
    }
    if (mine == NULL) {
        return ENOLCK;
    }
    mine->object_id = object_id;
    mine->holder = holder;
    mine->pid = pid;
    mine->kind = (uint32_t)kind;
    return 0;
}

int locks_release(wfs_locks_t *t, uint32_t object_id, uint64_t holder) {
    int n = 0;

    for (int i = 0; t != NULL && object_id != 0 && i < WFS_LOCKS_MAX; i++) {
        if (t->e[i].object_id == object_id && t->e[i].holder == holder) {
            memset(&t->e[i], 0, sizeof t->e[i]);
            n++;
        }
    }
    return n;
}

int locks_release_holder(wfs_locks_t *t, uint64_t holder) {
    int n = 0;

    for (int i = 0; t != NULL && holder != 0 && i < WFS_LOCKS_MAX; i++) {
        if (t->e[i].object_id != 0 && t->e[i].holder == holder) {
            memset(&t->e[i], 0, sizeof t->e[i]);
            n++;
        }
    }
    return n;
}

int locks_release_pid(wfs_locks_t *t, uint32_t pid) {
    int n = 0;

    for (int i = 0; t != NULL && pid != 0 && i < WFS_LOCKS_MAX; i++) {
        if (t->e[i].object_id != 0 && t->e[i].pid == pid) {
            memset(&t->e[i], 0, sizeof t->e[i]);
            n++;
        }
    }
    return n;
}

/* 1 if object `locked` is `ancestor` or sits anywhere below it in the support chain. Only
 * objects are climbed: a place is never carried by an object, and moving an object never moves
 * a place. The step count stops a corrupt parent loop. */
static int is_at_or_below(const wfs_scene_t *sc, uint32_t locked, uint32_t ancestor) {
    uint32_t id = locked;

    for (int step = 0; step <= WFS_MAX_OBJECTS && id != 0; step++) {
        const wfs_object_t *o = NULL;
        if (id == ancestor) {
            return 1;
        }
        for (uint32_t i = 0; sc != NULL && i < sc->n_objects && i < WFS_MAX_OBJECTS; i++) {
            if (sc->objects[i].id == id) {
                o = &sc->objects[i];
                break;
            }
        }
        id = o != NULL ? o->parent_id : 0;
    }
    return 0;
}

int locks_check_move(const wfs_locks_t *t, const wfs_scene_t *sc, uint32_t object_id,
                     uint32_t caller_pid) {
    if (t == NULL || object_id == 0) {
        return EINVAL;
    }
    for (int i = 0; i < WFS_LOCKS_MAX; i++) {
        const wfs_lock_t *e = &t->e[i];
        if (e->object_id == 0 || e->kind != LOCK_EXCLUSIVE || e->pid == caller_pid) {
            continue;                                    /* FS-72: a shared lock changes nothing */
        }
        if (e->object_id == object_id
            || (sc != NULL && is_at_or_below(sc, e->object_id, object_id))) {
            return EBUSY;
        }
    }
    return 0;
}

uint32_t locks_get_exclusive_pid(const wfs_locks_t *t, uint32_t object_id) {
    for (int i = 0; t != NULL && object_id != 0 && i < WFS_LOCKS_MAX; i++) {
        if (t->e[i].object_id == object_id && t->e[i].kind == LOCK_EXCLUSIVE) {
            return t->e[i].pid;
        }
    }
    return 0;
}
