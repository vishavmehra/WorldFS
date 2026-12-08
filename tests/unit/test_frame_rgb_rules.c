// SOURCES: qnx/eyes/frame_rgb.c qnx/eyes/plane_ray.c qnx/eyes/framerec.c qnx/eyes/sanitize.c
// SOURCES: qnx/common/math3d.c
/* tests/unit/test_frame_rgb_rules.c -- boxes to desk detections: what is refused, and why.
 *
 * Every drop rule alone, with the exact counter it must bump and every other counter at zero;
 * the order the rules apply in; boxes at the four image borders; a camera below the desk, at the
 * desk's height, looking up, and rays that run along the desk; the caps on the output; and
 * the order of the output. Argument errors and a random soak are in test_frame_rgb_soak.c. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rgb_rec.h"
#include "ut.h"

static const double SIN_MIN = 0.04997917;   /* sin(0.05 rad), WFS_PLANE_MIN_RAY_ANGLE_RAD */

/* One box, one call: it must land in `reason` and nowhere else. Returns the detection's count. */
static int expect_only(const framerec_t *rec, double z0, const wfs_desk_rect_t *desk,
                       const wfs_coproc_det_t *b, int reason, wfs_detection_t *d) {
    wfs_detection_t scratch;
    frame_rgb_stats_t st;
    const int rc = frame_rgb_detect(rec, z0, desk, b, 1, d ? d : &scratch, 1, &st);
    CHECK_EQ_INT(rc, reason == R_KEPT);
    CHECK_EQ_INT(st.n_boxes, 1);
    CHECK(sum_ok(&st));
    for (int r = 0; r < R_N; r++) {
        CHECK_EQ_INT(cnt(&st, r), r == reason);
    }
    return rc;
}

/* The unit ray through pixel (u, v), centre coordinates: its z component in the bench frame,
 * from the rotation matrix alone. Negative: going down. */
static double ray_z(const cam_t *c, double u, double v) {
    const double a = (u - K.cx) / K.fx, b = (v - K.cy) / K.fy;
    return (c->R[2][0] * a + c->R[2][1] * b + c->R[2][2]) / sqrt(a * a + b * b + 1.0);
}

/* The first box bottom edge (y1, 100..479) whose three bottom rays (left corner, middle, right
 * corner) all go down (kind 0), run along the desk (1) or go up (2), with a margin round the
 * limit of sin(0.05). */
static int find_row(const cam_t *c, int x0, int x1, int kind) {
    for (int y1 = 100; y1 < 480; y1++) {
        const double zs[3] = {ray_z(c, x0 - 0.5, y1 - 0.5),
                              ray_z(c, 0.5 * (x0 + x1) - 0.5, y1 - 0.5),
                              ray_z(c, x1 - 0.5, y1 - 0.5)};
        int all = 1;
        for (int i = 0; i < 3; i++) {
            const double z = zs[i];
            all &= kind == 0 ? z < -SIN_MIN * 1.2 : kind == 1 ? fabs(z) < SIN_MIN * 0.8
                                                              : z > SIN_MIN * 1.2;
        }
        if (all) {
            return y1;
        }
    }
    return -1;
}

/* A 60 x 90 box with its bottom-centre on desk point (x, y, z0). */
static wfs_coproc_det_t box_on(const cam_t *c, const char *label, double x, double y, double z0) {
    const double P[3] = {x, y, z0};
    double u, v, zc;
    CHECK(project(c, P, &u, &v, &zc));
    const int xc = (int)lround(u + 0.5), y1 = (int)lround(v + 0.5);
    CHECK(xc - 30 >= 1 && xc + 30 <= 639 && y1 - 90 >= 1 && y1 <= 479);
    return mkbox(label, 0.9, xc - 30, y1 - 90, xc + 30, y1);
}

