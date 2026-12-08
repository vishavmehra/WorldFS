// SOURCES: qnx/eyes/color.c qnx/eyes/backproject.c qnx/eyes/plane.c qnx/eyes/cluster.c tests/synth/synth.c
/* tests/unit/test_color_mean.c -- the mean colour of one object's pixels, with depth edges
 * skipped. Part 1: small synthetic frames with a known object, background and rim colour.
 * Part 2: the real chain (renderer, back-projection, planes, clusters) on a scene whose pixels
 * are mixed with a stray colour wherever two surfaces meet. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/eyes/color.h"
#include "../synth/synth.h"
#include "math3d.h"
#include "ut.h"

/* ---- Part 1: synthetic frames -------------------------------------------------------- */

#define SW 64
#define SH 48
#define PAD 16

static const wfs_intrinsics_t SK = { 50.0, 50.0, 32.0, 24.0 };
static uint16_t g_depth[SW * SH];      /* what the camera sees */
static uint16_t g_objd[SW * SH];       /* the object's pixels only, others 0: for the points */
static uint8_t  g_img[SH * (3 * SW + PAD)];
static wfs_pt_t g_pts[SW * SH];
static wfs_pose_t g_id;

typedef struct { int u0, v0, u1, v1; } rect_t;     /* pixels [u0, u1) x [v0, v1) */

static const uint8_t OBJ[3] = { 200, 30, 30 };
static const uint8_t BG[3]  = { 20, 40, 180 };
static const uint8_t RIM[3] = { 255, 255, 255 };    /* what a mixed pixel looks like */

static int in_rect(const rect_t *r, int u, int v) {
    return u >= r->u0 && u < r->u1 && v >= r->v0 && v < r->v1;
}

static void put_px(int stride, int u, int v, const uint8_t c[3]) {
    memcpy(&g_img[(size_t)v * (size_t)stride + 3 * (size_t)u], c, 3);
}

/* Fills the frame: the object at obj_mm, the background at 1000 mm. Object pixels on the rect's
 * outer ring and background pixels right outside it get the rim colour. The row padding is junk. */
static size_t build(const rect_t *r, int obj_mm, int stride) {
    memset(g_img, 0xAB, sizeof g_img);
    memset(g_objd, 0, sizeof g_objd);
    for (int v = 0; v < SH; v++) {
        for (int u = 0; u < SW; u++) {
            const int obj = in_rect(r, u, v);
            const int ring_in = obj && !in_rect(&(rect_t){ r->u0 + 1, r->v0 + 1, r->u1 - 1,
                                                         r->v1 - 1 }, u, v);
            const int ring_out = !obj && in_rect(&(rect_t){ r->u0 - 1, r->v0 - 1, r->u1 + 1,
                                                          r->v1 + 1 }, u, v);
            g_depth[v * SW + u] = (uint16_t)(obj ? obj_mm : 1000);
            if (obj) {
                g_objd[v * SW + u] = (uint16_t)obj_mm;
            }
            put_px(stride, u, v, ring_in || ring_out ? RIM : (obj ? OBJ : BG));
        }
    }
    return backproject_depth_image(g_objd, SW, SH, &SK, &g_id, 1, g_pts, SW * SH);
}

static int mean_of(size_t npts, int stride, uint8_t out[3]) {
    return color_mean_rgb(g_img, SW, SH, stride, g_depth, &SK, &g_id, g_pts, npts, out);
}

static void check_rgb(const uint8_t got[3], int r, int g, int b) {
    CHECK_EQ_INT(got[0], r);
    CHECK_EQ_INT(got[1], g);
    CHECK_EQ_INT(got[2], b);
}

