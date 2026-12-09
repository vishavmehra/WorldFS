/* qnx/safety/status.h -- the stop latch, mirrored read-only for the other processes (shared
 * memory). architecture 5.1: "Stop latch: wfs-safety, readable by all, process memory mirrored
 * read-only"; wfs-tree needs it for .wfs/status and for FS-85 (refuse act while stopped).
 *
 * wfs-safety writes it once per monitor tick, field by field; a reader that sees latched = 1
 * with an older reason has caught the update half way and reads again. The block name and
 * layout are not in shm.h yet: Opus decides whether they move there.
 */
#ifndef WFS_SAFETY_STATUS_H
#define WFS_SAFETY_STATUS_H

#include <stdatomic.h>
#include <stdint.h>

#include "config.h"

#define WFS_SAFETY_STATUS_VERSION 2
// VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/s/shm_open.html): shm_open() name rules, as for WFS_SCENE_SHM_NAME
#define WFS_SAFETY_SHM_NAME  "/wfs_safety"      /* CONFIG-REQUEST: move to shm.h */

typedef struct {
    uint32_t version;
    _Atomic uint32_t latched;      /* 1 = stopped */
    _Atomic uint32_t reason;       /* estop_reason_e */
    _Atomic uint32_t sets;         /* stops since start */
    _Atomic uint32_t verdict;      /* mon_verdict_e of the latest tick */
    _Atomic uint32_t joint;        /* offending joint, UINT32_MAX = none */
    _Atomic uint32_t hb_missed;    /* heartbeat periods missing right now */
    _Atomic uint32_t polls;        /* grows while the monitor lives: a reader's liveness check */
    _Atomic uint64_t t_set_wall_ns;  /* wall-clock time of the latest stop, for the why text */
    /* Read-only mirror of the arm's joint angles, for wfs-eyes (armmask). The arm has one door,
     * /dev/arm0 (I-4), and wfs-safety already reads it every poll; a copy of what it read is not a
     * second door. Sequence-locked: pose_seq is odd while wfs-safety writes. PLACEHOLDER: no doc
     * says where wfs-eyes gets the arm pose from. */
    _Atomic uint32_t pose_seq;
    uint32_t _pad0;
    uint64_t t_pose_ns;              /* CLOCK_MONOTONIC time of the state these angles came from */
    double q[WFS_ARM_NJOINTS];       /* rad */
} wfs_safety_status_t;

_Static_assert(sizeof(wfs_safety_status_t) == 40 + 8 + 8 + 8 * WFS_ARM_NJOINTS,
               "wfs_safety_status_t size");

/* Writer side (wfs-safety only). */
static inline void wfs_safety_pose_store(wfs_safety_status_t *s, const double q[WFS_ARM_NJOINTS],
                                         uint64_t t_ns) {
    uint32_t v = atomic_load_explicit(&s->pose_seq, memory_order_relaxed);
    atomic_store_explicit(&s->pose_seq, v + 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    s->t_pose_ns = t_ns;
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) s->q[i] = q[i];
    atomic_store_explicit(&s->pose_seq, v + 2u, memory_order_release);
}

/* Reader side. 0 and a consistent copy; -1 if the writer never wrote or kept being torn. */
static inline int wfs_safety_pose_load(const wfs_safety_status_t *s, double q[WFS_ARM_NJOINTS],
                                       uint64_t *t_ns) {
    for (int tries = 0; tries < 1000; tries++) {
        uint32_t a = atomic_load_explicit(&s->pose_seq, memory_order_acquire);
        if ((a & 1u) || a == 0u) continue;
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) q[i] = s->q[i];
        *t_ns = s->t_pose_ns;
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&s->pose_seq, memory_order_relaxed) == a) return 0;
    }
    return -1;
}

#endif /* WFS_SAFETY_STATUS_H */
