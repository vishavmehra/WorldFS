// SOURCES: qnx/eyes/rgbrec.c qnx/eyes/frame_rgb.c qnx/eyes/plane_ray.c qnx/eyes/framerec.c qnx/eyes/sanitize.c qnx/common/math3d.c
/* tests/unit/test_eyes_rgbrec.c -- DET boxes of a frame without depth to cluster records.
 *
 * The geometry is frame_rgb_detect's (tested in test_frame_rgb*.c); this file tests what
 * rgbrec.c adds: a box with no nameable label is refused, and the tracker's detection becomes
 * the cluster record.
 *
 * The camera is 0.5 m above the desk looking straight down, image top toward bench +X. Its pose
 * (a half turn about the axis (1, -1, 0) / sqrt 2) and the pinhole used to work out the expected
 * desk points are written here, apart from the code under test. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "../../qnx/eyes/rgbrec.h"
#include "ut.h"

#define CAM_H 0.5
#define TOL   1e-3

static const wfs_desk_rect_t DESK = {0.0, -1.0, 1.0, 1.0};

static framerec_t record(void) {
    framerec_t r;
    memset(&r, 0, sizeof r);
    r.has_depth = 0;
    r.hdr.width = WFS_CAM_W;
    r.hdr.height = WFS_CAM_H;
    r.hdr.fx = 500.0f;
    r.hdr.fy = 500.0f;
    r.hdr.cx = 319.5f;
    r.hdr.cy = 239.5f;
    r.hdr.cam_pose.p[0] = 0.3;
    r.hdr.cam_pose.p[1] = 0.1;
    r.hdr.cam_pose.p[2] = CAM_H;
    r.hdr.cam_pose.q[0] = 0.0;
    r.hdr.cam_pose.q[1] = sqrt(0.5);
    r.hdr.cam_pose.q[2] = -sqrt(0.5);
    r.hdr.cam_pose.q[3] = 0.0;
    return r;
}

static wfs_coproc_det_t det(const char *label, double conf, int x0, int y0, int x1, int y1) {
    wfs_coproc_det_t d;
    memset(&d, 0, sizeof d);
    d.kind = WFS_COPROC_KIND_OK;
    snprintf(d.label, sizeof d.label, "%s", label);
    d.conf = conf;
    d.x0 = x0; d.y0 = y0; d.x1 = x1; d.y1 = y1;
    return d;
}

/* Where pixel (u, v) meets the desk: the camera looks down, its y axis is bench -X and its x axis
 * bench -Y, so a point at depth CAM_H is (cam_x, cam_y, CAM_H) in the camera frame. */
static void desk_point(double u, double v, double out[2]) {
    double cam_x = (u - 319.5) / 500.0 * CAM_H, cam_y = (v - 239.5) / 500.0 * CAM_H;
    out[0] = 0.3 - cam_y;
    out[1] = 0.1 - cam_x;
}

static void test_one_box(void) {
    framerec_t rec = record();
    wfs_coproc_det_t d = det("gear", 0.9, 300, 200, 340, 281);   /* far edges are exclusive */
    wfs_cluster_rec_t r[4];
    CHECK_EQ_INT(eyes_rgb_records(&rec, &d, 1, 0.0, &DESK, r, 4), 1);
    double want[2];
    desk_point(319.5, 280.0, want);                  /* the bottom-centre centre sample */
    CHECK_NEAR(r[0].pose.p[0], want[0], TOL);
    CHECK_NEAR(r[0].pose.p[1], want[1], TOL);
    CHECK_NEAR(r[0].pose.p[2], 0.0, 1e-12);          /* the desk: the bottom of the object */
    /* frame_rgb_detect measures edge to edge: 300..340 is 40 pixel steps (the old draft cast the
     * centre samples 300..339 and got 39) */
    CHECK_NEAR(r[0].size[0], 40.0 / 500.0 * CAM_H, TOL);
    CHECK_NEAR(r[0].size[1], r[0].size[0], 1e-12);
    CHECK_EQ_INT(r[0].shape, SHAPE_BOX);
    CHECK_EQ_INT(r[0].height_unknown, 1);
    CHECK_EQ_INT(r[0].has_color, 0);
    CHECK_NEAR(r[0].pose.q[0], 1.0, 1e-12);
    CHECK_STR_EQ(r[0].label, "gear");
    CHECK_NEAR(r[0].confidence, 0.9, 1e-6);
}

static void test_desk_height(void) {
    /* A desk 0.1 m higher is 0.1 m nearer: the same pixel maps to a point closer to the camera's
     * axis, and the record stands on the new height. */
    framerec_t rec = record();
    wfs_coproc_det_t d = det("cup", 0.5, 300, 200, 340, 281);
    wfs_cluster_rec_t r[1];
    CHECK_EQ_INT(eyes_rgb_records(&rec, &d, 1, 0.1, &DESK, r, 1), 1);
    CHECK_NEAR(r[0].pose.p[2], 0.1, 1e-12);
    double cam_y = (280.0 - 239.5) / 500.0 * (CAM_H - 0.1);
    CHECK_NEAR(r[0].pose.p[0], 0.3 - cam_y, TOL);
}