static void test_each_rule_alone(void) {
    named_cam_t nc[5];
    cams(nc);
    framerec_t rec;
    CHECK_EQ_INT(make_rec(&nc[0].cam, 0, &rec), FRAMEREC_OK);
    const wfs_coproc_det_t ok = box_on(&nc[0].cam, "ok", 0.35, 0.05, 0.0);
    wfs_detection_t d;
    expect_only(&rec, 0.0, &BIG_DESK, &ok, R_KEPT, &d);
    CHECK_STR_EQ(d.label, "ok");

    /* A box that is not a box, or not in the image. */
    const wfs_coproc_det_t bad[] = {
        mkbox("b", 0.9, 100, 100, 100, 200),  mkbox("b", 0.9, 100, 100, 200, 100),
        mkbox("b", 0.9, 200, 100, 100, 200),  mkbox("b", 0.9, 100, 200, 200, 100),
        mkbox("b", 0.9, -1, 100, 200, 200),   mkbox("b", 0.9, 100, -1, 200, 200),
        mkbox("b", 0.9, 100, 100, 641, 200),  mkbox("b", 0.9, 100, 100, 200, 481),
        mkbox("b", 0.9, 0, 0, 0, 0),          mkbox("b", 0.9, 1 << 30, 100, 1 << 30, 200),
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        expect_only(&rec, 0.0, &BIG_DESK, &bad[i], R_BAD, NULL);
    }
    /* A line the parser refused is not a box, whatever else the struct holds. */
    const int kinds[] = {WFS_COPROC_KIND_BAD, WFS_COPROC_KIND_NONE, WFS_COPROC_KIND_ERR, 77};
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        wfs_coproc_det_t refused = ok;
        refused.kind = kinds[i];
        expect_only(&rec, 0.0, &BIG_DESK, &refused, R_BAD, NULL);
    }

    /* Confidence: below WFS_LABEL_CONF_MIN, not a number, or minus infinity is refused; exactly
     * the minimum and anything above (infinity included) is kept. */
    const double lows[] = {nextafter(WFS_LABEL_CONF_MIN, 0.0), 0.0, -1.0, NAN, -INFINITY};
    for (size_t i = 0; i < sizeof lows / sizeof lows[0]; i++) {
        wfs_coproc_det_t b = ok;
        b.conf = lows[i];
        expect_only(&rec, 0.0, &BIG_DESK, &b, R_LOW, NULL);
    }
    const double highs[] = {WFS_LABEL_CONF_MIN, 0.99, 1.0, 1.0000001, 5.0, INFINITY};
    for (size_t i = 0; i < sizeof highs / sizeof highs[0]; i++) {
        wfs_coproc_det_t b = ok;
        b.conf = highs[i];
        expect_only(&rec, 0.0, &BIG_DESK, &b, R_KEPT, &d);
        CHECK(d.confidence >= (float)WFS_LABEL_CONF_MIN && d.confidence <= 1.0f);
    }

    /* The bottom edge at the last row of the image: no contact point. One row up it is fine. */
    wfs_coproc_det_t edge = mkbox("e", 0.9, 280, 390, 340, 480);
    expect_only(&rec, 0.0, &BIG_DESK, &edge, R_CLIP, NULL);
    edge.y1 = 479;
    expect_only(&rec, 0.0, &BIG_DESK, &edge, R_KEPT, NULL);

    /* The desk rectangle, boundary inclusive: the exact position is in, one ulp over is out. */
    wfs_desk_rect_t tight = {d.centre[0] - 1, d.centre[1] - 1, d.centre[0] + 1, d.centre[1] + 1};
    expect_only(&rec, 0.0, &BIG_DESK, &ok, R_KEPT, &d);
    tight = (wfs_desk_rect_t){d.centre[0] - 1, d.centre[1] - 1, d.centre[0], d.centre[1]};
    expect_only(&rec, 0.0, &tight, &ok, R_KEPT, NULL);
    tight.x1 = nextafter(d.centre[0], -INFINITY);
    expect_only(&rec, 0.0, &tight, &ok, R_OUT, NULL);
    tight.x1 = d.centre[0];
    tight.y1 = nextafter(d.centre[1], -INFINITY);
    expect_only(&rec, 0.0, &tight, &ok, R_OUT, NULL);
    tight = (wfs_desk_rect_t){nextafter(d.centre[0], INFINITY), -1, 2, 1};
    expect_only(&rec, 0.0, &tight, &ok, R_OUT, NULL);
    tight = (wfs_desk_rect_t){-1, nextafter(d.centre[1], INFINITY), 1, 2};
    expect_only(&rec, 0.0, &tight, &ok, R_OUT, NULL);
    const wfs_desk_rect_t point = {d.centre[0], d.centre[1], d.centre[0], d.centre[1]};
    expect_only(&rec, 0.0, &point, &ok, R_KEPT, NULL);       /* a zero-area rectangle is legal */
}

