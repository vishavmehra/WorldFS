// SOURCES: qnx/eyes/thumbpub.c qnx/eyes/thumb.c qnx/eyes/jpeg_enc.c qnx/eyes/jpeg_enc_tab.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c
/* tests/unit/test_eyes_thumbpub.c -- the thumbnails wfs-eyes stores after a frame (thumbpub.c).
 *
 * The id of a detection comes from the scene block wfs-eyes maps read-only (thumb_shm.h, KNOWN
 * LIMIT). What this file adds, and what is checked here: a detection that matches no single
 * published object stores nothing; two detections of ONE frame that match the same object store
 * neither (either could be a new object beside a published one); a scene copy that is torn or of
 * another version stores nothing; and what is stored is a real, small JPEG that decodes. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eyes_sock_script.h"
#include "../../qnx/eyes/jpeg.h"
#include "../../qnx/eyes/thumb_shm.h"
#include "../../qnx/eyes/thumbpub.h"
#include "ut.h"

#define BOX 0.06    /* a 6 cm cube: its bottom is 3 cm below its centre */
#define W WFS_CAM_W
#define H WFS_CAM_H

static eyes_ctx_t g_ctx;                    /* about 1.4 MB: static */
static wfs_scene_t g_scene;                 /* the block wfs-scene would have written */
static wfs_thumb_block_t g_block;
static uint8_t g_rgb[(size_t)W * H * 3u];
static eyes_frame_t g_frame;
static wfs_detection_t g_dets[WFS_MAX_OBJECTS];
static frame_detection_t g_info[WFS_MAX_OBJECTS];
static jpeg_scratch_t g_js;
static uint8_t g_dec[(size_t)WFS_THUMB_MAX_PX * WFS_THUMB_MAX_PX * 3u];

static void add_box(uint32_t id, double x, double y) {
    wfs_object_t *o = &g_scene.objects[g_scene.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->shape = SHAPE_BOX;
    o->size[0] = o->size[1] = o->size[2] = BOX;
    o->pose.p[0] = x;
    o->pose.p[1] = y;
    o->pose.p[2] = BOX / 2;
    o->state = ST_RESTING;
}

static void add_det(int i, double x, double y) {
    wfs_detection_t *d = &g_dets[i];
    memset(d, 0, sizeof *d);
    d->centre[0] = x;
    d->centre[1] = y;
    d->centre[2] = BOX / 2;
    d->size[0] = d->size[1] = d->size[2] = BOX;
    d->shape = SHAPE_BOX;
    memset(&g_info[i], 0, sizeof g_info[i]);
    g_info[i].crop[0] = 100 + 20 * i;
    g_info[i].crop[1] = 80;
    g_info[i].crop[2] = 90;                 /* wider than a thumbnail: it is shrunk */
    g_info[i].crop[3] = 60;
}

static void reset(void) {
    script_net_reset();
    memset(&g_ctx, 0, sizeof g_ctx);
    memset(&g_scene, 0, sizeof g_scene);
    g_scene.version = WFS_SCENE_VERSION;
    thumb_shm_init(&g_block);
    g_ctx.scene = &g_scene;
    g_ctx.thumbs = &g_block;
    wfs_seqlock_init_gate(&g_ctx.scene_gate);
    memset(&g_frame, 0, sizeof g_frame);
    g_frame.rec.hdr.width = W;
    g_frame.rec.hdr.height = H;
    g_frame.rgb = g_rgb;
}

static int slot_of(uint32_t id) {
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        if (g_block.slot[i].object_id == id) return i;
    }
    return -1;
}

static void test_ids(void) {
    uint32_t ids[WFS_MAX_OBJECTS];
    reset();
    add_box(1, 0.30, 0.10);
    add_box(2, 0.60, -0.20);
    add_box(3, 0.30, -0.30);
    add_det(0, 0.30, 0.10);                 /* the one object 1 */
    add_det(1, 0.60, -0.20);                /* the one object 2 */
    add_det(2, 0.30, -0.30);                /* object 3 ... */
    add_det(3, 0.30, -0.31);                /* ... and another detection of it: neither */
    add_det(4, 0.90, 0.40);                 /* nothing there */
    eyes_thumb_ids(&g_scene, g_dets, 5, ids);
    CHECK_EQ_INT(ids[0], 1);
    CHECK_EQ_INT(ids[1], 2);
    CHECK_EQ_INT(ids[2], 0);
    CHECK_EQ_INT(ids[3], 0);
    CHECK_EQ_INT(ids[4], 0);
    eyes_thumb_ids(&g_scene, g_dets, 2, ids);   /* with the pair left out, 3 is not in the way */
    CHECK_EQ_INT(ids[0], 1);
    CHECK_EQ_INT(ids[1], 2);
    eyes_thumb_ids(&g_scene, g_dets + 2, 1, ids);   /* alone, the first of the pair matches */
    CHECK_EQ_INT(ids[0], 3);
    /* a count above the scene's limit reads no further than WFS_MAX_OBJECTS */
    eyes_thumb_ids(&g_scene, g_dets, WFS_MAX_OBJECTS, ids);
    CHECK_EQ_INT(ids[0], 1);
}

