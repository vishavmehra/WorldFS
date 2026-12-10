// SOURCES: qnx/eyes/pipeline.c qnx/eyes/thumbpub.c qnx/eyes/thumb.c qnx/eyes/jpeg_enc.c qnx/eyes/jpeg_enc_tab.c qnx/eyes/label_cache.c qnx/eyes/rgbrec.c qnx/eyes/frame_rgb.c qnx/eyes/plane_ray.c qnx/eyes/framerec.c qnx/eyes/sanitize.c qnx/eyes/frame.c qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/color.c qnx/eyes/crop.c qnx/eyes/detect.c qnx/eyes/coproc_client.c qnx/eyes/coproc_detect.c qnx/eyes/coproc_common.c qnx/eyes/coproc_label.c qnx/eyes/sockline.c qnx/eyes/handpub.c qnx/eyes/hand.c qnx/plan/kin.c qnx/common/math3d.c tests/synth/synth.c tests/synth/scene.c
/* tests/unit/test_eyes_pipeline.c -- eyes_run_frame (pipeline.c) on a synthetic depth frame, with
 * the OS behind it replaced: the arm pose (loop.c), the pulse to wfs-scene (loop.c), the clock
 * and the socket (eyes_sock_script.h).
 *
 * What matters: a frame that cannot be judged is NOT published (no arm pose, or a stale one),
 * so silence turns the scene stale instead of making objects vanish; a published frame carries
 * every object once and pulses wfs-scene once; unknown objects go to the labeler's mailbox and
 * are not asked about twice; a cached answer reaches the record; thumbnails are stored after the
 * pulse; and a frame without depth that the model does not answer publishes nothing. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "eyes_sock_script.h"
#include "../../qnx/eyes/eyes_priv.h"
#include "../../qnx/eyes/frame.h"
#include "../../qnx/eyes/thumb_shm.h"
#include "../synth/scene.h"
#include "ut.h"

#define W WFS_CAM_W
#define H WFS_CAM_H

static eyes_ctx_t g_ctx;                          /* about 1.4 MB: static */
static wfs_cluster_block_t g_clusters;
static wfs_scene_t g_scene_shm;
static wfs_thumb_block_t g_thumbs;
static synth_scene_t g_world;
static uint16_t g_depth[W * H];
static uint8_t g_ids[W * H];
static uint8_t g_rgb[W * H * 3];
static eyes_frame_t g_frame;

static const double ARM_Q[WFS_ARM_NJOINTS] = { 0.9, 0.2, 0.0, -1.9, 0.0, 2.0, 0.785 };

/* The seams the OS fills on the target (loop.c). */
static struct { int ok; uint64_t t_ns; } g_pose;
static int g_pulses;

int eyes_arm_pose_read(const eyes_ctx_t *c, double q[WFS_ARM_NJOINTS], uint64_t *t_pose_ns) {
    (void)c;
    if (!g_pose.ok) return -1;
    memcpy(q, ARM_Q, sizeof ARM_Q);
    *t_pose_ns = g_pose.t_ns;
    return 0;
}

void eyes_pulse_scene(eyes_ctx_t *c) {
    (void)c;
    g_pulses++;
}

static void build_world(void) {
    wfs_capsule_t caps[WFS_FRAME_ARM_NCAPS];
    synth_scene_spec_t sp = { 3, 3, 1, 0.15, -0.15, NULL, 0, 1.0 };
    sp.narm = frame_arm_capsules(ARM_Q, caps, WFS_FRAME_ARM_NCAPS);
    sp.arm = caps;
    CHECK_EQ_INT(synth_scene_build(&sp, &g_world), 0);
    synth_render_depth(g_depth, g_ids, W, H, &SYNTH_K, &g_world.cam, g_world.prims, g_world.nprims,
                       0.0, 1);
    synth_paint_rgb(g_rgb, g_ids, W, H, g_world.color, g_world.nprims,
                    (const uint8_t[3]){ 255, 0, 255 });
}

