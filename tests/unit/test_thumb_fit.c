// SOURCES: qnx/eyes/thumb.c qnx/eyes/jpeg_enc.c qnx/eyes/jpeg_enc_tab.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c qnx/tree/props_obj.c qnx/common/logring.c
/* tests/unit/test_thumb_fit.c -- the thumbnail of an object (feature C8): crop, shrink, and the
 * bounded search for a quality that fits. The producer (thumb_encode) is run against the
 * consumer's gate (props_check_image, with WFS_THUMB_MAX_PX and WFS_THUMB_MAX_BYTES): whatever
 * the producer returns, the tree must accept, and whatever it cannot make fit it must refuse. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/jpeg.h"
#include "../../qnx/eyes/jpeg_enc.h"
#include "../../qnx/eyes/thumb.h"
#include "../../qnx/tree/props_obj.h"
#include "enc_img.h"
#include "ut.h"

#define FW 1024
#define FH 768

static int g_verbose;
static uint8_t g_frame[FW * FH * 3];
static uint8_t g_work[THUMB_WORK_BYTES(WFS_THUMB_MAX_PX)];
static uint8_t g_out[WFS_THUMB_MAX_BYTES + 64];
static uint8_t g_dec[WFS_THUMB_MAX_PX * WFS_THUMB_MAX_PX * 3];
static jpeg_scratch_t g_sc;

static thumb_req_t req(int fw, int fh, int x, int y, int w, int h, int gray) {
    thumb_req_t r;
    memset(&r, 0, sizeof r);
    r.rgb = g_frame;
    r.w = fw;
    r.h = fh;
    r.stride = fw * 3;
    r.crop[0] = x;
    r.crop[1] = y;
    r.crop[2] = w;
    r.crop[3] = h;
    r.gray = gray;
    r.max_px = WFS_THUMB_MAX_PX;
    r.max_bytes = WFS_THUMB_MAX_BYTES;
    return r;
}

/* The quality of rung t, from the constants: 75, 60, 45, 30, 15, 10. */
static int rung_quality(int t) {
    int v = WFS_THUMB_Q_START - t * WFS_THUMB_Q_STEP;
    return v < WFS_THUMB_Q_MIN ? WFS_THUMB_Q_MIN : v;
}

static int on_ladder(int q) {
    for (int t = 0; t < WFS_THUMB_TRIES; t++) {
        if (q == rung_quality(t)) return 1;
    }
    return 0;
}

static void test_fit_dims(void) {
    static const int t[][5] = {   /* cw, ch, max_px, expected ow, expected oh */
        { 640, 480, 128, 128, 96 },  { 480, 640, 128, 96, 128 }, { 128, 128, 128, 128, 128 },
        { 100, 50, 128, 100, 50 },   { 129, 1, 128, 128, 1 },    { 1, 65535, 128, 1, 128 },
        { 65535, 65535, 128, 128, 128 }, { 1, 1, 128, 1, 1 },    { 130, 100, 128, 128, 98 },
        { 200, 200, 64, 64, 64 },    { 3, 3, 1, 1, 1 },          { 5, 2, 4, 4, 2 },
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        int ow = 0, oh = 0;
        thumb_fit_dims(t[i][0], t[i][1], t[i][2], &ow, &oh);
        CHECK_EQ_INT(ow, t[i][3]);
        CHECK_EQ_INT(oh, t[i][4]);
    }
    /* for every size: never enlarged, never zero, never over the cap, shape kept to a pixel */
    int bad = 0;
    for (int cw = 1; cw <= 400; cw += 7) {
        for (int ch = 1; ch <= 400; ch += 5) {
            int ow, oh;
            thumb_fit_dims(cw, ch, 128, &ow, &oh);
            int longer = cw > ch ? cw : ch, scaled = cw > 128 || ch > 128;
            if (ow < 1 || oh < 1 || ow > cw || oh > ch || ow > 128 || oh > 128) bad++;
            if (scaled && (cw > ch ? ow : oh) != 128) bad++;
            if (!scaled && (ow != cw || oh != ch)) bad++;
            /* oh / ow = ch / cw to within half a pixel on the shorter side */
            double want = cw >= ch ? (double)ch * ow / cw : (double)cw * oh / ch;
            double got = cw >= ch ? oh : ow;
            if (scaled && (got - want > 1.0 || want - got > 1.0) && want >= 1.0) bad++;
            (void)longer;
        }
    }
    CHECK_EQ_INT(bad, 0);
}

