// SOURCES: qnx/eyes/backproject.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/frame.c qnx/eyes/armmask.c qnx/eyes/color.c qnx/eyes/crop.c qnx/plan/kin.c tests/synth/synth.c tests/synth/scene.c
/* tests/unit/test_geom_sec.c -- the fuzzing findings in qnx/eyes (L13).
 *
 * SEC-57  a flat depth image with a tiny focal length sent every point about 1e9 m away, and
 *         has_support_area cast (x - x0) / 0.05 to int: out of range, INT_MIN on x86-64, which
 *         passed "cx < GRID_N" and wrote about 2 GiB below the stack. Both halves are tested:
 *         frame_find_objects refuses implausible intrinsics, and plane_find_supports, given the
 *         far points directly, neither crashes nor finds a support.
 * SEC-58  the same cast pattern in point_key, find_rim and box_of_points: points that are NaN,
 *         infinite or 1e30 m away must be skipped, not cast.
 * SEC-61  plane_find_supports left stack bytes in its output: the same input twice, with the
 *         stack dirtied differently between the calls, must give the same bytes. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/frame.h"
#include "../synth/scene.h"
#include "ut.h"

#define W WFS_CAM_W
#define H WFS_CAM_H

static uint16_t g_depth[W * H];
static uint8_t  g_ids[W * H];
static wfs_frame_scratch_t g_scr;
static wfs_frame_out_t     g_out, g_out_b;
static synth_scene_t       g_scene;

static wfs_frame_in_t flat_input(double f) {
    wfs_frame_in_t in;
    memset(&in, 0, sizeof in);
    for (int i = 0; i < W * H; i++) {
        g_depth[i] = 1000;                       /* every pixel the same depth */
    }
    in.depth_mm = g_depth;
    in.w = W;
    in.h = H;
    in.seed = 1;
    in.k = (wfs_intrinsics_t){ f, f, 0.5 * W - 0.5, 0.5 * H - 0.5 };
    in.cam_to_bench.p[0] = 0.35;
    in.cam_to_bench.p[2] = 0.9;                  /* looking straight down */
    in.cam_to_bench.q[1] = 0.7071067811865476;
    in.cam_to_bench.q[2] = -0.7071067811865476;
    return in;
}

static void test_intrinsics(void) {
    const double bad_f[] = { 4e-7, 0.0, -570.0, 9.99, 20001.0, NAN, INFINITY, 1e300 };
    for (size_t i = 0; i < sizeof bad_f / sizeof bad_f[0]; i++) {
        wfs_frame_in_t in = flat_input(bad_f[i]);
        CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out), WFS_FRAME_ERR_ARGS);
        CHECK_EQ_INT(g_out.ndets, 0);
    }
    wfs_frame_in_t in = flat_input(570.0);
    CHECK(frame_find_objects(&in, &g_scr, &g_out) >= 0);
    const double bad_c[][2] = { { -1.0, 240.0 }, { 320.0, -0.5 }, { 641.0, 240.0 },
                                { 320.0, 481.0 }, { NAN, 240.0 }, { 320.0, INFINITY } };
    for (size_t i = 0; i < sizeof bad_c / sizeof bad_c[0]; i++) {
        in = flat_input(570.0);
        in.k.cx = bad_c[i][0];
        in.k.cy = bad_c[i][1];
        CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_out), WFS_FRAME_ERR_ARGS);
    }
    in = flat_input(WFS_FRAME_FOCAL_MIN_PX);          /* the limits themselves are in */
    CHECK(frame_find_objects(&in, &g_scr, &g_out) >= 0);
    in = flat_input(WFS_FRAME_FOCAL_MAX_PX);
    CHECK(frame_find_objects(&in, &g_scr, &g_out) >= 0);
}

/* Coplanar points a million metres apart: the repro without the camera. Before the fix the
 * first point past 3.2 m from the minimum wrote outside the occupancy grid. */
static wfs_pt_t g_far[4000];
static void test_far_points(int with_nan) {
    size_t n = 0;
    for (int i = -30; i <= 30; i++) {            /* 3721 points: over WFS_PLANE_MIN_PTS */
        for (int j = -30; j <= 30; j++) {
            g_far[n++] = (wfs_pt_t){ (float)(i * 4e7), (float)(j * 4e7), 0.0f };
        }
    }
    if (with_nan) {
        g_far[3] = (wfs_pt_t){ NAN, 0.0f, 0.0f };
        g_far[5] = (wfs_pt_t){ INFINITY, 1.0f, 0.0f };
        g_far[7] = (wfs_pt_t){ 0.0f, -INFINITY, 0.0f };
    }
    wfs_plane_t planes[WFS_PLANE_MAX];
    CHECK_EQ_INT(plane_find_supports(g_far, &n, 5, planes, WFS_PLANE_MAX), 0);
}