static void reset(void) {
    script_net_reset();
    memset(&g_ctx, 0, sizeof g_ctx);
    pthread_mutex_init(&g_ctx.lock, NULL);
    pthread_cond_init(&g_ctx.cv, NULL);
    eyes_cache_init(&g_ctx.cache);
    memset(&g_clusters, 0, sizeof g_clusters);
    g_clusters.version = WFS_CLUSTER_VERSION;
    g_ctx.out = &g_clusters;
    g_ctx.host = "10.0.2.2";
    g_ctx.coproc_port = 47004;
    g_ctx.scene_coid = -1;
    g_pose.ok = 1;
    g_pose.t_ns = g_net.now_ns - 1000000ULL;          /* a millisecond old */
    g_pulses = 0;
    memset(&g_frame, 0, sizeof g_frame);
    g_frame.rec.has_depth = 1;
    g_frame.rec.hdr.width = W;
    g_frame.rec.hdr.height = H;
    g_frame.rec.hdr.fx = (float)SYNTH_K.fx;
    g_frame.rec.hdr.fy = (float)SYNTH_K.fy;
    g_frame.rec.hdr.cx = (float)SYNTH_K.cx;
    g_frame.rec.hdr.cy = (float)SYNTH_K.cy;
    g_frame.rec.hdr.cam_pose = g_world.cam;
    g_frame.rec.hdr.seq = 5;
    g_frame.depth_mm = g_depth;
    g_frame.rgb = g_rgb;
}

static void test_not_published_without_a_pose(void) {
    reset();
    g_pose.ok = 0;
    eyes_run_frame(&g_ctx, &g_frame);
    CHECK_EQ_INT(g_clusters.seq, 0);
    CHECK_EQ_INT(g_pulses, 0);
    CHECK_EQ_INT(g_ctx.job_ready, 0);

    reset();
    g_net.now_ns = 10000000000ULL;                      /* the pose is 9 s old: stale */
    g_pose.t_ns = 1000000000ULL;
    eyes_run_frame(&g_ctx, &g_frame);
    CHECK_EQ_INT(g_clusters.seq, 0);
    CHECK_EQ_INT(g_pulses, 0);
}

static void test_published_and_asked_once(void) {
    reset();
    eyes_run_frame(&g_ctx, &g_frame);
    CHECK_EQ_INT(g_clusters.seq, 2);                    /* one write, even again */
    CHECK_EQ_INT(g_clusters.n, g_world.nobj);
    CHECK_EQ_INT((long long)g_clusters.t_frame_ns, (long long)g_net.now_ns);
    CHECK_EQ_INT(g_pulses, 1);
    for (uint32_t i = 0; i < g_clusters.n; i++) {
        const wfs_cluster_rec_t *r = &g_clusters.rec[i];
        CHECK(r->shape == SHAPE_BOX || r->shape == SHAPE_CYLINDER || r->shape == SHAPE_SPHERE);
        CHECK_EQ_INT(r->has_color, 1);
        CHECK_EQ_INT(r->label[0], 0);                   /* nobody has named it yet */
        CHECK(r->npts > 0);
    }
    /* every object waits in the labeler's mailbox, with a crop and a request id */
    CHECK_EQ_INT(g_ctx.job_ready, 1);
    CHECK_EQ_INT(g_ctx.job_n, g_world.nobj);
    for (int i = 0; i < g_ctx.job_n; i++) {
        const eyes_job_item_t *it = &g_ctx.job_item[i];
        CHECK(it->png_len > 8 && memcmp(it->png, "\x89PNG", 4) == 0);
        CHECK(it->id >= 1 && it->id <= WFS_COPROC_ID_MAX);
        CHECK(strcmp(it->cls, "box") == 0 || strcmp(it->cls, "cylinder") == 0 ||
              strcmp(it->cls, "sphere") == 0);
        CHECK(it->color[0] != 0);
        eyes_cache_entry_t *e = eyes_cache_match(&g_ctx.cache, it->key.shape, it->key.size, it->key.pos);
        CHECK(e != NULL && e->state == CACHE_PENDING);
    }
    /* the same objects in the next frame: published again, not asked again while pending */
    int job_n = g_ctx.job_n;
    g_frame.rec.hdr.seq = 6;
    eyes_run_frame(&g_ctx, &g_frame);
    CHECK_EQ_INT(g_clusters.seq, 4);
    CHECK_EQ_INT(g_ctx.job_n, job_n);
    CHECK_EQ_INT(g_pulses, 2);
}