/* Four flat quadrants. The whole frame as the box: each output pixel of a quadrant is the mean
 * of source pixels of that quadrant only, so it is that quadrant's colour exactly, and what is
 * read back is that colour within the JPEG error. Quality 75, 4:2:0, flat areas away from the
 * quadrant edges: the error is the DC rounding (step 8 luma, 8 chroma) and the colour
 * conversion, below 8 levels per channel; the limit is 8. */
/* The arithmetic of the shrink, exactly (a JPEG of it could not show a rounding error). */
static void test_shrink_exact(void) {
    uint8_t src[16 * 3], dst[16 * 3];
    memset(src, 0, sizeof src);
    /* identity: nothing is averaged when the size is kept */
    for (int i = 0; i < 12; i++) src[i] = (uint8_t)(i * 21);
    thumb_shrink_rgb(src, 12, 0, 0, 4, 1, dst, 4, 1);
    CHECK(memcmp(src, dst, 12) == 0);
    /* 5 -> 2: [0,3) and [2,5), the middle pixel in both: (10+20+30)/3 and (30+40+50)/3 */
    for (int i = 0; i < 5; i++) memset(src + 3 * i, 10 * (i + 1), 3);
    thumb_shrink_rgb(src, 15, 0, 0, 5, 1, dst, 2, 1);
    CHECK_EQ_INT(dst[0], 20);
    CHECK_EQ_INT(dst[3], 40);
    /* 7 -> 3: [0,3) [2,5) [4,7): the last window reaches the last pixel */
    for (int i = 0; i < 7; i++) memset(src + 3 * i, i == 6 ? 90 : 0, 3);
    thumb_shrink_rgb(src, 21, 0, 0, 7, 1, dst, 3, 1);
    CHECK_EQ_INT(dst[0], 0);
    CHECK_EQ_INT(dst[3], 0);
    CHECK_EQ_INT(dst[6], 30);
    /* the mean rounds half up: 0,0,1,1 over a 2 x 2 window is 0.5 -> 1; 0,0,0,1 is 0.25 -> 0 */
    memset(src, 0, sizeof src);
    src[6] = src[7] = src[8] = 1;   /* row 1, column 0 */
    src[9] = src[10] = src[11] = 1; /* row 1, column 1 */
    thumb_shrink_rgb(src, 6, 0, 0, 2, 2, dst, 1, 1);
    CHECK_EQ_INT(dst[0], 1);
    src[6] = src[7] = src[8] = 0;
    thumb_shrink_rgb(src, 6, 0, 0, 2, 2, dst, 1, 1);
    CHECK_EQ_INT(dst[0], 0);
    /* a sub-box of a wider image: x0, y0 and stride are honoured */
    static uint8_t big[10 * 8 * 3], out4[4 * 4 * 3];
    memset(big, 0, sizeof big);
    for (int y = 2; y < 6; y++) {
        for (int x = 3; x < 7; x++) big[((size_t)y * 10 + (size_t)x) * 3 + 1] = 200;
    }
    thumb_shrink_rgb(big, 30, 3, 2, 4, 4, out4, 2, 2);
    for (int i = 0; i < 4; i++) {
        CHECK(out4[3 * i] == 0 && out4[3 * i + 1] == 200 && out4[3 * i + 2] == 0);
    }
    /* every source pixel reaches the output: one bright pixel anywhere changes some output */
    int lost = 0;
    static const int dims[][4] = { { 7, 3, 3, 2 }, { 20, 20, 7, 7 }, { 33, 5, 4, 5 },
                                   { 130, 100, 128, 98 }, { 129, 129, 128, 128 } };
    static uint8_t img[130 * 100 * 3], res[128 * 128 * 3];
    for (size_t d = 0; d < sizeof dims / sizeof dims[0]; d++) {
        int cw = dims[d][0], ch = dims[d][1], ow = dims[d][2], oh = dims[d][3];
        for (int i = 0; i < cw * ch; i += 3) {
            memset(img, 0, (size_t)cw * (size_t)ch * 3u);
            img[(size_t)i * 3] = 255;
            thumb_shrink_rgb(img, cw * 3, 0, 0, cw, ch, res, ow, oh);
            int any = 0;
            for (int k = 0; k < ow * oh; k++) if (res[3 * k]) any = 1;
            if (!any) lost++;
        }
    }
    CHECK_EQ_INT(lost, 0);
}

