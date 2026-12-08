// SOURCES: qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c
/* tests/unit/test_jpeg_refuse.c -- what the baseline JPEG decoder must refuse, and with which code.
 *
 * Two kinds of input. First, real files from jpeg_cases.gen.h with one thing changed: a frame
 * marker swapped, a table removed, a bad Huffman table inserted, the buffer cut short. Second,
 * tiny 8 x 8 grey files written here bit by bit with a Huffman code of our own, so the entropy
 * errors (a DC size past 11, EOBn, a run past the block, a ZRL past it, marker inside the data,
 * junk before EOI) can each be made on purpose. Some of the hand-made streams are valid and are
 * decoded, so a refusal there means the error check is wrong and not the stream. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/jpeg.h"
#include "jpeg_cases.gen.h"
#include "ut.h"

#define BUFN 70000u
#define CANARY_N 16

static uint8_t g_base[BUFN];       /* the unmodified file */
static uint8_t g_mut[BUFN];        /* the modified copy */
static uint8_t g_out[64 * 64 * 3 + CANARY_N];
static jpeg_scratch_t g_scratch;
static size_t g_base_len;

static size_t load(const char *name, uint8_t *buf) {
    for (int i = 0; i < JC_NCASES; i++) {
        if (strcmp(JC_CASES[i].name, name) == 0) {
            return jc_unhex(JC_CASES[i].jpeg_hex, buf, BUFN);
        }
    }
    CHECK(0);
    return 0;
}

static int dec_cap(const uint8_t *d, size_t n, size_t cap) {
    uint32_t w = 0, h = 0;
    memset(g_out, 0xA5, sizeof g_out);
    const int rc = jpeg_decode(d, n, &g_scratch, g_out, cap, &w, &h);
    for (size_t i = cap; i < cap + CANARY_N && i < sizeof g_out; i++) {
        if (g_out[i] != 0xA5) {
            CHECK(0);                  /* wrote past rgb_cap */
            break;
        }
    }
    return rc;
}

static int dec(const uint8_t *d, size_t n) {
    return dec_cap(d, n, 64 * 64 * 3);
}

/* Offset of the first segment with this marker before SOS, or (size_t)-1. */
static size_t find_seg(const uint8_t *d, size_t n, int marker) {
    size_t i = 2;
    while (i + 4 <= n) {
        if (d[i] != 0xFF) {
            return (size_t)-1;
        }
        if (d[i + 1] == marker) {
            return i;
        }
        if (d[i + 1] == 0xDA) {
            return (size_t)-1;
        }
        i += 2 + (((size_t)d[i + 2] << 8) | d[i + 3]);
    }
    return (size_t)-1;
}

/* g_mut = g_base with every segment of this marker cut out. Returns the new length. */
static size_t without(int marker) {
    size_t i = 2, o = 2;
    memcpy(g_mut, g_base, 2);
    while (i + 4 <= g_base_len && g_base[i + 1] != 0xDA) {
        const size_t l = 2 + (((size_t)g_base[i + 2] << 8) | g_base[i + 3]);
        if (g_base[i + 1] != marker) {
            memcpy(g_mut + o, g_base + i, l);
            o += l;
        }
        i += l;
    }
    memcpy(g_mut + o, g_base + i, g_base_len - i);
    return o + g_base_len - i;
}

/* g_mut = g_base with ins[0..ilen) inserted at offset at. Returns the new length. */
static size_t splice(size_t at, const uint8_t *ins, size_t ilen) {
    memcpy(g_mut, g_base, at);
    memcpy(g_mut + at, ins, ilen);
    memcpy(g_mut + at + ilen, g_base + at, g_base_len - at);
    return g_base_len + ilen;
}

static void reset_mut(void) {
    memcpy(g_mut, g_base, g_base_len);
}

/* ---- Frame types, precision, components, sampling ------------------------------------------------- */