static void test_rim_is_skipped(void) {
    const rect_t R = { 20, 10, 40, 30 };                   /* 20 x 20 = 400 pixels */
    for (int pad = 0; pad <= 9; pad += 9) {                /* packed rows, then padded rows */
        const int stride = 3 * SW + pad;
        const size_t n = build(&R, 800, stride);
        CHECK_EQ_INT(n, 400);
        uint8_t m[3];
        CHECK_EQ_INT(mean_of(n, stride, m), 18 * 18);      /* the ring of 76 is on a depth edge */
        check_rgb(m, OBJ[0], OBJ[1], OBJ[2]);
    }
    /* Averaging the whole 400 would have pulled the mean toward the rim colour: this is what the
     * skip prevents. 76 white pixels of 400 move red from 200 to 210. */
    int sum_r = 0;
    for (int v = 10; v < 30; v++) {
        for (int u = 20; u < 40; u++) {
            sum_r += g_img[(size_t)v * (3 * SW + 9) + 3 * (size_t)u];
        }
    }
    CHECK_EQ_INT((sum_r + 200) / 400, 210);
}

static void test_image_border(void) {
    const rect_t R = { 0, 0, 10, 10 };
    const size_t n = build(&R, 800, 3 * SW);
    uint8_t m[3];
    /* u, v = 0 have no full neighbourhood, and 9 is a rim: 8 x 8 remain */
    CHECK_EQ_INT(mean_of(n, 3 * SW, m), 8 * 8);
    check_rgb(m, OBJ[0], OBJ[1], OBJ[2]);
}

/* A depth step of exactly WFS_COLOR_EDGE_DEPTH_M (15 mm) is not an edge; 16 mm is. */
static void test_step_threshold(void) {
    const rect_t R = { 20, 10, 40, 30 };
    for (int step = 15; step <= 16; step++) {
        const size_t n = build(&R, 800, 3 * SW);
        for (int v = 10; v < 30; v++) {
            for (int u = 30; u < 40; u++) {
                g_depth[v * SW + u] = (uint16_t)(800 + step);
                g_objd[v * SW + u] = (uint16_t)(800 + step);
            }
        }
        const size_t n2 = backproject_depth_image(g_objd, SW, SH, &SK, &g_id, 1, g_pts, SW * SH);
        CHECK_EQ_INT(n2, n);
        uint8_t m[3];
        CHECK_EQ_INT(mean_of(n2, 3 * SW, m), step == 15 ? 18 * 18 : 18 * 18 - 2 * 18);
        check_rgb(m, OBJ[0], OBJ[1], OBJ[2]);
    }
}

/* A pixel with no depth reading inside the object: it has no point, and its 8 neighbours are on
 * an edge. */
static void test_hole(void) {
    const rect_t R = { 20, 10, 40, 30 };
    build(&R, 800, 3 * SW);
    g_depth[20 * SW + 30] = 0;
    g_objd[20 * SW + 30] = 0;
    const size_t n = backproject_depth_image(g_objd, SW, SH, &SK, &g_id, 1, g_pts, SW * SH);
    CHECK_EQ_INT(n, 399);
    uint8_t m[3];
    CHECK_EQ_INT(mean_of(n, 3 * SW, m), 18 * 18 - 1 - 8);   /* the hole has no point; 8 edges */
    check_rgb(m, OBJ[0], OBJ[1], OBJ[2]);
}

/* Every neighbour 20 mm from the next: all edges, nothing to average. */
static void test_steep_surface(void) {
    const rect_t R = { 20, 10, 40, 30 };
    build(&R, 800, 3 * SW);
    for (int v = 10; v < 30; v++) {
        for (int u = 20; u < 40; u++) {
            g_depth[v * SW + u] = g_objd[v * SW + u] = (uint16_t)(800 + 20 * (u - 20));
        }
    }
    const size_t n = backproject_depth_image(g_objd, SW, SH, &SK, &g_id, 1, g_pts, SW * SH);
    uint8_t m[3] = { 9, 9, 9 };
    CHECK_EQ_INT(mean_of(n, 3 * SW, m), 0);
    check_rgb(m, 0, 0, 0);
}

/* Two halves, red 10 and 11: the mean 10.5 rounds up. Deterministic: same input, same output. */
static void test_rounding(void) {
    const rect_t R = { 20, 10, 40, 30 };
    const size_t n = build(&R, 800, 3 * SW);
    for (int v = 10; v < 30; v++) {
        for (int u = 20; u < 40; u++) {
            const uint8_t c[3] = { (uint8_t)(u < 30 ? 10 : 11), 20, 30 };
            put_px(3 * SW, u, v, c);
        }
    }
    uint8_t m[3], m2[3];
    CHECK_EQ_INT(mean_of(n, 3 * SW, m), 18 * 18);
    check_rgb(m, 11, 20, 30);
    CHECK_EQ_INT(mean_of(n, 3 * SW, m2), 18 * 18);
    CHECK(memcmp(m, m2, 3) == 0);
}

