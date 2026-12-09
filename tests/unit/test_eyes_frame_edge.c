// SOURCES: qnx/eyes/frame.c qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/color.c qnx/eyes/crop.c qnx/plan/kin.c tests/synth/synth.c tests/synth/scene.c
/* tests/unit/test_eyes_frame_edge.c -- frame_find_objects on the awkward frames: an empty scene,
 * all-hole depth, no colour image, objects that touch, objects at the frame edge, bad arguments,
 * a padded colour stride, the arm mask's control run, and repeatability. */
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/color.h"
#include "../../qnx/eyes/crop.h"
#include "../../qnx/eyes/frame.h"
#include "../../qnx/plan/arm_capsules.gen.h"
#include "../../qnx/plan/kin.h"
#include "../synth/scene.h"
#include "math3d.h"
#include "ut.h"

#define W WFS_CAM_W
#define H WFS_CAM_H

static uint16_t g_depth[W * H];
static uint8_t  g_ids[W * H];
static uint8_t  g_rgb[W * H * 3];
static uint8_t  g_pad[(W * 3 + 13) * H];
static wfs_frame_scratch_t g_scr;
static wfs_frame_out_t     g_out, g_out2;
static synth_scene_t       g_scene;

static wfs_frame_in_t input_of(const wfs_pose_t *cam, const uint8_t *rgb, uint64_t seed) {
    wfs_frame_in_t in;
    memset(&in, 0, sizeof in);
    in.depth_mm = g_depth;
    in.rgb = rgb;
    in.w = W;
    in.h = H;
    in.k = SYNTH_K;
    in.cam_to_bench = *cam;
    in.seed = seed;
    return in;
}

static void render(const synth_prim_t *prims, int n, const wfs_pose_t *cam) {
    static uint8_t colors[16][3];
    for (int i = 0; i < 16; i++) {
        memcpy(colors[i], SYNTH_PALETTE[(i * 3 + 1) % 11], 3);
    }
    synth_render_depth(g_depth, g_ids, W, H, &SYNTH_K, cam, prims, n, 0.0, 1);
    synth_paint_rgb(g_rgb, g_ids, W, H, (const uint8_t (*)[3])colors, 16,
                    (const uint8_t[3]){ 255, 0, 255 });
}

/* A hand-made scene on the bench: ground plus the given boxes and cylinders. */
static wfs_pose_t bench_camera(void) {
    const double eye[3] = { 0.05, 0.0, 1.2 }, tgt[3] = { 0.5, 0.0, 0.0 };
    wfs_pose_t cam;
    synth_look_at(eye, tgt, &cam);
    return cam;
}

static const synth_prim_t GROUND = { SHAPE_BOX, { 10.0, 10.0, 0.1 }, { 0.5, 0.0, -0.05 }, 0.0 };

static synth_prim_t box(double w, double d, double h, double x, double y) {
    return (synth_prim_t){ SHAPE_BOX, { w, d, h }, { x, y, 0.5 * h }, 0.0 };
}

static void test_empty_and_holes(void) {
    const wfs_pose_t cam = bench_camera();
    render(&GROUND, 1, &cam);
    wfs_frame_in_t in = input_of(&cam, g_rgb, 1);
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out), WFS_FRAME_OK);
    CHECK_EQ_INT(g_out.nplanes, 1);                    /* the bench alone */
    CHECK_NEAR(g_out.planes[0].d, 0.0, 0.001);
    CHECK_EQ_INT(g_out.ndets, 0);
    CHECK_EQ_INT(g_out.n_clusters, 0);
    CHECK(g_out.npoints > 200000);
    memset(g_depth, 0, sizeof g_depth);                /* every pixel a hole */
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out), WFS_FRAME_OK);
    CHECK_EQ_INT(g_out.npoints, 0);
    CHECK_EQ_INT(g_out.nplanes, 0);
    CHECK_EQ_INT(g_out.ndets, 0);
    for (int i = 0; i < W * H; i++) {                  /* only the far wall, past the depth range */
        g_depth[i] = 5000;
    }
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out), WFS_FRAME_OK);
    CHECK_EQ_INT(g_out.npoints, 0);
    CHECK_EQ_INT(g_out.ndets, 0);
}