static void test_store(void) {
    reset();
    for (size_t i = 0; i < sizeof g_rgb; i++) g_rgb[i] = (uint8_t)(i * 7u);   /* busy picture */
    add_box(1, 0.30, 0.10);
    add_box(2, 0.60, -0.20);
    add_box(3, 0.30, -0.30);
    add_det(0, 0.30, 0.10);
    add_det(1, 0.60, -0.20);
    add_det(2, 0.30, -0.30);
    add_det(3, 0.30, -0.31);
    add_det(4, 0.90, 0.40);
    /* object 3 had a picture from an earlier frame; the ambiguous pair must leave it alone */
    static const uint8_t old_pic[8] = { 0xFF, 0xD8, 1, 2, 3, 4, 0xFF, 0xD9 };
    CHECK(thumb_shm_put(&g_block, 3, old_pic, sizeof old_pic, 5) >= 0);
    uint32_t gen_before = g_block.slot[slot_of(3)].generation;

    int stored = eyes_thumbs_store(&g_ctx, &g_frame, g_dets, g_info, 5, 123456789ULL);
    CHECK_EQ_INT(stored, 2);
    CHECK(slot_of(1) >= 0 && slot_of(2) >= 0);
    CHECK_EQ_INT(g_block.slot[slot_of(1)].t_ns, 123456789ULL);
    CHECK_EQ_INT(g_block.slot[slot_of(3)].generation, gen_before);
    CHECK_EQ_INT(g_block.slot[slot_of(3)].len, sizeof old_pic);

    static uint8_t pic[WFS_THUMB_MAX_BYTES];
    size_t len = 0;
    uint32_t gen = 0;
    CHECK_EQ_INT(thumb_shm_get(&g_block, 1, pic, sizeof pic, &len, &gen), THUMB_SHM_OK);
    CHECK(len > 100 && len <= WFS_THUMB_MAX_BYTES);
    CHECK(pic[0] == 0xFF && pic[1] == 0xD8 && pic[len - 2] == 0xFF && pic[len - 1] == 0xD9);
    uint32_t w = 0, h = 0;
    CHECK_EQ_INT(jpeg_decode(pic, len, &g_js, g_dec, sizeof g_dec, &w, &h), JPEG_OK);
    CHECK(w >= 1 && w <= WFS_THUMB_MAX_PX && h >= 1 && h <= WFS_THUMB_MAX_PX);
    CHECK_EQ_INT(w, 90);                                  /* never enlarged */
    CHECK_EQ_INT(h, 60);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 4, pic, sizeof pic, &len, &gen), THUMB_SHM_NONE);
}

static void test_nothing_to_store(void) {
    reset();
    add_box(1, 0.30, 0.10);
    add_det(0, 0.30, 0.10);
    CHECK_EQ_INT(eyes_thumbs_store(&g_ctx, &g_frame, g_dets, g_info, 0, 1), 0);
    eyes_frame_t nocolour = g_frame;
    nocolour.rgb = NULL;
    CHECK_EQ_INT(eyes_thumbs_store(&g_ctx, &nocolour, g_dets, g_info, 1, 1), 0);
    g_info[0].crop[2] = 0;                                  /* no crop box */
    CHECK_EQ_INT(eyes_thumbs_store(&g_ctx, &g_frame, g_dets, g_info, 1, 1), 0);
    add_det(0, 0.30, 0.10);
    g_ctx.thumbs = NULL;
    CHECK_EQ_INT(eyes_thumbs_store(&g_ctx, &g_frame, g_dets, g_info, 1, 1), 0);
    g_ctx.thumbs = &g_block;
    g_ctx.scene = NULL;
    CHECK_EQ_INT(eyes_thumbs_store(&g_ctx, &g_frame, g_dets, g_info, 1, 1), 0);
    CHECK_EQ_INT(slot_of(1), -1);
    g_ctx.scene = &g_scene;
    CHECK_EQ_INT(eyes_thumbs_store(&g_ctx, &g_frame, g_dets, g_info, 1, 1), 1);   /* sanity */
}

static void test_bad_scene_copy(void) {
    reset();
    add_box(1, 0.30, 0.10);
    add_det(0, 0.30, 0.10);
    g_scene.version = WFS_SCENE_VERSION + 1;                /* another layout: never trusted */
    CHECK_EQ_INT(eyes_thumbs_store(&g_ctx, &g_frame, g_dets, g_info, 1, 1), 0);
    CHECK_EQ_INT(slot_of(1), -1);
    g_scene.version = WFS_SCENE_VERSION;
    g_scene.seq = 3;                                        /* the writer is stuck mid-write */
    wfs_seqlock_init_gate(&g_ctx.scene_gate);
    CHECK_EQ_INT(eyes_thumbs_store(&g_ctx, &g_frame, g_dets, g_info, 1, 1), 0);
    CHECK_EQ_INT(slot_of(1), -1);
}

int main(void) {
    test_ids();
    test_store();
    test_nothing_to_store();
    test_bad_scene_copy();
    return UT_DONE();
}
