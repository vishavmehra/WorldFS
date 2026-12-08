// SOURCES: qnx/eyes/frame_rgb.c qnx/eyes/plane_ray.c qnx/eyes/framerec.c qnx/common/math3d.c
/* tests/unit/test_frame_rgb.c -- boxes to desk detections: where the objects land.
 *
 * Synthetic desk scenes. Known desk points and known boxes of known size are pushed through a
 * pinhole written in plane_cam.h (independent of plane_ray.c), cut to whole-pixel boxes the way
 * a DET line gives them, and handed to frame_rgb_detect. Four things are checked.
 *   1. A hand-worked answer for a camera looking straight down: no code but arithmetic.
 *   2. Contact-point boxes (the desk point is the bottom-centre of the box). The detection must
 *      equal an independent ray-plane intersection of the box's own pixel to 1e-9 m, and be
 *      within the whole-pixel grid's limit of the true desk point. Where the grid allows 5 mm
 *      the result is within 5 mm; where it does not (a low camera, a far point) the test says
 *      how far off the grid itself is.
 *   3. Whole 3D objects, projected corner by corner, so the box is their bounding box. What one
 *      camera can and cannot see is measured here: the position is the near bottom edge, not the
 *      middle of the footprint, and the width is read at the bottom edge's depth.
 *   4. Field contents, frame_has_depth and that the inputs are left alone.
 * Measured figures are printed. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rgb_rec.h"
#include "ut.h"

#define PX_HALF_W 30
#define PX_H      90

static const double SIN_MIN = 0.04997917;   /* sin(0.05 rad), WFS_PLANE_MIN_RAY_ANGLE_RAD */

/* The ray through pixel (u, v), in centre coordinates, against the plane z = z0, from the
 * rotation matrix alone. 0 if it never arrives (camera not above, or the ray does not go down). */
static int desk_hit(const cam_t *c, double u, double v, double z0, double out[3]) {
    const double dc[3] = {(u - K.cx) / K.fx, (v - K.cy) / K.fy, 1.0};
    double d[3];
    for (int i = 0; i < 3; i++) {
        d[i] = c->R[i][0] * dc[0] + c->R[i][1] * dc[1] + c->R[i][2] * dc[2];
    }
    if (!(c->pose.p[2] > z0 && d[2] < 0.0)) {
        return 0;
    }
    const double t = (z0 - c->pose.p[2]) / d[2];
    for (int i = 0; i < 3; i++) {
        out[i] = c->pose.p[i] + t * d[i];
    }
    return 1;
}

/* ---- 1. A hand-worked answer -------------------------------------------------------------- */

/* Camera at (0.35, -0.05, 0.70) looking straight down, image right = bench -Y and image down =
 * bench -X (the camera's up is the bench's forward). Desk at z = 0, so every depth is 0.70 m and
 * a pixel is 0.70 / f metres wide there. Box edges (300, 200)-(360, 300): the bottom-centre
 * pixel is (329.5, 299.5) in centre coordinates, and the box is 60 pixels wide. */
static void test_hand_worked(void) {
    named_cam_t nc[5];
    cams(nc);
    framerec_t rec;
    CHECK_EQ_INT(make_rec(&nc[2].cam, 0, &rec), FRAMEREC_OK);
    const wfs_rgb_box_t b = mkbox("gear", 0.9, 300, 200, 360, 300);
    wfs_detection_t d;
    frame_rgb_stats_t st;
    const wfs_desk_rect_t desk = {-1, -1, 1, 1};
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &desk, &b, 1, &d, 1, &st), 1);
    CHECK_NEAR(d.centre[0], 0.35 - (299.5 - 238.75) * 0.70 / 538.0, 1e-9);
    CHECK_NEAR(d.centre[1], -0.05 - (329.5 - 322.25) * 0.70 / 540.0, 1e-9);
    CHECK_NEAR(d.centre[2], 0.0, 0.0);
    CHECK_NEAR(d.size[0], 60.0 * 0.70 / 540.0, 1e-9);
    CHECK_NEAR(d.size[1], d.size[0], 0.0);
    CHECK_EQ_INT(st.n_kept, 1);
}

/* ---- 2. Contact-point boxes ---------------------------------------------------------------- */