/* The same scene with and without colour: geometry identical, colour fields empty. Also a
 * padded colour stride gives the same colours as packed rows, and a rerun is identical. */
static void test_rgb_variants(void) {
    synth_scene_spec_t sp = { 1, 8, 3, 0.08, 0.0, NULL, 0, 0.0 };
    CHECK_EQ_INT(synth_scene_build(&sp, &g_scene), 0);
    synth_render_depth(g_depth, g_ids, W, H, &SYNTH_K, &g_scene.cam, g_scene.prims,
                       g_scene.nprims, 0.0, 1);
    synth_paint_rgb(g_rgb, g_ids, W, H, g_scene.color, g_scene.nprims,
                    (const uint8_t[3]){ 255, 0, 255 });
    wfs_frame_in_t in = input_of(&g_scene.cam, g_rgb, 7);
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out), WFS_FRAME_OK);
    CHECK_EQ_INT(g_out.ndets, 8);

    in.rgb = NULL;                                      /* no colour image */
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out2), WFS_FRAME_OK);
    CHECK_EQ_INT(g_out2.ndets, 8);
    for (int i = 0; i < g_out2.ndets; i++) {
        const frame_detection_t *a = &g_out.info[i], *b = &g_out2.info[i];
        const uint8_t *brgb = g_out2.dets[i].color_rgb;
        CHECK_EQ_INT(b->has_color, 0);
        CHECK_EQ_INT(b->color[0], 0);                   /* content.md has no word: left empty */
        CHECK(brgb[0] == 0 && brgb[1] == 0 && brgb[2] == 0);
        CHECK(a->has_color && a->color[0] != '\0');
        CHECK(memcmp(a->fit.size, b->fit.size, sizeof a->fit.size) == 0);
        CHECK(memcmp(a->fit.pose.p, b->fit.pose.p, sizeof a->fit.pose.p) == 0);
        CHECK(memcmp(a->bbox, b->bbox, sizeof a->bbox) == 0);
        CHECK(memcmp(a->crop, b->crop, sizeof a->crop) == 0);
        CHECK_EQ_INT(frame_crop_png(b, NULL, W, H, 0, g_pad, sizeof g_pad), 0);   /* no picture */
    }

    for (int v = 0; v < H; v++) {                       /* the same image on rows of 3 W + 13 */
        memcpy(&g_pad[(size_t)v * (3 * W + 13)], &g_rgb[(size_t)v * 3 * W], 3 * W);
        memset(&g_pad[(size_t)v * (3 * W + 13) + 3 * W], 0x5A, 13);
    }
    in.rgb = g_pad;
    in.rgb_stride = 3 * W + 13;
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out2), WFS_FRAME_OK);
    CHECK_EQ_INT(g_out2.ndets, 8);
    for (int i = 0; i < 8; i++) {
        CHECK_STR_EQ(g_out2.info[i].color, g_out.info[i].color);
        CHECK(memcmp(g_out2.dets[i].color_rgb, g_out.dets[i].color_rgb, 3) == 0);
    }
    in.rgb = g_rgb;
    in.rgb_stride = 0;                                  /* and a plain rerun is bit-identical */
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out2), WFS_FRAME_OK);
    CHECK_EQ_INT(g_out2.ndets, g_out.ndets);
    for (int i = 0; i < g_out.ndets; i++) {
        CHECK(memcmp(&g_out.info[i].fit.pose, &g_out2.info[i].fit.pose, sizeof(wfs_pose_t)) == 0);
        CHECK(memcmp(g_out.info[i].fit.size, g_out2.info[i].fit.size, 24) == 0);
        CHECK(memcmp(g_out.dets[i].color_rgb, g_out2.dets[i].color_rgb, 3) == 0);
        CHECK(memcmp(g_out.dets[i].centre, g_out2.dets[i].centre, 24) == 0);
        CHECK(memcmp(g_out.dets[i].size, g_out2.dets[i].size, 24) == 0);
        CHECK_EQ_INT(g_out.dets[i].shape, g_out2.dets[i].shape);
    }
}