static void test_quadrants(void) {
    static const uint8_t col[4][3] = { { 220, 40, 40 }, { 40, 200, 60 }, { 50, 60, 210 },
                                       { 200, 200, 40 } };
    for (int y = 0; y < FH; y++) {
        for (int x = 0; x < FW; x++) {
            int quad = (y >= FH / 2) * 2 + (x >= FW / 2);
            memcpy(g_frame + ((size_t)y * FW + (size_t)x) * 3u, col[quad], 3);
        }
    }
    thumb_req_t r = req(FW, FH, 0, 0, FW, FH, 0);
    int q = 0;
    size_t n = thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q);
    uint32_t w = 0, h = 0;
    CHECK(n > 0);
    CHECK_EQ_INT(q, WFS_THUMB_Q_START);   /* flat areas fit at the first try */
    CHECK_EQ_INT(props_check_image(g_out, n), 0);
    CHECK_EQ_INT(jpeg_decode(g_out, n, &g_sc, g_dec, sizeof g_dec, &w, &h), JPEG_OK);
    CHECK_EQ_INT(w, 128);
    CHECK_EQ_INT(h, 96);   /* 1024 x 768 is 4:3 */
    for (int quad = 0; quad < 4; quad++) {
        uint32_t cx = (uint32_t)(quad & 1 ? 96 : 32), cy = (uint32_t)(quad & 2 ? 72 : 24);
        const uint8_t *p = g_dec + ((size_t)cy * w + cx) * 3u;
        CHECK(img_maxdiff(p, col[quad], 3) <= 8);
    }
    /* a box inside one quadrant gives that quadrant's colour everywhere */
    r = req(FW, FH, 600, 100, 200, 150, 0);
    n = thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q);
    CHECK(n > 0);
    CHECK_EQ_INT(jpeg_decode(g_out, n, &g_sc, g_dec, sizeof g_dec, &w, &h), JPEG_OK);
    CHECK_EQ_INT(w, 128);
    CHECK_EQ_INT(h, 96);   /* 200 x 150 */
    int worst = 0;
    for (size_t i = 0; i < (size_t)w * h; i++) {
        int d = img_maxdiff(g_dec + 3 * i, col[1], 3);
        if (d > worst) worst = d;
    }
    CHECK(worst <= 8);
}

