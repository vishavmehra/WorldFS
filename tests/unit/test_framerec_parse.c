// SOURCES: qnx/eyes/framerec.c
/* tests/unit/test_framerec_parse.c -- the frame-record parser.
 *
 * Known answer: the 104-byte header in jpeg_cases.gen.h was packed by Python with the format
 * string camera.py uses ('<IHHHHIQII4f7d'), so field order, widths and byte order are checked
 * against the sender, not against this parser's own idea of them. The record is that header,
 * the JPEG of the 640 x 480 case, and a depth section the test fills itself.
 *
 * Then: named corruptions of every header field with the exact code each must give, a sweep of
 * every header byte under three bit patterns, and lengths off by one. A second record is built
 * by an independent writer in this file, with values chosen to expose a wrong byte order.
 * The same checks run on a JPEG-only record (a real camera: encoding JPEG, depth_len 0). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/framerec.h"
#include "jpeg_cases.gen.h"
#include "ut.h"

#define HDR   FRAMEREC_HDR_BYTES
#define MAXJ  65536u
#define DEPTH (640u * 480u * 2u)

static uint8_t g_jpeg[MAXJ];
static uint8_t g_rec[HDR + MAXJ + DEPTH];    /* the golden record */
static uint8_t g_mut[HDR + MAXJ + DEPTH];    /* a corrupted copy */
static size_t g_jpeg_len, g_rec_len;

/* ---- An independent writer: little-endian by shifts, doubles and floats by memcpy ------------ */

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

/* Header offsets of '<IHHHHIQII4f7d'. */
enum { O_MAGIC = 0, O_VER = 4, O_ENC = 6, O_W = 8, O_H = 10, O_SEQ = 12, O_T = 16, O_CL = 24,
       O_DL = 28, O_FX = 32, O_FY = 36, O_CX = 40, O_CY = 44, O_P = 48, O_Q = 72 };

static void write_hdr(uint8_t *h, uint32_t clen) {
    memset(h, 0, HDR);
    put(h + O_MAGIC, 0x46534657u, 4);
    put(h + O_VER, 1, 2);
    put(h + O_ENC, 5, 2);
    put(h + O_W, 640, 2);
    put(h + O_H, 480, 2);
    put(h + O_SEQ, 0x01020304u, 4);
    put(h + O_T, 0x0102030405060708ull, 8);
    put(h + O_CL, clen, 4);
    put(h + O_DL, DEPTH, 4);
    putf(h + O_FX, 579.25f);
    putf(h + O_FY, 580.5f);
    putf(h + O_CX, 319.5f);
    putf(h + O_CY, -239.5f);
    putd(h + O_P, 1.5);
    putd(h + O_P + 8, -0.25);
    putd(h + O_P + 16, 1024.0);
    putd(h + O_Q, 0.5);
    putd(h + O_Q + 8, -0.5);
    putd(h + O_Q + 16, 0.5);
    putd(h + O_Q + 24, -0.5);
}

/* ---- Known answer ---------------------------------------------------------------------------- */

static void make_golden(void) {
    for (int i = 0; i < JC_NCASES; i++) {
        if (strcmp(JC_CASES[i].name, "420_q85_640x480") == 0) {
            g_jpeg_len = jc_unhex(JC_CASES[i].jpeg_hex, g_jpeg, sizeof g_jpeg);
        }
    }
    CHECK_EQ_INT(g_jpeg_len, JC_REC_COLOR_LEN);
    CHECK_EQ_INT(jc_unhex(jc_rec_hdr_hex, g_rec, HDR), (long long)HDR);
    memcpy(g_rec + HDR, g_jpeg, g_jpeg_len);
    for (uint32_t i = 0; i < DEPTH / 2; i++) {         /* a pattern with both bytes nonzero */
        put(g_rec + HDR + g_jpeg_len + 2 * (size_t)i, (i * 7u + 300u) & 0xFFFFu, 2);
    }
    g_rec_len = HDR + g_jpeg_len + DEPTH;
}

