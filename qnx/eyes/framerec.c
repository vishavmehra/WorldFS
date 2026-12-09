/* qnx/eyes/framerec.c -- parser for one frame record of the plant's TCP link (pure). */
#include <math.h>
#include <string.h>

#include "framerec.h"

/* Field order and widths: bridges.py FRAME_HDR_FMT = "<IHHHHIQII4f7d". Offsets are spelled out
 * so a reader can check them against the format by eye. */
#define OFF_MAGIC     0
#define OFF_VERSION   4
#define OFF_ENCODING  6
#define OFF_WIDTH     8
#define OFF_HEIGHT    10
#define OFF_SEQ       12
#define OFF_T_NS      16
#define OFF_COLOR_LEN 24
#define OFF_DEPTH_LEN 28
#define OFF_INTR      32      /* fx, fy, cx, cy: four float32 */
#define OFF_POSE      48      /* p[3], then q[4]: seven float64 */

_Static_assert(OFF_POSE + 7 * 8 == FRAMEREC_HDR_BYTES, "header layout");
_Static_assert(sizeof(wfs_frame_hdr_t) == FRAMEREC_HDR_BYTES, "wfs_frame_hdr_t is the plant's");

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((unsigned)p[0] | ((unsigned)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const uint8_t *p) {
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

/* IEEE-754 values travel as little-endian integers; memcpy moves the bits without a cast. */
static float rd_f32(const uint8_t *p) {
    const uint32_t u = rd32(p);
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static double rd_f64(const uint8_t *p) {
    const uint64_t u = rd64(p);
    double f;
    memcpy(&f, &u, sizeof f);
    return f;
}

/* A focal length a camera of this size can have; NaN fails both tests (SEC-92). */
static int focal_ok(float f) {
    return f >= WFS_FRAME_FOCAL_MIN_PX && f <= WFS_FRAME_FOCAL_MAX_PX;
}

int framerec_parse_header(const uint8_t *buf, size_t len, framerec_t *out) {
    if (out == NULL) {
        return FRAMEREC_E_ARG;
    }
    memset(out, 0, sizeof *out);
    if (buf == NULL) {
        return FRAMEREC_E_ARG;
    }
    if (len < FRAMEREC_HDR_BYTES) {
        return FRAMEREC_E_SHORT;
    }
    wfs_frame_hdr_t *h = &out->hdr;
    h->magic = rd32(buf + OFF_MAGIC);
    h->version = rd16(buf + OFF_VERSION);
    h->encoding = rd16(buf + OFF_ENCODING);
    h->width = rd16(buf + OFF_WIDTH);
    h->height = rd16(buf + OFF_HEIGHT);
    h->seq = rd32(buf + OFF_SEQ);
    h->t_ns = rd64(buf + OFF_T_NS);
    h->color_len = rd32(buf + OFF_COLOR_LEN);
    h->depth_len = rd32(buf + OFF_DEPTH_LEN);
    h->fx = rd_f32(buf + OFF_INTR);
    h->fy = rd_f32(buf + OFF_INTR + 4);
    h->cx = rd_f32(buf + OFF_INTR + 8);
    h->cy = rd_f32(buf + OFF_INTR + 12);
    for (int i = 0; i < 3; i++) {
        h->cam_pose.p[i] = rd_f64(buf + OFF_POSE + 8 * i);
    }
    for (int i = 0; i < 4; i++) {
        h->cam_pose.q[i] = rd_f64(buf + OFF_POSE + 24 + 8 * i);
    }

    const int has_depth = h->encoding == FRAMEREC_ENCODING;   /* else JPEG alone */
    int rc = FRAMEREC_OK;
    if (h->magic != WFS_FRAME_MAGIC) {
        rc = FRAMEREC_E_MAGIC;
    } else if (h->version != FRAMEREC_VERSION) {
        rc = FRAMEREC_E_VERSION;
    } else if (h->encoding != FRAMEREC_ENCODING && h->encoding != FRAMEREC_ENCODING_JPEG) {
        rc = FRAMEREC_E_ENCODING;
    } else if (h->width != WFS_CAM_W || h->height != WFS_CAM_H) {
        rc = FRAMEREC_E_DIMS;
    } else if (h->t_ns > FRAMEREC_T_NS_MAX) {
        rc = FRAMEREC_E_TIME;
    } else if (h->color_len == 0 || h->color_len > FRAMEREC_MAX_JPEG_BYTES) {
        rc = FRAMEREC_E_COLOR_LEN;
    } else if (h->depth_len != (has_depth ? (uint32_t)h->width * h->height * 2u : 0u)) {
        rc = FRAMEREC_E_DEPTH_LEN;
    } else if (!focal_ok(h->fx) || !focal_ok(h->fy) || !isfinite(h->cx) || !isfinite(h->cy)) {
        rc = FRAMEREC_E_FLOAT;
    } else {
        for (int i = 0; i < 3; i++) {
            if (!isfinite(h->cam_pose.p[i])) {
                rc = FRAMEREC_E_FLOAT;
            }
        }
        for (int i = 0; i < 4; i++) {
            if (!isfinite(h->cam_pose.q[i])) {
                rc = FRAMEREC_E_FLOAT;
            }
        }
        /* A rotation is a unit quaternion. One of norm 1.05 is finite and used to pass, then
         * moved the depth path's desk plane (SEC-62), so the norm is checked here, where the
         * bytes come in. The squares of finite components can overflow or underflow; the norm
         * then comes out inf or 0 and fails the test as it should: neither is within the
         * tolerance of 1. */
        if (rc == FRAMEREC_OK) {
            const double *q = h->cam_pose.q;
            const double n = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            if (!(fabs(n - 1.0) <= WFS_FRAMEREC_Q_NORM_TOL)) {
                rc = FRAMEREC_E_FLOAT;
            }
        }
    }
    if (rc != FRAMEREC_OK) {
        memset(out, 0, sizeof *out);       /* a refusal hands back nothing: no decoded fields */
        return rc;                         /* a caller might read (SEC-87) */
    }
    /* Both lengths are bounded above, so none of these sums can overflow. */
    out->jpeg_off = FRAMEREC_HDR_BYTES;
    out->jpeg_len = h->color_len;
    out->has_depth = has_depth;
    out->depth_off = out->jpeg_off + out->jpeg_len;
    out->depth_len = h->depth_len;
    out->total_len = out->depth_off + out->depth_len;
    return FRAMEREC_OK;
}

int framerec_parse(const uint8_t *buf, size_t len, framerec_t *out) {
    const int rc = framerec_parse_header(buf, len, out);
    if (rc != FRAMEREC_OK) {
        return rc;
    }
    if (len != out->total_len) {
        const int e = len < out->total_len ? FRAMEREC_E_SHORT : FRAMEREC_E_TRAILING;
        memset(out, 0, sizeof *out);       /* the header was fine, the record is not (SEC-87) */
        return e;
    }
    return FRAMEREC_OK;
}
