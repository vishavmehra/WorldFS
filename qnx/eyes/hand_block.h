/* qnx/eyes/hand_block.h -- what wfs-eyes says about a hand in the work area (header-only, pure).
 *
 * One small sequence-locked block, the same single-writer pattern as cluster_block.h: wfs-eyes
 * writes the verdict of every depth frame it could judge, wfs-scene reads it, debounces it and
 * publishes the flag in the scene block (scene_hand.h), where wfs-tree and the referee read it.
 * It is a block of its own so the cluster block and the IPC headers stay as they are. Whatever
 * detects the person (hand.h today; a better detector behind the seam of hand_glue.c) writes this
 * block and nothing else; the reader cannot tell which one it was.
 *
 * present is the verdict of ONE frame. "No verdict" (frame dropped, background still being learned)
 * writes nothing: the reader sees t_frame_ns stand still and, after a while, treats the block as
 * stale (scene_hand.h). A writer that crashed leaves the last verdict standing; the staleness rule
 * is what clears it.
 */
#ifndef WFS_HAND_BLOCK_H
#define WFS_HAND_BLOCK_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define WFS_HAND_VERSION     1
// VERIFY IN QNX 8.0: shm_open() name rules, same as WFS_CLUSTER_SHM_NAME.
#define WFS_HAND_SHM_NAME    "/wfs_hand"

typedef struct {
    uint32_t version;                  /* WFS_HAND_VERSION                                   */
    _Atomic uint32_t seq;              /* odd while wfs-eyes writes                          */
    uint64_t t_frame_ns;               /* monotonic time of the frame behind the verdict     */
    uint32_t present;                  /* 1: a hand or body is in the work area              */
    uint32_t px;                       /* pixels of the largest blob behind it (a log figure) */
    uint32_t n_frames;                 /* verdicts written since wfs-eyes started            */
    uint32_t _pad0;
} wfs_hand_block_t;

/* Writer (wfs-eyes). */
static inline void wfs_hand_publish(wfs_hand_block_t *b, uint64_t t_ns, int present,
                                    uint32_t px) {
    uint32_t s = atomic_load_explicit(&b->seq, memory_order_relaxed);
    atomic_store_explicit(&b->seq, s + 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    b->t_frame_ns = t_ns;
    b->present = present ? 1u : 0u;
    b->px = px;
    b->n_frames++;
    atomic_store_explicit(&b->seq, s + 2u, memory_order_release);
}

/* Reader (wfs-scene). 0 and a consistent copy, -1 if the version is wrong, -2 if torn. */
static inline int wfs_hand_read(const wfs_hand_block_t *b, wfs_hand_block_t *dst) {
    if (b->version != WFS_HAND_VERSION) return -1;
    for (int tries = 0; tries < 1000; tries++) {
        uint32_t s0 = atomic_load_explicit(&b->seq, memory_order_acquire);
        if (s0 & 1u) continue;
        memcpy(dst, b, sizeof *dst);
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&b->seq, memory_order_relaxed) == s0) return 0;
    }
    return -2;
}

#endif /* WFS_HAND_BLOCK_H */