/* A box 60 x 90 whose bottom-centre is the pixel of desk point P, cut to whole-pixel edges. The
 * bottom-centre then lies within half a pixel of the exact pixel, in each direction. */
static int box_at(const cam_t *c, const double P[3], wfs_rgb_box_t *b, double *bound_m) {
    double u, v, zc;
    if (!project(c, P, &u, &v, &zc) || elev_sin(c, P) > -SIN_MIN * 1.05) {
        return 0;
    }
    const int xc = (int)lround(u + 0.5), y1 = (int)lround(v + 0.5);
    if (xc - PX_HALF_W < 1 || xc + PX_HALF_W > 639 || y1 - PX_H < 1 || y1 > 479) {
        return 0;
    }
    *b = mkbox("obj", 0.9, xc - PX_HALF_W, y1 - PX_H, xc + PX_HALF_W, y1);
    /* The limit of a whole-pixel grid here: the worst of the four corners of the half-pixel cell
     * round the exact pixel, each taken to the desk by the independent intersection. */
    *bound_m = 0.0;
    for (int k = 0; k < 4; k++) {
        double h[3];
        if (!desk_hit(c, u + ((k & 1) ? 0.5 : -0.5), v + ((k & 2) ? 0.5 : -0.5), P[2], h)) {
            return 0;
        }
        *bound_m = fmax(*bound_m, hypot(h[0] - P[0], h[1] - P[1]));
    }
    return 1;
}

static void test_contact_boxes(void) {
    static const double z0s[2] = {0.0, 0.03};
    named_cam_t nc[5];
    cams(nc);
    for (int ci = 0; ci < 5; ci++) {
        int n_total = 0, n_5mm = 0;
        double worst_all = 0.0, worst_5mm = 0.0, worst_grid = 0.0;
        for (int zi = 0; zi < 2; zi++) {
            const double z0 = z0s[zi];
            framerec_t rec;
            CHECK_EQ_INT(make_rec(&nc[ci].cam, 0, &rec), FRAMEREC_OK);
            wfs_rgb_box_t boxes[121];
            double truth[121][3], bound[121];
            int n = 0;
            for (int ix = 0; ix < 11; ix++) {
                for (int iy = 0; iy < 11; iy++) {
                    const double P[3] = {0.20 + 0.05 * ix, -0.25 + 0.05 * iy, z0};
                    if (box_at(&nc[ci].cam, P, &boxes[n], &bound[n])) {
                        memcpy(truth[n], P, sizeof P);
                        n++;
                    }
                }
            }
            CHECK(n >= 20);
            wfs_detection_t out[121];
            frame_rgb_stats_t st;
            CHECK_EQ_INT(frame_rgb_detect(&rec, z0, &BIG_DESK, boxes, n, out, 121, &st), n);
            CHECK_EQ_INT(st.n_kept, n);
            CHECK_EQ_INT(st.n_boxes, n);
            for (int i = 0; i < n; i++) {
                const wfs_rgb_box_t *b = &boxes[i];
                double h[3], l[3], r[3];
                /* Exactly the intersection of the box's own pixels. */
                CHECK(desk_hit(&nc[ci].cam, 0.5 * (b->x0 + b->x1) - 0.5, b->y1 - 0.5, z0, h));
                CHECK(desk_hit(&nc[ci].cam, b->x0 - 0.5, b->y1 - 0.5, z0, l));
                CHECK(desk_hit(&nc[ci].cam, b->x1 - 0.5, b->y1 - 0.5, z0, r));
                CHECK_NEAR(out[i].centre[0], h[0], 1e-9);
                CHECK_NEAR(out[i].centre[1], h[1], 1e-9);
                CHECK_NEAR(out[i].size[0], hypot(r[0] - l[0], r[1] - l[1]), 1e-9);
                /* Against the true desk point: never worse than the pixel grid allows. */
                const double e = hypot(out[i].centre[0] - truth[i][0],
                                       out[i].centre[1] - truth[i][1]);
                CHECK(e <= bound[i] * (1.0 + 1e-6) + 1e-9);
                worst_all = fmax(worst_all, e);
                worst_grid = fmax(worst_grid, bound[i]);
                n_total++;
                if (bound[i] <= 0.005) {
                    CHECK(e <= 0.005);
                    worst_5mm = fmax(worst_5mm, e);
                    n_5mm++;
                }
            }
        }
        if (ci < 3) {      /* the three cameras that look at the desk from a sensible height */
            CHECK(n_5mm == n_total);
        }
        CHECK(n_5mm >= 20);
        printf("  contact boxes, %-17s: %3d boxes, worst error %.2f mm (grid limit %.2f mm); "
               "%3d within 5 mm, worst %.2f mm\n", nc[ci].name, n_total, worst_all * 1e3,
               worst_grid * 1e3, n_5mm, worst_5mm * 1e3);
    }
}

