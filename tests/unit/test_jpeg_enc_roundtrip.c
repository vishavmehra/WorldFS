// SOURCES: qnx/eyes/jpeg_enc.c qnx/eyes/jpeg_enc_tab.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c
/* tests/unit/test_jpeg_enc_roundtrip.c -- the baseline JPEG encoder, checked by decoding what it
 * writes with the repository's own decoder (qnx/eyes/jpeg.c) and measuring the error.
 *
 * Two kinds of threshold, both justified here and not tuned afterwards:
 *
 *  1. GREY, a bound that follows from the standard and holds for ANY content. The 8 x 8 DCT is
 *     orthonormal, so the squared error of a block in samples equals the squared error of its
 *     coefficients. Rounding to the nearest step q leaves at most q / 2 on each, so the root mean
 *     square error of a grey image whose sides are multiples of 8 is at most
 *         sqrt(mean(q_k^2)) / 2
 *     with q_k the 64 quantisation steps the DECODER read from the file (so the encoder's table
 *     scaling is not trusted here). Clamping to 0..255 only moves a sample toward the original.
 *     Three slack terms are added in RMS, as the triangle inequality allows: 0.5 for the output
 *     rounding, 0.5 for the decoder's integer inverse DCT, 0.5 for the expected image being the
 *     rounded luma. The bound is loose at low quality (it assumes the worst rounding of every
 *     coefficient) and tight near quality 100.
 *
 *  2. COLOUR 4:2:0, measured floors. The conversion to YCbCr, the 2 x 2 chroma mean and the
 *     decoder's chroma replication all lose information that depends on the picture, so there is
 *     no content-free bound. The floors below were read from this test's own -v output on the
 *     development host (gcc, -O2) and set 3 dB lower, enough to survive another compiler's float
 *     contraction. Measured values are printed next to each floor with -v.
 *
 * On top of those: more quality never gives a worse picture or a smaller file, the output is
 * byte for byte the same on a second run, and the file starts with SOI, ends with EOI and holds
 * no unstuffed 0xFF in its entropy data. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/jpeg.h"
#include "../../qnx/eyes/jpeg_enc.h"
#include "enc_img.h"
#include "ut.h"

#define DIM 64
#define NPIX (DIM * DIM)

static jpeg_scratch_t g_sc;
static uint8_t g_img[NPIX * 3], g_dec[NPIX * 3], g_ref[NPIX * 3], g_out[1 << 16], g_out2[1 << 16];
static int g_verbose;

/* Encodes g_img, decodes into g_dec. Returns the file size, 0 when anything refused. */
static size_t roundtrip(int q, int gray, uint8_t *out) {
    size_t n = jpeg_encode(g_img, DIM, DIM, DIM * 3, q, gray, out, sizeof g_out);
    uint32_t w = 0, h = 0;
    CHECK(n > 0);
    if (n == 0) return 0;
    int r = jpeg_decode(out, n, &g_sc, g_dec, sizeof g_dec, &w, &h);
    CHECK_EQ_INT(r, JPEG_OK);
    CHECK_EQ_INT(w, DIM);
    CHECK_EQ_INT(h, DIM);
    return r == JPEG_OK ? n : 0;
}

static double qt_rms(const jpeg_scratch_t *s) {
    double sum = 0.0;
    for (int k = 0; k < 64; k++) sum += (double)s->qt[0][k] * (double)s->qt[0][k];
    return sqrt(sum / 64.0);
}

/* Offset of the first byte after the SOS header, or 0 if the file has no scan. */
static size_t scan_start(const uint8_t *f, size_t n) {
    size_t i = 2;
    while (i + 3 < n) {
        size_t len = ((size_t)f[i + 2] << 8) | f[i + 3];
        if (f[i + 1] == 0xDA) return i + 2 + len;
        i += 2 + len;
    }
    return 0;
}

/* A file is SOI ... EOI, and after the SOS header every 0xFF is followed by 0x00 until the EOI. */
static void check_structure(const uint8_t *f, size_t n) {
    size_t i = scan_start(f, n);
    int stray = 0;
    CHECK(n > 4 && f[0] == 0xFF && f[1] == 0xD8 && f[n - 2] == 0xFF && f[n - 1] == 0xD9);
    CHECK(i > 0);
    for (; i > 0 && i + 2 < n; i++) {   /* entropy data, up to but not including the EOI */
        if (f[i] == 0xFF && f[i + 1] != 0x00) stray++;
        else if (f[i] == 0xFF) i++;     /* skip the stuffed zero */
    }
    CHECK_EQ_INT(stray, 0);
}

