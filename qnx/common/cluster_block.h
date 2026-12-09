/* scratch/placeholder/cluster_block.h -- PLACEHOLDER for the eyes -> scene transport.
 *
 * Why this file exists: ipc.h has no detection message and flow.md only says "cluster lists to
 * wfs-scene". A sequence-locked block written by wfs-eyes and read by wfs-scene follows the same
 * single-writer rule as the scene block and keeps the frame path free of message round trips.
 * The decision to keep it (or use MsgSend) is Opus's. Everything else this file used to hold
 * (the world-model API) is now the real tracker.h, scene_model.h, names.h and verify.h.
 *
 * It must not include frame.h or tracker.h: both define a type called wfs_detection_t, and this
 * header is read by both sides. A record holds the fields of the tracker's detection; wfs-scene
 * turns each into a wfs_detection_t.
 */
#ifndef WFS_CLUSTER_BLOCK_H
#define WFS_CLUSTER_BLOCK_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "config.h"
#include "shm.h"

#define WFS_CLUSTER_VERSION    3                    /* PLACEHOLDER (3: height_unknown) */
#define WFS_CLUSTER_SHM_NAME   "/wfs_clusters"      /* PLACEHOLDER; VERIFY shm name rules */

typedef struct {
    uint32_t shape;                    /* wfs_shape_e                                 */
    uint32_t npts;
    double   size[3];                  /* as wfs_object_t.size                        */
    wfs_pose_t pose;                   /* full centre and orientation, base frame     */
    double   residual_m;
    char     label[WFS_CLASS_LEN];     /* sanitised class word by wfs-eyes; "" = no name yet */
    float    confidence;               /* 0..1 of the label; 0 when label is ""       */
    uint8_t  color_rgb[3];
    uint8_t  has_color;
    uint8_t  height_unknown;           /* 1: pose.p[2] is the desk, size[2] is not read */
} wfs_cluster_rec_t;

typedef struct {
    uint32_t version;                  /* WFS_CLUSTER_VERSION                         */
    _Atomic uint32_t seq;              /* odd while wfs-eyes writes                   */
    uint64_t t_frame_ns;               /* monotonic time of the frame                 */
    uint32_t n;
    uint32_t _pad0;
    wfs_cluster_rec_t rec[WFS_MAX_OBJECTS];
} wfs_cluster_block_t;

/* Writer (wfs-eyes). */
static inline void wfs_cluster_publish(wfs_cluster_block_t *b, uint64_t t_ns,
                                       const wfs_cluster_rec_t *rec, uint32_t n) {
    if (n > WFS_MAX_OBJECTS) n = WFS_MAX_OBJECTS;
    uint32_t s = atomic_load_explicit(&b->seq, memory_order_relaxed);
    atomic_store_explicit(&b->seq, s + 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    b->t_frame_ns = t_ns;
    b->n = n;
    memcpy(b->rec, rec, (size_t)n * sizeof rec[0]);
    atomic_store_explicit(&b->seq, s + 2u, memory_order_release);
}

/* Reader (wfs-scene). 0 and a consistent copy, -1 if the version is wrong, -2 if torn. */
static inline int wfs_cluster_read(const wfs_cluster_block_t *b, wfs_cluster_block_t *dst) {
    if (b->version != WFS_CLUSTER_VERSION) return -1;
    for (int tries = 0; tries < 1000; tries++) {
        uint32_t s0 = atomic_load_explicit(&b->seq, memory_order_acquire);
        if (s0 & 1u) continue;
        memcpy(dst, b, sizeof *dst);
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&b->seq, memory_order_relaxed) == s0) return 0;
    }
    return -2;
}

#endif /* WFS_CLUSTER_BLOCK_H */
