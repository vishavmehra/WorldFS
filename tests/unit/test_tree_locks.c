// SOURCES: qnx/tree/locks.c
/* tests/unit/test_tree_locks.c -- advisory locks on object directories: FS-70 (an exclusive lock
 * makes rename and unlink EBUSY for other callers), FS-71 (released on unlock, on the last close
 * of the open, and when the holder dies), FS-72 (a shared lock changes nothing). */
#include <errno.h>
#include <string.h>

#include "../../qnx/tree/locks.h"
#include "ut.h"

enum { OBJ = 7, OTHER = 8, BOX = 20, MID = 21, DEEP = 22, SIB = 23, SHELF = 3 };
enum { PID_A = 100, PID_B = 200, PID_C = 300 };
enum { H_A = 0xA1, H_A2 = 0xA2, H_B = 0xB1, H_C = 0xC1 };   /* opens (OCB addresses) */

static wfs_locks_t t;

static void put(wfs_scene_t *sc, uint32_t id, uint32_t parent) {
    sc->objects[sc->n_objects].id = id;
    sc->objects[sc->n_objects].parent_id = parent;
    sc->n_objects++;
}

static void test_conflicts(void) {
    locks_init(&t);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_SHARED), 0);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_B, PID_B, LOCK_SHARED), 0);       /* shared + shared */
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_C, PID_C, LOCK_EXCLUSIVE), EAGAIN);
    CHECK_EQ_INT(locks_release(&t, OBJ, H_A), 1);
    CHECK_EQ_INT(locks_release(&t, OBJ, H_B), 1);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_C, PID_C, LOCK_EXCLUSIVE), 0);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_SHARED), EAGAIN);  /* next to exclusive */
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_EXCLUSIVE), EAGAIN);
    CHECK_EQ_INT(locks_acquire(&t, OTHER, H_A, PID_A, LOCK_EXCLUSIVE), 0);  /* another object */
    CHECK_EQ_INT(locks_get_exclusive_pid(&t, OBJ), PID_C);
    CHECK_EQ_INT(locks_get_exclusive_pid(&t, OTHER), PID_A);
    CHECK_EQ_INT(locks_get_exclusive_pid(&t, 99), 0);
}

static void test_same_open(void) {
    locks_init(&t);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_EXCLUSIVE), 0);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_EXCLUSIVE), 0);    /* again: no-op */
    int used = 0;
    for (int i = 0; i < WFS_LOCKS_MAX; i++) {
        used += t.e[i].object_id != 0;
    }
    CHECK_EQ_INT(used, 1);                                                  /* still one slot */
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_SHARED), 0);       /* downgrade */
    CHECK_EQ_INT(locks_get_exclusive_pid(&t, OBJ), 0);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_B, PID_B, LOCK_SHARED), 0);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_EXCLUSIVE), EAGAIN); /* upgrade, B too */
    CHECK_EQ_INT(locks_get_exclusive_pid(&t, OBJ), 0);                      /* A kept shared */
    CHECK_EQ_INT(locks_release(&t, OBJ, H_B), 1);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_EXCLUSIVE), 0);    /* alone now */
    CHECK_EQ_INT(locks_get_exclusive_pid(&t, OBJ), PID_A);
}

static void test_move_check(void) {      /* FS-70, FS-72 */
    locks_init(&t);
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_B), 0);                /* nothing locked */
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_SHARED), 0);
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_B), 0);                /* FS-72 */
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_EXCLUSIVE), 0);
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_B), EBUSY);            /* FS-70 */
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_C), EBUSY);
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_A), 0);                /* the holder itself */
    CHECK_EQ_INT(locks_check_move(&t, NULL, OTHER, PID_B), 0);              /* another object */
    CHECK_EQ_INT(locks_check_move(NULL, NULL, OBJ, PID_B), EINVAL);
    CHECK_EQ_INT(locks_check_move(&t, NULL, 0, PID_B), EINVAL);
}

static void test_release_paths(void) {   /* FS-71 */
    locks_init(&t);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_EXCLUSIVE), 0);
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_B), EBUSY);
    CHECK_EQ_INT(locks_release(&t, OBJ, H_A), 1);                           /* explicit unlock */
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_B), 0);
    CHECK_EQ_INT(locks_release(&t, OBJ, H_A), 0);                           /* nothing to free */
    CHECK_EQ_INT(locks_release(&t, OBJ, H_B), 0);                           /* not the holder */

    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_EXCLUSIVE), 0);
    CHECK_EQ_INT(locks_release(&t, OBJ, H_B), 0);                           /* B cannot free A's */
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_B), EBUSY);
    CHECK_EQ_INT(locks_release_holder(&t, H_A2), 0);                        /* a different open */
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_B), EBUSY);
    CHECK_EQ_INT(locks_release_holder(&t, H_A), 1);                         /* last close */
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_B), 0);

    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, LOCK_EXCLUSIVE), 0);
    CHECK_EQ_INT(locks_acquire(&t, OTHER, H_A2, PID_A, LOCK_SHARED), 0);
    CHECK_EQ_INT(locks_release_pid(&t, PID_B), 0);                          /* someone else died */
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_B), EBUSY);
    CHECK_EQ_INT(locks_release_pid(&t, PID_A), 2);                          /* the holder died */
    CHECK_EQ_INT(locks_check_move(&t, NULL, OBJ, PID_B), 0);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_C, PID_C, LOCK_EXCLUSIVE), 0);    /* the slot is free */
    CHECK_EQ_INT(locks_release_holder(&t, 0), 0);                           /* 0 is no holder */
    CHECK_EQ_INT(locks_release_pid(&t, 0), 0);
}

