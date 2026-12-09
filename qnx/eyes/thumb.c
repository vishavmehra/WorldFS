/* qnx/eyes/thumb.c -- crop, shrink, encode (contract in thumb.h). */
#include "thumb.h"

#include "jpeg_enc.h"

void thumb_fit_dims(int cw, int ch, int max_px, int *ow, int *oh) {
    int m = cw > ch ? cw : ch;
    if (m <= max_px) {
        *ow = cw;
        *oh = ch;
        return;
    }
    /* int64: a side of 65535 times a max_px that is itself large would overflow 32 bits */
    if (cw >= ch) {
        *ow = max_px;
        *oh = (int)(((int64_t)ch * max_px + cw / 2) / cw);
    } else {
        *oh = max_px;
        *ow = (int)(((int64_t)cw * max_px + ch / 2) / ch);
    }
    if (*ow < 1) *ow = 1;
    if (*oh < 1) *oh = 1;
}

/* Clips the box to the frame. Returns 0 and the clipped x0, y0, cw, ch, or -1 when it is empty. */
static int clip_box(const thumb_req_t *rq, int *x0, int *y0, int *cw, int *ch) {
    int64_t x1 = (int64_t)rq->crop[0] + rq->crop[2];
    int64_t y1 = (int64_t)rq->crop[1] + rq->crop[3];
    int64_t cx = rq->crop[0] < 0 ? 0 : rq->crop[0];
    int64_t cy = rq->crop[1] < 0 ? 0 : rq->crop[1];
    if (rq->crop[2] <= 0 || rq->crop[3] <= 0) {
        return -1;
    }
    if (x1 > rq->w) x1 = rq->w;
    if (y1 > rq->h) y1 = rq->h;
    if (x1 <= cx || y1 <= cy) {
        return -1;
    }
    *x0 = (int)cx;
    *y0 = (int)cy;
    *cw = (int)(x1 - cx);
    *ch = (int)(y1 - cy);
    return 0;
}

/* Output pixel (ox, oy) is the mean of the source rectangle [ox * cw / ow, ceil((ox+1) * cw / ow))
 * and the same in y: neighbouring rectangles share at most one row or column, and every source
 * pixel is used. A rectangle is at most (cw / ow + 1) x (ch / oh + 1) pixels, which keeps the sum
 * of 8-bit samples within 32 bits for any frame the encoder can write (65535 / 1 + 1)^2 * 255. */
void thumb_shrink_rgb(const uint8_t *rgb, int stride, int x0, int y0, int cw, int ch, uint8_t *dst,
                      int ow, int oh) {
    for (int oy = 0; oy < oh; oy++) {
        int sy0 = (int)((int64_t)oy * ch / oh);
        int sy1 = (int)(((int64_t)(oy + 1) * ch + oh - 1) / oh);
        for (int ox = 0; ox < ow; ox++) {
            int sx0 = (int)((int64_t)ox * cw / ow);
            int sx1 = (int)(((int64_t)(ox + 1) * cw + ow - 1) / ow);
            uint32_t sum[3] = { 0, 0, 0 };
            uint32_t cnt = (uint32_t)(sx1 - sx0) * (uint32_t)(sy1 - sy0);
            for (int y = sy0; y < sy1; y++) {
                const uint8_t *p = rgb + (size_t)(y0 + y) * (size_t)stride +
                                   (size_t)(x0 + sx0) * 3u;
                for (int x = sx0; x < sx1; x++, p += 3) {
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                }
            }
            uint8_t *d = dst + ((size_t)oy * (size_t)ow + (size_t)ox) * 3u;
            for (int c = 0; c < 3; c++) {
                d[c] = (uint8_t)((sum[c] + cnt / 2) / cnt);
            }
        }
    }
}

size_t thumb_encode(const thumb_req_t *rq, uint8_t *work, size_t work_sz, uint8_t *out,
                    size_t out_sz, int *quality_used) {
    int x0, y0, cw, ch, ow, oh;
    if (!rq || !rq->rgb || !work || !out || rq->max_px < 1 || rq->max_bytes == 0 ||
        work_sz < THUMB_WORK_BYTES(rq->max_px)) {
        return 0;
    }
    /* A frame side over the encoder's limit would overflow the sums in shrink() as well. */
    if (rq->w < 1 || rq->h < 1 || rq->w > JPEG_ENC_MAX_DIM || rq->h > JPEG_ENC_MAX_DIM ||
        rq->stride < 3 * rq->w) {
        return 0;
    }
    if (clip_box(rq, &x0, &y0, &cw, &ch) != 0) {
        return 0;
    }
    thumb_fit_dims(cw, ch, rq->max_px, &ow, &oh);
    thumb_shrink_rgb(rq->rgb, rq->stride, x0, y0, cw, ch, work, ow, oh);
    size_t cap = out_sz < rq->max_bytes ? out_sz : rq->max_bytes;
    int q = WFS_THUMB_Q_START;
    for (int t = 0; t < WFS_THUMB_TRIES; t++) {
        size_t n = jpeg_encode(work, ow, oh, ow * 3, q, rq->gray, out, cap);
        if (n > 0) {
            if (quality_used) *quality_used = q;
            return n;
        }
        if (q <= WFS_THUMB_Q_MIN) {
            break;   /* the lowest quality did not fit either; more tries would repeat it */
        }
        q = q - WFS_THUMB_Q_STEP < WFS_THUMB_Q_MIN ? WFS_THUMB_Q_MIN : q - WFS_THUMB_Q_STEP;
    }
    return 0;
}