static void test_precedence(void) {
    named_cam_t nc[5];
    cams(nc);
    framerec_t rec;
    CHECK_EQ_INT(make_rec(&nc[0].cam, 0, &rec), FRAMEREC_OK);
    const wfs_desk_rect_t nowhere = {10, 10, 11, 11};
    wfs_coproc_det_t b = box_on(&nc[0].cam, "p", 0.35, 0.05, 0.0);
    b.conf = 0.1;                                            /* low and outside: low wins */
    expect_only(&rec, 0.0, &nowhere, &b, R_LOW, NULL);
    b.x1 = b.x0;                                             /* bad and low: bad wins */
    expect_only(&rec, 0.0, &BIG_DESK, &b, R_BAD, NULL);
    b = box_on(&nc[0].cam, "p", 0.35, 0.05, 0.0);
    b.y1 = 480;                                              /* clipped and outside: clipped */
    expect_only(&rec, 0.0, &nowhere, &b, R_CLIP, NULL);
    b.conf = 0.1;                                            /* low, clipped: low */
    expect_only(&rec, 0.0, &BIG_DESK, &b, R_LOW, NULL);
    b = box_on(&nc[0].cam, "p", 0.35, 0.05, 0.0);
    expect_only(&rec, 0.6, &nowhere, &b, R_BELOW, NULL);     /* the camera (0.45) is below it */
    b.conf = 0.1;
    expect_only(&rec, 0.6, &BIG_DESK, &b, R_LOW, NULL);
}

static void test_borders(void) {
    named_cam_t nc[5];
    cams(nc);
    framerec_t rec;
    CHECK_EQ_INT(make_rec(&nc[0].cam, 0, &rec), FRAMEREC_OK);
    /* Left and right: kept, and counted as side-clipped only when the box touches the column. */
    const struct { int x0, x1, side; } sides[] = {
        {0, 60, 1}, {1, 61, 0}, {580, 640, 1}, {579, 639, 0}, {0, 640, 1}, {1, 639, 0},
    };
    for (size_t i = 0; i < sizeof sides / sizeof sides[0]; i++) {
        const wfs_coproc_det_t b = mkbox("s", 0.9, sides[i].x0, 300, sides[i].x1, 400);
        wfs_detection_t d;
        frame_rgb_stats_t st;
        CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, &b, 1, &d, 1, &st), 1);
        CHECK_EQ_INT(st.n_side_clipped, sides[i].side);
        CHECK(sum_ok(&st));
        CHECK(d.size[0] > 0.0);
    }
    /* A side-clipped box that is dropped is not counted as side-clipped. */
    wfs_coproc_det_t gone = mkbox("g", 0.9, 0, 300, 60, 400);
    gone.conf = 0.1;
    frame_rgb_stats_t st;
    wfs_detection_t d;
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, &gone, 1, &d, 1, &st), 0);
    CHECK_EQ_INT(st.n_side_clipped, 0);
    gone = mkbox("g", 0.9, 0, 300, 60, 480);
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, &gone, 1, &d, 1, &st), 0);
    CHECK_EQ_INT(st.n_side_clipped, 0);
    CHECK_EQ_INT(st.n_drop_clip_bottom, 1);
    /* The top of the image is not a reason: the height is unknown anyway. */
    const wfs_coproc_det_t top = mkbox("t", 0.9, 250, 0, 330, 300);
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, &top, 1, &d, 1, &st), 1);
    CHECK_EQ_INT(st.n_side_clipped, 0);
    /* The whole image: the bottom is clipped. */
    const wfs_coproc_det_t all = mkbox("a", 0.9, 0, 0, 640, 480);
    expect_only(&rec, 0.0, &BIG_DESK, &all, R_CLIP, NULL);
    /* The smallest box there is: one pixel. */
    const wfs_coproc_det_t one = mkbox("o", 0.9, 320, 300, 321, 301);
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, &one, 1, &d, 1, &st), 1);
    CHECK(d.size[0] > 0.0 && d.size[0] < 0.01);
}