/* Points that cannot be keyed or boxed beside a real object: the object is still found. */
static wfs_pt_t g_in[4000], g_cl_out[4000];
static wfs_voxel_t g_vox[1u << 13];
static uint32_t g_queue[1u << 13];
static void test_cluster_extremes(void) {
    size_t n = 0;
    for (double x = 0.30; x < 0.36; x += 0.0025) {
        for (double y = 0.10; y < 0.16; y += 0.0025) {
            g_in[n++] = (wfs_pt_t){ (float)x, (float)y, 0.04f };
        }
    }
    const float big = 3.0e38f;
    const wfs_pt_t extreme[] = { { 1e30f, 0.1f, 0.04f }, { 0.3f, -1e30f, 0.04f },
                                 { NAN, 0.1f, 0.04f }, { 0.3f, NAN, 0.04f },
                                 { 0.3f, 0.1f, NAN }, { INFINITY, INFINITY, INFINITY },
                                 { -big, big, big }, { 0.3f, 0.1f, 1e30f } };
    for (size_t i = 0; i < sizeof extreme / sizeof extreme[0]; i++) {
        g_in[n++] = extreme[i];
    }
    const wfs_plane_t pl = { { 0.0, 0.0, 1.0 }, 0.0, 0, 0, { 0, 0 }, { 0, 0 } };
    wfs_cluster_ws_t ws = { g_vox, g_queue, 1u << 13, 0 };
    wfs_cluster_t cl[4];
    CHECK_EQ_INT(cluster_find_objects(g_in, n, &pl, 1, &ws, g_cl_out, cl, 4), 1);
    CHECK(cl[0].count > 0 && cl[0].count <= 24 * 24);
}

/* A rim and a band made of points that are not numbers: fit refuses or fits, never indexes. */
static void test_fit_extremes(void) {
    static wfs_pt_t pts[1200];
    size_t n = 0;
    for (double x = 0.30; x < 0.36; x += 0.0025) {
        for (double y = 0.10; y < 0.16; y += 0.0025) {
            pts[n++] = (wfs_pt_t){ (float)x, (float)y, 0.04f };
        }
    }
    pts[1] = (wfs_pt_t){ NAN, NAN, NAN };
    pts[2] = (wfs_pt_t){ INFINITY, 0.1f, 0.04f };
    pts[3] = (wfs_pt_t){ 0.3f, 0.1f, INFINITY };
    const wfs_plane_t pl = { { 0.0, 0.0, 1.0 }, 0.0, 0, 0, { 0, 0 }, { 0, 0 } };
    wfs_fit_t fit;
    const int r = fit_cluster_shape(pts, (uint32_t)n, &pl, 1, &fit);
    CHECK(r == 0 || r == -1);                         /* it returns, whichever it says */
}

/* Fills the stack below the caller, so that the next call's locals start on known junk. */
__attribute__((noinline)) static void dirty_stack(unsigned char fill) {
    volatile unsigned char junk[16384];
    for (size_t i = 0; i < sizeof junk; i++) {
        junk[i] = fill;
    }
}

static wfs_pt_t g_bench[20000], g_copy[20000];
static void test_plane_bytes(void) {
    size_t n0 = 0;
    for (double x = 0.0; x < 0.8; x += 0.01) {          /* a bench and a shelf board above it */
        for (double y = 0.0; y < 0.8; y += 0.01) {
            g_bench[n0++] = (wfs_pt_t){ (float)x, (float)y, 0.0f };
            g_bench[n0++] = (wfs_pt_t){ (float)(x + 1.2), (float)y, 0.12f };
        }
    }
    wfs_plane_t pa[WFS_PLANE_MAX], pb[WFS_PLANE_MAX];
    memset(pa, 0x11, sizeof pa);                          /* the caller's array starts as junk */
    memset(pb, 0xEE, sizeof pb);                          /* ... different junk each time      */
    memcpy(g_copy, g_bench, n0 * sizeof g_bench[0]);
    size_t na = n0, nb = n0;
    dirty_stack(0xAA);
    const int fa = plane_find_supports(g_copy, &na, 9, pa, WFS_PLANE_MAX);
    memcpy(g_copy, g_bench, n0 * sizeof g_bench[0]);
    dirty_stack(0x55);
    const int fb = plane_find_supports(g_copy, &nb, 9, pb, WFS_PLANE_MAX);
    CHECK_EQ_INT(fa, 2);
    CHECK_EQ_INT(fb, fa);
    CHECK_EQ_INT((int)na, (int)nb);
    CHECK(memcmp(pa, pb, sizeof pa[0] * (size_t)fa) == 0);
}

/* The whole output of a frame, byte for byte, twice. */
static void test_frame_bytes(void) {
    const synth_scene_spec_t sp = { 7, 4, 2, 0.08, 0.0, NULL, 0, 0.0 };
    CHECK_EQ_INT(synth_scene_build(&sp, &g_scene), 0);
    synth_render_depth(g_depth, g_ids, W, H, &SYNTH_K, &g_scene.cam, g_scene.prims,
                       g_scene.nprims, 0.0, 1);
    wfs_frame_in_t in;
    memset(&in, 0, sizeof in);
    in.depth_mm = g_depth;
    in.w = W;
    in.h = H;
    in.k = SYNTH_K;
    in.cam_to_bench = g_scene.cam;
    in.seed = 3;
    memset(&g_out, 0x11, sizeof g_out);
    memset(&g_out_b, 0xEE, sizeof g_out_b);
    dirty_stack(0xAA);
    const int ra = frame_find_objects(&in, &g_scr, &g_out);
    dirty_stack(0x55);
    const int rb = frame_find_objects(&in, &g_scr, &g_out_b);
    CHECK(ra >= 0);
    CHECK_EQ_INT(ra, rb);
    CHECK_EQ_INT(g_out.ndets, 4);
    CHECK(memcmp(&g_out, &g_out_b, sizeof g_out) == 0);
}

int main(void) {
    test_intrinsics();
    test_far_points(0);
    test_far_points(1);
    test_cluster_extremes();
    test_fit_extremes();
    test_plane_bytes();
    test_frame_bytes();
    return UT_DONE();
}
