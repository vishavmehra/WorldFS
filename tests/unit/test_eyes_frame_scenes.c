// SOURCES: qnx/eyes/frame.c qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/color.c qnx/eyes/crop.c qnx/plan/kin.c tests/synth/synth.c tests/synth/scene.c
/* tests/unit/test_eyes_frame_scenes.c -- frame_find_objects on whole synthetic scenes.
 *
 * Boxes, cylinders and spheres on the bench and on two shelf levels, with the arm in view or
 * not, checked against the truth with the gates of test_geom_scenes (every object found once,
 * centre within 5 mm, the right shape, sizes within 4 to 6 mm), plus the colour word and mean
 * colour, the pixel box, the crop rectangle and the PNG crop. Also reports host milliseconds per
 * 640 x 480 frame for 3, 8 and 12 objects (printed, not asserted: it depends on the machine). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../../qnx/eyes/color.h"
#include "../../qnx/eyes/crop.h"
#include "../../qnx/eyes/frame.h"
#include "../synth/scene.h"
#include "math3d.h"
#include "ut.h"

#define W WFS_CAM_W
#define H WFS_CAM_H

static uint16_t g_depth[W * H];
static uint8_t  g_ids[W * H];
static uint8_t  g_rgb[W * H * 3];
static uint8_t  g_png[1u << 21];
static wfs_frame_scratch_t g_scr;
static wfs_frame_out_t     g_out;
static synth_scene_t       g_scene;

/* Arm pose for the scenes with the arm in view: the hand low over the bench at y = +0.46. */
static const double ARM_Q[WFS_ARM_NJOINTS] = { 0.9, 0.2, 0.0, -1.9, 0.0, 2.0, 0.785 };

static double g_worst_mm, g_sum_mm;
static int    g_objects, g_by_shape[3], g_scenes, g_dets;

static wfs_frame_in_t input_of(const synth_scene_t *s, const double *arm_q, uint64_t seed) {
    wfs_frame_in_t in;
    memset(&in, 0, sizeof in);
    in.depth_mm = g_depth;
    in.rgb = g_rgb;
    in.w = W;
    in.h = H;
    in.k = SYNTH_K;
    in.cam_to_bench = s->cam;
    in.arm_q = arm_q;
    in.seed = seed;
    return in;
}

static void render(const synth_scene_t *s) {
    synth_render_depth(g_depth, g_ids, W, H, &SYNTH_K, &s->cam, s->prims, s->nprims, 0.0, 1);
    synth_paint_rgb(g_rgb, g_ids, W, H, s->color, s->nprims, (const uint8_t[3]){ 255, 0, 255 });
}

static int truth_box(int id, int box[4]) {
    box[0] = W; box[1] = H; box[2] = -1; box[3] = -1;
    for (int v = 0; v < H; v++) {
        for (int u = 0; u < W; u++) {
            if (g_ids[v * W + u] == id) {
                box[0] = u < box[0] ? u : box[0]; box[2] = u > box[2] ? u : box[2];
                box[1] = v < box[1] ? v : box[1]; box[3] = v > box[3] ? v : box[3];
            }
        }
    }
    return box[2] >= 0;
}

static int count_ids_from(int first_id) {
    int c = 0;
    for (int i = 0; i < W * H; i++) {
        c += g_ids[i] >= first_id;
    }
    return c;
}

static void check_planes(const synth_scene_t *s, const wfs_frame_out_t *o) {
    CHECK_EQ_INT(o->nplanes, s->nlevels);
    for (int l = 0; l < s->nlevels; l++) {
        int found = 0;
        for (int p = 0; p < o->nplanes; p++) {
            found |= fabs(o->planes[p].d - s->level_z[l]) < 0.002 && o->planes[p].n[2] > 0.9999;
        }
        CHECK(found);                                  /* the bench and every shelf level */
    }
}

/* One detection against one object: shape, centre, size (the gates of test_geom_scenes), then
 * colour, pixel box, crop and PNG. */