static void test_grey_bound(void) {
    static const img_kind_e kinds[] = { IMG_GRADIENT, IMG_BLOCKS, IMG_NOISE, IMG_COLOR };
    static const int qs[] = { 1, 10, 25, 50, 75, 90, 100 };
    for (size_t k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {
        img_fill(kinds[k], g_img, DIM, DIM);
        img_luma(g_img, g_ref, DIM, DIM);
        for (size_t qi = 0; qi < sizeof qs / sizeof qs[0]; qi++) {
            if (roundtrip(qs[qi], 1, g_out) == 0) continue;
            double rms = sqrt(img_mse(g_ref, g_dec, sizeof g_dec));
            double bound = qt_rms(&g_sc) / 2.0 + 1.5;
            if (g_verbose) {
                printf("grey kind %d q %3d: rms %.3f  bound %.3f\n", kinds[k], qs[qi], rms, bound);
            }
            CHECK(rms <= bound);
            /* grey decodes to R = G = B */
            int grey_ok = 1;
            for (size_t i = 0; i < NPIX; i++) {
                const uint8_t *d = g_dec + 3 * i;
                if (d[0] != d[1] || d[0] != d[2]) grey_ok = 0;
            }
            CHECK(grey_ok);
        }
    }
}

typedef struct {
    img_kind_e kind;
    int q;
    double floor_db;   /* measured on the host minus 3 dB; see the header comment */
} floor_t;

/* A flat colour must come back within one level per channel (48 dB), which is what the colour
 * conversion's rounding allows: that floor is a derivation, the others are measured. White noise
 * is not listed: its chroma changes at every pixel, the 2 x 2 chroma mean destroys most of it
 * (13 dB measured at quality 100), and that is the format, not a defect. Its luma is checked
 * apart below. */
static const floor_t FLOORS[] = {
    { IMG_GRADIENT, 50, 36.5 }, { IMG_GRADIENT, 75, 38.0 }, { IMG_GRADIENT, 90, 41.5 },
    { IMG_GRADIENT, 100, 42.0 },
    { IMG_BLOCKS, 75, 24.5 }, { IMG_BLOCKS, 100, 47.0 },
    { IMG_COLOR, 50, 42.5 }, { IMG_COLOR, 100, 48.0 },
};

static void test_colour_floors(void) {
    for (size_t i = 0; i < sizeof FLOORS / sizeof FLOORS[0]; i++) {
        img_fill(FLOORS[i].kind, g_img, DIM, DIM);
        if (roundtrip(FLOORS[i].q, 0, g_out) == 0) continue;
        double p = img_psnr(g_img, g_dec, sizeof g_dec);
        if (g_verbose) printf("colour kind %d q %3d: psnr %.2f dB  floor %.2f dB\n",
                              FLOORS[i].kind, FLOORS[i].q, p, FLOORS[i].floor_db);
        CHECK(p >= FLOORS[i].floor_db);
    }
}

/* The luma channel is not subsampled, so the luma of a colour decode follows the grey bound's
 * rule: at quality 100 the steps are 1 and the luma error is about one level. Measured luma RMS
 * at quality 100 on noise is printed with -v (1.05 on the host). The 2.5 limit is the grey bound
 * at that quality (steps of 1: 0.5, plus the slacks: 1.5) plus 0.5 for the decoder rounding R, G
 * and B before the luma is taken again. */
static void test_colour_luma(void) {
    static uint8_t lo[NPIX * 3], ld[NPIX * 3];
    img_fill(IMG_NOISE, g_img, DIM, DIM);
    if (roundtrip(100, 0, g_out) == 0) return;
    img_luma(g_img, lo, DIM, DIM);
    img_luma(g_dec, ld, DIM, DIM);
    double rms = sqrt(img_mse(lo, ld, sizeof lo));
    if (g_verbose) printf("colour noise q 100: luma rms %.3f\n", rms);
    CHECK(rms <= 2.5);
}

/* The tables are well formed: the code counts add up to the symbols, the decoder's own table
 * builder accepts each one (it refuses an over-subscribed set), no symbol appears twice, and the
 * zigzag order is a permutation of 0..63 that starts 0, 1, 8. */
static void test_tables(void) {
    for (int t = 0; t < 4; t++) {
        const jpeg_enc_spec_t *sp = &jpeg_enc_spec[t];
        jpeg_huff_t h;
        unsigned sum = 0;
        int seen[256] = { 0 }, dup = 0;
        for (int i = 0; i < 16; i++) sum += sp->bits[i];
        CHECK_EQ_INT(sum, sp->n);
        CHECK_EQ_INT(jpeg_huff_build(&h, sp->bits, sp->vals, sp->n), JPEG_OK);
        for (unsigned i = 0; i < sp->n; i++) dup += seen[sp->vals[i]]++;
        CHECK_EQ_INT(dup, 0);
    }
    CHECK_EQ_INT(jpeg_enc_spec[JPEG_ENC_DC_LUMA].n, 12);
    CHECK_EQ_INT(jpeg_enc_spec[JPEG_ENC_AC_LUMA].n, 162);
    int used[64] = { 0 }, bad = 0;
    for (int k = 0; k < 64; k++) {
        if (jpeg_enc_zigzag[k] > 63 || used[jpeg_enc_zigzag[k]]++) bad++;
    }
    CHECK_EQ_INT(bad, 0);
    CHECK(jpeg_enc_zigzag[0] == 0 && jpeg_enc_zigzag[1] == 1 && jpeg_enc_zigzag[2] == 8);
    CHECK(jpeg_enc_qt_luma[0] == 16 && jpeg_enc_qt_luma[63] == 99);
    CHECK(jpeg_enc_qt_chroma[0] == 17 && jpeg_enc_qt_chroma[63] == 99);
}

/* Known answers. For a FLAT picture every step of the encoder is exact arithmetic (only the DC
 * coefficient is non-zero), so the entropy-coded scan is the same on every compiler. The six
 * scans below are what libjpeg-turbo writes for the same flat pictures (Pillow 12.3.0, quality
 * as listed, 4:2:0 for colour): the standard Huffman codes, the DC difference coding, the end
 * of block, the padding with ones and the 0xFF 0x00 stuffing (the last case) all have to be
 * right for the bytes to match. They were produced once and are pasted here; the test does not
 * need Pillow. Headers are not compared byte for byte: libjpeg writes each Huffman table as its
 * own segment and this encoder writes them in one, which is equally valid. */
typedef struct {
    int w, h, q, gray;
    uint8_t r, g, b;
    const char *scan;   /* hex: everything after the SOS header, EOI included */
} golden_t;

static const golden_t GOLDEN[] = {
    { 16, 16, 75, 1, 200, 200, 200, "f48a28a2bfffd9" },
    { 8, 8, 50, 1, 128, 128, 128, "2bffd9" },
    { 16, 16, 75, 0, 200, 100, 50, "8e8a28af9a3ec0ffd9" },
    { 24, 8, 90, 0, 0, 0, 0, "fcaaa28a2800a28a2803ffd9" },
    { 17, 9, 60, 0, 255, 255, 255, "f4ea28a2800a28a2803fffd9" },
    { 8, 8, 100, 1, 0, 0, 0, "ff003ffaffd9" },
};

static size_t unhex(const char *h, uint8_t *out) {
    size_t n = 0;
    for (; h[0] && h[1]; h += 2) {
        unsigned v;
        sscanf(h, "%2x", &v);
        out[n++] = (uint8_t)v;
    }
    return n;
}

static void test_golden_scans(void) {
    static uint8_t img[24 * 16 * 3], out[4096];
    uint8_t want[64];
    for (size_t k = 0; k < sizeof GOLDEN / sizeof GOLDEN[0]; k++) {
        const golden_t *g = &GOLDEN[k];
        for (int i = 0; i < g->w * g->h; i++) {
            img[3 * i] = g->r;
            img[3 * i + 1] = g->g;
            img[3 * i + 2] = g->b;
        }
        size_t n = jpeg_encode(img, g->w, g->h, g->w * 3, g->q, g->gray, out, sizeof out);
        size_t wn = unhex(g->scan, want);
        size_t i = scan_start(out, n);
        CHECK(n > 0 && i > 0);
        CHECK_EQ_INT(n - i, wn);
        CHECK(n - i == wn && memcmp(out + i, want, wn) == 0);
    }
}

static void test_monotonic_and_stable(void) {
    static const img_kind_e kinds[] = { IMG_GRADIENT, IMG_BLOCKS, IMG_NOISE };
    for (size_t k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {
        for (int gray = 0; gray <= 1; gray++) {
            double last_p = -1.0;
            size_t last_n = 0;
            img_fill(kinds[k], g_img, DIM, DIM);
            for (int q = 10; q <= 100; q += 30) {
                size_t n = roundtrip(q, gray, g_out);
                if (n == 0) continue;
                const uint8_t *cmp = g_img;
                if (gray) { img_luma(g_img, g_ref, DIM, DIM); cmp = g_ref; }
                double p = img_psnr(cmp, g_dec, sizeof g_dec);
                CHECK(p >= last_p);
                CHECK(n >= last_n);
                last_p = p;
                last_n = n;
                check_structure(g_out, n);
                size_t n2 = jpeg_encode(g_img, DIM, DIM, DIM * 3, q, gray, g_out2, sizeof g_out2);
                CHECK_EQ_INT(n2, n);
                CHECK(memcmp(g_out, g_out2, n) == 0);
            }
        }
    }
}

int main(int argc, char **argv) {
    g_verbose = argc > 1 && strcmp(argv[1], "-v") == 0;
    test_tables();
    test_grey_bound();
    test_colour_floors();
    test_colour_luma();
    test_golden_scans();
    test_monotonic_and_stable();
    return UT_DONE();
}