static void test_crop(void) {
    uint32_t w, h;
    int q;
    img_fill(IMG_GRADIENT, g_frame, FW, FH);
    thumb_req_t r;
    /* a 40 x 30 box is below the cap: not enlarged */
    r = req(FW, FH, 100, 100, 40, 30, 0);
    size_t n = thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q);
    CHECK(n > 0);
    CHECK_EQ_INT(jpeg_peek_size(g_out, n, &w, &h), JPEG_OK);
    CHECK_EQ_INT(w, 40);
    CHECK_EQ_INT(h, 30);
    /* partly outside on the left and top: cut to the frame */
    r = req(FW, FH, -20, -10, 60, 50, 0);
    n = thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q);
    CHECK_EQ_INT(jpeg_peek_size(g_out, n, &w, &h), JPEG_OK);
    CHECK_EQ_INT(w, 40);
    CHECK_EQ_INT(h, 40);
    /* partly outside on the right and bottom */
    r = req(FW, FH, FW - 10, FH - 5, 60, 50, 0);
    n = thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q);
    CHECK_EQ_INT(jpeg_peek_size(g_out, n, &w, &h), JPEG_OK);
    CHECK_EQ_INT(w, 10);
    CHECK_EQ_INT(h, 5);
    /* a box that is wider than the frame, with values that would overflow 32 bits when added */
    r = req(FW, FH, -2000000000, -2000000000, 2147483647, 2147483647, 0);
    n = thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q);
    CHECK_EQ_INT(jpeg_peek_size(g_out, n, &w, &h), JPEG_OK);
    CHECK_EQ_INT(w, 128);
    CHECK_EQ_INT(h, 96);
    /* no pixel inside the frame, or an empty box: refused */
    int32_t none[][4] = { { FW, 0, 10, 10 }, { 0, FH, 10, 10 }, { -50, 0, 50, 10 },
                          { 0, -50, 10, 50 }, { 5, 5, 0, 10 }, { 5, 5, 10, 0 },
                          { 5, 5, -4, 10 }, { 5, 5, 10, -4 }, { 2147483647, 0, 2147483647, 5 } };
    for (size_t i = 0; i < sizeof none / sizeof none[0]; i++) {
        r = req(FW, FH, none[i][0], none[i][1], none[i][2], none[i][3], 0);
        CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q), 0);
    }
}

/* Whatever the producer returns, the consumer's gate takes; and the producer is held to the
 * limits. The worst contents (noise, random black and white) are what make the quality ladder
 * work: at 128 x 128 the first try does not fit and a later one does. */
static void test_gate(void) {
    /* The lowest rung must fit the largest picture of the worst content in the cap, or the
     * ladder could refuse a real thumbnail. IMG_BW makes the largest files (about 5.3 KB at
     * quality 10, 128 x 128 colour, measured with -v) against a cap of 8192. */
    static const img_kind_e worst[] = { IMG_NOISE, IMG_BINARY, IMG_BW };
    for (size_t k = 0; k < sizeof worst / sizeof worst[0]; k++) {
        img_fill(worst[k], g_frame, FW, FH);
        size_t n = jpeg_encode(g_frame, WFS_THUMB_MAX_PX, WFS_THUMB_MAX_PX, FW * 3, WFS_THUMB_Q_MIN,
                               0, g_out, sizeof g_out);
        if (g_verbose) {
            printf("worst kind %d at quality %d: %zu bytes", worst[k], WFS_THUMB_Q_MIN, n);
            putchar(10);
        }
        CHECK(n > 0 && n <= WFS_THUMB_MAX_BYTES);
    }

    static const img_kind_e kinds[] = { IMG_GRADIENT, IMG_SOFT, IMG_BLOCKS, IMG_NOISE, IMG_BINARY,
                                        IMG_BW, IMG_COLOR };
    static const int boxes[][2] = { { 1, 1 }, { 2, 3 }, { 17, 9 }, { 127, 127 }, { 128, 128 },
                                    { 129, 129 }, { 200, 100 }, { 640, 480 }, { 1024, 768 } };
    int ladder_hit[8] = { 0 };
    for (size_t k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {
        img_fill(kinds[k], g_frame, FW, FH);
        for (size_t b = 0; b < sizeof boxes / sizeof boxes[0]; b++) {
            for (int gray = 0; gray <= 1; gray++) {
                thumb_req_t r = req(FW, FH, 0, 0, boxes[b][0], boxes[b][1], gray);
                int q = 0;
                uint32_t w = 0, h = 0;
                size_t n = thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q);
                CHECK(n > 0);
                if (n == 0) continue;
                CHECK(n <= WFS_THUMB_MAX_BYTES);
                CHECK(on_ladder(q));
                CHECK_EQ_INT(props_check_image(g_out, n), 0);
                CHECK_EQ_INT(jpeg_decode(g_out, n, &g_sc, g_dec, sizeof g_dec, &w, &h), JPEG_OK);
                CHECK(w <= WFS_THUMB_MAX_PX && h <= WFS_THUMB_MAX_PX);
                for (int t = 0; t < WFS_THUMB_TRIES; t++) {
                    if (q == rung_quality(t)) ladder_hit[t]++;
                }
                if (gray) {   /* a grey file decodes to R = G = B */
                    int ok = 1;
                    for (size_t i = 0; i < (size_t)w * h; i++) {
                        const uint8_t *d = g_dec + 3 * i;
                        if (d[0] != d[1] || d[0] != d[2]) ok = 0;
                    }
                    CHECK(ok);
                }
            }
        }
    }
    CHECK(ladder_hit[0] > 0);   /* smooth content fits at the first quality */
    CHECK(ladder_hit[1] + ladder_hit[2] + ladder_hit[3] + ladder_hit[4] + ladder_hit[5] > 0);
}