static void test_golden(void) {
    framerec_t r;
    CHECK_EQ_INT(framerec_parse(g_rec, g_rec_len, &r), FRAMEREC_OK);
    CHECK_EQ_INT(r.hdr.magic, WFS_FRAME_MAGIC);
    CHECK_EQ_INT(r.hdr.version, 1);
    CHECK_EQ_INT(r.hdr.encoding, WFS_FRAME_ENC_JPEG | WFS_FRAME_ENC_DEPTH_RAW16);
    CHECK_EQ_INT(r.hdr.width, WFS_CAM_W);
    CHECK_EQ_INT(r.hdr.height, WFS_CAM_H);
    CHECK_EQ_INT(r.hdr.seq, JC_REC_SEQ);
    CHECK_EQ_INT((long long)r.hdr.t_ns, (long long)JC_REC_T_NS);
    CHECK_EQ_INT(r.hdr.color_len, JC_REC_COLOR_LEN);
    CHECK_EQ_INT(r.hdr.depth_len, JC_REC_DEPTH_LEN);
    CHECK_NEAR(r.hdr.fx, JC_REC_FX, 0.0);          /* exact: a float widened to double */
    CHECK_NEAR(r.hdr.fy, JC_REC_FY, 0.0);
    CHECK_NEAR(r.hdr.cx, JC_REC_CX, 0.0);
    CHECK_NEAR(r.hdr.cy, JC_REC_CY, 0.0);
    for (int i = 0; i < 3; i++) {
        CHECK_NEAR(r.hdr.cam_pose.p[i], JC_REC_P[i], 0.0);
    }
    for (int i = 0; i < 4; i++) {
        CHECK_NEAR(r.hdr.cam_pose.q[i], JC_REC_Q[i], 0.0);
    }
    CHECK_EQ_INT((long long)r.jpeg_off, (long long)HDR);
    CHECK_EQ_INT((long long)r.jpeg_len, (long long)g_jpeg_len);
    CHECK_EQ_INT((long long)r.depth_off, (long long)(HDR + g_jpeg_len));
    CHECK_EQ_INT((long long)r.depth_len, (long long)DEPTH);
    CHECK_EQ_INT((long long)r.total_len, (long long)g_rec_len);
    CHECK_EQ_INT(r.has_depth, 1);
    CHECK(memcmp(g_rec + r.jpeg_off, g_jpeg, g_jpeg_len) == 0);
    CHECK_EQ_INT(g_rec[r.jpeg_off], 0xFF);             /* the JPEG starts with SOI */
    CHECK_EQ_INT(g_rec[r.jpeg_off + 1], 0xD8);
    CHECK_EQ_INT(g_rec[r.depth_off], 300 & 0xFF);      /* first depth value, little-endian */
    CHECK_EQ_INT(g_rec[r.depth_off + 1], 300 >> 8);
}

/* A record built here, not by Python: every multi-byte field has distinct bytes. */
static void test_independent_record(void) {
    uint8_t *rec = g_mut;
    write_hdr(rec, 1000);
    memset(rec + HDR, 0xAB, 1000 + DEPTH);
    framerec_t r;
    CHECK_EQ_INT(framerec_parse(rec, HDR + 1000 + DEPTH, &r), FRAMEREC_OK);
    CHECK_EQ_INT(r.hdr.seq, 0x01020304u);
    CHECK_EQ_INT((long long)r.hdr.t_ns, 0x0102030405060708ll);
    CHECK_EQ_INT(r.hdr.color_len, 1000);
    CHECK_NEAR(r.hdr.fx, 579.25, 0.0);
    CHECK_NEAR(r.hdr.fy, 580.5, 0.0);
    CHECK_NEAR(r.hdr.cy, -239.5, 0.0);           /* a negative principal point is not refused */
    CHECK_NEAR(r.hdr.cam_pose.p[0], 1.5, 0.0);
    CHECK_NEAR(r.hdr.cam_pose.p[1], -0.25, 0.0);
    CHECK_NEAR(r.hdr.cam_pose.p[2], 1024.0, 0.0);
    CHECK_NEAR(r.hdr.cam_pose.q[1], -0.5, 0.0);
    CHECK_EQ_INT((long long)r.total_len, (long long)(HDR + 1000 + DEPTH));
}

/* ---- Lengths --------------------------------------------------------------------------------- */

