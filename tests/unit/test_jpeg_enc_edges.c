// SOURCES: qnx/eyes/jpeg_enc.c qnx/eyes/jpeg_enc_tab.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c
/* tests/unit/test_jpeg_enc_edges.c -- jpeg_encode at the edges: one pixel, sizes that are not a
 * multiple of the block, flat black and white, the largest side the header can hold, bad
 * arguments, a buffer that is too small, a stride wider than the row. Every encode is read back
 * with the repository's decoder (qnx/eyes/jpeg.c). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../qnx/eyes/jpeg.h"
#include "../../qnx/eyes/jpeg_enc.h"
#include "enc_img.h"
#include "ut.h"

static jpeg_scratch_t g_sc;

static void test_one_pixel(void) {
    static const uint8_t px[3] = { 200, 100, 50 };
    uint8_t out[1024], dec[3];
    uint32_t w = 0, h = 0;
    for (int gray = 0; gray <= 1; gray++) {
        size_t n = jpeg_encode(px, 1, 1, 3, 100, gray, out, sizeof out);
        CHECK(n > 0);
        CHECK_EQ_INT(jpeg_decode(out, n, &g_sc, dec, sizeof dec, &w, &h), JPEG_OK);
        CHECK_EQ_INT(w, 1);
        CHECK_EQ_INT(h, 1);
        if (!gray) {
            CHECK(img_maxdiff(px, dec, 3) <= 2);   /* the colour conversion rounds twice */
        } else {
            uint8_t luma[3];
            img_luma(px, luma, 1, 1);
            CHECK(img_maxdiff(luma, dec, 3) <= 1);
        }
    }
}

/* Every size around the 8 and 16 pixel block edges, grey and colour: it decodes, it has the
 * size that was asked for, and the padding did not drag the picture away. IMG_SOFT is used (a
 * slope of one level per pixel) because a steep image of 2 pixels has chroma that changes at
 * every pixel, which 4:2:0 cannot keep at any quality. Padding by repetition costs next to
 * nothing on it: the lowest PSNR over the 288 cases measures above 45 dB, and the floor is
 * 40 dB. A padding bug (zeros, or the wrong row) puts a dark or bright band in the last block
 * and costs far more than 5 dB. */
static void test_odd_sizes(void) {
    static const int sizes[] = { 1, 2, 7, 8, 9, 15, 16, 17, 23, 31, 33, 50 };
    static uint8_t img[50 * 50 * 3], dec[50 * 50 * 3], ref[50 * 50 * 3], out[1 << 14];
    int n_sizes = (int)(sizeof sizes / sizeof sizes[0]);
    for (int a = 0; a < n_sizes; a++) {
        for (int b = 0; b < n_sizes; b++) {
            int w = sizes[a], h = sizes[b];
            for (int gray = 0; gray <= 1; gray++) {
                uint32_t dw = 0, dh = 0;
                img_fill(IMG_SOFT, img, w, h);
                size_t n = jpeg_encode(img, w, h, w * 3, 90, gray, out, sizeof out);
                int r = n ? jpeg_decode(out, n, &g_sc, dec, sizeof dec, &dw, &dh) : -99;
                CHECK_EQ_INT(r, JPEG_OK);
                if (r != JPEG_OK) continue;
                CHECK_EQ_INT(dw, w);
                CHECK_EQ_INT(dh, h);
                const uint8_t *want = img;
                if (gray) {
                    img_luma(img, ref, w, h);
                    want = ref;
                }
                double pp = img_psnr(want, dec, (size_t)w * (size_t)h * 3u);
                if (pp < 40.0) fprintf(stderr, "w %d h %d gray %d psnr %.2f\n", w, h, gray, pp);
                CHECK(pp >= 40.0);
            }
        }
    }
}

static void test_flat(void) {
    static uint8_t img[32 * 32 * 3], dec[32 * 32 * 3], out[1 << 13];
    static const img_kind_e kinds[] = { IMG_BLACK, IMG_WHITE };
    for (int k = 0; k < 2; k++) {
        for (int gray = 0; gray <= 1; gray++) {
            uint32_t w, h;
            img_fill(kinds[k], img, 32, 32);
            size_t n = jpeg_encode(img, 32, 32, 96, 90, gray, out, sizeof out);
            CHECK(n > 0);
            CHECK_EQ_INT(jpeg_decode(out, n, &g_sc, dec, sizeof dec, &w, &h), JPEG_OK);
            /* the DC step at quality 90 is 3 (luma) and 4 (chroma): a flat picture is within it */
            CHECK(img_maxdiff(img, dec, sizeof dec) <= 2);
            /* all-black costs next to nothing beyond the headers: one DC symbol per block */
            if (kinds[k] == IMG_BLACK && gray) CHECK(n < 800);
        }
    }
}

/* The header holds 16 bits per side: the largest picture is 65535 wide or 65535 high, and one
 * pixel more is refused before anything is written. */