/* The search is bounded and monotonic: a smaller cap never gives a higher quality, every
 * quality it uses is on the ladder, the file never exceeds the cap, and below the smallest file
 * the ladder can make the answer is 0 and not a file over the cap. Walks the cap from 700 to
 * 8192 bytes on noise, and finds the exact edges: the smallest cap that works must be met at
 * the LAST rung (quality 10), one byte less must give 0. */
static void test_ladder(void) {
    thumb_req_t r;
    int last_q = 0, seen[WFS_THUMB_TRIES] = { 0 };
    img_fill(IMG_NOISE, g_frame, FW, FH);
    for (size_t cap = 600; cap <= WFS_THUMB_MAX_BYTES; cap += 61) {
        int q = 0;
        r = req(FW, FH, 0, 0, 128, 128, 0);
        r.max_bytes = cap;
        size_t n = thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q);
        CHECK(n <= cap);
        if (n == 0) continue;   /* too small for any rung */
        CHECK(on_ladder(q));
        CHECK(q >= last_q);     /* a larger cap never gives a lower quality than a smaller one */
        last_q = q;
        for (int t = 0; t < WFS_THUMB_TRIES; t++) {
            if (q == rung_quality(t)) seen[t]++;
        }
    }
    size_t lo = 0, hi = WFS_THUMB_MAX_BYTES;   /* the smallest cap with an answer, by bisection */
    while (lo + 1 < hi) {
        size_t mid = (lo + hi) / 2;
        int q = 0;
        r = req(FW, FH, 0, 0, 128, 128, 0);
        r.max_bytes = mid;
        if (thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q) > 0) hi = mid;
        else lo = mid;
    }
    int q = 0;
    r = req(FW, FH, 0, 0, 128, 128, 0);
    r.max_bytes = hi;
    size_t n = thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q);
    CHECK_EQ_INT(q, WFS_THUMB_Q_MIN);
    CHECK_EQ_INT(n, hi);   /* the file is exactly the cap: nothing smaller was made */
    r.max_bytes = hi - 1;
    CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q), 0);
    if (g_verbose) {
        for (int t = 0; t < WFS_THUMB_TRIES; t++) printf("rung %d seen %d times\n", t, seen[t]);
        printf("smallest cap with an answer: %zu bytes\n", hi);
    }
    for (int t = 2; t < WFS_THUMB_TRIES; t++) CHECK(seen[t] > 0);
}