static void test_camera_geometry(void) {
    named_cam_t nc[5];
    cams(nc);
    framerec_t rec;
    wfs_coproc_det_t boxes[3];
    wfs_detection_t d[3];
    frame_rgb_stats_t st;

    /* Camera below the desk, and exactly at its height: nothing can be placed. */
    CHECK_EQ_INT(make_rec(&nc[0].cam, 0, &rec), FRAMEREC_OK);
    for (int i = 0; i < 3; i++) {
        boxes[i] = box_on(&nc[0].cam, "p", 0.30 + 0.1 * i, 0.0, 0.0);
    }
    const double z_above[3] = {0.46, 0.45, 1.0};
    for (int zi = 0; zi < 3; zi++) {
        CHECK_EQ_INT(frame_rgb_detect(&rec, z_above[zi], &BIG_DESK, boxes, 3, d, 3, &st), 0);
        CHECK_EQ_INT(st.n_drop_below, 3);
        CHECK(sum_ok(&st));
    }
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.449, &BIG_DESK, boxes, 3, d, 3, &st) >= 0, 1);
    CHECK_EQ_INT(st.n_drop_below, 0);                       /* a hair above the desk is fine */

    /* A camera looking up: every bottom ray goes up (or along the desk). */
    const double fwd_up[3] = {1, 0, 0.3};
    const cam_t up = make_cam(-0.30, 0.0, 0.45, fwd_up, 0.0);
    CHECK_EQ_INT(make_rec(&up, 0, &rec), FRAMEREC_OK);
    for (int y1 = 120; y1 < 480; y1 += 120) {
        const wfs_coproc_det_t b = mkbox("u", 0.9, 280, y1 - 60, 340, y1);
        CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, &b, 1, d, 1, &st), 0);
        CHECK_EQ_INT(st.n_drop_behind + st.n_drop_parallel + st.n_drop_clip_bottom, 1);
        CHECK_EQ_INT(st.n_drop_behind, y1 < 480);
    }

    /* The low camera: rows of rays that go down, run along the desk, and go up. */
    CHECK_EQ_INT(make_rec(&nc[4].cam, 0, &rec), FRAMEREC_OK);
    const int row_down = find_row(&nc[4].cam, 290, 350, 0);
    const int row_par = find_row(&nc[4].cam, 290, 350, 1);
    const int row_up = find_row(&nc[4].cam, 290, 350, 2);
    CHECK(row_down > 0 && row_par > 0 && row_up > 0);
    CHECK(row_up < row_par && row_par < row_down);
    const int rows[3] = {row_down, row_par, row_up};
    const int want[3] = {R_KEPT, R_PAR, R_BEHIND};
    for (int i = 0; i < 3; i++) {
        const wfs_coproc_det_t b = mkbox("r", 0.9, 290, rows[i] - 40, 350, rows[i]);
        expect_only(&rec, 0.0, &BIG_DESK, &b, want[i], NULL);
    }
    /* One bottom corner over the limit is enough: the box is refused as a whole. A box whose
     * left corner ray is exactly at the limit row but whose middle is steeper is still refused
     * by whichever of its three rays fails first, never kept with a made-up corner. */
    const wfs_coproc_det_t wide = mkbox("w", 0.9, 0, row_par - 40, 640, row_par);
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, &wide, 1, d, 1, &st), 0);
    CHECK(st.n_drop_parallel + st.n_drop_behind == 1);
}