/* Two boxes that touch cannot be told apart (the documented voxel limit): one detection, a box
 * as long as both. Three centimetres apart they are two. */
static void test_touching(void) {
    const wfs_pose_t cam = bench_camera();
    for (int gap_mm = 0; gap_mm <= 30; gap_mm += 30) {
        const synth_prim_t prims[4] = {
            GROUND, box(0.06, 0.06, 0.05, 0.40, -0.05),
            box(0.06, 0.06, 0.05, 0.46 + gap_mm * 1e-3, -0.05),
            box(0.06, 0.06, 0.05, 0.45, 0.15) };
        render(prims, 4, &cam);
        const wfs_frame_in_t in = input_of(&cam, g_rgb, 1);
        CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out), WFS_FRAME_OK);
        CHECK_EQ_INT(g_out.ndets, gap_mm == 0 ? 2 : 3);
        int pair = 0;
        for (int i = 0; i < g_out.ndets; i++) {
            const frame_detection_t *d = &g_out.info[i];
            if (d->fit.pose.p[1] < 0.0) {              /* the pair is at y = -0.05 */
                pair++;
                if (gap_mm == 0) {
                    CHECK_EQ_INT(d->fit.shape, SHAPE_BOX);
                    CHECK_NEAR(d->fit.size[0], 0.12, 0.008);
                    CHECK_NEAR(d->fit.pose.p[0], 0.43, 0.005);
                }
            }
        }
        CHECK_EQ_INT(pair, gap_mm == 0 ? 1 : 2);
    }
}

/* An object at either side of the picture: the crop is clipped to the frame, not refused. */
static void test_frame_edge(void) {
    const wfs_pose_t cam = bench_camera();
    for (int side = -1; side <= 1; side += 2) {
        const synth_prim_t prims[2] = { GROUND,
            { SHAPE_CYLINDER, { 0.03, 0.03, 0.06 }, { 0.50, side * 0.70, 0.03 }, 0.0 } };
        render(prims, 2, &cam);
        const wfs_frame_in_t in = input_of(&cam, g_rgb, 1);
        CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out), WFS_FRAME_OK);
        CHECK_EQ_INT(g_out.ndets, 1);
        if (g_out.ndets != 1) {
            continue;
        }
        const frame_detection_t *d = &g_out.info[0];
        CHECK(d->crop[0] >= 0 && d->crop[1] >= 0 && d->crop[0] + d->crop[2] <= W &&
              d->crop[1] + d->crop[3] <= H);
        if (side > 0) {                                 /* y > 0 is the left of the picture */
            CHECK(d->bbox[0] < WFS_COPROC_CROP_PAD_PX);
            CHECK_EQ_INT(d->crop[0], 0);
        } else {
            CHECK(d->bbox[2] > W - 1 - WFS_COPROC_CROP_PAD_PX);
            CHECK_EQ_INT(d->crop[0] + d->crop[2], W);
        }
        static uint8_t png[1u << 20];
        CHECK_EQ_INT(frame_crop_png(d, g_rgb, W, H, 0, png, sizeof png),
                     crop_png_size(d->crop[2], d->crop[3]));
        CHECK_EQ_INT(frame_crop_png(d, g_rgb, W, H, 0, png, 100), 0);       /* too small */
    }
}