/* ---- 3. Whole objects --------------------------------------------------------------------- */

/* The distance from p to the rectangle [x0, x1] x [y0, y1]; 0 inside. */
static double dist_to_rect(const double p[3], double x0, double y0, double x1, double y1) {
    return hypot(fmax(fmax(x0 - p[0], 0.0), p[0] - x1), fmax(fmax(y0 - p[1], 0.0), p[1] - y1));
}

typedef struct { double w, d, h; } obj_t;   /* width along Y, depth along X, height */

/* Bounding box of the eight corners, to whole-pixel edges. 0 if a corner is behind the camera or
 * the box leaves the image or touches its bottom. */
static int box_of_object(const cam_t *c, double cx, double cy, const obj_t *o, wfs_rgb_box_t *b) {
    double umin = 1e9, umax = -1e9, vmin = 1e9, vmax = -1e9;
    for (int k = 0; k < 8; k++) {
        const double P[3] = {cx + ((k & 1) ? 0.5 : -0.5) * o->d,
                             cy + ((k & 2) ? 0.5 : -0.5) * o->w, (k & 4) ? o->h : 0.0};
        double u, v, zc;
        if (!project(c, P, &u, &v, &zc)) {
            return 0;
        }
        umin = fmin(umin, u + 0.5);
        umax = fmax(umax, u + 0.5);
        vmin = fmin(vmin, v + 0.5);
        vmax = fmax(vmax, v + 0.5);
    }
    const int x0 = (int)floor(umin), y0 = (int)floor(vmin);
    const int x1 = (int)ceil(umax), y1 = (int)ceil(vmax);
    if (x0 < 1 || y0 < 1 || x1 > 639 || y1 > 479) {
        return 0;
    }
    *b = mkbox("obj", 0.9, x0, y0, x1, y1);
    return 1;
}

static void test_objects(void) {
    static const obj_t objs[3] = {{0.040, 0.040, 0.050}, {0.060, 0.030, 0.030},
                                  {0.030, 0.050, 0.080}};
    named_cam_t nc[5];
    cams(nc);
    static const int axis_aligned[4] = {0, 1, 2, 4};   /* the rolled and yawed camera is not */
    for (int a = 0; a < 4; a++) {
        const cam_t *cam = &nc[axis_aligned[a]].cam;
        framerec_t rec;
        CHECK_EQ_INT(make_rec(cam, 0, &rec), FRAMEREC_OK);
        int n = 0;
        double worst_edge = 0.0, worst_centre = 0.0, min_margin = 1e9, over[3] = {0, 0, 0};
        for (int oi = 0; oi < 3; oi++) {
            for (int ix = 0; ix < 7; ix++) {
                for (int iy = 0; iy < 5; iy++) {
                    const double cx = 0.25 + 0.06 * ix, cy = -0.20 + 0.10 * iy;
                    wfs_rgb_box_t b;
                    wfs_detection_t d;
                    frame_rgb_stats_t st;
                    if (!box_of_object(cam, cx, cy, &objs[oi], &b)) {
                        continue;
                    }
                    const int rc = frame_rgb_detect(&rec, 0.0, &BIG_DESK, &b, 1, &d, 1, &st);
                    if (rc != 1) {      /* a grazing ray on the low camera: dropped, not wrong */
                        CHECK(st.n_drop_parallel + st.n_drop_behind == 1);
                        continue;
                    }
                    n++;
                    const double hw = 0.5 * objs[oi].w, hd = 0.5 * objs[oi].d;
                    /* Where it landed, against the footprint [cx +- d/2] x [cy +- w/2]. */
                    const double off = dist_to_rect(d.centre, cx - hd, cy - hw, cx + hd, cy + hw);
                    const double mid = hypot(d.centre[0] - cx, d.centre[1] - cy);
                    CHECK(off <= 0.025);            /* an envelope, set from the figures printed */
                    CHECK(mid <= hd + 0.025);       /* so the middle is no closer than the edge */
                    worst_edge = fmax(worst_edge, off);
                    worst_centre = fmax(worst_centre, mid);
                    /* The box holds the object's bottom edge, so the width is never short. */
                    CHECK(d.size[0] >= objs[oi].w - 0.0005);
                    min_margin = fmin(min_margin, d.size[0] - objs[oi].w);
                    over[oi] = fmax(over[oi], d.size[0] / objs[oi].w - 1.0);
                    CHECK_NEAR(d.size[2], FRAME_RGB_HEIGHT_UNKNOWN, 0.0);
                }
            }
        }
        CHECK(n >= 40);
        printf("  3D objects, %-17s: %3d, contact at most %.1f mm off the footprint and %.1f mm "
               "from its middle; width never short (least margin %.2f mm), long by at most %.0f%% "
               "(%.0f mm tall), %.0f%% (%.0f), %.0f%% (%.0f)\n", nc[axis_aligned[a]].name, n,
               worst_edge * 1e3, worst_centre * 1e3, min_margin * 1e3, over[0] * 100.0,
               objs[0].h * 1e3, over[1] * 100.0, objs[1].h * 1e3, over[2] * 100.0, objs[2].h * 1e3);
    }
}

