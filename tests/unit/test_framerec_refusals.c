// SOURCES: qnx/eyes/framerec.c
/* tests/unit/test_framerec_refusals.c -- what a refused frame record leaves behind (L13 task 7).
 *
 * SEC-87  framerec_parse_header decoded every field into *out and then, on a refusal, returned
 *         the code with the decoded fields still there: color_len 0xFFFFFFFF, a NaN pose. A
 *         caller that ignored the code read them. Every refusal, from either entry point, must
 *         leave *out all zero: the whole struct, padding included, tested byte for byte against
 *         zero from a struct that started as junk.
 * SEC-90  FRAMEREC_MAX_RECORD_BYTES is the most a record can hold: header + a JPEG as big as
 *         the raw RGB image + raw 16-bit depth, 1536104 at 640 x 480. No accepted total_len may
 *         be above it, and the largest legal record is exactly it.
 * SEC-92  (the part that is safe to add) a focal length outside WFS_FRAME_FOCAL_MIN_PX ..
 *         WFS_FRAME_FOCAL_MAX_PX is refused at the link, as frame_find_objects does downstream. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/framerec.h"
#include "ut.h"

#define HDR   FRAMEREC_HDR_BYTES
#define DEPTH ((uint32_t)WFS_CAM_W * WFS_CAM_H * 2u)

enum { O_MAGIC = 0, O_VER = 4, O_ENC = 6, O_W = 8, O_H = 10, O_SEQ = 12, O_T = 16, O_CL = 24,
       O_DL = 28, O_FX = 32, O_FY = 36, O_CX = 40, O_CY = 44, O_P = 48, O_Q = 72 };

static void put(uint8_t *p, uint64_t v, int n) {
    for (int i = 0; i < n; i++) {
        p[i] = (uint8_t)(v >> (8 * i));
    }
}

static void putf(uint8_t *p, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    put(p, u, 4);
}

static void putd(uint8_t *p, double d) {
    uint64_t u;
    memcpy(&u, &d, 8);
    put(p, u, 8);
}

/* A header the parser accepts: the plant's encoding, a 100-byte JPEG, a unit quaternion. */
static void good_hdr(uint8_t *h) {
    memset(h, 0, HDR);
    put(h + O_MAGIC, WFS_FRAME_MAGIC, 4);
    put(h + O_VER, 1, 2);
    put(h + O_ENC, WFS_FRAME_ENC_JPEG | WFS_FRAME_ENC_DEPTH_RAW16, 2);
    put(h + O_W, WFS_CAM_W, 2);
    put(h + O_H, WFS_CAM_H, 2);
    put(h + O_SEQ, 7, 4);
    put(h + O_T, 123456789u, 8);
    put(h + O_CL, 100, 4);
    put(h + O_DL, DEPTH, 4);
    putf(h + O_FX, 570.0f);
    putf(h + O_FY, 570.0f);
    putf(h + O_CX, 319.5f);
    putf(h + O_CY, 239.5f);
    putd(h + O_P, 0.35);
    putd(h + O_P + 8, -0.12);
    putd(h + O_P + 16, 0.85);
    putd(h + O_Q, 0.5);
    putd(h + O_Q + 8, 0.5);
    putd(h + O_Q + 16, -0.5);
    putd(h + O_Q + 24, 0.5);
}

/* The whole struct, byte for byte, is zero. */
static int all_zero(const framerec_t *r) {
    static const framerec_t zero;       /* static storage: every byte zero */
    return memcmp(r, &zero, sizeof zero) == 0;
}

/* Starts *out as junk, so that a field the parser never writes shows up as non-zero. */
static void junk(framerec_t *r) {
    memset(r, 0xA5, sizeof *r);
}

static uint8_t g_h[HDR];
static uint8_t g_rec[HDR + 100 + DEPTH + 1];

/* One refusal through the header parser: the code, and an all-zero *out. */
static void refused(const char *what, int want) {
    framerec_t r;
    junk(&r);
    const int rc = framerec_parse_header(g_h, HDR, &r);
    if (rc != want || !all_zero(&r)) {
        printf("framerec refusal %s: rc %d (want %d), out %s\n", what, rc, want,
               all_zero(&r) ? "zero" : "NOT ZERO");
    }
    CHECK_EQ_INT(rc, want);
    CHECK(all_zero(&r));
}