static void check_object(const synth_scene_t *s, int oi, const wfs_detection_t *t,
                         const frame_detection_t *d, const wfs_frame_in_t *in, uint64_t seed) {
    const synth_prim_t *o = &s->prims[s->obj0 + oi];
    const double dd[3] = { d->fit.pose.p[0] - o->c[0], d->fit.pose.p[1] - o->c[1],
                           d->fit.pose.p[2] - o->c[2] };
    const double err = math3d_norm_v3(dd);
    CHECK_EQ_INT(d->fit.shape, o->shape);
    CHECK_EQ_INT(t->shape, o->shape);                  /* the tracker's copy is the fit's */
    CHECK(memcmp(t->centre, d->fit.pose.p, sizeof t->centre) == 0);
    CHECK(memcmp(t->size, d->fit.size, sizeof t->size) == 0);
    CHECK_EQ_INT(t->label[0], 0);
    CHECK(err < 0.005);
    g_worst_mm = fmax(g_worst_mm, err * 1e3);
    g_sum_mm += err * 1e3;
    g_objects++;
    g_by_shape[o->shape]++;
    if (o->shape == SHAPE_BOX) {
        CHECK_NEAR(d->fit.size[0], fmax(o->size[0], o->size[1]), 0.006);
        CHECK_NEAR(d->fit.size[1], fmin(o->size[0], o->size[1]), 0.006);
        CHECK_NEAR(d->fit.size[2], o->size[2], 0.004);
    } else {
        CHECK_NEAR(d->fit.size[0], o->size[0], 0.004);
        CHECK_NEAR(d->fit.size[2], o->size[2], 0.004);
    }
    CHECK(d->fit.support >= 0 && d->fit.support < 3);
    /* colour: the painted word exactly; the mean to 8 levels. Measured worst here is 5: pixels on
     * the contact line between an object wall and its support are not depth edges, so a few
     * mixed pixels survive the edge skip. */
    const uint8_t *want = s->color[s->obj0 + oi];
    CHECK_EQ_INT(d->has_color, 1);
    CHECK_STR_EQ(d->color, SYNTH_WORDS[(seed + (uint64_t)oi) % 11]);
    for (int c = 0; c < 3; c++) {
        CHECK(abs(t->color_rgb[c] - want[c]) <= 8);
    }
    CHECK(d->ncolor_px > 30);
    /* pixel box: inside the truth box and within 4 px of it (the base, 4 mm up, is a plane) */
    int tb[4];
    CHECK(truth_box(s->obj0 + oi + 1, tb));
    CHECK(d->bbox[0] >= tb[0] && d->bbox[1] >= tb[1] && d->bbox[2] <= tb[2] && d->bbox[3] <= tb[3]);
    CHECK(d->bbox[0] - tb[0] <= 4 && d->bbox[1] - tb[1] <= 4 && tb[2] - d->bbox[2] <= 4 &&
          tb[3] - d->bbox[3] <= 4);
    /* crop: the pixel box plus the pad, clipped to the frame, so it holds the whole truth box */
    const int px0 = d->bbox[0] - WFS_COPROC_CROP_PAD_PX;
    const int py0 = d->bbox[1] - WFS_COPROC_CROP_PAD_PX;
    const int cx0 = px0 < 0 ? 0 : px0;
    const int cy0 = py0 < 0 ? 0 : py0;
    CHECK_EQ_INT(d->crop[0], cx0);
    CHECK_EQ_INT(d->crop[1], cy0);
    CHECK(d->crop[0] + d->crop[2] <= W && d->crop[1] + d->crop[3] <= H);
    CHECK(d->crop[0] <= tb[0] && d->crop[1] <= tb[1] && d->crop[0] + d->crop[2] > tb[2] &&
          d->crop[1] + d->crop[3] > tb[3]);
    const size_t need = crop_png_size(d->crop[2], d->crop[3]);
    CHECK_EQ_INT(frame_crop_png(d, in->rgb, W, H, 0, g_png, sizeof g_png), need);
    CHECK(memcmp(g_png, "\x89PNG\r\n\x1a\n", 8) == 0);
    CHECK_EQ_INT(g_png[19], d->crop[2] & 0xFF);        /* IHDR width and height, low bytes */
    CHECK_EQ_INT(g_png[23], d->crop[3] & 0xFF);
}

