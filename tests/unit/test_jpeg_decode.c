// SOURCES: qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c
/* tests/unit/test_jpeg_decode.c -- the baseline JPEG decoder against Pillow (libjpeg-turbo).
 *
 * jpeg_cases.gen.h holds JPEG files Pillow wrote and the pixels Pillow decodes from them. Every
 * case is decoded here and compared sample by sample. The cases fall in classes, and each class
 * has ONE tolerance, set from a measurement of that class and not changed since:
 *
 *   EXACT   grey and 4:4:4. Nothing is upsampled, the inverse DCT and the colour conversion
 *           are libjpeg's own integer ones, so the decode must match bit for bit.
 *   SMOOTH  4:2:2 and 4:2:0 on smooth content, quality 50 and up. libjpeg-turbo interpolates the
 *           chroma ("fancy upsampling"), this decoder replicates it, so the two differ by the
 *           chroma gradient over half a pixel, scaled by the 1.40 and 1.77 colour factors.
 *   LOWQ    the same at quality 10. Chroma blocks are coarsely quantised, so neighbouring blocks
 *           differ by large steps and interpolation across the block edge matters more.
 *   EDGE    the 640 x 480 render-like image: 4:2:0 with hard colour edges. At an edge the
 *           interpolated value and the replicated one can differ by a large part of the step,
 *           so the maximum is large; the mean says how rare that is.
 *
 * The luma channel is the same in both decoders, so these tolerances bound the chroma method
 * only. Run with -v to print every case's maximum and mean difference per channel and the
 * decode time of the 640 x 480 case (host time, not a QNX number). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../qnx/eyes/jpeg.h"
#include "jpeg_cases.gen.h"
#include "ut.h"

#define CANARY      0xA5
#define CANARY_N    64
#define MAX_JPEG    65536u
#define MAX_RGB     (640u * 480u * 3u)

/* Tolerance per class (index = JC_CLS_*): the largest absolute difference allowed in any channel,
 * and the largest mean absolute difference allowed over a case. Set once, on 2026-12-09, from the
 * first run of this decoder against these files (run with -v): the class maximum, and the class
 * maximum of the mean rounded up to 0.1. Why they are not zero is in the comment at the top; why
 * they are small is that replication and interpolation of a smooth chroma plane differ by a
 * fraction of one chroma step. The decoder is all integer, so every platform reproduces them. */
static const int TOL_MAX[4] = {0, 6, 9, 26};
static const double TOL_MEAN[4] = {0.0, 1.4, 2.0, 0.4};

static uint8_t g_jpeg[MAX_JPEG];
static uint8_t g_exp[MAX_RGB];
static uint8_t g_rgb[MAX_RGB + CANARY_N];
static jpeg_scratch_t g_scratch;

static int g_verbose;

static void run_case(const jc_case_t *c) {
    const size_t jn = jc_unhex(c->jpeg_hex, g_jpeg, sizeof g_jpeg);
    const size_t en = jc_unhex(c->rgb_hex, g_exp, sizeof g_exp);
    const unsigned sw = (c->w + c->step - 1) / c->step, sh = (c->h + c->step - 1) / c->step;
    CHECK_EQ_INT((long long)en, (long long)sw * sh * 3);

    uint32_t pw = 0, ph = 0;
    CHECK_EQ_INT(jpeg_peek_size(g_jpeg, jn, &pw, &ph), JPEG_OK);
    CHECK_EQ_INT(pw, c->w);
    CHECK_EQ_INT(ph, c->h);

    const size_t cap = (size_t)c->w * c->h * 3;
    memset(g_rgb, CANARY, sizeof g_rgb);
    uint32_t w = 0, h = 0;
    const int rc = jpeg_decode(g_jpeg, jn, &g_scratch, g_rgb, cap, &w, &h);
    CHECK_EQ_INT(rc, JPEG_OK);
    CHECK_EQ_INT(w, c->w);
    CHECK_EQ_INT(h, c->h);
    int canary_ok = 1;
    for (size_t i = 0; i < CANARY_N; i++) {
        canary_ok &= g_rgb[cap + i] == CANARY;
    }
    CHECK(canary_ok);       /* nothing written past the end of the output buffer */
    if (rc != JPEG_OK) {
        return;
    }

    int maxd[3] = {0, 0, 0};
    double sum[3] = {0, 0, 0};
    for (unsigned sy = 0; sy < sh; sy++) {
        for (unsigned sx = 0; sx < sw; sx++) {
            const uint8_t *got = g_rgb + ((size_t)sy * c->step * c->w + (size_t)sx * c->step) * 3;
            const uint8_t *want = g_exp + ((size_t)sy * sw + sx) * 3;
            for (int ch = 0; ch < 3; ch++) {
                const int d = abs((int)got[ch] - (int)want[ch]);
                maxd[ch] = d > maxd[ch] ? d : maxd[ch];
                sum[ch] += d;
            }
        }
    }
    const double npx = (double)sw * sh;
    int worst = 0;
    double worst_mean = 0;
    for (int ch = 0; ch < 3; ch++) {
        worst = maxd[ch] > worst ? maxd[ch] : worst;
        worst_mean = sum[ch] / npx > worst_mean ? sum[ch] / npx : worst_mean;
    }
    if (g_verbose) {
        printf("%-24s %-6s max R%3d G%3d B%3d   mean R%.3f G%.3f B%.3f\n", c->name,
               c->cls == JC_CLS_EXACT ? "EXACT" : c->cls == JC_CLS_SMOOTH ? "SMOOTH"
               : c->cls == JC_CLS_LOWQ ? "LOWQ" : "EDGE", maxd[0], maxd[1], maxd[2],
               sum[0] / npx, sum[1] / npx, sum[2] / npx);
    }
    if (worst > TOL_MAX[c->cls] || worst_mean > TOL_MEAN[c->cls]) {
        fprintf(stderr, "%s: max %d (tol %d), mean %.3f (tol %.3f)\n", c->name, worst,
                TOL_MAX[c->cls], worst_mean, TOL_MEAN[c->cls]);
    }
    CHECK(worst <= TOL_MAX[c->cls]);
    CHECK(worst_mean <= TOL_MEAN[c->cls]);
}

static void time_big(void) {
    const jc_case_t *big = NULL;
    for (int i = 0; i < JC_NCASES; i++) {
        if (strcmp(JC_CASES[i].name, "420_q85_640x480") == 0) {
            big = &JC_CASES[i];
        }
    }
    CHECK(big != NULL);
    if (!big) {
        return;
    }
    const size_t jn = jc_unhex(big->jpeg_hex, g_jpeg, sizeof g_jpeg);
    uint32_t w, h;
    enum { REPS = 100 };
    const clock_t t0 = clock();
    for (int i = 0; i < REPS; i++) {
        if (jpeg_decode(g_jpeg, jn, &g_scratch, g_rgb, MAX_RGB, &w, &h) != JPEG_OK) {
            break;
        }
    }
    const double ms = 1000.0 * (double)(clock() - t0) / CLOCKS_PER_SEC / REPS;
    printf("decode 640x480 4:2:0 q85 (%zu bytes): %.2f ms per frame, host only, %d frames\n",
           jn, ms, (int)REPS);
}

int main(int argc, char **argv) {
    g_verbose = argc > 1 && strcmp(argv[1], "-v") == 0;
    for (int i = 0; i < JC_NCASES; i++) {
        run_case(&JC_CASES[i]);
    }
    if (g_verbose) {
        time_big();
    }
    return UT_DONE();
}