static void test_caps_and_order(void) {
    named_cam_t nc[5];
    cams(nc);
    framerec_t rec;
    CHECK_EQ_INT(make_rec(&nc[0].cam, 0, &rec), FRAMEREC_OK);
    wfs_coproc_det_t boxes[7];
    const char *names[7] = {"a", "b", "c", "d", "e", "f", "g"};
    for (int i = 0; i < 7; i++) {
        boxes[i] = box_on(&nc[0].cam, names[i], 0.30 + 0.05 * i, -0.1 + 0.03 * i, 0.0);
    }
    boxes[3].conf = 0.2;                                      /* "d" is refused: low */
    wfs_detection_t out[7], canary[7];
    memset(out, 0xCD, sizeof out);
    memcpy(canary, out, sizeof out);
    frame_rgb_stats_t st;
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, boxes, 7, out, 3, &st), 3);
    CHECK_STR_EQ(out[0].label, "a");                          /* the first three, in order */
    CHECK_STR_EQ(out[1].label, "b");
    CHECK_STR_EQ(out[2].label, "c");
    CHECK(memcmp(&out[3], &canary[3], 4 * sizeof out[0]) == 0);   /* nothing past the maximum */
    CHECK_EQ_INT(st.n_boxes, 7);
    CHECK_EQ_INT(st.n_kept, 3);
    CHECK_EQ_INT(st.n_drop_low_conf, 1);
    CHECK_EQ_INT(st.n_drop_over_max, 3);                      /* e, f, g */
    CHECK(sum_ok(&st));
    /* Exactly the number that fit, and one more than fit. */
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, boxes, 7, out, 6, &st), 6);
    CHECK_EQ_INT(st.n_drop_over_max, 0);
    CHECK_STR_EQ(out[3].label, "e");                          /* "d" is not there */
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, boxes, 7, out, 5, &st), 5);
    CHECK_EQ_INT(st.n_drop_over_max, 1);
    /* A maximum of zero writes nothing, so the output may be NULL. */
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, boxes, 7, NULL, 0, &st), 0);
    CHECK_EQ_INT(st.n_drop_over_max, 6);
    CHECK(sum_ok(&st));
    /* No boxes: zero, with and without a boxes pointer, with and without stats. */
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, boxes, 0, out, 7, &st), 0);
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, NULL, 0, NULL, 0, &st), 0);
    CHECK_EQ_INT(st.n_boxes, 0);
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, boxes, 7, out, 7, NULL), 6);

    /* Labels become classes through sanitize_label: lower case, a-z 0-9 and single hyphens. A
     * full 32-character label is cut to what a detection holds; an unterminated label array is
     * never read past its end; a hostile label is made harmless or, when nothing is left, empty
     * (the tracker's "no model named it"). */
    wfs_coproc_det_t l = box_on(&nc[0].cam, "x", 0.4, 0.0, 0.0);
    memset(l.label, 'Q', sizeof l.label);                     /* no terminator at all */
    memset(out, 0xCD, sizeof out);
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, &l, 1, out, 1, &st), 1);
    CHECK_EQ_INT(strlen(out[0].label), WFS_CLASS_LEN - 1);
    CHECK(out[0].label[0] == 'q' && out[0].label[WFS_CLASS_LEN - 2] == 'q');
    CHECK_EQ_INT(out[0].label[WFS_CLASS_LEN - 1], 0);
    static const char *const raw[] = {"../../etc/x", "Gear", "A_b..C", "../..", "---", "%s%n",
                                      "caf\xc3\xa9", "-x-", "vial2", ""};
    static const char *const cls[] = {"etc-x", "gear", "a-b-c", "", "", "s-n", "caf", "x",
                                      "vial2", ""};
    for (size_t i = 0; i < sizeof raw / sizeof raw[0]; i++) {
        memset(&l.label, 0, sizeof l.label);
        snprintf(l.label, sizeof l.label, "%s", raw[i]);
        CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, &l, 1, out, 1, &st), 1);
        CHECK_STR_EQ(out[0].label, cls[i]);
    }
}

static void test_mixed_scene(void) {
    named_cam_t nc[5];
    cams(nc);
    framerec_t rec;
    CHECK_EQ_INT(make_rec(&nc[4].cam, 0, &rec), FRAMEREC_OK);   /* the low camera, desk at 0 */
    const wfs_desk_rect_t desk = {0.0, -1.0, 0.6, 1.0};
    const int row_par = find_row(&nc[4].cam, 290, 350, 1);
    const int row_up = find_row(&nc[4].cam, 290, 350, 2);
    CHECK(row_par > 0 && row_up > 0);
    wfs_coproc_det_t bx[8] = {
        box_on(&nc[4].cam, "kept", 0.40, 0.0, 0.0),
        mkbox("bad", 0.9, 100, 100, 100, 200),
        mkbox("low", 0.1, 200, 300, 260, 400),
        mkbox("par", 0.9, 290, row_par - 40, 350, row_par),
        mkbox("behind", 0.9, 290, row_up - 40, 350, row_up),
        mkbox("clip", 0.9, 280, 400, 340, 480),
        box_on(&nc[4].cam, "out", 0.70, 0.0, 0.0),
        box_on(&nc[4].cam, "over", 0.45, 0.1, 0.0),
    };
    wfs_detection_t d[8];
    frame_rgb_stats_t st;
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &desk, bx, 8, d, 1, &st), 1);
    CHECK_STR_EQ(d[0].label, "kept");
    const uint32_t want[R_N] = {1, 1, 1, 0, 1, 1, 1, 1, 1};
    for (int r = 0; r < R_N; r++) {
        CHECK_EQ_INT(cnt(&st, r), want[r]);
    }
    CHECK_EQ_INT(st.n_boxes, 8);
    CHECK(sum_ok(&st));
}

int main(void) {
    test_each_rule_alone();
    test_precedence();
    test_borders();
    test_camera_geometry();
    test_caps_and_order();
    test_mixed_scene();
    return UT_DONE();
}