static void test_lengths(void) {
    framerec_t r;
    CHECK_EQ_INT(framerec_parse(g_rec, g_rec_len - 1, &r), FRAMEREC_E_SHORT);
    CHECK_EQ_INT(framerec_parse(g_rec, g_rec_len + 1, &r), FRAMEREC_E_TRAILING);
    CHECK_EQ_INT(framerec_parse(g_rec, g_rec_len + 1000, &r), FRAMEREC_E_TRAILING);
    CHECK_EQ_INT(framerec_parse(g_rec, HDR, &r), FRAMEREC_E_SHORT);
    CHECK_EQ_INT(framerec_parse(g_rec, HDR + 1, &r), FRAMEREC_E_SHORT);
    CHECK_EQ_INT(framerec_parse(g_rec, 0, &r), FRAMEREC_E_SHORT);
    int all_short = 1;
    for (size_t n = 0; n < HDR; n++) {
        all_short &= framerec_parse(g_rec, n, &r) == FRAMEREC_E_SHORT;
        all_short &= framerec_parse_header(g_rec, n, &r) == FRAMEREC_E_SHORT;
    }
    CHECK(all_short);
    CHECK_EQ_INT(framerec_parse(NULL, 100, &r), FRAMEREC_E_ARG);
    CHECK_EQ_INT(framerec_parse(g_rec, g_rec_len, NULL), FRAMEREC_E_ARG);
    CHECK_EQ_INT(framerec_parse_header(NULL, 100, &r), FRAMEREC_E_ARG);

    /* The header alone says how big the record is; the buffer may hold more or less after it. */
    CHECK_EQ_INT(framerec_parse_header(g_rec, HDR, &r), FRAMEREC_OK);
    CHECK_EQ_INT((long long)r.total_len, (long long)g_rec_len);
    CHECK_EQ_INT(framerec_parse_header(g_rec, g_rec_len + 50, &r), FRAMEREC_OK);

    /* The header lies by one byte about a section, the buffer is as it was. */
    memcpy(g_mut, g_rec, g_rec_len);
    put(g_mut + O_CL, g_jpeg_len + 1, 4);
    CHECK_EQ_INT(framerec_parse(g_mut, g_rec_len, &r), FRAMEREC_E_SHORT);
    put(g_mut + O_CL, g_jpeg_len - 1, 4);
    CHECK_EQ_INT(framerec_parse(g_mut, g_rec_len, &r), FRAMEREC_E_TRAILING);
    put(g_mut + O_CL, g_jpeg_len, 4);
    put(g_mut + O_DL, DEPTH + 1, 4);
    CHECK_EQ_INT(framerec_parse(g_mut, g_rec_len, &r), FRAMEREC_E_DEPTH_LEN);
    put(g_mut + O_DL, DEPTH - 1, 4);
    CHECK_EQ_INT(framerec_parse(g_mut, g_rec_len, &r), FRAMEREC_E_DEPTH_LEN);
}

/* ---- Every field, named ---------------------------------------------------------------------- */

static int parse_hdr_with(void (*corrupt)(uint8_t *), framerec_t *r) {
    memcpy(g_mut, g_rec, HDR);
    corrupt(g_mut);
    return framerec_parse_header(g_mut, HDR, r);
}

#define FIELD_CASE(fn, stmt, expect) \
    static void fn(uint8_t *h) { stmt; } \
    static void t_##fn(void) { framerec_t r; CHECK_EQ_INT(parse_hdr_with(fn, &r), expect); }

FIELD_CASE(magic_zero, put(h + O_MAGIC, 0, 4), FRAMEREC_E_MAGIC)
FIELD_CASE(magic_swapped, put(h + O_MAGIC, 0x57465346u, 4), FRAMEREC_E_MAGIC)
FIELD_CASE(magic_bit, h[O_MAGIC + 3] ^= 0x01, FRAMEREC_E_MAGIC)
FIELD_CASE(ver_zero, put(h + O_VER, 0, 2), FRAMEREC_E_VERSION)
FIELD_CASE(ver_two, put(h + O_VER, 2, 2), FRAMEREC_E_VERSION)
FIELD_CASE(ver_swapped, put(h + O_VER, 0x0100, 2), FRAMEREC_E_VERSION)
FIELD_CASE(enc_zero, put(h + O_ENC, 0, 2), FRAMEREC_E_ENCODING)
FIELD_CASE(enc_jpeg_only_with_depth_len, put(h + O_ENC, 1, 2), FRAMEREC_E_DEPTH_LEN)
FIELD_CASE(enc_jpeg_only_ok, put(h + O_ENC, 1, 2); put(h + O_DL, 0, 4), FRAMEREC_OK)
FIELD_CASE(enc_jpeg_only_dl_one, put(h + O_ENC, 1, 2); put(h + O_DL, 1, 4), FRAMEREC_E_DEPTH_LEN)
FIELD_CASE(enc_jpeg_only_dl_half, put(h + O_ENC, 1, 2); put(h + O_DL, DEPTH / 2, 4),
           FRAMEREC_E_DEPTH_LEN)