static void test_frame_types(void) {
    static const struct { int marker, want; } t[] = {
        {0xC1, JPEG_E_EXTENDED},    {0xC2, JPEG_E_PROGRESSIVE}, {0xC3, JPEG_E_LOSSLESS},
        {0xC5, JPEG_E_EXTENDED},    {0xC6, JPEG_E_PROGRESSIVE}, {0xC7, JPEG_E_LOSSLESS},
        {0xC8, JPEG_E_MARKER},      {0xC9, JPEG_E_ARITH},       {0xCA, JPEG_E_ARITH},
        {0xCB, JPEG_E_LOSSLESS},    {0xCD, JPEG_E_ARITH},       {0xCE, JPEG_E_ARITH},
        {0xCF, JPEG_E_LOSSLESS},
    };
    const size_t sof = find_seg(g_base, g_base_len, 0xC0);
    CHECK(sof != (size_t)-1);
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        reset_mut();
        g_mut[sof + 1] = (uint8_t)t[i].marker;
        CHECK_EQ_INT(dec(g_mut, g_base_len), t[i].want);
        uint32_t w, h;
        CHECK_EQ_INT(jpeg_peek_size(g_mut, g_base_len, &w, &h), t[i].want);
    }
    /* A real progressive file, written by Pillow. */
    static uint8_t prog[8192];
    const size_t pn = jc_unhex(jc_progressive_hex, prog, sizeof prog);
    CHECK_EQ_INT(dec(prog, pn), JPEG_E_PROGRESSIVE);
    /* A DAC segment (arithmetic conditioning) before the frame header. */
    static const uint8_t dac[] = {0xFF, 0xCC, 0x00, 0x04, 0x00, 0x00};
    const size_t n = splice(2, dac, sizeof dac);
    CHECK_EQ_INT(dec(g_mut, n), JPEG_E_ARITH);
}

static void test_precision_components_sampling(void) {
    const size_t sof = find_seg(g_base, g_base_len, 0xC0);
    reset_mut();
    g_mut[sof + 4] = 12;                                   /* 12-bit samples in a SOF0 */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_PRECISION);
    g_mut[sof + 1] = 0xC1;                                 /* the real thing: SOF1, 12 bits */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_PRECISION);
    reset_mut();
    g_mut[sof + 4] = 16;
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_PRECISION);

    static uint8_t cmyk[8192];
    const size_t cn = jc_unhex(jc_cmyk_hex, cmyk, sizeof cmyk);
    CHECK_EQ_INT(dec(cmyk, cn), JPEG_E_COMPONENTS);        /* 4 components */
    for (int nf = 0; nf <= 5; nf++) {
        if (nf == 1 || nf == 3) {
            continue;
        }
        reset_mut();
        g_mut[sof + 9] = (uint8_t)nf;
        CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_COMPONENTS);
    }
    reset_mut();
    g_mut[sof + 10 + 3] = g_mut[sof + 10];                 /* two components with one id */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_COMPONENTS);

    /* Luma layouts that are not 1x1, 2x1 or 2x2 (and a few that are not even legal). */
    static const uint8_t bad_hv[] = {0x41, 0x14, 0x12, 0x31, 0x13, 0x00, 0x51, 0x05, 0x44, 0x0F};
    for (size_t i = 0; i < sizeof bad_hv; i++) {
        reset_mut();
        g_mut[sof + 11] = bad_hv[i];
        CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_SAMPLING);
    }
    reset_mut();
    g_mut[sof + 11 + 3] = 0x22;                            /* a subsampled chroma component */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_SAMPLING);
    reset_mut();
    g_mut[sof + 11 + 3] = 0x21;
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_SAMPLING);
}

/* ---- Tables --------------------------------------------------------------------------------------- */