static void test_bad_input(void) {
    const rect_t R = { 20, 10, 40, 30 };
    const size_t n = build(&R, 800, 3 * SW);
    uint8_t m[3] = { 7, 7, 7 };
    CHECK_EQ_INT(color_mean_rgb(NULL, SW, SH, 3 * SW, g_depth, &SK, &g_id, g_pts, n, m), 0);
    check_rgb(m, 0, 0, 0);
    CHECK_EQ_INT(color_mean_rgb(g_img, SW, SH, 3 * SW, NULL, &SK, &g_id, g_pts, n, m), 0);
    CHECK_EQ_INT(color_mean_rgb(g_img, SW, SH, 3 * SW - 1, g_depth, &SK, &g_id, g_pts, n, m), 0);
    CHECK_EQ_INT(color_mean_rgb(g_img, SW, SH, 3 * SW, g_depth, &SK, &g_id, NULL, n, m), 0);
    CHECK_EQ_INT(color_mean_rgb(g_img, SW, SH, 3 * SW, g_depth, &SK, &g_id, g_pts, 0, m), 0);
    CHECK_EQ_INT(color_mean_rgb(g_img, SW, SH, 3 * SW, g_depth, &SK, &g_id, g_pts, n, NULL), 0);
    /* points behind the camera or off the picture are ignored, not counted and not read */
    wfs_pt_t extra[3] = { { 0.0f, 0.0f, -1.0f }, { 100.0f, 0.0f, 1.0f }, { 0.0f, -100.0f, 1.0f } };
    CHECK_EQ_INT(color_mean_rgb(g_img, SW, SH, 3 * SW, g_depth, &SK, &g_id, extra, 3, m), 0);
}

/* ---- Part 2: the real chain ---------------------------------------------------------- */

#define W WFS_CAM_W
#define H WFS_CAM_H
#define NOBJ 3

static uint16_t g_bdepth[W * H];
static uint8_t  g_bids[W * H];
static uint8_t  g_bimg[W * H * 3];
static wfs_pt_t g_bpts[W * H];
static wfs_pt_t g_bout[W * H];
static wfs_voxel_t g_vox[1u << 17];
static uint32_t g_queue[1u << 17];
static const wfs_intrinsics_t BK = { 525.0, 525.0, 319.5, 239.5 };

static const uint8_t GROUND[3] = { 200, 200, 200 };
static const uint8_t PAINT[NOBJ][3] = { { 210, 40, 40 }, { 40, 170, 60 }, { 60, 90, 220 } };
static const uint8_t STRAY[3] = { 255, 0, 255 };

static const uint8_t *paint_of(int id) {          /* id 0 no hit, 1 ground, 2.. the objects */
    return id >= 2 ? PAINT[id - 2] : GROUND;
}

/* A pixel next to another surface mixes half of the stray colour in, as a real sensor does. */
static void paint_scene(void) {
    for (int v = 0; v < H; v++) {
        for (int u = 0; u < W; u++) {
            const int id = g_bids[v * W + u];
            int mixed = 0;
            for (int dv = -1; dv <= 1; dv++) {
                for (int du = -1; du <= 1; du++) {
                    const int uu = u + du, vv = v + dv;
                    mixed |= uu >= 0 && uu < W && vv >= 0 && vv < H && g_bids[vv * W + uu] != id;
                }
            }
            for (int c = 0; c < 3; c++) {
                g_bimg[(v * W + u) * 3 + c] =
                    mixed ? (uint8_t)((paint_of(id)[c] + STRAY[c]) / 2) : paint_of(id)[c];
            }
        }
    }
}

