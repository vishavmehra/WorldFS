/* tests/unit/rgb_rec.h -- a frame record, boxes and a desk for the frame_rgb tests.
 *
 * The 104-byte header is packed here by shifts and memcpy, independently of framerec.c, from a
 * synthetic camera (plane_cam.h), then handed to framerec_parse so the tests use a record the
 * real parser accepted. The JPEG section is 16 filler bytes: framerec does not look inside it and
 * frame_rgb never does. Host only. */
#ifndef WFS_TEST_RGB_REC_H
#define WFS_TEST_RGB_REC_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plane_cam.h"
#include "../../qnx/eyes/frame_rgb.h"
#include "../../qnx/eyes/framerec.h"

#define BIG_DESK ((wfs_desk_rect_t){-2.0, -2.0, 2.0, 2.0})

#define RGB_REC_COLOR_LEN  16u
#define RGB_REC_DEPTH_LEN  (640u * 480u * 2u)

static uint8_t g_recbuf[FRAMEREC_HDR_BYTES + RGB_REC_COLOR_LEN + RGB_REC_DEPTH_LEN];

static inline void rec_put(uint8_t *p, uint64_t v, int n) {
    for (int i = 0; i < n; i++) {
        p[i] = (uint8_t)(v >> (8 * i));
    }
}

static inline void rec_putf(uint8_t *p, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    rec_put(p, u, 4);
}

static inline void rec_putd(uint8_t *p, double d) {
    uint64_t u;
    memcpy(&u, &d, 8);
    rec_put(p, u, 8);
}

/* Packs '<IHHHHIQII4f7d' for camera c (K from plane_cam.h), parses it, returns framerec_parse's
 * code. has_depth selects encoding JPEG|DEPTH_RAW16 with a depth section, or JPEG alone. */
static inline int make_rec_at(const cam_t *c, int has_depth, uint32_t seq, uint64_t t_ns,
                              framerec_t *out) {
    uint8_t *h = g_recbuf;
    memset(g_recbuf, 0, sizeof g_recbuf);
    rec_put(h + 0, 0x46534657u, 4);
    rec_put(h + 4, 1, 2);
    rec_put(h + 6, has_depth ? 5 : 1, 2);
    rec_put(h + 8, 640, 2);
    rec_put(h + 10, 480, 2);
    rec_put(h + 12, seq, 4);
    rec_put(h + 16, t_ns, 8);
    rec_put(h + 24, RGB_REC_COLOR_LEN, 4);
    rec_put(h + 28, has_depth ? RGB_REC_DEPTH_LEN : 0u, 4);
    rec_putf(h + 32, (float)K.fx);
    rec_putf(h + 36, (float)K.fy);
    rec_putf(h + 40, (float)K.cx);
    rec_putf(h + 44, (float)K.cy);
    for (int i = 0; i < 3; i++) {
        rec_putd(h + 48 + 8 * i, c->pose.p[i]);
    }
    for (int i = 0; i < 4; i++) {
        rec_putd(h + 72 + 8 * i, c->pose.q[i]);
    }
    const size_t len =
        FRAMEREC_HDR_BYTES + RGB_REC_COLOR_LEN + (has_depth ? RGB_REC_DEPTH_LEN : 0u);
    return framerec_parse(g_recbuf, len, out);
}

static inline int make_rec(const cam_t *c, int has_depth, framerec_t *out) {
    return make_rec_at(c, has_depth, 7, 123456789ull, out);
}

static inline wfs_coproc_det_t mkbox(const char *label, double conf, int x0, int y0, int x1,
                                     int y1) {
    wfs_coproc_det_t b;
    memset(&b, 0, sizeof b);
    b.kind = WFS_COPROC_KIND_OK;
    snprintf(b.label, sizeof b.label, "%s", label);
    b.conf = conf;
    b.x0 = x0;
    b.y0 = y0;
    b.x1 = x1;
    b.y1 = y1;
    return b;
}

/* The ray through pixel (u, v), in centre coordinates, against the plane z = z0, from the
 * rotation matrix alone. 0 if it never arrives (camera not above, or the ray does not go down). */
static inline int desk_hit(const cam_t *c, double u, double v, double z0, double out[3]) {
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

/* The distance from p to the rectangle [x0, x1] x [y0, y1]; 0 inside. */
static inline double dist_to_rect(const double p[3], double x0, double y0, double x1, double y1) {
    return hypot(fmax(fmax(x0 - p[0], 0.0), p[0] - x1), fmax(fmax(y0 - p[1], 0.0), p[1] - y1));
}

typedef struct { double w, d, h; } obj_t;   /* width along Y, depth along X, height */

/* Bounding box of the object's eight corners (footprint centre cx, cy on the desk z = 0), to
 * whole-pixel edges, the way a detector gives it. 0 if a corner is behind the camera. With
 * clip == 0 also 0 if the box leaves the image or touches its bottom or right edge; with
 * clip == 1 the box is cut to the image, as a real detector does, and 0 only if nothing is left. */
static inline int box_of_object(const cam_t *c, double cx, double cy, const obj_t *o, int clip,
                                wfs_coproc_det_t *b) {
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
    int x0 = (int)floor(umin), y0 = (int)floor(vmin);
    int x1 = (int)ceil(umax), y1 = (int)ceil(vmax);
    if (clip) {
        x0 = x0 < 0 ? 0 : x0;
        y0 = y0 < 0 ? 0 : y0;
        x1 = x1 > 640 ? 640 : x1;
        y1 = y1 > 480 ? 480 : y1;
        if (x0 >= x1 || y0 >= y1) {
            return 0;
        }
    } else if (x0 < 1 || y0 < 1 || x1 > 639 || y1 > 479) {
        return 0;
    }
    *b = mkbox("obj", 0.9, x0, y0, x1, y1);
    return 1;
}

enum { R_KEPT, R_BAD, R_LOW, R_BELOW, R_PAR, R_BEHIND, R_CLIP, R_OUT, R_OVER, R_N };

static inline uint32_t cnt(const frame_rgb_stats_t *s, int r) {
    switch (r) {
    case R_KEPT:   return s->n_kept;
    case R_BAD:    return s->n_drop_bad_box;
    case R_LOW:    return s->n_drop_low_conf;
    case R_BELOW:  return s->n_drop_below;
    case R_PAR:    return s->n_drop_parallel;
    case R_BEHIND: return s->n_drop_behind;
    case R_CLIP:   return s->n_drop_clip_bottom;
    case R_OUT:    return s->n_drop_outside;
    default:       return s->n_drop_over_max;
    }
}

static inline int sum_ok(const frame_rgb_stats_t *s) {
    uint32_t t = 0;
    for (int r = 0; r < R_N; r++) {
        t += cnt(s, r);
    }
    return s->n_boxes == t;
}

#endif /* WFS_TEST_RGB_REC_H */