static void test_tables(void) {
    uint8_t seg[200];
    /* A 16-bit quantisation table: Pq = 1 and 128 bytes. */
    memset(seg, 1, sizeof seg);
    seg[0] = 0xFF; seg[1] = 0xDB; seg[2] = 0x00; seg[3] = 0x83; seg[4] = 0x10;
    CHECK_EQ_INT(dec(g_mut, splice(2, seg, 5 + 128)), JPEG_E_DQT16);
    /* A quantisation table that is cut short, and one with a bad id. */
    seg[3] = 0x20; seg[4] = 0x00;
    CHECK_EQ_INT(dec(g_mut, splice(2, seg, 2 + 0x20)), JPEG_E_MARKER);
    seg[3] = 0x43; seg[4] = 0x04;
    CHECK_EQ_INT(dec(g_mut, splice(2, seg, 2 + 0x43)), JPEG_E_MARKER);

    /* Missing tables: every DHT cut out, then every DQT. */
    CHECK_EQ_INT(dec(g_mut, without(0xC4)), JPEG_E_NO_TABLE);
    CHECK_EQ_INT(dec(g_mut, without(0xDB)), JPEG_E_NO_TABLE);

    /* Bad Huffman tables, each inserted ahead of the real ones. */
    struct { const char *what; uint8_t tc_th; uint8_t c1, c2, c3; uint8_t nsym; } bad[] = {
        {"three codes of length 1", 0x00, 3, 0, 0, 3},
        {"two codes of length 1: all ones is reserved", 0x00, 2, 0, 0, 2},
        {"five codes of length 2", 0x00, 0, 5, 0, 5},
        {"class 2", 0x20, 0, 1, 0, 1},
        {"table id 4", 0x04, 0, 1, 0, 1},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        memset(seg, 0, sizeof seg);
        seg[0] = 0xFF; seg[1] = 0xC4;
        seg[2] = 0; seg[3] = (uint8_t)(2 + 1 + 16 + bad[i].nsym);
        seg[4] = bad[i].tc_th;
        seg[5] = bad[i].c1; seg[6] = bad[i].c2; seg[7] = bad[i].c3;
        const size_t n = splice(2, seg, 2 + seg[3]);
        if (dec(g_mut, n) != JPEG_E_HUFF) {
            fprintf(stderr, "bad table not refused: %s\n", bad[i].what);
        }
        CHECK_EQ_INT(dec(g_mut, n), JPEG_E_HUFF);
    }
    /* A table whose symbol list runs past its segment. */
    memset(seg, 0, sizeof seg);
    seg[0] = 0xFF; seg[1] = 0xC4; seg[3] = 2 + 1 + 16 + 1; seg[4] = 0x00; seg[6] = 3;
    CHECK_EQ_INT(dec(g_mut, splice(2, seg, 2 + seg[3])), JPEG_E_HUFF);
    /* A segment too short to hold one table header. */
    seg[3] = 2 + 5;
    CHECK_EQ_INT(dec(g_mut, splice(2, seg, 2 + seg[3])), JPEG_E_HUFF);
}

/* ---- Structure: markers, scan header, size, truncation ------------------------------------------- */