static void test_header_refusals(void) {
    good_hdr(g_h);
    framerec_t r;
    junk(&r);
    CHECK_EQ_INT(framerec_parse_header(g_h, HDR, &r), FRAMEREC_OK);
    CHECK(!all_zero(&r));                                  /* a good header does fill it */
    CHECK_EQ_INT((long long)r.total_len, (long long)(HDR + 100 + DEPTH));

    good_hdr(g_h); put(g_h + O_MAGIC, 0, 4);          refused("magic", FRAMEREC_E_MAGIC);
    good_hdr(g_h); put(g_h + O_VER, 2, 2);            refused("version", FRAMEREC_E_VERSION);
    good_hdr(g_h); put(g_h + O_ENC, 3, 2);            refused("encoding", FRAMEREC_E_ENCODING);
    good_hdr(g_h); put(g_h + O_W, 641, 2);            refused("width", FRAMEREC_E_DIMS);
    good_hdr(g_h); put(g_h + O_H, 0, 2);              refused("height", FRAMEREC_E_DIMS);
    good_hdr(g_h); put(g_h + O_T, UINT64_MAX, 8);     refused("time", FRAMEREC_E_TIME);
    good_hdr(g_h); put(g_h + O_CL, 0, 4);             refused("color 0", FRAMEREC_E_COLOR_LEN);
    good_hdr(g_h); put(g_h + O_CL, FRAMEREC_MAX_JPEG_BYTES + 1, 4);
    refused("color over", FRAMEREC_E_COLOR_LEN);
    good_hdr(g_h); put(g_h + O_DL, 0, 4);             refused("depth 0", FRAMEREC_E_DEPTH_LEN);
    good_hdr(g_h); put(g_h + O_DL, DEPTH + 2, 4);     refused("depth over", FRAMEREC_E_DEPTH_LEN);
    good_hdr(g_h); putf(g_h + O_FX, NAN);             refused("fx nan", FRAMEREC_E_FLOAT);
    good_hdr(g_h); putf(g_h + O_FY, -1.0f);           refused("fy neg", FRAMEREC_E_FLOAT);
    good_hdr(g_h); putf(g_h + O_CX, INFINITY);        refused("cx inf", FRAMEREC_E_FLOAT);
    good_hdr(g_h); putf(g_h + O_CY, NAN);             refused("cy nan", FRAMEREC_E_FLOAT);
    good_hdr(g_h); putd(g_h + O_P + 8, NAN);          refused("pose nan", FRAMEREC_E_FLOAT);
    good_hdr(g_h); putd(g_h + O_Q, 0.7);              refused("quat norm", FRAMEREC_E_FLOAT);
}

/* L13's repro: a refusal with the worst fields in it. Before: color_len 0xFFFFFFFF and a NaN
 * pose handed back with the code. */
static void test_repro(void) {
    good_hdr(g_h);
    put(g_h + O_CL, 0xFFFFFFFFu, 4);
    putd(g_h + O_P, NAN);
    refused("repro 1 color_len 0xFFFFFFFF + NaN pose", FRAMEREC_E_COLOR_LEN);
    good_hdr(g_h);
    putd(g_h + O_P, NAN);
    refused("repro 2 NaN pose", FRAMEREC_E_FLOAT);
}

static void test_args_and_short(void) {
    framerec_t r;
    good_hdr(g_h);
    junk(&r);
    CHECK_EQ_INT(framerec_parse_header(NULL, HDR, &r), FRAMEREC_E_ARG);
    CHECK(all_zero(&r));
    junk(&r);
    CHECK_EQ_INT(framerec_parse(NULL, HDR, &r), FRAMEREC_E_ARG);
    CHECK(all_zero(&r));
    CHECK_EQ_INT(framerec_parse_header(g_h, HDR, NULL), FRAMEREC_E_ARG);
    CHECK_EQ_INT(framerec_parse(g_h, HDR, NULL), FRAMEREC_E_ARG);
    for (size_t n = 0; n < HDR; n += 13) {                  /* too few bytes for a header */
        junk(&r);
        CHECK_EQ_INT(framerec_parse_header(g_h, n, &r), FRAMEREC_E_SHORT);
        CHECK(all_zero(&r));
        junk(&r);
        CHECK_EQ_INT(framerec_parse(g_h, n, &r), FRAMEREC_E_SHORT);
        CHECK(all_zero(&r));
    }
}