/* ---- 4. Field contents, frame_has_depth, inputs untouched ---------------------------------- */

static void test_fields_and_depth_flag(void) {
    named_cam_t nc[5];
    cams(nc);
    framerec_t with, without;
    CHECK_EQ_INT(make_rec(&nc[0].cam, 1, &with), FRAMEREC_OK);
    CHECK_EQ_INT(make_rec(&nc[0].cam, 0, &without), FRAMEREC_OK);
    CHECK_EQ_INT(frame_has_depth(&with), 1);
    CHECK_EQ_INT(frame_has_depth(&without), 0);
    CHECK_EQ_INT(frame_has_depth(NULL), 0);

    wfs_rgb_box_t boxes[2] = {mkbox("solvent can", 0.75, 250, 250, 330, 330),
                              mkbox("x", 2.5, 360, 260, 420, 330)};
    const wfs_rgb_box_t copy[2] = {boxes[0], boxes[1]};
    const framerec_t rec_copy = without;
    wfs_detection_t d[2];
    memset(d, 0xAB, sizeof d);
    frame_rgb_stats_t st;
    CHECK_EQ_INT(frame_rgb_detect(&without, 0.0, &BIG_DESK, boxes, 2, d, 2, &st), 2);
    CHECK_STR_EQ(d[0].label, "solvent can");
    CHECK_STR_EQ(d[1].label, "x");
    CHECK_NEAR(d[0].confidence, 0.75, 1e-7);
    CHECK_NEAR(d[1].confidence, 1.0, 0.0);              /* clamped */
    for (int i = 0; i < 2; i++) {
        CHECK_NEAR(d[i].centre[2], 0.0, 0.0);           /* on the desk */
        CHECK_NEAR(d[i].size[0], d[i].size[1], 0.0);    /* a square footprint is assumed */
        CHECK(d[i].size[0] > 0.0);
        CHECK_NEAR(d[i].size[2], FRAME_RGB_HEIGHT_UNKNOWN, 0.0);
        CHECK_EQ_INT(d[i].shape, SHAPE_BOX);
        CHECK(d[i].color_rgb[0] == 0 && d[i].color_rgb[1] == 0 && d[i].color_rgb[2] == 0);
    }
    CHECK(memcmp(boxes, copy, sizeof boxes) == 0);      /* inputs are left alone */
    CHECK(memcmp(&without, &rec_copy, sizeof without) == 0);

    /* A depth record is refused, and the depth path is the one to use. */
    CHECK_EQ_INT(frame_rgb_detect(&with, 0.0, &BIG_DESK, boxes, 2, d, 2, &st),
                 FRAME_RGB_ERR_DEPTH);
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    test_hand_worked();
    test_contact_boxes();
    test_objects();
    test_fields_and_depth_flag();
    return UT_DONE();
}
