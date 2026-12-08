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
 *
 * Version gate (technical-doc 3.4, CLAUDE.md 4.5): a block whose `version` is not
 * WFS_SCENE_VERSION has another layout and may be smaller than ours, so a reader must not copy
 * it. wfs_seqlock_read_checked() looks at `version` first, copies only after it matches, and
 * after a mismatch looks again only once per WFS_SCENE_RETRY_MS.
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

/* After a wrong scene version a reader looks again only this often (technical-doc 3.4). */
#ifndef WFS_SCENE_RETRY_MS
#define WFS_SCENE_RETRY_MS 1000  /* CONFIG-REQUEST: move to config.h */
#endif

/* Read results. 0 is success. */
#define WFS_SEQLOCK_ETORN    (-1)   /* every attempt overlapped a write, or the writer is stuck */
#define WFS_SEQLOCK_EVERSION (-2)   /* the block's layout version is not WFS_SCENE_VERSION */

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
    return WFS_SEQLOCK_ETORN;
}

/* ---- Version gate ------------------------------------------------------------------------- */

/* One gate per mapping, owned by the reader. All fields start at 0 (wfs_seqlock_init_gate). */
typedef struct {
    int      healthy;        /* 1 after a good read, 0 after a version mismatch (and at start) */
    int      logged;         /* 1 while a mismatch episode has been logged and not yet cleared */
    uint32_t seen_version;   /* the wrong version last seen */
    uint64_t next_try_ns;    /* while logged, no look at the block before this time */
} wfs_scene_gate_t;

static inline void wfs_seqlock_init_gate(wfs_scene_gate_t *g) {
    g->healthy = 0;
    g->logged = 0;
    g->seen_version = 0;
    g->next_try_ns = 0;
}

static inline int wfs_seqlock_reject_version(wfs_scene_gate_t *g, uint32_t v, uint64_t now_ns,
                                             int *log_now) {
    g->healthy = 0;
    g->seen_version = v;
    g->next_try_ns = now_ns + (uint64_t)WFS_SCENE_RETRY_MS * 1000000ull;
    if (!g->logged) {
        g->logged = 1;
        if (log_now != NULL) {
            *log_now = 1;   /* first sighting of this episode: the caller logs once */
        }
    }
    return WFS_SEQLOCK_EVERSION;
}

/* Reads the scene block `shm` into dst only if its version is WFS_SCENE_VERSION.
 *   0                      dst holds a consistent snapshot. Use dst ONLY on this return.
 *   WFS_SEQLOCK_EVERSION   wrong version: gate->healthy = 0. The caller reports unhealthy, and
 *                          logs once if *log_now was set to 1. While the episode is logged, calls
 *                          before next_try_ns return this without reading shm at all.
 *   WFS_SEQLOCK_ETORN      the seqlock gave up (see WFS_SEQLOCK_MAX_RETRIES): healthy and logged
 *                          are left as they were.
 * `version` is read first, alone: in a block with another layout, anything after it may lie past
 * the end of a smaller mapping. log_now may be NULL; otherwise it is 0 on return unless this call
 * starts a new mismatch episode. Success clears the episode, so a later bad version logs again.
 * On EVERSION from the check after the copy (the version changed meanwhile) dst has been written
 * and holds the rejected block: that is why dst is valid on return 0 only. */
static inline int wfs_seqlock_read_checked(wfs_scene_gate_t *g, const volatile wfs_scene_t *shm,
                                           wfs_scene_t *dst, uint64_t now_ns, int *log_now) {
    if (log_now != NULL) {
        *log_now = 0;
    }
    if (g->logged && now_ns < g->next_try_ns) {
        return WFS_SEQLOCK_EVERSION;   /* retry once per WFS_SCENE_RETRY_MS, not per call */
    }
    uint32_t v = wfs_seqlock_load(&shm->version, memory_order_acquire);
    if (v != WFS_SCENE_VERSION) {
        return wfs_seqlock_reject_version(g, v, now_ns, log_now);
    }
    int r = wfs_seqlock_read_scene(shm, dst);
    if (r != 0) {
        return WFS_SEQLOCK_ETORN;
    }
    if (dst->version != WFS_SCENE_VERSION) {
        return wfs_seqlock_reject_version(g, dst->version, now_ns, log_now);
    }
    g->healthy = 1;
    g->logged = 0;
    return 0;
}

#endif /* WFS_SEQLOCK_H */
