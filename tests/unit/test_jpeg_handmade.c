// SOURCES: qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c
/* tests/unit/test_jpeg_handmade.c -- the entropy decode of the baseline JPEG decoder, on tiny
 * 8 x 8 grey files written here bit by bit with a Huffman code of our own.
 *
 * Writing the stream by hand lets each entropy error be made on purpose: a DC size past 11, EOBn,
 * a run past the block, a ZRL past it, a marker inside the data, junk before EOI. Several of the
 * streams are valid and are decoded, so a refusal there means the error check is wrong and not
 * the stream. The files built from real Pillow output and edited are in test_jpeg_refuse.c. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/jpeg.h"
#include "ut.h"

static jpeg_scratch_t g_scratch;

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

    grey_head(&b, 16, 200);                       /* one AC term: 200 cos((2x+1) pi/16) / 2^1.5 */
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
    grey_end(&b, 1);                              /* no EOB: k reaching 64 would end here */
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

int main(void) {
    test_handmade();
    return UT_DONE();
}