static void test_answer_reaches_the_record(void) {
    reset();
    eyes_run_frame(&g_ctx, &g_frame);
    /* the labeler settles the first item and gives the mailbox back */
    const eyes_job_item_t *it = &g_ctx.job_item[0];
    eyes_cache_entry_t *e = eyes_cache_match(&g_ctx.cache, it->key.shape, it->key.size, it->key.pos);
    CHECK(e != NULL);
    if (e == NULL) return;
    eyes_cache_set_answer(e, "gear-1", "gear", 0.9f, g_net.now_ns);
    g_ctx.job_ready = 0;
    g_frame.rec.hdr.seq = 6;
    eyes_run_frame(&g_ctx, &g_frame);
    int named = 0;
    for (uint32_t i = 0; i < g_clusters.n; i++) {
        if (strcmp(g_clusters.rec[i].label, "gear") == 0) {
            named++;
            CHECK(g_clusters.rec[i].confidence > 0.89f);
        } else {
            CHECK_EQ_INT(g_clusters.rec[i].label[0], 0);
        }
    }
    CHECK_EQ_INT(named, 1);
    CHECK_EQ_INT(g_ctx.job_ready, 0);                   /* the other two are PENDING: not asked twice */
}

/* The scene as wfs-scene would have published it from the first frame: ids 1..n. */
static void scene_from_clusters(void) {
    memset(&g_scene_shm, 0, sizeof g_scene_shm);
    g_scene_shm.version = WFS_SCENE_VERSION;
    for (uint32_t i = 0; i < g_clusters.n; i++) {
        wfs_object_t *o = &g_scene_shm.objects[g_scene_shm.n_objects++];
        o->id = 1u + i;
        o->shape = g_clusters.rec[i].shape;
        memcpy(o->size, g_clusters.rec[i].size, sizeof o->size);
        o->pose = g_clusters.rec[i].pose;
        o->state = ST_RESTING;
    }
}

static void test_thumbnails_follow_the_publish(void) {
    reset();
    eyes_run_frame(&g_ctx, &g_frame);                   /* no thumbnail block yet: nothing stored */
    scene_from_clusters();
    thumb_shm_init(&g_thumbs);
    g_ctx.scene = &g_scene_shm;
    g_ctx.thumbs = &g_thumbs;
    wfs_seqlock_init_gate(&g_ctx.scene_gate);
    g_ctx.job_ready = 0;
    g_frame.rec.hdr.seq = 6;
    eyes_run_frame(&g_ctx, &g_frame);
    CHECK_EQ_INT(g_pulses, 2);
    int stored = 0;
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) stored += g_thumbs.slot[i].object_id != 0;
    CHECK_EQ_INT(stored, g_world.nobj);
    for (uint32_t id = 1; id <= (uint32_t)g_world.nobj; id++) {
        uint8_t pic[WFS_THUMB_MAX_BYTES];
        size_t len = 0;
        CHECK_EQ_INT(thumb_shm_get(&g_thumbs, id, pic, sizeof pic, &len, NULL), THUMB_SHM_OK);
        CHECK(len > 100 && pic[0] == 0xFF && pic[1] == 0xD8);
    }
}

static void test_no_depth_and_no_answer(void) {
    reset();
    g_frame.rec.has_depth = 0;
    g_frame.depth_mm = NULL;
    g_frame.jpeg = g_rgb;                               /* any bytes: the scripted socket ignores them */
    g_frame.jpeg_len = 100;
    g_net.connect_fd = -1;                              /* no coprocessor */
    eyes_run_frame(&g_ctx, &g_frame);
    CHECK_EQ_INT(g_clusters.seq, 0);
    CHECK_EQ_INT(g_pulses, 0);

    reset();                                            /* the model says NONE: nothing is said */
    g_frame.rec.has_depth = 0;
    g_frame.depth_mm = NULL;
    g_frame.jpeg = g_rgb;
    g_frame.jpeg_len = 100;
    g_net.now_ns += 10000000000ULL;                     /* past the reconnect back-off */
    script_net_script("NONE 6\n", 7);
    eyes_run_frame(&g_ctx, &g_frame);
    CHECK_EQ_INT(g_clusters.seq, 0);
    CHECK_EQ_INT(g_pulses, 0);
}

int main(void) {
    build_world();
    if (g_world.nobj != 3) {
        fprintf(stderr, "synthetic world did not build\n");
        return 1;
    }
    test_not_published_without_a_pose();
    test_published_and_asked_once();
    test_answer_reaches_the_record();
    test_thumbnails_follow_the_publish();
    test_no_depth_and_no_answer();
    return UT_DONE();
}