static void test_structure(void) {
    uint8_t seg[8];
    CHECK_EQ_INT(jpeg_decode(NULL, 10, &g_scratch, g_out, 100, &(uint32_t){0}, &(uint32_t){0}),
                 JPEG_E_ARG);
    CHECK_EQ_INT(jpeg_decode(g_base, 10, NULL, g_out, 100, &(uint32_t){0}, &(uint32_t){0}),
                 JPEG_E_ARG);
    CHECK_EQ_INT(jpeg_decode(g_base, 10, &g_scratch, NULL, 100, &(uint32_t){0}, &(uint32_t){0}),
                 JPEG_E_ARG);
    CHECK_EQ_INT(jpeg_decode(g_base, 10, &g_scratch, g_out, 100, NULL, &(uint32_t){0}),
                 JPEG_E_ARG);
    CHECK_EQ_INT(jpeg_peek_size(NULL, 10, &(uint32_t){0}, &(uint32_t){0}), JPEG_E_ARG);

    CHECK_EQ_INT(dec(g_base, 0), JPEG_E_TRUNCATED);
    CHECK_EQ_INT(dec(g_base, 1), JPEG_E_TRUNCATED);
    CHECK_EQ_INT(dec(g_base, 2), JPEG_E_TRUNCATED);        /* SOI and nothing else */
    static const uint8_t png[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    CHECK_EQ_INT(dec(png, sizeof png), JPEG_E_NOT_JPEG);

    /* Markers that may not appear where they do. */
    static const uint8_t stray[][2] = {{0xFF, 0xD0}, {0xFF, 0xD7}, {0xFF, 0xD9}, {0xFF, 0xD8},
                                       {0xFF, 0x01}, {0xFF, 0x02}, {0xFF, 0xBF}, {0xFF, 0xDC},
                                       {0xFF, 0xDF}, {0xFF, 0xF0}, {0xFF, 0xFD}, {0xFF, 0x00}};
    for (size_t i = 0; i < sizeof stray / sizeof stray[0]; i++) {
        CHECK_EQ_INT(dec(g_mut, splice(2, stray[i], 2)), JPEG_E_MARKER);
    }
    static const uint8_t junk[] = {0x12};
    CHECK_EQ_INT(dec(g_mut, splice(2, junk, 1)), JPEG_E_MARKER);   /* a byte between segments */
    const size_t sof = find_seg(g_base, g_base_len, 0xC0);
    CHECK_EQ_INT(dec(g_mut, splice(sof, &g_base[sof], 2 + 2 + 6 + 9)), JPEG_E_MARKER);  /* 2nd SOF */
    reset_mut();
    seg[0] = 0xFF; seg[1] = 0xDD; seg[2] = 0; seg[3] = 5; seg[4] = 0; seg[5] = 0; seg[6] = 0;
    CHECK_EQ_INT(dec(g_mut, splice(2, seg, 7)), JPEG_E_MARKER);    /* DRI with a bad length */
    {   /* SOS ahead of SOF */
        const size_t sos = find_seg(g_base, g_base_len, 0xDA);
        const size_t n = splice(2, &g_base[sos], 2 + 2 + 6 + 2 * 3);
        CHECK_EQ_INT(dec(g_mut, n), JPEG_E_MARKER);
    }
    seg[0] = 0xFF; seg[1] = 0xE0; seg[2] = 0; seg[3] = 1;        /* a segment length below 2 */
    CHECK_EQ_INT(dec(g_mut, splice(2, seg, 4)), JPEG_E_MARKER);

    /* Scan header. */
    const size_t sos = find_seg(g_base, g_base_len, 0xDA);
    reset_mut();
    g_mut[sos + 4] = 2;                                        /* Ns = 2 */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_SCAN);
    reset_mut();
    g_mut[sos + 5] ^= 0x40;                                    /* component id mismatch */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_SCAN);
    reset_mut();
    g_mut[sos + 5 + 6] = 1;                                    /* Ss = 1 */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_SCAN);
    reset_mut();
    g_mut[sos + 5 + 7] = 62;                                   /* Se = 62 */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_SCAN);
    reset_mut();
    g_mut[sos + 5 + 8] = 0x01;                                 /* Al = 1 */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_SCAN);
    reset_mut();
    g_mut[sos + 6] = 0x44;                                     /* Td = 4 */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_NO_TABLE);
    reset_mut();
    g_mut[sos + 6] = 0x33;                                     /* a table that was never defined */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_NO_TABLE);
    reset_mut();
    g_mut[find_seg(g_base, g_base_len, 0xC0) + 10 + 2] = 3;    /* luma uses quantisation table 3 */
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_NO_TABLE);
}