static void test_real_clusters(void) {
    const synth_prim_t prims[1 + NOBJ] = {
        { SHAPE_BOX,      { 10.0, 10.0, 0.1 },   { 0.5, 0.0, -0.05 },  0.0 },
        { SHAPE_BOX,      { 0.08, 0.06, 0.07 },  { 0.40, -0.12, 0.035 }, 0.5 },
        { SHAPE_CYLINDER, { 0.04, 0.04, 0.09 },  { 0.50, 0.10, 0.045 }, 0.0 },
        { SHAPE_SPHERE,   { 0.035, 0.035, 0.035 }, { 0.60, -0.02, 0.035 }, 0.0 },
    };
    const double eye[3] = { 0.5 - 0.65, 0.0, 0.77 }, tgt[3] = { 0.5, 0.0, 0.03 };
    wfs_pose_t cam;
    synth_look_at(eye, tgt, &cam);
    synth_render_depth(g_bdepth, g_bids, W, H, &BK, &cam, prims, 1 + NOBJ, 0.0, 1);
    paint_scene();

    size_t n = backproject_depth_image(g_bdepth, W, H, &BK, &cam, 1, g_bpts, (size_t)W * H);
    wfs_plane_t planes[WFS_PLANE_MAX];
    const int np = plane_find_supports(g_bpts, &n, 1, planes, WFS_PLANE_MAX);
    wfs_cluster_ws_t ws = { g_vox, g_queue, 1u << 17, 0 };
    wfs_cluster_t cl[8];
    const int nc = cluster_find_objects(g_bpts, n, planes, np, &ws, g_bout, cl, 8);
    CHECK_EQ_INT(nc, NOBJ);

    int matched = 0;
    for (int i = 0; i < nc && i < 8; i++) {
        const wfs_pt_t *pts = &g_bout[cl[i].first];
        uint8_t m[3];
        const int used = color_mean_rgb(g_bimg, W, H, 3 * W, g_bdepth, &BK, &cam, pts,
                                        cl[i].count, m);
        CHECK(used > 0 && (uint32_t)used < cl[i].count);       /* the rim was dropped ... */
        CHECK((uint32_t)used * 10 > cl[i].count * 6);          /* ... and most pixels kept */
        /* Which object is it? The one whose paint is within 2 levels of the mean. Contact lines
         * between an object's wall and the ground are not depth edges, so a few mixed pixels may
         * remain; measured, they move the mean by at most 1 level. */
        for (int k = 0; k < NOBJ; k++) {
            const int near = abs(m[0] - PAINT[k][0]) <= 2 && abs(m[1] - PAINT[k][1]) <= 2 &&
                             abs(m[2] - PAINT[k][2]) <= 2;
            matched += near;
        }
        /* Without the skip the stray colour would show: the plain mean is further off. */
        long sum[3] = { 0, 0, 0 };
        int plain_n = 0;
        for (uint32_t j = 0; j < cl[i].count; j++) {
            double u, v, z;
            double pb[3] = { pts[j].x, pts[j].y, pts[j].z };
            if (backproject_project_point(&BK, &cam, pb, &u, &v, &z) == 0) {
                const uint8_t *px = &g_bimg[((int)(v + 0.5) * W + (int)(u + 0.5)) * 3];
                sum[0] += px[0]; sum[1] += px[1]; sum[2] += px[2];
                plain_n++;
            }
        }
        double err_plain = 0, err_skip = 0;
        for (int k = 0; k < NOBJ; k++) {
            if (abs(m[0] - PAINT[k][0]) <= 2 && abs(m[1] - PAINT[k][1]) <= 2) {
                for (int c = 0; c < 3; c++) {
                    err_skip += fabs((double)m[c] - PAINT[k][c]);
                    err_plain += fabs((double)sum[c] / plain_n - PAINT[k][c]);
                }
            }
        }
        CHECK(err_skip < err_plain);
    }
    CHECK_EQ_INT(matched, NOBJ);          /* every object found exactly once, by colour */
}

int main(void) {
    math3d_identity_pose(&g_id);
    test_rim_is_skipped();
    test_image_border();
    test_step_threshold();
    test_hole();
    test_steep_surface();
    test_rounding();
    test_bad_input();
    test_real_clusters();
    return UT_DONE();
}
