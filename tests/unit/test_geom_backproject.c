// SOURCES: qnx/eyes/backproject.c tests/synth/synth.c
/* tests/unit/test_geom_backproject.c -- pinhole back-projection (technical-doc 5.1).
 * Also locks the camera convention shared with the synthetic renderer and lane L7's plant. */
#include <stdint.h>
#include <stdlib.h>

#include "../../qnx/eyes/geom.h"
#include "../synth/synth.h"
#include "math3d.h"
#include "ut.h"

#define W WFS_CAM_W
#define H WFS_CAM_H

static uint16_t g_depth[W * H];
static wfs_pt_t g_pts[W * H];

static const wfs_intrinsics_t K = { 525.0, 520.0, 319.5, 239.5 };

static void test_pinhole(void) {
    wfs_pose_t id;
    math3d_identity_pose(&id);
    uint16_t d[3 * 3] = { 0 };
    for (int i = 0; i < 9; i++) {
        d[i] = 1000;
    }
    wfs_intrinsics_t k = { 100.0, 100.0, 1.0, 1.0 };       /* 3 x 3 image, centre pixel (1,1) */
    wfs_pt_t out[9];
    CHECK_EQ_INT(backproject_depth_image(d, 3, 3, &k, &id, 1, out, 9), 9);
    /* Row-major: index 4 is the principal point, on the optical axis. */
    CHECK_NEAR(out[4].x, 0.0, 1e-7);
    CHECK_NEAR(out[4].y, 0.0, 1e-7);
    CHECK_NEAR(out[4].z, 1.0, 1e-7);
    /* Pixel (2, 0): x = (2-1) * 1 / 100 right, y = (0-1) * 1 / 100 up in the image = -0.01. */
    CHECK_NEAR(out[2].x, 0.01, 1e-7);
    CHECK_NEAR(out[2].y, -0.01, 1e-7);
    CHECK_NEAR(out[2].z, 1.0, 1e-7);
}

static void test_range_and_stride(void) {
    wfs_pose_t id;
    math3d_identity_pose(&id);
    uint16_t d[8] = { 0, 299, 300, 1000, 2000, 2001, 65535, 1500 };
    wfs_pt_t out[8];
    /* Kept: 300, 1000, 2000, 1500. Dropped: 0, 299 (< min), 2001 and 65535 (> max). */
    CHECK_EQ_INT(backproject_depth_image(d, 8, 1, &K, &id, 1, out, 8), 4);
    CHECK_NEAR(out[0].z, 0.3, 1e-6);
    CHECK_NEAR(out[2].z, 2.0, 1e-6);
    CHECK_NEAR(out[3].z, 1.5, 1e-6);
    /* Stride 2 reads columns 0, 2, 4, 6: 0, 300, 2000, 65535 -> two kept. */
    CHECK_EQ_INT(backproject_depth_image(d, 8, 1, &K, &id, 2, out, 8), 2);
    /* Stride below 1 means 1. */
    CHECK_EQ_INT(backproject_depth_image(d, 8, 1, &K, &id, 0, out, 8), 4);
    /* A full buffer stops the loop without writing past the end. */
    out[2].x = 123.0f;
    CHECK_EQ_INT(backproject_depth_image(d, 8, 1, &K, &id, 1, out, 2), 2);
    CHECK_NEAR(out[2].x, 123.0, 0.0);
    /* Bad arguments give 0. */
    CHECK_EQ_INT(backproject_depth_image(NULL, 8, 1, &K, &id, 1, out, 8), 0);
    CHECK_EQ_INT(backproject_depth_image(d, 0, 1, &K, &id, 1, out, 8), 0);
}

