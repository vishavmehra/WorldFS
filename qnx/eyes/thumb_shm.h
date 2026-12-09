/* qnx/eyes/thumb_shm.h -- the thumbnail block: wfs-eyes writes, wfs-tree reads (pure, header-only).
 *
 * One shared-memory block holds the newest thumbnail (qnx/eyes/thumb.h) of each object, so that
 * a read of .image.jpg costs the tree no message (Opus ruling, lane L24 brief 2). One writer
 * (wfs-eyes), any number of readers. Each slot has its own sequence lock, the way seqlock.h
 * guards the scene: the writer makes the slot's seq odd, writes, makes it even; a reader copies
 * and keeps the copy only if seq was even before and unchanged after. A reader never blocks the
 * writer, and a slow reader of one object never delays a write for another.
 *
 * SHM-REQUEST: the two structs, the version and the name below are to move to shm.h, next to
 * the trajectory buffer (Opus edits that file, lane L24 does not). Until then they live here and
 * the size pins below are the contract. Moving them is a cut and paste: nothing else here names
 * the file they are in.
 *
 * Layout rules of shm.h: fixed-width fields, no hidden padding, every size pinned. The block
 * starts with its version; a reader that finds another version or another slot count must not
 * touch the slots (CLAUDE.md 4.5). */
#ifndef WFS_THUMB_SHM_H
#define WFS_THUMB_SHM_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "config.h"
#include "seqlock.h"
#include "shm.h"

/* ---- SHM-REQUEST: move to shm.h ------------------------------------------------------- */

#define WFS_THUMB_VERSION   1
// VERIFY IN QNX 8.0: shm_open() name rules and read-only mapping by non-owner processes.
#define WFS_THUMB_SHM_NAME  "/wfs_thumb"

typedef struct {
    volatile uint32_t seq;      /* odd while the writer is writing this slot                  */
    uint32_t  object_id;        /* wfs_object_t.id the picture belongs to; 0 = slot unused    */
    uint32_t  len;              /* bytes of jpeg in use: 1..WFS_THUMB_MAX_BYTES, 0 = unused   */
    uint32_t  generation;       /* +1 on every write to this slot; a reader that sees the same
                                 * object_id and generation again has the same picture        */
    uint64_t  t_ns;             /* time stamp of the frame it was cut from (as t_seen_ns)     */
    uint8_t   jpeg[WFS_THUMB_MAX_BYTES];
} wfs_thumb_slot_t;

typedef struct {
    uint32_t  version;          /* WFS_THUMB_VERSION                                          */
    uint32_t  n_slots;          /* WFS_MAX_OBJECTS: one slot per object the scene can hold    */
    wfs_thumb_slot_t slot[WFS_MAX_OBJECTS];
} wfs_thumb_block_t;

_Static_assert(sizeof(wfs_thumb_slot_t) == 24 + WFS_THUMB_MAX_BYTES, "wfs_thumb_slot_t size");
_Static_assert(offsetof(wfs_thumb_slot_t, jpeg) == 24, "wfs_thumb_slot_t jpeg offset");
_Static_assert(offsetof(wfs_thumb_block_t, slot) == 8, "wfs_thumb_block_t slot offset");
_Static_assert(sizeof(wfs_thumb_block_t) == 8 + WFS_MAX_OBJECTS * (24 + WFS_THUMB_MAX_BYTES),
               "wfs_thumb_block_t size");

/* ---- Results --------------------------------------------------------------------------- */

#define THUMB_SHM_OK       0
#define THUMB_SHM_NONE   (-1)   /* no picture is stored for that object                      */
#define THUMB_SHM_TORN   (-2)   /* every attempt overlapped a write, or the writer is stuck  */
#define THUMB_SHM_VERSION (-3)  /* the block's version or slot count is not ours             */
#define THUMB_SHM_ARG    (-4)   /* bad argument (writer: id 0, no bytes, too many bytes)     */
#define THUMB_SHM_CAP    (-5)   /* the reader's buffer is smaller than the stored picture    */

/* ---- Writer (wfs-eyes only) ---------------------------------------------------------- */

/* Creates the block's header and empties every slot. Call once, before any reader maps it. */
static inline void thumb_shm_init(volatile wfs_thumb_block_t *b) {
    memset((void *)b, 0, sizeof(wfs_thumb_block_t));
    b->version = WFS_THUMB_VERSION;
    b->n_slots = WFS_MAX_OBJECTS;
}

/* The slot to write for object id: the one that already holds it, else an unused one, else the
 * one whose picture is the oldest (its object has gone from the scene or is the least recently
 * seen). */
static inline int thumb_shm_pick(const volatile wfs_thumb_block_t *b, uint32_t id) {
    int free_slot = -1, oldest = 0;
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        uint32_t oid = b->slot[i].object_id;
        if (oid == id) {
            return i;
        }
        if (oid == 0 && free_slot < 0) {
            free_slot = i;
        }
        if (b->slot[i].t_ns < b->slot[oldest].t_ns) {
            oldest = i;
        }
    }
    return free_slot >= 0 ? free_slot : oldest;
}