/* framerec_parse: a good header on a record of the wrong length is also a refusal. */
static void test_record_length(void) {
    framerec_t r;
    good_hdr(g_rec);
    const size_t total = HDR + 100 + DEPTH;
    junk(&r);
    CHECK_EQ_INT(framerec_parse(g_rec, total, &r), FRAMEREC_OK);
    CHECK(!all_zero(&r));
    junk(&r);
    CHECK_EQ_INT(framerec_parse(g_rec, total - 1, &r), FRAMEREC_E_SHORT);
    CHECK(all_zero(&r));
    junk(&r);
    CHECK_EQ_INT(framerec_parse(g_rec, HDR, &r), FRAMEREC_E_SHORT);
    CHECK(all_zero(&r));
    junk(&r);
    CHECK_EQ_INT(framerec_parse(g_rec, total + 1, &r), FRAMEREC_E_TRAILING);
    CHECK(all_zero(&r));
}

/* SEC-90 */
static void test_max_record(void) {
    CHECK_EQ_INT((long long)FRAMEREC_MAX_RECORD_BYTES,
                 (long long)(HDR + (size_t)WFS_CAM_W * WFS_CAM_H * 3 +
                             (size_t)WFS_CAM_W * WFS_CAM_H * 2));
    if (WFS_CAM_W == 640 && WFS_CAM_H == 480) {
        CHECK_EQ_INT((long long)FRAMEREC_MAX_RECORD_BYTES, 1536104);
    }
    const uint32_t cl[] = { 1, 100, 4096, FRAMEREC_MAX_JPEG_BYTES - 1, FRAMEREC_MAX_JPEG_BYTES,
                            FRAMEREC_MAX_JPEG_BYTES + 1, 0x7FFFFFFFu, 0xFFFFFFFFu };
    const uint32_t enc[] = { WFS_FRAME_ENC_JPEG | WFS_FRAME_ENC_DEPTH_RAW16, WFS_FRAME_ENC_JPEG };
    int accepted = 0, largest_seen = 0;
    for (size_t e = 0; e < 2; e++) {
        for (size_t i = 0; i < sizeof cl / sizeof cl[0]; i++) {
            framerec_t r;
            good_hdr(g_h);
            put(g_h + O_ENC, enc[e], 2);
            put(g_h + O_CL, cl[i], 4);
            put(g_h + O_DL, e == 0 ? DEPTH : 0, 4);
            const int rc = framerec_parse_header(g_h, HDR, &r);
            if (rc == FRAMEREC_OK) {
                accepted++;
                CHECK(r.total_len <= FRAMEREC_MAX_RECORD_BYTES);
                largest_seen |= r.total_len == FRAMEREC_MAX_RECORD_BYTES;
            } else {
                CHECK(all_zero(&r));
            }
            CHECK_EQ_INT(rc == FRAMEREC_OK, cl[i] <= FRAMEREC_MAX_JPEG_BYTES);
        }
    }
    CHECK_EQ_INT(accepted, 10);      /* five lengths up to the bound, in each of two encodings */
    CHECK(largest_seen);                       /* the biggest legal record is exactly the bound */
}

/* SEC-92, the focal part */
static void test_focal(void) {
    const struct { float f; int ok; } c[] = {
        { 570.0f, 1 }, { (float)WFS_FRAME_FOCAL_MIN_PX, 1 }, { (float)WFS_FRAME_FOCAL_MAX_PX, 1 },
        { 9.99f, 0 }, { 20001.0f, 0 }, { 4e-7f, 0 }, { 1e30f, 0 }, { 0.0f, 0 },
    };
    for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
        for (int axis = 0; axis < 2; axis++) {
            framerec_t r;
            good_hdr(g_h);
            putf(g_h + (axis ? O_FY : O_FX), c[i].f);
            const int rc = framerec_parse_header(g_h, HDR, &r);
            CHECK_EQ_INT(rc, c[i].ok ? FRAMEREC_OK : FRAMEREC_E_FLOAT);
            CHECK_EQ_INT(all_zero(&r), !c[i].ok);
        }
    }
}

int main(void) {
    test_header_refusals();
    test_repro();
    test_args_and_short();
    test_record_length();
    test_max_record();
    test_focal();
    return UT_DONE();
}