FIELD_CASE(enc_jpeg_only_dl_full, put(h + O_ENC, 1, 2); put(h + O_DL, DEPTH, 4),
           FRAMEREC_E_DEPTH_LEN)
FIELD_CASE(enc_jpeg_only_dl_huge, put(h + O_ENC, 1, 2); put(h + O_DL, 0xFFFFFFFFu, 4),
           FRAMEREC_E_DEPTH_LEN)
FIELD_CASE(enc_jpeg_only_cl_zero, put(h + O_ENC, 1, 2); put(h + O_DL, 0, 4); put(h + O_CL, 0, 4),
           FRAMEREC_E_COLOR_LEN)
FIELD_CASE(enc_jpeg_only_cl_over,
           put(h + O_ENC, 1, 2); put(h + O_DL, 0, 4);
           put(h + O_CL, FRAMEREC_MAX_JPEG_BYTES + 1, 4), FRAMEREC_E_COLOR_LEN)
FIELD_CASE(enc_jpeg_only_magic, put(h + O_ENC, 1, 2); put(h + O_DL, 0, 4); put(h + O_MAGIC, 0, 4),
           FRAMEREC_E_MAGIC)
FIELD_CASE(enc_jpeg_only_w, put(h + O_ENC, 1, 2); put(h + O_DL, 0, 4); put(h + O_W, 320, 2),
           FRAMEREC_E_DIMS)
FIELD_CASE(enc_jpeg_only_fx_nan, put(h + O_ENC, 1, 2); put(h + O_DL, 0, 4); putf(h + O_FX, NAN),
           FRAMEREC_E_FLOAT)