static void test_bad_arguments(void) {
    const wfs_pose_t cam = bench_camera();
    render(&GROUND, 1, &cam);
    wfs_frame_in_t in = input_of(&cam, g_rgb, 1);
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, NULL), WFS_FRAME_ERR_ARGS);
    CHECK_EQ_INT(frame_find_objects(NULL, &g_scr, &g_out), WFS_FRAME_ERR_ARGS);
    CHECK_EQ_INT(g_out.ndets, 0);
    CHECK_EQ_INT(frame_find_objects(&in, NULL, &g_out), WFS_FRAME_ERR_ARGS);
    wfs_frame_in_t bad = in;
    bad.depth_mm = NULL;
    CHECK_EQ_INT(frame_find_objects(&bad, &g_scr, &g_out), WFS_FRAME_ERR_ARGS);
    bad = in; bad.w = W + 1;
    CHECK_EQ_INT(frame_find_objects(&bad, &g_scr, &g_out), WFS_FRAME_ERR_ARGS);
    bad = in; bad.h = 0;
    CHECK_EQ_INT(frame_find_objects(&bad, &g_scr, &g_out), WFS_FRAME_ERR_ARGS);
    bad = in; bad.rgb_stride = 3 * W - 1;
    CHECK_EQ_INT(frame_find_objects(&bad, &g_scr, &g_out), WFS_FRAME_ERR_ARGS);
    bad = in; bad.rgb_stride = -4;
    CHECK_EQ_INT(frame_find_objects(&bad, &g_scr, &g_out), WFS_FRAME_ERR_ARGS);
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out), WFS_FRAME_OK);   /* and still fine */
    CHECK_EQ_INT(frame_crop_png(NULL, g_rgb, W, H, 0, g_pad, sizeof g_pad), 0);
}

static void test_arm_capsules(void) {
    const double q[WFS_ARM_NJOINTS] = { 0.3, -0.5, 0.2, -1.6, 0.1, 1.4, 0.5 };
    wfs_capsule_t caps[WFS_FRAME_ARM_NCAPS];
    CHECK_EQ_INT(frame_arm_capsules(q, caps, WFS_FRAME_ARM_NCAPS), WFS_FRAME_ARM_NCAPS);
    CHECK_EQ_INT(frame_arm_capsules(q, caps, WFS_FRAME_ARM_NCAPS - 1), 0);   /* room needed */
    CHECK_EQ_INT(frame_arm_capsules(NULL, caps, WFS_FRAME_ARM_NCAPS), 0);
    CHECK_EQ_INT(frame_arm_capsules(q, NULL, WFS_FRAME_ARM_NCAPS), 0);
    /* each capsule is the table entry carried by its frame: length and radius are unchanged by
     * the rigid motion, and the end points sit where kin says the frame is */
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(q, f);
    for (int i = 0; i < WFS_FRAME_ARM_NCAPS; i++) {
        const wfs_arm_capsule_def_t *def = &WFS_ARM_CAPSULES[i];
        double pa[3], pb[3];
        math3d_apply_pose(&f[def->frame], def->a, pa);
        math3d_apply_pose(&f[def->frame], def->b, pb);
        CHECK_NEAR(math3d_dist_v3(caps[i].a, pa), 0.0, 1e-12);
        CHECK_NEAR(math3d_dist_v3(caps[i].b, pb), 0.0, 1e-12);
        CHECK_NEAR(math3d_dist_v3(caps[i].a, caps[i].b), math3d_dist_v3(def->a, def->b), 1e-9);
        CHECK_NEAR(caps[i].r, def->r, 1e-12);
    }
    /* the hand moves with the tool: the finger capsules end near the tool point */
    wfs_pose_t tool;
    kin_compute_tool(q, &tool);
    CHECK(math3d_dist_v3(caps[WFS_FRAME_ARM_NCAPS - 1].b, tool.p) < 0.15);
}

/* SEC-16: a hostile size is refused up front, never wrapped into a small number. 3 * w does not
 * fit an int for w > 715827882, and for w = 1431655766 it wraps to 2, so a stride of 3 would pass
 * an int test. Every call below hands over small buffers: a call that got past the gate would
 * read far outside them. */
