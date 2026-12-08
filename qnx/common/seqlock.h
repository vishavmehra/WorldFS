/* qnx/common/seqlock.h -- sequence lock for the shared scene block (technical-doc 3.3).
 *
 * Header-only, static inline, no OS calls: <stdatomic.h> fences and memcpy only, so the scene
 * writer, every reader and the host tests share one implementation.
 *
 * One writer (wfs-scene), any number of readers. The writer makes `seq` odd, writes, then makes
 * it even again. A reader copies the block and keeps the copy only if `seq` was even before the
 * copy and unchanged after it. Readers never block the writer and never take a kernel lock, so
 * even wfs-ctrl could read the scene safely.
 *
 * Memory-model note (the classic seqlock, Boehm 2012): the payload copy is a plain memcpy that
 * can overlap a write. In C11's formal model that is a data race. It is harmless here because
 * the version re-check throws away every copy that overlapped a write, and the fences below stop
 * the compiler and the CPU from moving the payload accesses outside the two `seq` reads.
 * A reader must never look at a snapshot unless the read function returned 0.
 */
#ifndef WFS_SEQLOCK_H
#define WFS_SEQLOCK_H

#include <stddef.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "shm.h"

/* How many attempts a reader makes before it gives up and returns -1. An attempt that sees an
 * odd seq costs only a load and a compare, but the writer stays odd for a whole 22 KB memcpy,
 * so the bound must cover many spins. On the host 1000 was too few (readers gave up during
 * ordinary writes); 100000 gave no give-ups in the stress test. Hitting the bound means the
 * writer died mid-write (seq stuck odd) or was preempted inside its critical section: the
 * bound also stops a high-priority reader from spinning forever against a low-priority writer.
 * The caller decides what -1 means (retry later, report unhealthy). */
#ifndef WFS_SEQLOCK_MAX_RETRIES
#define WFS_SEQLOCK_MAX_RETRIES 100000  /* CONFIG-REQUEST: move to config.h */
#endif

/* shm.h declares seq as `volatile uint32_t`, and the layout is frozen. C11 atomics work on
 * _Atomic objects, so the access goes through a cast. _Atomic(uint32_t) has the size and
 * alignment of uint32_t on every compiler we target. */
static inline uint32_t wfs_seqlock_load(const volatile uint32_t *seq, memory_order mo) {
    return atomic_load_explicit((const volatile _Atomic(uint32_t) *)seq, mo);
}

static inline void wfs_seqlock_store(volatile uint32_t *seq, uint32_t v, memory_order mo) {
    atomic_store_explicit((volatile _Atomic(uint32_t) *)seq, v, mo);
}

/* ---- Writer ------------------------------------------------------------------------------- */

/* seq becomes odd, then the fence keeps every payload store after that. */
static inline void wfs_seqlock_write_begin(volatile uint32_t *seq) {
    uint32_t s = wfs_seqlock_load(seq, memory_order_relaxed);
    wfs_seqlock_store(seq, s + 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
}

/* The fence keeps every payload store before the store that makes seq even again. */
static inline void wfs_seqlock_write_end(volatile uint32_t *seq) {
    uint32_t s = wfs_seqlock_load(seq, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    wfs_seqlock_store(seq, s + 1u, memory_order_relaxed);
}

/* Publishes `src` into the shared block. Everything is copied except `seq`, which only
 * begin/end touch: a plain whole-struct copy would overwrite it with src's value and break the
 * odd/even protocol. */
static inline void wfs_seqlock_write_scene(volatile wfs_scene_t *dst, const wfs_scene_t *src) {
    const size_t off = offsetof(wfs_scene_t, seq);
    const size_t after = off + sizeof(src->seq);
    unsigned char *d = (unsigned char *)(void *)dst;
    const unsigned char *s = (const unsigned char *)(const void *)src;

    wfs_seqlock_write_begin(&dst->seq);
    memcpy(d, s, off);
    memcpy(d + after, s + after, sizeof(wfs_scene_t) - after);
    wfs_seqlock_write_end(&dst->seq);
}

/* ---- Reader ------------------------------------------------------------------------------- */

/* Copies a consistent snapshot of the scene into dst. Returns 0 on success, -1 if
 * WFS_SEQLOCK_MAX_RETRIES attempts all overlapped a write (dst is then undefined). On success
 * dst->seq holds the even sequence number the copy was taken at. */
static inline int wfs_seqlock_read_scene(const volatile wfs_scene_t *src, wfs_scene_t *dst) {
    for (int tries = 0; tries < WFS_SEQLOCK_MAX_RETRIES; tries++) {
        uint32_t s0 = wfs_seqlock_load(&src->seq, memory_order_acquire);
        if (s0 & 1u) {
            continue;  /* writer is inside its critical section */
        }
        memcpy(dst, (const wfs_scene_t *)(const void *)src, sizeof(*dst));
        atomic_thread_fence(memory_order_acquire);
        if (wfs_seqlock_load(&src->seq, memory_order_relaxed) == s0) {
            dst->seq = s0;  /* the copied seq field may be from the middle of a write */
            return 0;
        }
    }
    return -1;
}

#endif /* WFS_SEQLOCK_H */
