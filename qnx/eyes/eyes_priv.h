/* qnx/eyes/eyes_priv.h -- state shared by the files of wfs-eyes (main, loop, pipeline, labeler).
 * Built with qcc, not run. Two threads: the pipeline thread (frames in, clusters out, never
 * waits for a model) and the labeler thread (the only one that talks to the coprocessor for
 * LABEL). They meet at one mutex that guards the label cache and a one-job mailbox.
 *
 * One job is up to WFS_COPROC_BATCH objects; the coprocessor protocol (qnx/eyes/coproc_proto.h,
 * lane L4) asks about ONE object per request line, followed by that object's PNG crop. The
 * pipeline fills the items while job_ready is 0 and then sets it; the labeler reads them in place
 * and clears job_ready only when the whole job is settled, so the pipeline never overwrites a
 * crop that is being sent.
 *
 * This header is pure: no OS type. The OS enters through the functions at the end (loop.c) and
 * through sockio.h (io.c).
 */
#ifndef WFS_EYES_PRIV_H
#define WFS_EYES_PRIV_H

#include <pthread.h>

#include "cluster_block.h"
#include "coproc_proto.h"                    /* lane L4 */
#include "eyes.h"
#include "label_cache.h"
#include "seqlock.h"

/* CONFIG-REQUEST: tunable, largest PNG crop sent for one object. A crop of about 130 x 130
 * pixels is 52 KB (stored, uncompressed PNG); an object bigger than this is simply not asked
 * about. WFS_COPROC_PNG_MAX (1 MiB) is the server's limit and is far above this. */
#define WFS_EYES_CROP_MAX_BYTES  (128u * 1024u)

typedef struct { uint32_t shape; double size[3]; double pos[3]; } eyes_job_key_t;

typedef struct {
    eyes_job_key_t key;                       /* what the cache entry is called */
    uint32_t       id;                        /* request id echoed by the server */
    char           cls[WFS_CLASS_LEN];        /* shape word: box, cylinder or sphere */
    char           color[WFS_COPROC_COLOR_MAX + 1];   /* one of the 11 colour words */
    double         full_m[3];                 /* full extents, metres */
    size_t         png_len;
    uint8_t        png[WFS_EYES_CROP_MAX_BYTES];
} eyes_job_item_t;

typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t  cv;
    eyes_cache_t    cache;

    int             job_ready;                    /* 1: the labeler owns the items */
    int             job_n;
    eyes_job_item_t job_item[WFS_COPROC_BATCH];

    wfs_cluster_block_t   *out;                   /* written here, read by wfs-scene */
    const void     *safety;                       /* loop.c's: the arm pose mirror (opaque here) */
    int             scene_coid;                   /* -1 until wfs-scene is found (loop.c) */
    const char     *host;
    uint16_t        camera_port;
    uint16_t        coproc_port;
    int             truth;                        /* --truth: NOT DRAFTED */

    /* Thumbnails (thumbpub.c). scene is wfs-scene's block, mapped read-only; thumbs is the block
     * this process creates and wfs-tree reads. Either NULL: no thumbnails, everything else runs. */
    const volatile wfs_scene_t   *scene;
    wfs_scene_gate_t              scene_gate;
    wfs_scene_t                   scene_copy;     /* the last consistent copy, 22 KB: not a stack */
    volatile wfs_thumb_block_t   *thumbs;
} eyes_ctx_t;

/* pipeline.c: one frame in, one cluster block published, wfs-scene pulsed, thumbnails stored. */
void eyes_run_frame(eyes_ctx_t *c, const eyes_frame_t *f);

/* labeler.c: thread body, and the part of it that settles one job (host-tested). */
void *eyes_labeler_thread(void *arg);
/* Asks about the first n items of the job, then hands the mailbox back (job_ready 0). *fd is the
 * coprocessor connection to keep, or -1; it is opened when needed and closed when it breaks. */
void eyes_labeler_job(eyes_ctx_t *c, int *fd, int n);

/* loop.c (glue): the OS side of the pipeline thread. */
/* The arm's joint angles from wfs-safety's mirror. 0 and q, t_pose_ns filled; -1 when it has
 * never been written or kept being torn. */
int  eyes_arm_pose_read(const eyes_ctx_t *c, double q[WFS_ARM_NJOINTS], uint64_t *t_pose_ns);
/* One pulse to wfs-scene (WFS_PULSE_FRAME). Never blocks; finds wfs-scene again if it restarted. */
void eyes_pulse_scene(eyes_ctx_t *c);
/* The pipeline thread body: connect to the camera, read, process, forever. */
void *eyes_pipeline_thread(void *arg);

#endif /* WFS_EYES_PRIV_H */