static void test_pose(void) {
    /* Camera 1 m ahead of the arm base and 0.5 m up, turned 90 degrees about bench Z. A pixel
     * 10 columns right of the principal point at 1 m is camera point (0.1, 0, 1); turning it
     * 90 degrees about Z gives (0, 0.1, 1); the camera position then adds (1, 0, 0.5). */
    wfs_pose_t cam;
    const double axis[3] = { 0.0, 0.0, 1.0 };
    math3d_make_quat(axis, WFS_GEOM_PI / 2.0, cam.q);
    math3d_set_v3(cam.p, 1.0, 0.0, 0.5);
    uint16_t d[11] = { 0 };
    d[10] = 1000;
    wfs_intrinsics_t k = { 100.0, 100.0, 0.0, 0.0 };
    wfs_pt_t out[1];
    CHECK_EQ_INT(backproject_depth_image(d, 11, 1, &k, &cam, 1, out, 1), 1);
    CHECK_NEAR(out[0].x, 1.0, 1e-6);
    CHECK_NEAR(out[0].y, 0.1, 1e-6);
    CHECK_NEAR(out[0].z, 1.5, 1e-6);
}

/* test_backproject.c in technical-doc 5.1: project a known point both ways, agree to 0.1 mm. */
static void test_round_trip(void) {
    uint64_t rng = 7;
    const double eye[3] = { -0.2, 0.1, 0.9 }, target[3] = { 0.5, 0.0, 0.0 };
    wfs_pose_t cam;
    synth_look_at(eye, target, &cam);
    for (int i = 0; i < 200; i++) {
        double p[3] = { 0.2 + 0.6 * synth_rand(&rng), -0.4 + 0.8 * synth_rand(&rng),
                        0.2 * synth_rand(&rng) };
        double u, v, z;
        CHECK_EQ_INT(backproject_project_point(&K, &cam, p, &u, &v, &z), 0);
        long ui = lround(u), vi = lround(v);
        if (ui < 0 || ui >= W || vi < 0 || vi >= H) {
            continue;
        }
        /* Back-project the exact (u, v, z): it must return p to well under 0.1 mm. */
        double xc = (u - K.cx) / K.fx * z, yc = (v - K.cy) / K.fy * z;
        double pc[3] = { xc, yc, z }, pb[3];
        math3d_apply_pose(&cam, pc, pb);
        CHECK_NEAR(pb[0], p[0], 1e-4);
        CHECK_NEAR(pb[1], p[1], 1e-4);
        CHECK_NEAR(pb[2], p[2], 1e-4);
    }
    double p_behind[3] = { -1.0, 0.1, 0.9 }, u, v, z;
    CHECK_EQ_INT(backproject_project_point(&K, &cam, p_behind, &u, &v, &z), -1);
}

/* The renderer and back-projection agree: a rendered flat floor comes back at z = 0. */
static void test_synth_agrees(void) {
    synth_prim_t floor = { SHAPE_BOX, { 10.0, 10.0, 0.1 }, { 0.0, 0.0, -0.05 }, 0.0 };
    const double eye[3] = { -0.3, 0.0, 0.85 }, target[3] = { 0.5, 0.0, 0.0 };
    wfs_pose_t cam;
    synth_look_at(eye, target, &cam);
    synth_render_depth(g_depth, NULL, W, H, &K, &cam, &floor, 1, 0.0, 1);
    size_t n = backproject_depth_image(g_depth, W, H, &K, &cam, 1, g_pts, (size_t)W * H);
    CHECK(n > (size_t)W * H / 2);
    double worst = 0.0;
    for (size_t i = 0; i < n; i++) {
        worst = fabs(g_pts[i].z) > worst ? fabs(g_pts[i].z) : worst;
    }
    /* Depth is rounded to 1 mm, so a point can sit up to 0.5 mm along its ray off the floor. */
    CHECK(worst < 0.001);
    /* The pixel at the principal point looks at the target: its point is on the floor under
     * the target (the renderer's look-at aims the optical axis at it). */
    uint16_t mm = g_depth[(size_t)239 * W + 319];
    double dist = sqrt(0.8 * 0.8 + 0.85 * 0.85);
    CHECK_NEAR(mm / 1000.0, dist, 0.002);
}

int main(void) {
    test_pinhole();
    test_range_and_stride();
    test_pose();
    test_round_trip();
    test_synth_agrees();
    return UT_DONE();
}