static void test_label_is_sanitised_or_refused(void) {
    framerec_t rec = record();
    wfs_cluster_rec_t r[2];
    wfs_coproc_det_t d = det("../Etc/Passwd", 0.8, 300, 200, 340, 281);
    CHECK_EQ_INT(eyes_rgb_records(&rec, &d, 1, 0.0, &DESK, r, 2), 1);
    CHECK_STR_EQ(r[0].label, "etc-passwd");          /* no dot, no slash, lower case */
    CHECK_NEAR(r[0].confidence, 0.8, 1e-6);
    /* Nothing usable is left of these labels: the box is refused, not kept without a name. */
    const char *bad[] = { "!!!", "../..", "...", "/", "\x01\x02", "" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        d = det(bad[i], 0.8, 300, 200, 340, 281);
        CHECK_EQ_INT(eyes_rgb_records(&rec, &d, 1, 0.0, &DESK, r, 2), 0);
    }
    /* An unnameable box does not leave a hole: the next one is record 0. */
    wfs_coproc_det_t two[2] = { det("!!!", 0.9, 100, 200, 140, 281),
                                det("gear", 0.7, 300, 200, 340, 281) };
    CHECK_EQ_INT(eyes_rgb_records(&rec, two, 2, 0.0, &DESK, r, 2), 1);
    CHECK_STR_EQ(r[0].label, "gear");
}

static void test_dropped_boxes(void) {
    framerec_t rec = record();
    wfs_cluster_rec_t r[4];
    /* The bottom edge is the picture's last row: the contact line is out of view. */
    wfs_coproc_det_t cut = det("a", 0.9, 300, 300, 340, WFS_CAM_H);
    CHECK_EQ_INT(eyes_rgb_records(&rec, &cut, 1, 0.0, &DESK, r, 4), 0);
    /* Cut at the side only: the width is a lower bound, the position is still the contact. */
    wfs_coproc_det_t side = det("b", 0.9, 0, 200, 40, 281);
    CHECK_EQ_INT(eyes_rgb_records(&rec, &side, 1, 0.0, &DESK, r, 4), 1);
    wfs_coproc_det_t two[2] = { cut, det("gear", 0.7, 300, 200, 340, 281) };
    CHECK_EQ_INT(eyes_rgb_records(&rec, two, 2, 0.0, &DESK, r, 4), 1);
    CHECK_STR_EQ(r[0].label, "gear");
}

static void test_bad_inputs(void) {
    framerec_t rec = record();
    wfs_cluster_rec_t r[2];
    wfs_coproc_det_t d = det("gear", 0.9, 300, 200, 340, 281);
    CHECK_EQ_INT(eyes_rgb_records(NULL, &d, 1, 0.0, &DESK, r, 2), 0);
    CHECK_EQ_INT(eyes_rgb_records(&rec, NULL, 1, 0.0, &DESK, r, 2), 0);
    CHECK_EQ_INT(eyes_rgb_records(&rec, &d, 1, 0.0, NULL, r, 2), 0);
    CHECK_EQ_INT(eyes_rgb_records(&rec, &d, 1, 0.0, &DESK, NULL, 2), 0);
    CHECK_EQ_INT(eyes_rgb_records(&rec, &d, 0, 0.0, &DESK, r, 2), 0);
    CHECK_EQ_INT(eyes_rgb_records(&rec, &d, 1, 0.0, &DESK, r, 0), 0);
    rec.hdr.fx = 0.0f;                               /* an uncalibrated header: no guess */
    CHECK_EQ_INT(eyes_rgb_records(&rec, &d, 1, 0.0, &DESK, r, 2), 0);
    rec = record();
    rec.hdr.cam_pose.p[2] = -0.2;                    /* camera below the desk plane */
    CHECK_EQ_INT(eyes_rgb_records(&rec, &d, 1, 0.0, &DESK, r, 2), 0);
    rec = record();
    rec.has_depth = 1;                               /* a record with depth is not this path */
    CHECK_EQ_INT(eyes_rgb_records(&rec, &d, 1, 0.0, &DESK, r, 2), 0);
}

static void test_cap(void) {
    framerec_t rec = record();
    wfs_coproc_det_t d[3];
    wfs_cluster_rec_t r[3];
    for (int i = 0; i < 3; i++) d[i] = det("gear", 0.9, 100 + 120 * i, 200, 140 + 120 * i, 281);
    CHECK_EQ_INT(eyes_rgb_records(&rec, d, 3, 0.0, &DESK, r, 2), 2);
    CHECK_EQ_INT(eyes_rgb_records(&rec, d, 3, 0.0, &DESK, r, 3), 3);
}

int main(void) {
    test_one_box();
    test_desk_height();
    test_label_is_sanitised_or_refused();
    test_dropped_boxes();
    test_bad_inputs();
    test_cap();
    return UT_DONE();
}