/* Matches detections to objects by nearest centre, each used once. */
static void check_scene(const synth_scene_t *s, const wfs_frame_in_t *in, const wfs_frame_out_t *o,
                        uint64_t seed) {
    CHECK_EQ_INT(o->n_clusters, s->nobj);              /* neither a miss nor a ghost */
    CHECK_EQ_INT(o->n_unfit, 0);
    CHECK_EQ_INT(o->ndets, s->nobj);
    check_planes(s, o);
    int used[WFS_FRAME_MAX_DETS] = { 0 };
    for (int i = 0; i < s->nobj; i++) {
        const synth_prim_t *p = &s->prims[s->obj0 + i];
        int best = -1;
        double best_err = 1e30;
        for (int k = 0; k < o->ndets; k++) {
            const double dd[3] = { o->dets[k].centre[0] - p->c[0],
                                   o->dets[k].centre[1] - p->c[1],
                                   o->dets[k].centre[2] - p->c[2] };
            if (!used[k] && math3d_norm_v3(dd) < best_err) {
                best_err = math3d_norm_v3(dd);
                best = k;
            }
        }
        CHECK(best >= 0);
        if (best >= 0) {
            used[best] = 1;
            check_object(s, i, &o->dets[best], &o->info[best], in, seed);
        }
    }
}

static double now_ms(void) {
    return 1000.0 * (double)clock() / CLOCKS_PER_SEC;
}

static void run_scene(uint64_t seed, int nobj, int levels, const double *arm_q, int time_it) {
    synth_scene_spec_t sp = { seed, nobj, levels, nobj > 3 ? 0.08 : 0.15, 0.0, NULL, 0, 0.0 };
    wfs_capsule_t caps[WFS_FRAME_ARM_NCAPS];
    if (arm_q != NULL) {
        sp.narm = frame_arm_capsules(arm_q, caps, WFS_FRAME_ARM_NCAPS);
        sp.arm = caps;
        sp.arm_scale = 1.0;                  /* the arm as the planner knows it */
        sp.row_y = -0.15;                    /* objects on the far side from the arm */
    }
    CHECK_EQ_INT(synth_scene_build(&sp, &g_scene), 0);
    if (g_scene.nobj != nobj) {
        return;
    }
    render(&g_scene);
    const wfs_frame_in_t in = input_of(&g_scene, arm_q, seed);
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out), WFS_FRAME_OK);
    g_scenes++;
    g_dets += (int)g_out.ndets;
    check_scene(&g_scene, &in, &g_out, seed);
    if (arm_q != NULL) {
        const int arm_px = count_ids_from(g_scene.obj0 + g_scene.nobj + 1);
        CHECK(arm_px > 3000);                              /* the arm really is in view ... */
        CHECK(g_out.n_arm_removed > 3000);                 /* ... and the mask took it out */
    } else {
        CHECK_EQ_INT(g_out.n_arm_removed, 0);
    }
    if (time_it) {
        const int reps = 5;
        const double t0 = now_ms();
        for (int r = 0; r < reps; r++) {
            frame_find_objects(&in, &g_scr, &g_out);
        }
        printf("test_eyes_frame_scenes: %2d objects on %d level(s): %.1f ms per frame (host, "
               "%d frames averaged)\n", nobj, levels, (now_ms() - t0) / reps, reps);
    }
}

static void test_palette_names(void) {
    for (int i = 0; i < 11; i++) {                     /* the painted words must be what we say */
        CHECK_STR_EQ(color_name_rgb(SYNTH_PALETTE[i]), SYNTH_WORDS[i]);
    }
}

int main(void) {
    test_palette_names();
    for (uint64_t seed = 1; seed <= 3; seed++) {       /* bench only, a few objects */
        run_scene(seed, 3, 1, NULL, seed == 1);
    }
    for (uint64_t seed = 1; seed <= 2; seed++) {       /* bench and two shelf levels */
        run_scene(seed, 3, 3, NULL, seed == 1);
        run_scene(seed, 8, 3, NULL, seed == 1);
        run_scene(seed, 12, 3, NULL, seed == 1);
    }
    for (uint64_t seed = 1; seed <= 2; seed++) {       /* the arm in view, masked */
        run_scene(seed, 6, 2, ARM_Q, 0);
    }
    CHECK(g_by_shape[0] > 5 && g_by_shape[1] > 5 && g_by_shape[2] > 5);
    printf("test_eyes_frame_scenes: %d scenes, %d detections for %d objects (%d box, %d cylinder, "
           "%d sphere), centre error mean %.3f mm, worst %.3f mm\n", g_scenes, g_dets,
           g_objects, g_by_shape[0], g_by_shape[1], g_by_shape[2],
           g_objects ? g_sum_mm / g_objects : 0.0, g_worst_mm);
    return UT_DONE();
}