static void test_carried(void) {         /* a container cannot be moved around a locked object */
    static wfs_scene_t sc;
    memset(&sc, 0, sizeof sc);
    put(&sc, BOX, SHELF);        /* BOX on a place; MID in BOX; DEEP in MID; SIB beside MID */
    put(&sc, MID, BOX);
    put(&sc, DEEP, MID);
    put(&sc, SIB, BOX);
    locks_init(&t);
    CHECK_EQ_INT(locks_acquire(&t, DEEP, H_A, PID_A, LOCK_EXCLUSIVE), 0);
    CHECK_EQ_INT(locks_check_move(&t, &sc, DEEP, PID_B), EBUSY);
    CHECK_EQ_INT(locks_check_move(&t, &sc, MID, PID_B), EBUSY);             /* carries DEEP */
    CHECK_EQ_INT(locks_check_move(&t, &sc, BOX, PID_B), EBUSY);             /* carries MID */
    CHECK_EQ_INT(locks_check_move(&t, &sc, SIB, PID_B), 0);                 /* beside, not above */
    CHECK_EQ_INT(locks_check_move(&t, &sc, BOX, PID_A), 0);                 /* the holder's own */
    CHECK_EQ_INT(locks_check_move(&t, NULL, BOX, PID_B), 0);                /* no scene: itself only */
    CHECK_EQ_INT(locks_release(&t, DEEP, H_A), 1);
    CHECK_EQ_INT(locks_acquire(&t, DEEP, H_A, PID_A, LOCK_SHARED), 0);
    CHECK_EQ_INT(locks_check_move(&t, &sc, BOX, PID_B), 0);                 /* FS-72 */
}

static void test_corrupt_parents(void) { /* a parent loop in the scene must not hang the check */
    static wfs_scene_t sc;
    memset(&sc, 0, sizeof sc);
    put(&sc, 30, 31);
    put(&sc, 31, 30);
    locks_init(&t);
    CHECK_EQ_INT(locks_acquire(&t, 30, H_A, PID_A, LOCK_EXCLUSIVE), 0);
    CHECK_EQ_INT(locks_check_move(&t, &sc, 44, PID_B), 0);
    CHECK_EQ_INT(locks_check_move(&t, &sc, 31, PID_B), EBUSY);              /* 30 sits on 31 */
}

static void test_limits(void) {
    locks_init(&t);
    CHECK_EQ_INT(locks_acquire(NULL, OBJ, H_A, PID_A, LOCK_SHARED), EINVAL);
    CHECK_EQ_INT(locks_acquire(&t, 0, H_A, PID_A, LOCK_SHARED), EINVAL);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, 0, PID_A, LOCK_SHARED), EINVAL);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, (lock_kind_e)0), EINVAL);
    CHECK_EQ_INT(locks_acquire(&t, OBJ, H_A, PID_A, (lock_kind_e)3), EINVAL);
    for (int i = 0; i < WFS_LOCKS_MAX; i++) {
        CHECK_EQ_INT(locks_acquire(&t, (uint32_t)(100 + i), H_A, PID_A, LOCK_EXCLUSIVE), 0);
    }
    CHECK_EQ_INT(locks_acquire(&t, 999, H_A, PID_A, LOCK_EXCLUSIVE), ENOLCK);   /* table full */
    CHECK_EQ_INT(locks_acquire(&t, 100, H_A, PID_A, LOCK_SHARED), 0);           /* a change fits */
    CHECK_EQ_INT(locks_release(&t, 101, H_A), 1);
    CHECK_EQ_INT(locks_acquire(&t, 999, H_A, PID_A, LOCK_EXCLUSIVE), 0);        /* the slot is back */
    locks_init(NULL);                                                           /* no crash */
    CHECK_EQ_INT(locks_release(NULL, OBJ, H_A), 0);
    CHECK_EQ_INT(locks_release_holder(NULL, H_A), 0);
    CHECK_EQ_INT(locks_release_pid(NULL, PID_A), 0);
    CHECK_EQ_INT(locks_get_exclusive_pid(NULL, OBJ), 0);
}

int main(void) {
    test_conflicts();
    test_same_open();
    test_move_check();
    test_release_paths();
    test_carried();
    test_corrupt_parents();
    test_limits();
    return UT_DONE();
}