/* Publishes jpeg[0..len) as the picture of object id, cut from the frame stamped t_ns. Returns
 * the slot index, or THUMB_SHM_ARG for id 0, len 0 or len over WFS_THUMB_MAX_BYTES (nothing is
 * written then). */
static inline int thumb_shm_put(volatile wfs_thumb_block_t *b, uint32_t id, const uint8_t *jpeg,
                                size_t len, uint64_t t_ns) {
    if (id == 0 || jpeg == NULL || len == 0 || len > WFS_THUMB_MAX_BYTES) {
        return THUMB_SHM_ARG;
    }
    int i = thumb_shm_pick(b, id);
    volatile wfs_thumb_slot_t *s = &b->slot[i];
    uint32_t gen = s->generation + 1u;
    wfs_seqlock_write_begin(&s->seq);
    s->object_id = id;
    s->len = (uint32_t)len;
    s->generation = gen;
    s->t_ns = t_ns;
    memcpy((void *)s->jpeg, jpeg, len);
    wfs_seqlock_write_end(&s->seq);
    return i;
}

/* Forgets the picture of object id (the object is gone): the slot becomes unused. Returns 1 if
 * there was one, else 0. The generation is kept, so a reused slot never repeats one. */
static inline int thumb_shm_drop(volatile wfs_thumb_block_t *b, uint32_t id) {
    if (id == 0) {
        return 0;
    }
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        volatile wfs_thumb_slot_t *s = &b->slot[i];
        if (s->object_id == id) {
            wfs_seqlock_write_begin(&s->seq);
            s->object_id = 0;
            s->len = 0;
            s->t_ns = 0;
            s->generation = s->generation + 1u;
            wfs_seqlock_write_end(&s->seq);
            return 1;
        }
    }
    return 0;
}

/* ---- Reader (wfs-tree, any number) ---------------------------------------------------- */

/* One slot, under its lock. THUMB_SHM_NONE: the slot does not hold id (it never did, or changed
 * hands between a look and the lock). THUMB_SHM_TORN: busy for every one of
 * WFS_SEQLOCK_MAX_RETRIES looks. Otherwise as thumb_shm_get. */
static inline int thumb_shm_read_slot(const volatile wfs_thumb_slot_t *s, uint32_t id,
                                      uint8_t *dst, size_t cap, size_t *len,
                                      uint32_t *generation) {
    for (int tries = 0; tries < WFS_SEQLOCK_MAX_RETRIES; tries++) {
        uint32_t s0 = wfs_seqlock_load(&s->seq, memory_order_acquire);
        if (s0 & 1u) {
            continue;   /* the writer is inside its critical section */
        }
        uint32_t oid = s->object_id, n = s->len, gen = s->generation;
        int fits = n <= WFS_THUMB_MAX_BYTES && n <= cap;
        if (oid == id && fits) {
            memcpy(dst, (const void *)s->jpeg, n);
        }
        atomic_thread_fence(memory_order_acquire);
        if (wfs_seqlock_load(&s->seq, memory_order_relaxed) != s0) {
            continue;   /* a write overlapped the copy: throw it away */
        }
        if (oid != id || n == 0) {
            return THUMB_SHM_NONE;
        }
        if (len) *len = n;
        if (!fits) {
            return THUMB_SHM_CAP;
        }
        if (generation) *generation = gen;
        return THUMB_SHM_OK;
    }
    return THUMB_SHM_TORN;
}

/* Copies the picture of object id into dst (cap bytes). THUMB_SHM_OK sets *len and *generation
 * (either may be NULL) and dst[0..*len) is one consistent picture. THUMB_SHM_NONE: none stored.
 * THUMB_SHM_CAP: it is longer than cap (*len says how long). THUMB_SHM_TORN: the writer kept the
 * slot busy for WFS_SEQLOCK_MAX_RETRIES looks; ask again later. THUMB_SHM_VERSION: the block is
 * not this layout, nothing was read. THUMB_SHM_ARG: NULL, or id 0. Never writes past dst[cap). */
static inline int thumb_shm_get(const volatile wfs_thumb_block_t *b, uint32_t id, uint8_t *dst,
                                size_t cap, size_t *len, uint32_t *generation) {
    if (b == NULL || dst == NULL || id == 0) {
        return THUMB_SHM_ARG;
    }
    if (b->version != WFS_THUMB_VERSION || b->n_slots != WFS_MAX_OBJECTS) {
        return THUMB_SHM_VERSION;
    }
    int torn = 0;
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        if (b->slot[i].object_id != id) {
            continue;   /* a look without the lock: a hit is checked again under it */
        }
        int r = thumb_shm_read_slot(&b->slot[i], id, dst, cap, len, generation);
        if (r == THUMB_SHM_TORN) {
            torn = 1;   /* gave up on this slot; do not stop looking at the others */
        } else if (r != THUMB_SHM_NONE) {
            return r;
        }
    }
    return torn ? THUMB_SHM_TORN : THUMB_SHM_NONE;
}

#endif /* WFS_THUMB_SHM_H */