FIELD_CASE(enc_depth_only, put(h + O_ENC, 4, 2), FRAMEREC_E_ENCODING)
FIELD_CASE(enc_png_only, put(h + O_ENC, 2, 2), FRAMEREC_E_ENCODING)
FIELD_CASE(enc_jpeg_high_bit, put(h + O_ENC, 0x8001, 2); put(h + O_DL, 0, 4), FRAMEREC_E_ENCODING)
FIELD_CASE(enc_jpeg_bit8, put(h + O_ENC, 0x0101, 2); put(h + O_DL, 0, 4), FRAMEREC_E_ENCODING)
FIELD_CASE(enc_jpeg_png, put(h + O_ENC, 3, 2); put(h + O_DL, 0, 4), FRAMEREC_E_ENCODING)
FIELD_CASE(enc_zero_dl_zero, put(h + O_ENC, 0, 2); put(h + O_DL, 0, 4), FRAMEREC_E_ENCODING)
FIELD_CASE(enc_png_depth, put(h + O_ENC, 3, 2), FRAMEREC_E_ENCODING)
FIELD_CASE(enc_both_depths, put(h + O_ENC, 7, 2), FRAMEREC_E_ENCODING)
FIELD_CASE(enc_high_bit, put(h + O_ENC, 0x8005, 2), FRAMEREC_E_ENCODING)
FIELD_CASE(w_less, put(h + O_W, 639, 2), FRAMEREC_E_DIMS)
FIELD_CASE(w_more, put(h + O_W, 641, 2), FRAMEREC_E_DIMS)
FIELD_CASE(w_zero, put(h + O_W, 0, 2), FRAMEREC_E_DIMS)
FIELD_CASE(w_max, put(h + O_W, 0xFFFF, 2), FRAMEREC_E_DIMS)
FIELD_CASE(w_swapped, put(h + O_W, 480, 2), FRAMEREC_E_DIMS)
FIELD_CASE(h_less, put(h + O_H, 479, 2), FRAMEREC_E_DIMS)
FIELD_CASE(h_more, put(h + O_H, 481, 2), FRAMEREC_E_DIMS)
FIELD_CASE(h_zero, put(h + O_H, 0, 2), FRAMEREC_E_DIMS)
FIELD_CASE(h_max, put(h + O_H, 0xFFFF, 2), FRAMEREC_E_DIMS)
FIELD_CASE(seq_zero, put(h + O_SEQ, 0, 4), FRAMEREC_OK)
FIELD_CASE(seq_max, put(h + O_SEQ, 0xFFFFFFFFu, 4), FRAMEREC_OK)
FIELD_CASE(t_zero, put(h + O_T, 0, 8), FRAMEREC_OK)
FIELD_CASE(t_max_signed, put(h + O_T, 0x7FFFFFFFFFFFFFFFull, 8), FRAMEREC_OK)
FIELD_CASE(t_sign_bit, put(h + O_T, 0x8000000000000000ull, 8), FRAMEREC_E_TIME)
FIELD_CASE(t_all_ones, put(h + O_T, ~0ull, 8), FRAMEREC_E_TIME)
FIELD_CASE(cl_zero, put(h + O_CL, 0, 4), FRAMEREC_E_COLOR_LEN)
FIELD_CASE(cl_one, put(h + O_CL, 1, 4), FRAMEREC_OK)
FIELD_CASE(cl_max, put(h + O_CL, FRAMEREC_MAX_JPEG_BYTES, 4), FRAMEREC_OK)
FIELD_CASE(cl_over, put(h + O_CL, FRAMEREC_MAX_JPEG_BYTES + 1, 4), FRAMEREC_E_COLOR_LEN)
FIELD_CASE(cl_huge, put(h + O_CL, 0xFFFFFFFFu, 4), FRAMEREC_E_COLOR_LEN)
FIELD_CASE(dl_zero, put(h + O_DL, 0, 4), FRAMEREC_E_DEPTH_LEN)
FIELD_CASE(dl_half, put(h + O_DL, DEPTH / 2, 4), FRAMEREC_E_DEPTH_LEN)
FIELD_CASE(dl_huge, put(h + O_DL, 0xFFFFFFFFu, 4), FRAMEREC_E_DEPTH_LEN)
FIELD_CASE(fx_zero, putf(h + O_FX, 0.0f), FRAMEREC_E_FLOAT)
FIELD_CASE(fx_neg, putf(h + O_FX, -1.0f), FRAMEREC_E_FLOAT)
FIELD_CASE(fx_nan, putf(h + O_FX, NAN), FRAMEREC_E_FLOAT)
FIELD_CASE(fx_inf, putf(h + O_FX, INFINITY), FRAMEREC_E_FLOAT)
FIELD_CASE(fy_zero, putf(h + O_FY, 0.0f), FRAMEREC_E_FLOAT)
FIELD_CASE(fy_neg_inf, putf(h + O_FY, -INFINITY), FRAMEREC_E_FLOAT)
FIELD_CASE(fy_nan, putf(h + O_FY, NAN), FRAMEREC_E_FLOAT)
FIELD_CASE(cx_nan, putf(h + O_CX, NAN), FRAMEREC_E_FLOAT)
FIELD_CASE(cx_inf, putf(h + O_CX, INFINITY), FRAMEREC_E_FLOAT)
FIELD_CASE(cx_neg, putf(h + O_CX, -5.0f), FRAMEREC_OK)
FIELD_CASE(cy_nan, putf(h + O_CY, NAN), FRAMEREC_E_FLOAT)
FIELD_CASE(cy_neg_inf, putf(h + O_CY, -INFINITY), FRAMEREC_E_FLOAT)
FIELD_CASE(p0_nan, putd(h + O_P, NAN), FRAMEREC_E_FLOAT)
FIELD_CASE(p1_inf, putd(h + O_P + 8, INFINITY), FRAMEREC_E_FLOAT)
FIELD_CASE(p2_neg_inf, putd(h + O_P + 16, -INFINITY), FRAMEREC_E_FLOAT)
FIELD_CASE(p2_big, putd(h + O_P + 16, 1e300), FRAMEREC_OK)
FIELD_CASE(q0_nan, putd(h + O_Q, NAN), FRAMEREC_E_FLOAT)
FIELD_CASE(q1_inf, putd(h + O_Q + 8, INFINITY), FRAMEREC_E_FLOAT)
FIELD_CASE(q2_nan, putd(h + O_Q + 16, NAN), FRAMEREC_E_FLOAT)
FIELD_CASE(q3_neg_inf, putd(h + O_Q + 24, -INFINITY), FRAMEREC_E_FLOAT)

/* ---- The camera quaternion must have norm 1 (SEC-62) ----------------------------------------- */

static void put_q(uint8_t *h, double s, const double q[4]) {
    for (int i = 0; i < 4; i++) {
        putd(h + O_Q + 8 * i, s * q[i]);
    }
}

