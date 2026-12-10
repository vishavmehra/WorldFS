/* qnx/eyes/main.c -- wfs-eyes: set-up and the two threads (glue). Built with qcc, not run.
 *
 * Start-up order step 6 (technical-doc 7.3): after wfs-scene and wfs-safety. It creates the
 * cluster block for wfs-scene and the thumbnail block for wfs-tree, maps the safety status
 * read-only (arm pose for the arm mask) and the scene block read-only (to name the object each
 * thumbnail belongs to), then receives frames until the end of time, reconnecting when the plant
 * goes away.
 *
 * Usage: wfs-eyes [--host <addr>] [--camera-port <n>] [--coproc-port <n>] [--truth]
 *   --truth reads plant ground truth instead of the camera: NOT DRAFTED, refused.
 */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "eyes_priv.h"
#include "handpub.h"
#include "prio.h"
#include "srv_glue.h"
#include "thumb_shm.h"
#include "../safety/status.h"

/* CONFIG-REQUEST (all three): tunables, defaults from env.template */
#define WFS_EYES_HOST_DEFAULT          "10.0.2.2"   /* host_addr */
#define WFS_EYES_CAMERA_PORT_DEFAULT   47003        /* camera_port */
#define WFS_EYES_COPROC_PORT_DEFAULT   47004        /* coproc_port */

static eyes_ctx_t ctx;                 /* about 1.4 MB with the job mailbox (8 crops): static */

/* A port is plain digits, 1..65535: atoi took "70000" as 4464 and "abc" as 0. */
static int port_arg(const char *s, uint16_t *out) {
    char *end = NULL;
    unsigned long v = strtoul(s, &end, 10);
    if (s[0] < '0' || s[0] > '9' || *end != 0 || v == 0 || v > 65535) return -1;
    *out = (uint16_t)v;
    return 0;
}

static int parse_args(int argc, char **argv) {
    ctx.host = WFS_EYES_HOST_DEFAULT;
    ctx.camera_port = WFS_EYES_CAMERA_PORT_DEFAULT;
    ctx.coproc_port = WFS_EYES_COPROC_PORT_DEFAULT;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--truth") == 0) { ctx.truth = 1; continue; }
        if (i + 1 >= argc) return -1;
        if (strcmp(argv[i], "--host") == 0) ctx.host = argv[++i];
        else if (strcmp(argv[i], "--camera-port") == 0) {
            if (port_arg(argv[++i], &ctx.camera_port) != 0) return -1;
        }
        else if (strcmp(argv[i], "--coproc-port") == 0) {
            if (port_arg(argv[++i], &ctx.coproc_port) != 0) return -1;
        }
        else return -1;
    }
    return 0;
}

static int start_threads(void) {
    pthread_attr_t attr;
    pthread_t pipeline, labeler;
    pthread_attr_init(&attr);
    // VERIFY IN QNX 8.0: pthread_attr_setstacksize() accepts this size (default stack size unknown)
    pthread_attr_setstacksize(&attr, WFS_EYES_STACK_BYTES);
    if (pthread_create(&labeler, &attr, eyes_labeler_thread, &ctx) != 0) return -1;
    if (pthread_create(&pipeline, &attr, eyes_pipeline_thread, &ctx) != 0) return -1;
    pthread_join(pipeline, NULL);                 /* does not return */
    return -1;
}

/* The thumbnail block, created and emptied here; the scene block, mapped read-only. A thumbnail
 * is a nicety: if either is missing the process runs without them and says so. */
static void map_thumbnails(void) {
    ctx.thumbs = wfs_shm_map(WFS_THUMB_SHM_NAME, sizeof(wfs_thumb_block_t), 1, 1);
    ctx.scene = wfs_srv_shm_wait(WFS_SCENE_SHM_NAME, sizeof(wfs_scene_t), 0, WFS_SRV_CONNECT_TRIES);
    if (ctx.thumbs == NULL || ctx.scene == NULL) {
        fprintf(stderr, "wfs-eyes: no thumbnails (thumb block %s, scene block %s)\n",
                ctx.thumbs != NULL ? "ok" : "missing", ctx.scene != NULL ? "ok" : "missing");
        ctx.thumbs = NULL;                        /* both or neither: eyes_thumbs_store checks */
        return;
    }
    wfs_seqlock_init_gate(&ctx.scene_gate);
    /* A block left by an earlier run may hold slots whose objects no longer exist, and a slot
     * whose writer was killed half way has an odd sequence number: empty every slot. */
    thumb_shm_init(ctx.thumbs);
}

/* The hand block, created and emptied here, read by wfs-scene. Without it the process runs and
 * says nothing about hands. */
static void map_hand(void) {
    wfs_hand_block_t *hb = wfs_shm_map(WFS_HAND_SHM_NAME, sizeof *hb, 1, 1);
    if (hb == NULL) {
        fprintf(stderr, "wfs-eyes: cannot create the hand block, hand presence is not reported\n");
        return;
    }
    uint32_t seq = atomic_load(&hb->seq);            /* a writer killed half way left it odd */
    atomic_store(&hb->seq, seq + (seq & 1u));
    hb->version = WFS_HAND_VERSION;
    eyes_hand_attach(hb);
}

int main(int argc, char **argv) {
    if (parse_args(argc, argv) != 0 || ctx.truth) {
        fprintf(stderr, "usage: wfs-eyes [--host a] [--camera-port n] [--coproc-port n]\n"
                        "(--truth is not drafted)\n");
        return EXIT_FAILURE;
    }
    pthread_mutex_init(&ctx.lock, NULL);
    pthread_cond_init(&ctx.cv, NULL);
    eyes_cache_init(&ctx.cache);
    ctx.scene_coid = -1;
    ctx.safety = wfs_srv_shm_wait(WFS_SAFETY_SHM_NAME, sizeof(wfs_safety_status_t), 0,
                                  WFS_SRV_CONNECT_TRIES);
    ctx.out = wfs_shm_map(WFS_CLUSTER_SHM_NAME, sizeof *ctx.out, 1, 1);
    if (ctx.safety == NULL || ctx.out == NULL) {
        fprintf(stderr, "wfs-eyes: cannot map the safety status or create the cluster block\n");
        return EXIT_FAILURE;
    }
    /* The block outlives this process. If an earlier run died inside wfs_cluster_publish, seq is
     * odd, and the next publish would flip the parity for good: make it even again. */
    uint32_t seq = atomic_load(&ctx.out->seq);
    atomic_store(&ctx.out->seq, seq + (seq & 1u));
    ctx.out->version = WFS_CLUSTER_VERSION;
    map_thumbnails();
    map_hand();
    wfs_srv_set_prio(WFS_PRIO_EYES);
    start_threads();
    return EXIT_FAILURE;
}