static void test_max_dim(void) {
    static uint8_t dec[65535 * 3 + 16];
    uint8_t *row = malloc(65535u * 3u);
    uint8_t *out = malloc(1u << 20);
    uint32_t w = 0, h = 0;
    CHECK(row != NULL && out != NULL);
    if (!row || !out) {
        free(row);
        free(out);
        return;
    }
    for (int i = 0; i < 65535; i++) {
        row[3 * i] = (uint8_t)(i & 255);
        row[3 * i + 1] = (uint8_t)((i >> 8) * 40);
        row[3 * i + 2] = 90;
    }
    size_t n = jpeg_encode(row, 65535, 1, 65535 * 3, 50, 0, out, 1u << 20);
    CHECK(n > 0);
    CHECK_EQ_INT(jpeg_decode(out, n, &g_sc, dec, sizeof dec, &w, &h), JPEG_OK);
    CHECK_EQ_INT(w, 65535);
    CHECK_EQ_INT(h, 1);
    /* 1 wide, 65535 high: the same bytes read as a column, stride 3 */
    n = jpeg_encode(row, 1, 65535, 3, 50, 1, out, 1u << 20);
    CHECK(n > 0);
    CHECK_EQ_INT(jpeg_peek_size(out, n, &w, &h), JPEG_OK);
    CHECK_EQ_INT(w, 1);
    CHECK_EQ_INT(h, 65535);
    CHECK_EQ_INT(jpeg_encode(row, 65536, 1, 65536 * 3, 50, 0, out, 1u << 20), 0);
    CHECK_EQ_INT(jpeg_encode(row, 1, 65536, 3, 50, 0, out, 1u << 20), 0);
    free(row);
    free(out);
}

static void test_bad_arguments(void) {
    static uint8_t img[8 * 8 * 3], out[4096];
    img_fill(IMG_GRADIENT, img, 8, 8);
    CHECK(jpeg_encode(img, 8, 8, 24, 75, 0, out, sizeof out) > 0);
    CHECK_EQ_INT(jpeg_encode(NULL, 8, 8, 24, 75, 0, out, sizeof out), 0);
    CHECK_EQ_INT(jpeg_encode(img, 8, 8, 24, 75, 0, NULL, sizeof out), 0);
    CHECK_EQ_INT(jpeg_encode(img, 8, 8, 24, 75, 0, out, 0), 0);
    CHECK_EQ_INT(jpeg_encode(img, 0, 8, 24, 75, 0, out, sizeof out), 0);
    CHECK_EQ_INT(jpeg_encode(img, 8, 0, 24, 75, 0, out, sizeof out), 0);
    CHECK_EQ_INT(jpeg_encode(img, -8, 8, 24, 75, 0, out, sizeof out), 0);
    CHECK_EQ_INT(jpeg_encode(img, 8, -8, 24, 75, 0, out, sizeof out), 0);
    CHECK_EQ_INT(jpeg_encode(img, 8, 8, 23, 75, 0, out, sizeof out), 0);   /* stride < 3 * w */
    CHECK_EQ_INT(jpeg_encode(img, 8, 8, -24, 75, 0, out, sizeof out), 0);
    CHECK_EQ_INT(jpeg_encode(img, 8, 8, 24, 0, 0, out, sizeof out), 0);    /* quality 0 */
    CHECK_EQ_INT(jpeg_encode(img, 8, 8, 24, 101, 0, out, sizeof out), 0);
    CHECK_EQ_INT(jpeg_encode(img, 8, 8, 24, -5, 0, out, sizeof out), 0);
    CHECK(jpeg_encode(img, 8, 8, 24, 1, 0, out, sizeof out) > 0);          /* the two limits */
    CHECK(jpeg_encode(img, 8, 8, 24, 100, 0, out, sizeof out) > 0);
}

/* A buffer one byte too small fails, the exact size works, and nothing is written past out_sz
 * (a canary after the buffer is checked for every size tried). */
static void test_no_room(void) {
    static uint8_t img[40 * 24 * 3], full[1 << 14];
    uint8_t buf[(1 << 14) + 16];
    img_fill(IMG_BLOCKS, img, 40, 24);
    for (int gray = 0; gray <= 1; gray++) {
        size_t n = jpeg_encode(img, 40, 24, 120, 60, gray, full, sizeof full);
        CHECK(n > 0);
        for (size_t cap = 1; cap <= n + 1; cap += (cap < 40 ? 1 : 37)) {
            memset(buf, 0xA5, sizeof buf);
            size_t r = jpeg_encode(img, 40, 24, 120, 60, gray, buf, cap);
            CHECK_EQ_INT(r, cap >= n ? n : 0);
            int clean = 1;
            for (size_t i = cap; i < sizeof buf; i++) if (buf[i] != 0xA5) clean = 0;
            CHECK(clean);
            if (r) CHECK(memcmp(buf, full, n) == 0);
        }
        CHECK_EQ_INT(jpeg_encode(img, 40, 24, 120, 60, gray, buf, n), n);
        CHECK_EQ_INT(jpeg_encode(img, 40, 24, 120, 60, gray, buf, n - 1), 0);
    }
}

/* A picture that is a view into a wider one (stride > 3 * w) encodes to the same bytes as a
 * packed copy, and the bytes to the right of the view are never read. */
static void test_stride(void) {
    enum { W = 21, H = 13, PAD = 30 };
    static uint8_t packed[W * H * 3], wide[(W * 3 + PAD) * H], out1[1 << 13], out2[1 << 13];
    img_fill(IMG_NOISE, packed, W, H);
    memset(wide, 0xEE, sizeof wide);
    for (int y = 0; y < H; y++) {
        memcpy(wide + (size_t)y * (W * 3 + PAD), packed + (size_t)y * W * 3, W * 3);
    }
    size_t a = jpeg_encode(packed, W, H, W * 3, 80, 0, out1, sizeof out1);
    size_t b = jpeg_encode(wide, W, H, W * 3 + PAD, 80, 0, out2, sizeof out2);
    CHECK(a > 0);
    CHECK_EQ_INT(a, b);
    CHECK(memcmp(out1, out2, a) == 0);
}

int main(void) {
    test_one_pixel();
    test_odd_sizes();
    test_flat();
    test_max_dim();
    test_bad_arguments();
    test_no_room();
    test_stride();
    return UT_DONE();
}