static void test_bad_arguments(void) {
    thumb_req_t r = req(FW, FH, 0, 0, 100, 100, 0);
    int q = 7;
    img_fill(IMG_GRADIENT, g_frame, FW, FH);
    /* quality_used is optional */
    CHECK(thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, NULL) > 0);
    CHECK_EQ_INT(thumb_encode(NULL, g_work, sizeof g_work, g_out, sizeof g_out, &q), 0);
    CHECK_EQ_INT(thumb_encode(&r, NULL, sizeof g_work, g_out, sizeof g_out, &q), 0);
    CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work, NULL, sizeof g_out, &q), 0);
    CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work, g_out, 0, &q), 0);
    CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work - 1, g_out, sizeof g_out, &q), 0);
    CHECK_EQ_INT(q, 7);   /* a failure leaves *quality_used alone */
    r.rgb = NULL;
    CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q), 0);
    r = req(FW, FH, 0, 0, 100, 100, 0);
    r.stride = FW * 3 - 1;
    CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q), 0);
    r = req(0, FH, 0, 0, 100, 100, 0);
    CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q), 0);
    r = req(FW, 0, 0, 0, 100, 100, 0);
    CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q), 0);
    r = req(JPEG_ENC_MAX_DIM + 1, FH, 0, 0, 100, 100, 0);
    r.stride = (JPEG_ENC_MAX_DIM + 1) * 3;
    CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q), 0);
    r = req(FW, FH, 0, 0, 100, 100, 0);
    r.max_px = 0;
    CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q), 0);
    r = req(FW, FH, 0, 0, 100, 100, 0);
    r.max_bytes = 0;
    CHECK_EQ_INT(thumb_encode(&r, g_work, sizeof g_work, g_out, sizeof g_out, &q), 0);
    /* a smaller max_px than the work buffer was sized for is fine, a larger one is not */
    r = req(FW, FH, 0, 0, 100, 100, 0);
    r.max_px = 32;
    CHECK(thumb_encode(&r, g_work, THUMB_WORK_BYTES(32), g_out, sizeof g_out, &q) > 0);
    CHECK_EQ_INT(thumb_encode(&r, g_work, THUMB_WORK_BYTES(32) - 1, g_out, sizeof g_out, &q), 0);
}

/* out_sz below max_bytes is the cap, and nothing is written past out_sz. */
static void test_out_cap(void) {
    thumb_req_t r = req(FW, FH, 0, 0, 128, 128, 0);
    uint8_t buf[WFS_THUMB_MAX_BYTES + 16];
    int q;
    img_fill(IMG_NOISE, g_frame, FW, FH);
    for (size_t cap = 900; cap <= 4000; cap += 349) {
        memset(buf, 0xA5, sizeof buf);
        size_t n = thumb_encode(&r, g_work, sizeof g_work, buf, cap, &q);
        CHECK(n <= cap);
        int clean = 1;
        for (size_t i = cap; i < sizeof buf; i++) if (buf[i] != 0xA5) clean = 0;
        CHECK(clean);
    }
}

/* A view into a wider frame (the stride is not 3 * w) gives the same bytes as a packed copy. */
static void test_stride(void) {
    enum { PW = 150, PH = 90 };
    static uint8_t packed[PW * PH * 3], out2[WFS_THUMB_MAX_BYTES];
    img_fill(IMG_NOISE, g_frame, FW, FH);
    for (int y = 0; y < PH; y++) {
        memcpy(packed + (size_t)y * PW * 3, g_frame + ((size_t)(y + 7) * FW + 11) * 3, PW * 3);
    }
    thumb_req_t a = req(FW, FH, 11, 7, PW, PH, 0), b = req(PW, PH, 0, 0, PW, PH, 0);
    b.rgb = packed;
    size_t na = thumb_encode(&a, g_work, sizeof g_work, g_out, sizeof g_out, NULL);
    size_t nb = thumb_encode(&b, g_work, sizeof g_work, out2, sizeof out2, NULL);
    CHECK(na > 0);
    CHECK_EQ_INT(na, nb);
    CHECK(memcmp(g_out, out2, na) == 0);
}

int main(int argc, char **argv) {
    g_verbose = argc > 1 && strcmp(argv[1], "-v") == 0;
    test_fit_dims();
    test_shrink_exact();
    test_quadrants();
    test_crop();
    test_gate();
    test_ladder();
    test_bad_arguments();
    test_out_cap();
    test_stride();
    return UT_DONE();
}