static void test_absurd_dims(void) {
    const wfs_pose_t cam = bench_camera();
    render(&GROUND, 1, &cam);
    const wfs_frame_in_t in = input_of(&cam, g_rgb, 1);
    static const int absurd[] = { 715827883, 1431655766, INT_MAX, INT_MIN, -1, 0, W - 1, W + 1 };
    for (size_t i = 0; i < sizeof absurd / sizeof absurd[0]; i++) {
        const int w = absurd[i];
        CHECK_EQ_INT(frame_check_dims(w, H, 0), WFS_FRAME_ERR_ARGS);
        CHECK_EQ_INT(frame_check_dims(W, w, 0), WFS_FRAME_ERR_ARGS);
        wfs_frame_in_t bad = in;
        bad.w = w;
        bad.rgb_stride = 3;
        CHECK_EQ_INT(frame_find_objects(&bad, &g_scr, &g_out), WFS_FRAME_ERR_ARGS);
        CHECK_EQ_INT(g_out.ndets, 0);
        bad = in;
        bad.h = w;
        CHECK_EQ_INT(frame_find_objects(&bad, &g_scr, &g_out), WFS_FRAME_ERR_ARGS);
    }
    CHECK_EQ_INT(frame_check_dims(W, H, 0), WFS_FRAME_OK);               /* what is allowed */
    CHECK_EQ_INT(frame_check_dims(W, H, 3 * W), WFS_FRAME_OK);
    CHECK_EQ_INT(frame_check_dims(W, H, 3 * W + 13), WFS_FRAME_OK);
    CHECK_EQ_INT(frame_check_dims(W, H, INT_MAX), WFS_FRAME_OK);         /* the caller's promise */
    CHECK_EQ_INT(frame_check_dims(W, H, 3 * W - 1), WFS_FRAME_ERR_ARGS);
    CHECK_EQ_INT(frame_check_dims(W, H, INT_MIN), WFS_FRAME_ERR_ARGS);
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out), WFS_FRAME_OK);

    frame_detection_t det;
    memset(&det, 0, sizeof det);
    det.crop[2] = 10;
    det.crop[3] = 10;
    memset(g_pad, 0xA5, 64);
    CHECK_EQ_INT(frame_crop_png(&det, g_rgb, 715827883, H, 3, g_pad, sizeof g_pad), 0);
    CHECK_EQ_INT(frame_crop_png(&det, g_rgb, 1431655766, H, 3, g_pad, sizeof g_pad), 0);
    CHECK_EQ_INT(frame_crop_png(&det, g_rgb, W, INT_MAX, 0, g_pad, sizeof g_pad), 0);
    CHECK_EQ_INT(g_pad[0], 0xA5);                                        /* nothing was written */
    /* the encoder and the colour mean refuse on their own too, whoever calls them */
    CHECK_EQ_INT(crop_encode_png(g_rgb, 1431655766, 4, 3, 0, 0, 1, 1, g_pad, sizeof g_pad), 0);
    CHECK_EQ_INT(crop_encode_png(g_rgb, 715827883, 4, 3, 0, 0, 1, 1, g_pad, sizeof g_pad), 0);
    CHECK_EQ_INT(g_pad[0], 0xA5);
    const double pc[3] = { 0.0, 0.0, 1.0 };
    double pb[3];
    math3d_apply_pose(&cam, pc, pb);
    const wfs_pt_t pt = { (float)pb[0], (float)pb[1], (float)pb[2] };
    uint8_t mean[3] = { 9, 9, 9 };
    CHECK_EQ_INT(color_mean_rgb(g_rgb, 715827883, H, 3, g_depth, &SYNTH_K, &cam, &pt, 1, mean), 0);
    CHECK_EQ_INT(mean[0] + mean[1] + mean[2], 0);
    CHECK_EQ_INT(color_mean_rgb(g_rgb, 1431655766, H, 3, g_depth, &SYNTH_K, &cam, &pt, 1, mean), 0);
}

int main(void) {
    test_empty_and_holes();
    test_rgb_variants();
    test_touching();
    test_frame_edge();
    test_bad_arguments();
    test_arm_capsules();
    test_absurd_dims();
    return UT_DONE();
}
