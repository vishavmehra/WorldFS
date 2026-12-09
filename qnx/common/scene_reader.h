/* scratch/placeholder/scene_reader.h -- PLACEHOLDER read side of the scene block for processes
 * that only read it (wfs-referee, wfs-plan). wfs-tree has its own copy in tree/main.c because it
 * also reports the gate in .wfs/status.
 *
 * Rules from technical-doc 3.4 and the Opus note:
 *   - fstat the block and require st_size == sizeof(wfs_scene_t) before mapping (shm_glue.h);
 *   - read through wfs_seqlock_read_checked() with a monotonic clock;
 *   - log once per mismatch episode;
 *   - a caller that gets a non-zero return reports "unhealthy" and does not use the snapshot.
 * UNVERIFIED on QNX 8.0 (shared memory and the monotonic clock carry their VERIFY markers in
 * shm_glue.h).
 */
#ifndef WFS_SCENE_READER_H
#define WFS_SCENE_READER_H

#include <stdio.h>

#include "shm_glue.h"
#include "srv_glue.h"

typedef struct {
    const wfs_scene_t *shm;       /* NULL until opened */
    wfs_scene_gate_t gate;
    const char *who;              /* process name for the log line */
} wfs_scene_reader_t;

/* Waits for wfs-scene to create the block. 0, or -1 on timeout or on a block of another size. */
static inline int wfs_scene_reader_open(wfs_scene_reader_t *r, const char *who, int tries) {
    r->who = who;
    wfs_seqlock_init_gate(&r->gate);
    r->shm = wfs_srv_shm_wait(WFS_SCENE_SHM_NAME, sizeof(wfs_scene_t), 0, tries);
    if (r->shm == NULL) {
        fprintf(stderr, "%s: scene block missing or of another size (version mismatch)\n", who);
        return -1;
    }
    return 0;
}

/* One consistent snapshot. 0 on success; otherwise the WFS_SEQLOCK_E* code and `out` is not to
 * be used. Version mismatches are logged once per episode. */
static inline int wfs_scene_reader_snapshot(wfs_scene_reader_t *r, wfs_scene_t *out) {
    int log_now = 0;
    int rc = wfs_seqlock_read_checked(&r->gate, r->shm, out, wfs_mono_ns(), &log_now);
    if (log_now) {
        fprintf(stderr, "%s: scene block has version %u, this build reads %u\n", r->who,
                (unsigned)r->gate.seen_version, (unsigned)WFS_SCENE_VERSION);
    }
    return rc;
}

#endif /* WFS_SCENE_READER_H */