static void test_size(void) {
    const size_t sof = find_seg(g_base, g_base_len, 0xC0);
    uint32_t pw = 0, ph = 0;
    CHECK_EQ_INT(jpeg_peek_size(g_base, g_base_len, &pw, &ph), JPEG_OK);
    CHECK_EQ_INT(pw, 33);
    CHECK_EQ_INT(ph, 17);
    const size_t need = 33 * 17 * 3;
    uint32_t w = 0, h = 0;
    memset(g_out, 0xA5, sizeof g_out);
    CHECK_EQ_INT(jpeg_decode(g_base, g_base_len, &g_scratch, g_out, need, &w, &h), JPEG_OK);
    w = h = 0;
    CHECK_EQ_INT(jpeg_decode(g_base, g_base_len, &g_scratch, g_out, need - 1, &w, &h), JPEG_E_SIZE);
    CHECK_EQ_INT(w, 33);                                       /* the size is reported anyway */
    CHECK_EQ_INT(h, 17);
    CHECK_EQ_INT(dec_cap(g_base, g_base_len, 0), JPEG_E_SIZE);
    CHECK_EQ_INT(dec_cap(g_base, g_base_len, 1), JPEG_E_SIZE);
    reset_mut();                                               /* zero width, zero height */
    g_mut[sof + 7] = g_mut[sof + 8] = 0;
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_SIZE);
    reset_mut();
    g_mut[sof + 5] = g_mut[sof + 6] = 0;
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_SIZE);
    reset_mut();                                               /* 65535 x 65535 in a 12 KB buffer */
    g_mut[sof + 5] = g_mut[sof + 6] = g_mut[sof + 7] = g_mut[sof + 8] = 0xFF;
    CHECK_EQ_INT(dec(g_mut, g_base_len), JPEG_E_SIZE);
    CHECK_EQ_INT(jpeg_peek_size(g_mut, g_base_len, &pw, &ph), JPEG_OK);   /* peek only reads */
    CHECK_EQ_INT(pw, 65535);
    CHECK_EQ_INT(ph, 65535);
    /* A size that fits the buffer but is not what the data holds: refused, not read past. */
    reset_mut();
    g_mut[sof + 5] = 0x00; g_mut[sof + 6] = 0x30;              /* height 48 */
    g_mut[sof + 7] = 0x00; g_mut[sof + 8] = 0x40;              /* width 64 */
    CHECK(dec(g_mut, g_base_len) < 0);

    /* Peek needs only the headers up to the frame header. */
    CHECK_EQ_INT(jpeg_peek_size(g_base, sof + 2 + 2 + 6 + 9, &pw, &ph), JPEG_OK);
    CHECK_EQ_INT(jpeg_peek_size(g_base, sof + 2 + 2 + 6 + 9 - 1, &pw, &ph), JPEG_E_TRUNCATED);
    CHECK_EQ_INT(jpeg_peek_size(g_base, 1, &pw, &ph), JPEG_E_TRUNCATED);
    const size_t n = without(0xC4);
    CHECK_EQ_INT(jpeg_peek_size(g_mut, n, &pw, &ph), JPEG_OK);
}

static void test_truncation(void) {
    CHECK_EQ_INT(dec(g_base, g_base_len), JPEG_OK);
    CHECK_EQ_INT(dec(g_base, g_base_len - 1), JPEG_E_TRUNCATED);   /* EOI cut to one byte */
    CHECK_EQ_INT(dec(g_base, g_base_len - 2), JPEG_E_TRUNCATED);   /* no EOI at all */
    const size_t sos = find_seg(g_base, g_base_len, 0xDA);
    const size_t scan = sos + 14;                                  /* first entropy byte */
    CHECK_EQ_INT(dec(g_base, scan), JPEG_E_TRUNCATED);             /* headers only */
    CHECK_EQ_INT(dec(g_base, scan + 3), JPEG_E_TRUNCATED);
    CHECK_EQ_INT(dec(g_base, (scan + g_base_len) / 2), JPEG_E_TRUNCATED);
    CHECK_EQ_INT(dec(g_base, sos + 4), JPEG_E_TRUNCATED);          /* inside the SOS header */
}

/* ---- Hand-made 8 x 8 grey files -------------------------------------------------------------------- */

typedef struct {
    uint8_t buf[512];
    size_t n;
    uint32_t acc;
    int nbits;
    int in_data;
} bw_t;

static void bw_byte(bw_t *b, uint8_t v) {
    b->buf[b->n++] = v;
    if (b->in_data && v == 0xFF) {
        b->buf[b->n++] = 0x00;                                 /* byte stuffing */
    }
}

static void bw_bytes(bw_t *b, const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        bw_byte(b, p[i]);
    }
}

static void bw_bits(bw_t *b, unsigned val, int nbits) {
    for (int i = nbits - 1; i >= 0; i--) {
        b->acc = (b->acc << 1) | ((val >> i) & 1u);
        if (++b->nbits == 8) {
            bw_byte(b, (uint8_t)b->acc);
            b->acc = 0;
            b->nbits = 0;
        }
    }
}

static void bw_pad(bw_t *b) {
    while (b->nbits != 0) {
        bw_bits(b, 1, 1);
    }
}

