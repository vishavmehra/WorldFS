/* tests/unit/rgb_rec.h -- a frame record, boxes and a desk for the frame_rgb tests.
 *
 * The 104-byte header is packed here by shifts and memcpy, independently of framerec.c, from a
 * synthetic camera (plane_cam.h), then handed to framerec_parse so the tests use a record the
 * real parser accepted. The JPEG section is 16 dummy bytes: framerec does not look inside it and
 * frame_rgb never does. Host only. */
#ifndef WFS_TEST_RGB_REC_H
#define WFS_TEST_RGB_REC_H

#include <stdint.h>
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
static inline int make_rec(const cam_t *c, int has_depth, framerec_t *out) {
    uint8_t *h = g_recbuf;
    memset(g_recbuf, 0, sizeof g_recbuf);
    rec_put(h + 0, 0x46534657u, 4);
    rec_put(h + 4, 1, 2);
    rec_put(h + 6, has_depth ? 5 : 1, 2);
    rec_put(h + 8, 640, 2);
    rec_put(h + 10, 480, 2);
    rec_put(h + 12, 7, 4);
    rec_put(h + 16, 123456789ull, 8);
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

static inline wfs_rgb_box_t mkbox(const char *label, double conf, int x0, int y0, int x1, int y1) {
    wfs_rgb_box_t b;
    memset(&b, 0, sizeof b);
    strncpy(b.label, label, WFS_LABEL_MAX);
    b.conf = conf;
    b.x0 = x0;
    b.y0 = y0;
    b.x1 = x1;
    b.y1 = y1;
    return b;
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