/* base: a valid header (g_rec or the JPEG-only record). Every case rewrites the four doubles. */
static void test_quat_norm(const uint8_t *base) {
    static const double Q[4] = {0.5, -0.5, 0.5, -0.5};     /* the golden record's, norm 1 */
    static const double ID[4] = {1, 0, 0, 0}, NEG[4] = {0, 0, 0, -1}, ZERO[4] = {0, 0, 0, 0};
    static const struct { const char *what; const double *q; double s; int want; } cases[] = {
        {"unit", Q, 1.0, FRAMEREC_OK},
        {"identity", ID, 1.0, FRAMEREC_OK},
        {"negative w-less unit", NEG, 1.0, FRAMEREC_OK},
        {"norm 1.05 (the finding)", Q, 1.05, FRAMEREC_E_FLOAT},
        {"norm 0.95", Q, 0.95, FRAMEREC_E_FLOAT},
        {"norm 1 + 0.9e-3", Q, 1.0009, FRAMEREC_OK},
        {"norm 1 + 1.1e-3", Q, 1.0011, FRAMEREC_E_FLOAT},
        {"norm 1 - 0.9e-3", Q, 0.9991, FRAMEREC_OK},
        {"norm 1 - 1.1e-3", Q, 0.9989, FRAMEREC_E_FLOAT},
        {"all zero", ZERO, 1.0, FRAMEREC_E_FLOAT},
        {"norm 2", Q, 2.0, FRAMEREC_E_FLOAT},
        {"norm 1e-200: the squares underflow", Q, 1e-200, FRAMEREC_E_FLOAT},
        {"smallest denormals", Q, 5e-324, FRAMEREC_E_FLOAT},
        {"norm 1e200: the squares overflow", Q, 1e200, FRAMEREC_E_FLOAT},
        {"norm 1e308", Q, 1e308, FRAMEREC_E_FLOAT},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        memcpy(g_mut, base, HDR);
        put_q(g_mut, cases[i].s, cases[i].q);
        framerec_t r;
        const int rc = framerec_parse_header(g_mut, HDR, &r);
        if (rc != cases[i].want) {
            printf("quaternion case \"%s\": %d, wanted %d\n", cases[i].what, rc, cases[i].want);
        }
        CHECK_EQ_INT(rc, cases[i].want);
        if (rc == FRAMEREC_OK) {                       /* what it gives back is what was sent */
            CHECK_NEAR(r.hdr.cam_pose.q[0], cases[i].s * cases[i].q[0], 0.0);
        } else {
            CHECK_EQ_INT(r.has_depth, 0);              /* and a refusal leaves nothing behind */
        }
    }
    /* Only the quaternion decides: a bad norm is not blamed on a field that is fine, and a
     * finite one is judged after the finiteness of every component. */
    memcpy(g_mut, base, HDR);
    put_q(g_mut, 1.05, Q);
    putd(g_mut + O_Q + 24, NAN);
    framerec_t r;
    CHECK_EQ_INT(framerec_parse_header(g_mut, HDR, &r), FRAMEREC_E_FLOAT);
    memcpy(g_mut, base, HDR);
    put(g_mut + O_MAGIC, 0, 4);
    put_q(g_mut, 1.05, Q);                             /* an earlier problem keeps its own code */
    CHECK_EQ_INT(framerec_parse_header(g_mut, HDR, &r), FRAMEREC_E_MAGIC);
}

static void test_named_fields(void) {
    t_magic_zero(); t_magic_swapped(); t_magic_bit();
    t_ver_zero(); t_ver_two(); t_ver_swapped();
    t_enc_zero(); t_enc_png_depth(); t_enc_both_depths(); t_enc_high_bit();
    t_enc_depth_only(); t_enc_png_only(); t_enc_jpeg_high_bit(); t_enc_jpeg_bit8();
    t_enc_jpeg_png(); t_enc_zero_dl_zero();
    t_enc_jpeg_only_with_depth_len(); t_enc_jpeg_only_ok(); t_enc_jpeg_only_dl_one();
    t_enc_jpeg_only_dl_half(); t_enc_jpeg_only_dl_full(); t_enc_jpeg_only_dl_huge();
    t_enc_jpeg_only_cl_zero(); t_enc_jpeg_only_cl_over(); t_enc_jpeg_only_magic();
    t_enc_jpeg_only_w(); t_enc_jpeg_only_fx_nan();
    t_w_less(); t_w_more(); t_w_zero(); t_w_max(); t_w_swapped();
    t_h_less(); t_h_more(); t_h_zero(); t_h_max();
    t_seq_zero(); t_seq_max();
    t_t_zero(); t_t_max_signed(); t_t_sign_bit(); t_t_all_ones();
    t_cl_zero(); t_cl_one(); t_cl_max(); t_cl_over(); t_cl_huge();
    t_dl_zero(); t_dl_half(); t_dl_huge();
    t_fx_zero(); t_fx_neg(); t_fx_nan(); t_fx_inf();
    t_fy_zero(); t_fy_neg_inf(); t_fy_nan();
    t_cx_nan(); t_cx_inf(); t_cx_neg(); t_cy_nan(); t_cy_neg_inf();
    t_p0_nan(); t_p1_inf(); t_p2_neg_inf(); t_p2_big();
    t_q0_nan(); t_q1_inf(); t_q2_nan(); t_q3_neg_inf();
}