/* A DHT segment for one table whose n symbols all have codes of the same length. */
static void bw_dht(bw_t *b, uint8_t tc_th, int code_len, const uint8_t *syms, size_t n) {
    static const uint8_t head[] = {0xFF, 0xC4, 0x00};
    bw_bytes(b, head, sizeof head);
    bw_byte(b, (uint8_t)(2 + 1 + 16 + n));
    bw_byte(b, tc_th);
    for (int l = 1; l <= 16; l++) {
        bw_byte(b, (uint8_t)(l == code_len ? n : 0));
    }
    bw_bytes(b, syms, n);
}

/* SOI, DQT (q0 for DC, q1 for the first AC, 1 elsewhere), SOF0 8x8 grey, a DC table of three
 * 2-bit codes (00 = size 0, 01 = size 1, 10 = size 12) and an AC table of seven 3-bit codes
 * (000 EOB, 001 run 0 size 1, 010 ZRL, 011 0x10 = EOBn, 100 run 15 size 1, 101 size 11,
 * 110 run 1 size 1), the SOS header. The entropy data follows. */
static void grey_head(bw_t *b, int q0, int q1) {
    memset(b, 0, sizeof *b);
    static const uint8_t soi[] = {0xFF, 0xD8};
    bw_bytes(b, soi, 2);
    static const uint8_t dqt[] = {0xFF, 0xDB, 0x00, 0x43, 0x00};
    bw_bytes(b, dqt, 5);
    bw_byte(b, (uint8_t)q0);
    bw_byte(b, (uint8_t)q1);
    for (int i = 2; i < 64; i++) {
        bw_byte(b, 1);
    }
    static const uint8_t sof[] = {0xFF, 0xC0, 0x00, 0x0B, 0x08, 0x00, 0x08, 0x00, 0x08, 0x01,
                                  0x01, 0x11, 0x00};
    bw_bytes(b, sof, sizeof sof);
    static const uint8_t dc_syms[] = {0, 1, 12};
    static const uint8_t ac_syms[] = {0x00, 0x01, 0xF0, 0x10, 0xF1, 0x0B, 0x11};
    bw_dht(b, 0x00, 2, dc_syms, sizeof dc_syms);
    bw_dht(b, 0x10, 3, ac_syms, sizeof ac_syms);
    static const uint8_t sos[] = {0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3F, 0x00};
    bw_bytes(b, sos, sizeof sos);
    b->in_data = 1;
}

static void grey_end(bw_t *b, int with_eoi) {
    bw_pad(b);
    b->in_data = 0;
    if (with_eoi) {
        b->buf[b->n++] = 0xFF;
        b->buf[b->n++] = 0xD9;
    }
}

static int grey_dec(const bw_t *b, uint8_t *px) {
    uint32_t w = 0, h = 0;
    uint8_t rgb[8 * 8 * 3];
    const int rc = jpeg_decode(b->buf, b->n, &g_scratch, rgb, sizeof rgb, &w, &h);
    if (rc == JPEG_OK) {
        for (int i = 0; i < 64; i++) {
            px[i] = rgb[3 * i];
            CHECK(rgb[3 * i] == rgb[3 * i + 1] && rgb[3 * i] == rgb[3 * i + 2]);
        }
    }
    return rc;
}

