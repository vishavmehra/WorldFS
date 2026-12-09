/* tests/unit/enc_img.h -- test images and error measures for the JPEG encoder and thumbnail
 * tests. Deterministic: the "noise" image comes from a fixed-seed generator, never rand(). */
#ifndef WFS_TEST_ENC_IMG_H
#define WFS_TEST_ENC_IMG_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    IMG_GRADIENT,   /* smooth: red along x, green along y, blue along x + y     */
    IMG_SOFT,       /* a slope of one level per pixel: smooth at every size     */
    IMG_BLOCKS,     /* hard edges: 8 x 8 cells in two colours per channel       */
    IMG_NOISE,      /* white noise per channel: uniform 0..255                  */
    IMG_BINARY,     /* every channel 0 or 255 at random: more energy than IMG_NOISE */
    IMG_BW,         /* black or white at random, all channels equal: the largest files */
    IMG_BLACK,
    IMG_WHITE,
    IMG_COLOR       /* one flat colour (200, 100, 50)                           */
} img_kind_e;

static inline void img_fill(img_kind_e kind, uint8_t *rgb, int w, int h) {
    uint32_t s = 12345u;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint8_t *p = rgb + ((size_t)y * (size_t)w + (size_t)x) * 3u;
            switch (kind) {
            case IMG_GRADIENT:
                p[0] = (uint8_t)(w > 1 ? x * 255 / (w - 1) : 0);
                p[1] = (uint8_t)(h > 1 ? y * 255 / (h - 1) : 0);
                p[2] = (uint8_t)((x + y) * 255 / (w + h));
                break;
            case IMG_SOFT:
                p[0] = (uint8_t)(100 + x % 100);
                p[1] = (uint8_t)(100 + y % 100);
                p[2] = 128;
                break;
            case IMG_BLOCKS:
                p[0] = ((x / 8 + y / 8) & 1) ? 220 : 30;
                p[1] = ((x / 8) & 1) ? 200 : 40;
                p[2] = ((y / 8) & 1) ? 180 : 60;
                break;
            case IMG_NOISE:
                for (int c = 0; c < 3; c++) {
                    s = s * 1664525u + 1013904223u;
                    p[c] = (uint8_t)(s >> 24);
                }
                break;
            case IMG_BINARY:
                for (int c = 0; c < 3; c++) {
                    s = s * 1664525u + 1013904223u;
                    p[c] = (s >> 24) & 1u ? 255 : 0;
                }
                break;
            case IMG_BW:
                s = s * 1664525u + 1013904223u;
                p[0] = p[1] = p[2] = (s >> 24) & 1u ? 255 : 0;
                break;
            case IMG_BLACK:
                p[0] = p[1] = p[2] = 0;
                break;
            case IMG_WHITE:
                p[0] = p[1] = p[2] = 255;
                break;
            case IMG_COLOR:
                p[0] = 200; p[1] = 100; p[2] = 50;
                break;
            }
        }
    }
}

/* The BT.601 luma of each pixel, repeated in all three channels: what a grey encode of rgb is
 * expected to give back, to within the quantisation error. */
static inline void img_luma(const uint8_t *rgb, uint8_t *out, int w, int h) {
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
        double y = 0.299 * rgb[3 * i] + 0.587 * rgb[3 * i + 1] + 0.114 * rgb[3 * i + 2];
        out[3 * i] = out[3 * i + 1] = out[3 * i + 2] = (uint8_t)(y + 0.5);
    }
}

static inline double img_mse(const uint8_t *a, const uint8_t *b, size_t n) {
    double s = 0.0;
    for (size_t i = 0; i < n; i++) {
        double d = (double)a[i] - (double)b[i];
        s += d * d;
    }
    return s / (double)n;
}

/* Peak signal to noise ratio over n samples; 99 for identical images. */
static inline double img_psnr(const uint8_t *a, const uint8_t *b, size_t n) {
    double mse = img_mse(a, b, n);
    return mse <= 0.0 ? 99.0 : 10.0 * log10(255.0 * 255.0 / mse);
}

static inline int img_maxdiff(const uint8_t *a, const uint8_t *b, size_t n) {
    int m = 0;
    for (size_t i = 0; i < n; i++) {
        int d = (int)a[i] - (int)b[i];
        m = d < 0 ? (-d > m ? -d : m) : (d > m ? d : m);
    }
    return m;
}

#endif /* WFS_TEST_ENC_IMG_H */