/* ---- Every header byte, three bit patterns --------------------------------------------------- */

static int in_range(int i, int lo, int n) {
    return i >= lo && i < lo + n;
}

static unsigned enc_of(const uint8_t *h) {
    return (unsigned)h[O_ENC] | ((unsigned)h[O_ENC + 1] << 8);
}

/* The sweep cannot know the exact code for a float field after a bit flip, so it asserts what is
 * certain: fields with a single valid value must give their code; anything that parses must be
 * self-consistent; nothing may give a code outside the list. rec is a whole valid record. */
static void sweep(const uint8_t *rec, size_t rec_len) {
    static const uint8_t flips[3] = {0x01, 0x80, 0xFF};
    int ok_total = 0, bad_total = 0;
    for (int i = 0; i < (int)HDR; i++) {
        for (int f = 0; f < 3; f++) {
            memcpy(g_mut, rec, rec_len);
            g_mut[i] ^= flips[f];
            framerec_t r;
            const int rc = framerec_parse_header(g_mut, HDR, &r);
            CHECK(rc <= 0 && rc >= FRAMEREC_E_TRAILING);
            int want = 1;                       /* 1: no fixed expectation */
            if (in_range(i, O_MAGIC, 4)) want = FRAMEREC_E_MAGIC;
            if (in_range(i, O_VER, 2)) want = FRAMEREC_E_VERSION;
            if (in_range(i, O_ENC, 2)) {        /* the other valid encoding fails on depth_len */
                const unsigned e = enc_of(g_mut);
                want = (e == WFS_FRAME_ENC_JPEG || e == FRAMEREC_ENCODING) ? FRAMEREC_E_DEPTH_LEN
                                                                           : FRAMEREC_E_ENCODING;
            }
            if (in_range(i, O_W, 4)) want = FRAMEREC_E_DIMS;
            if (in_range(i, O_DL, 4)) want = FRAMEREC_E_DEPTH_LEN;
            if (in_range(i, O_SEQ, 4)) want = FRAMEREC_OK;
            if (want != 1) {
                CHECK_EQ_INT(rc, want);
            }
            if (rc == FRAMEREC_OK) {
                ok_total++;
                const int depth = enc_of(g_mut) == FRAMEREC_ENCODING;
                CHECK_EQ_INT(r.has_depth, depth);
                CHECK_EQ_INT((long long)r.total_len,
                              (long long)(HDR + r.hdr.color_len + r.hdr.depth_len));
                CHECK(r.hdr.color_len >= 1 && r.hdr.color_len <= FRAMEREC_MAX_JPEG_BYTES);
                CHECK_EQ_INT(r.hdr.depth_len, depth ? 640u * 480u * 2u : 0u);
                CHECK(r.hdr.t_ns <= FRAMEREC_T_NS_MAX);
                CHECK(isfinite(r.hdr.fx) && r.hdr.fx > 0 && isfinite(r.hdr.fy) && r.hdr.fy > 0);
                const double *q = r.hdr.cam_pose.q; /* a parsed header has a unit rotation */
                CHECK(fabs(sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]) - 1.0) <=
                      WFS_FRAMEREC_Q_NORM_TOL);
                /* With the sections still in place, a changed length can never parse. */
                const int full = framerec_parse(g_mut, rec_len, &r);
                CHECK(full == FRAMEREC_OK || full == FRAMEREC_E_SHORT ||
                      full == FRAMEREC_E_TRAILING);
                CHECK((full == FRAMEREC_OK) == (r.hdr.color_len == g_jpeg_len));
            } else {
                bad_total++;
            }
        }
    }
    CHECK(ok_total > 0 && bad_total > 0);
}