static void test_handmade(void) {
    bw_t b;
    uint8_t px[64];

    grey_head(&b, 16, 200);                       /* DC size 0, EOB: flat 128 */
    bw_bits(&b, 0x0, 2); bw_bits(&b, 0x0, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_OK);
    for (int i = 0; i < 64; i++) {
        CHECK_EQ_INT(px[i], 128);
    }

    grey_head(&b, 16, 200);                       /* DC +1 (x16 = 16, /8 = +2) */
    bw_bits(&b, 0x1, 2); bw_bits(&b, 1, 1); bw_bits(&b, 0x0, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_OK);
    for (int i = 0; i < 64; i++) {
        CHECK_EQ_INT(px[i], 130);
    }

    grey_head(&b, 16, 200);                       /* DC -1 */
    bw_bits(&b, 0x1, 2); bw_bits(&b, 0, 1); bw_bits(&b, 0x0, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_OK);
    CHECK_EQ_INT(px[0], 126);

    grey_head(&b, 16, 200);                       /* one AC term: 200 * cos((2x+1) pi / 16) / 2^1.5 */
    bw_bits(&b, 0x0, 2); bw_bits(&b, 0x1, 3); bw_bits(&b, 1, 1); bw_bits(&b, 0x0, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_OK);
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            const double want = 128.0 + 0.25 * (1.0 / sqrt(2.0)) * 200.0 *
                                cos((2 * x + 1) * 3.14159265358979323846 / 16.0);
            CHECK_NEAR(px[y * 8 + x], want, 1.0);
        }
    }

    grey_head(&b, 16, 200);                       /* ZRL, then a coefficient, then EOB: valid */
    bw_bits(&b, 0x0, 2); bw_bits(&b, 0x2, 3); bw_bits(&b, 0x1, 3); bw_bits(&b, 1, 1);
    bw_bits(&b, 0x0, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_OK);

    grey_head(&b, 16, 200);                       /* fill bytes before the EOI are allowed */
    bw_bits(&b, 0x0, 2); bw_bits(&b, 0x0, 3);
    grey_end(&b, 0);
    b.buf[b.n++] = 0xFF; b.buf[b.n++] = 0xFF; b.buf[b.n++] = 0xFF; b.buf[b.n++] = 0xD9;
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_OK);

    grey_head(&b, 16, 200);                       /* DC size 12 */
    bw_bits(&b, 0x2, 2); bw_bits(&b, 0, 12); bw_bits(&b, 0x0, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_DATA);

    grey_head(&b, 16, 200);                       /* EOBn (0x10) */
    bw_bits(&b, 0x0, 2); bw_bits(&b, 0x3, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_DATA);

    grey_head(&b, 16, 200);                       /* run 15 + size 1, four times: 65 > 63 */
    bw_bits(&b, 0x0, 2);
    for (int i = 0; i < 4; i++) {
        bw_bits(&b, 0x4, 3); bw_bits(&b, 1, 1);
    }
    bw_bits(&b, 0x0, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_DATA);

    grey_head(&b, 16, 200);                       /* three of them end at 49: still fine */
    bw_bits(&b, 0x0, 2);
    for (int i = 0; i < 3; i++) {
        bw_bits(&b, 0x4, 3); bw_bits(&b, 1, 1);
    }
    bw_bits(&b, 0x0, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_OK);

    grey_head(&b, 16, 200);                       /* three ZRL (k = 49), then run 1 size 1: fine */
    bw_bits(&b, 0x0, 2);
    for (int i = 0; i < 3; i++) {
        bw_bits(&b, 0x2, 3);                      /* ZRL x3: k = 49 */
    }
    bw_bits(&b, 0x6, 3); bw_bits(&b, 1, 1);       /* run 1: k = 50 + 1 = 51 */
    bw_bits(&b, 0x0, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_OK);

    grey_head(&b, 16, 200);                       /* four ZRL: the fourth leaves the block */
    bw_bits(&b, 0x0, 2);
    for (int i = 0; i < 4; i++) {
        bw_bits(&b, 0x2, 3);
    }
    bw_bits(&b, 0x0, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_DATA);

    /* The edge of the block. Fifteen single coefficients put k at 16, two ZRL at 48. */
    grey_head(&b, 16, 200);                       /* a third ZRL would land on k = 64: refused */
    bw_bits(&b, 0x0, 2);
    for (int i = 0; i < 15; i++) {
        bw_bits(&b, 0x1, 3); bw_bits(&b, 1, 1);
    }
    for (int i = 0; i < 3; i++) {
        bw_bits(&b, 0x2, 3);
    }
    grey_end(&b, 1);                              /* no EOB: a decoder that let k reach 64 would end here */
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_DATA);

    grey_head(&b, 16, 200);                       /* run 15 size 1 at k = 48 fills the block */
    bw_bits(&b, 0x0, 2);                          /* up to coefficient 63: valid, and no EOB */
    for (int i = 0; i < 15; i++) {
        bw_bits(&b, 0x1, 3); bw_bits(&b, 1, 1);
    }
    for (int i = 0; i < 2; i++) {
        bw_bits(&b, 0x2, 3);
    }
    bw_bits(&b, 0x4, 3); bw_bits(&b, 1, 1);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_OK);

    grey_head(&b, 16, 200);                       /* run 15 size 1 at k = 49 would reach 64 */
    bw_bits(&b, 0x0, 2);
    for (int i = 0; i < 16; i++) {
        bw_bits(&b, 0x1, 3); bw_bits(&b, 1, 1);
    }
    for (int i = 0; i < 2; i++) {
        bw_bits(&b, 0x2, 3);
    }
    bw_bits(&b, 0x4, 3); bw_bits(&b, 1, 1);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_DATA);

    grey_head(&b, 16, 200);                       /* AC size 11 */
    bw_bits(&b, 0x0, 2); bw_bits(&b, 0x5, 3); bw_bits(&b, 0, 11); bw_bits(&b, 0x0, 3);
    grey_end(&b, 1);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_DATA);

    grey_head(&b, 16, 200);                       /* the data ends in the middle of the block */
    bw_bits(&b, 0x0, 2);
    grey_end(&b, 0);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_TRUNCATED);

    grey_head(&b, 16, 200);                       /* a marker (EOI) where the block needs bits */
    bw_bits(&b, 0x0, 2);
    bw_pad(&b);
    b.in_data = 0;
    b.buf[b.n++] = 0xFF; b.buf[b.n++] = 0xD9;
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_MARKER);

    grey_head(&b, 16, 200);                       /* one whole byte of junk before the EOI */
    bw_bits(&b, 0x0, 2); bw_bits(&b, 0x0, 3);
    grey_end(&b, 0);
    b.buf[b.n++] = 0x12;
    b.buf[b.n++] = 0xFF; b.buf[b.n++] = 0xD9;
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_DATA);

    grey_head(&b, 16, 200);                       /* no EOI */
    bw_bits(&b, 0x0, 2); bw_bits(&b, 0x0, 3);
    grey_end(&b, 0);
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_TRUNCATED);

    grey_head(&b, 16, 200);                       /* a second SOI where the EOI belongs */
    bw_bits(&b, 0x0, 2); bw_bits(&b, 0x0, 3);
    grey_end(&b, 0);
    b.buf[b.n++] = 0xFF; b.buf[b.n++] = 0xD8;
    CHECK_EQ_INT(grey_dec(&b, px), JPEG_E_MARKER);
}

/* ---- Restart markers ------------------------------------------------------------------------------- */

static void test_restart(void) {
    uint8_t rst[8192];
    const size_t n = load("420_q85_rstrow_64x48", rst);
    CHECK_EQ_INT(dec(rst, n), JPEG_OK);
    size_t first = 0;
    for (size_t i = find_seg(rst, n, 0xDA) + 14; i + 1 < n; i++) {
        if (rst[i] == 0xFF && rst[i + 1] >= 0xD0 && rst[i + 1] <= 0xD7) {
            first = i;
            break;
        }
    }
    CHECK(first != 0);
    memcpy(g_mut, rst, n);
    g_mut[first + 1] = 0xD1;                       /* the first restart must be RST0 */
    CHECK_EQ_INT(dec(g_mut, n), JPEG_E_MARKER);
    memcpy(g_mut, rst, n);
    g_mut[first] = 0x00;                           /* the marker is gone: data where it belongs */
    CHECK(dec(g_mut, n) < 0);
    memcpy(g_mut, rst, n);
    memmove(g_mut + first, g_mut + first + 2, n - first - 2);   /* the marker is missing */
    CHECK(dec(g_mut, n - 2) < 0);
    /* A restart interval of 1 on a file that has none: the decoder wants markers that are not there. */
    const size_t sof = find_seg(g_base, g_base_len, 0xC0);
    static const uint8_t dri[] = {0xFF, 0xDD, 0x00, 0x04, 0x00, 0x01};
    const size_t m = splice(sof, dri, sizeof dri);
    CHECK(dec(g_mut, m) < 0);
}

int main(void) {
    g_base_len = load("444_q85_33x17", g_base);
    CHECK(g_base_len > 0);
    CHECK_EQ_INT(dec(g_base, g_base_len), JPEG_OK);
    test_frame_types();
    test_precision_components_sampling();
    test_tables();
    test_structure();
    test_size();
    test_truncation();
    test_handmade();
    test_restart();
    return UT_DONE();
}