/* ---- A JPEG-only record: what a real camera sends -------------------------------------------- */

static uint8_t g_jrec[HDR + MAXJ];
static size_t g_jrec_len;

static void make_jpeg_only(void) {
    memcpy(g_jrec, g_rec, HDR);
    put(g_jrec + O_ENC, WFS_FRAME_ENC_JPEG, 2);
    put(g_jrec + O_DL, 0, 4);
    memcpy(g_jrec + HDR, g_jpeg, g_jpeg_len);
    g_jrec_len = HDR + g_jpeg_len;
}

static void test_jpeg_only(void) {
    framerec_t r;
    CHECK_EQ_INT(framerec_parse(g_jrec, g_jrec_len, &r), FRAMEREC_OK);
    CHECK_EQ_INT(r.has_depth, 0);
    CHECK_EQ_INT(r.hdr.encoding, WFS_FRAME_ENC_JPEG);
    CHECK_EQ_INT(r.hdr.depth_len, 0);
    CHECK_EQ_INT((long long)r.jpeg_off, (long long)HDR);
    CHECK_EQ_INT((long long)r.jpeg_len, (long long)g_jpeg_len);
    CHECK_EQ_INT((long long)r.depth_off, (long long)g_jrec_len);   /* the end of the JPEG */
    CHECK_EQ_INT((long long)r.depth_len, 0);
    CHECK_EQ_INT((long long)r.total_len, (long long)g_jrec_len);
    CHECK_EQ_INT(r.hdr.seq, JC_REC_SEQ);               /* the other fields are read the same */
    CHECK_NEAR(r.hdr.fx, JC_REC_FX, 0.0);
    CHECK_NEAR(r.hdr.cam_pose.q[3], JC_REC_Q[3], 0.0);
    CHECK_EQ_INT(g_jrec[r.jpeg_off], 0xFF);

    /* Lengths off by one, in both directions, and a depth section that has no right to be there. */
    CHECK_EQ_INT(framerec_parse(g_jrec, g_jrec_len - 1, &r), FRAMEREC_E_SHORT);
    CHECK_EQ_INT(framerec_parse(g_jrec, g_jrec_len + 1, &r), FRAMEREC_E_TRAILING);
    CHECK_EQ_INT(framerec_parse(g_jrec, g_jrec_len + (size_t)DEPTH, &r), FRAMEREC_E_TRAILING);
    CHECK_EQ_INT(framerec_parse(g_jrec, HDR, &r), FRAMEREC_E_SHORT);
    CHECK_EQ_INT(framerec_parse_header(g_jrec, HDR, &r), FRAMEREC_OK);
    CHECK_EQ_INT((long long)r.total_len, (long long)g_jrec_len);
    memcpy(g_mut, g_jrec, g_jrec_len);
    put(g_mut + O_CL, g_jpeg_len + 1, 4);
    CHECK_EQ_INT(framerec_parse(g_mut, g_jrec_len, &r), FRAMEREC_E_SHORT);
    put(g_mut + O_CL, g_jpeg_len - 1, 4);
    CHECK_EQ_INT(framerec_parse(g_mut, g_jrec_len, &r), FRAMEREC_E_TRAILING);
    int all_short = 1;
    for (size_t n = 0; n < HDR; n++) {
        all_short &= framerec_parse(g_jrec, n, &r) == FRAMEREC_E_SHORT;
    }
    CHECK(all_short);

    /* A failed parse leaves nothing behind: has_depth is zeroed with the rest. */
    memcpy(g_mut, g_rec, g_rec_len);
    CHECK_EQ_INT(framerec_parse(g_mut, g_rec_len, &r), FRAMEREC_OK);
    CHECK_EQ_INT(r.has_depth, 1);
    put(g_mut + O_MAGIC, 0, 4);
    CHECK_EQ_INT(framerec_parse(g_mut, g_rec_len, &r), FRAMEREC_E_MAGIC);
    CHECK_EQ_INT(r.has_depth, 0);

    sweep(g_jrec, g_jrec_len);
}

static void test_byte_sweep(void) {
    sweep(g_rec, g_rec_len);
}

int main(void) {
    make_golden();
    test_golden();
    test_independent_record();
    test_lengths();
    test_named_fields();
    test_byte_sweep();
    make_jpeg_only();
    test_jpeg_only();
    test_quat_norm(g_rec);
    test_quat_norm(g_jrec);
    return UT_DONE();
}
