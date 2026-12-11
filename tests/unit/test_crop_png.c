// SOURCES: qnx/eyes/crop.c
/* tests/unit/test_crop_png.c -- the PNG crop encoder.
 * Parses its own output with an independent reader (table CRC-32, Adler-32 with one final
 * reduction, a stored-block inflater): signature, chunk order IHDR / IDAT / IEND, lengths, every
 * CRC, the zlib header and Adler-32, then compares every decoded pixel with the source.
 * Run with a file name to also write one warehouse crop there, for a decoder outside this repo:
 *   test_crop_png.exe crop.png */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/crop.h"
#include "ut.h"

#define SRC_SZ 1000000u
#define OUT_SZ 1100000u
#define CANARY 0xEE

static uint8_t g_src[SRC_SZ];
static uint8_t g_out[OUT_SZ];
static uint8_t g_pix[SRC_SZ];          /* decoded pixels, packed RGB */
static uint32_t g_crc_tab[256];

static void init_tables(void) {
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) {
            c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
        g_crc_tab[n] = c;
    }
    uint64_t s = 12345;                                   /* a fixed pseudo-random frame */
    for (uint32_t i = 0; i < SRC_SZ; i++) {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        g_src[i] = (uint8_t)(s >> 56);
    }
}

static uint32_t crc_ref(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c = g_crc_tab[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

static uint32_t adler_ref(const uint8_t *p, size_t n) {
    uint64_t a = 1, b = 0;
    for (size_t i = 0; i < n; i++) {
        a += p[i];
        b += a;
    }
    return (uint32_t)(((b % 65521u) << 16) | (a % 65521u));
}

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

typedef struct { int ok; int w, h; int blocks; size_t max_block; } decoded_t;

/* Reads a PNG made by crop_encode_png into g_pix. Any structural fault clears ok. */
static decoded_t decode(const uint8_t *png, size_t len) {
    decoded_t d = { 0, 0, 0, 0, 0 };
    if (len < 8 + 25 + 12 || memcmp(png, "\x89PNG\r\n\x1a\n", 8) != 0) {
        return d;
    }
    size_t pos = 8;
    int stage = 0;                                        /* 0 IHDR, 1 IDAT, 2 IEND, 3 done */
    static uint8_t raw[SRC_SZ + SRC_SZ / 4];
    size_t nraw = 0;
    while (stage < 3) {
        if (pos + 12 > len) {
            return d;
        }
        const uint32_t clen = be32(png + pos);
        if (pos + 12 + (size_t)clen > len) {
            return d;
        }
        const uint8_t *type = png + pos + 4, *data = png + pos + 8;
        if (be32(data + clen) != crc_ref(type, 4 + (size_t)clen)) {
            return d;
        }
        if (stage == 0) {
            if (memcmp(type, "IHDR", 4) != 0 || clen != 13) {
                return d;
            }
            d.w = (int)be32(data);
            d.h = (int)be32(data + 4);
            if (data[8] != 8 || data[9] != 2 || data[10] != 0 || data[11] != 0 || data[12] != 0) {
                return d;
            }
            stage = 1;
        } else if (stage == 1) {
            if (memcmp(type, "IDAT", 4) != 0 || clen < 2 + 5 + 4 + 4) {
                return d;
            }
            if ((data[0] & 0x0F) != 8 || (data[0] >> 4) > 7 || ((data[0] << 8) | data[1]) % 31 ||
                (data[1] & 0x20)) {
                return d;                                 /* method, window, FCHECK, no FDICT */
            }
            size_t q = 2;
            int final = 0;
            while (!final) {
                if (q + 5 > clen || data[q] > 1) {        /* BFINAL in bit 0, BTYPE 00, no more */
                    return d;
                }
                final = data[q] & 1;
                const size_t n = (size_t)data[q + 1] | ((size_t)data[q + 2] << 8);
                const size_t nn = (size_t)data[q + 3] | ((size_t)data[q + 4] << 8);
                if ((n ^ nn) != 0xFFFFu || q + 5 + n > clen) {
                    return d;
                }
                memcpy(raw + nraw, data + q + 5, n);
                nraw += n;
                q += 5 + n;
                d.blocks++;
                d.max_block = n > d.max_block ? n : d.max_block;
            }
            if (q + 4 != clen || be32(data + q) != adler_ref(raw, nraw)) {
                return d;
            }
            stage = 2;
        } else {
            if (memcmp(type, "IEND", 4) != 0 || clen != 0) {
                return d;
            }
            stage = 3;
        }
        pos += 12 + (size_t)clen;
    }
    const size_t rowlen = 1 + 3 * (size_t)d.w;
    if (pos != len || nraw != rowlen * (size_t)d.h) {
        return d;
    }
    for (int y = 0; y < d.h; y++) {
        if (raw[(size_t)y * rowlen] != 0) {               /* filter type 0 on every row */
            return d;
        }
        memcpy(g_pix + (size_t)y * 3 * (size_t)d.w, raw + (size_t)y * rowlen + 1, 3 * (size_t)d.w);
    }
    d.ok = 1;
    return d;
}

/* Encodes the crop, decodes it again and compares it with the source pixel by pixel. */
static void roundtrip(int w, int h, int stride, int x0, int y0, int cw, int ch, int want_blocks) {
    const size_t need = crop_png_size(cw, ch);
    CHECK(need > 0);
    memset(g_out, CANARY, OUT_SZ);
    const size_t got = crop_encode_png(g_src, w, h, stride, x0, y0, cw, ch, g_out, need);
    CHECK_EQ_INT(got, need);
    int canary_ok = 1;
    for (size_t i = need; i < need + 64; i++) {            /* exact-fit buffer: nothing past it */
        canary_ok &= g_out[i] == CANARY;
    }
    CHECK(canary_ok);
    const decoded_t d = decode(g_out, got);
    CHECK(d.ok);
    CHECK_EQ_INT(d.w, cw);
    CHECK_EQ_INT(d.h, ch);
    CHECK_EQ_INT(d.blocks, want_blocks);
    if (want_blocks > 1) {
        CHECK_EQ_INT(d.max_block, 65535);
    }
    long bad = 0;
    for (int y = 0; y < ch; y++) {
        for (int x = 0; x < cw; x++) {
            for (int c = 0; c < 3; c++) {
                bad += g_pix[((size_t)y * (size_t)cw + (size_t)x) * 3 + (size_t)c] !=
                       g_src[(size_t)(y0 + y) * (size_t)stride + 3 * (size_t)(x0 + x) + (size_t)c];
            }
        }
    }
    CHECK_EQ_INT(bad, 0);
}

static void test_shapes(void) {
    CHECK_EQ_INT(crop_png_size(1, 1), 72);                 /* 8 + 25 + 27 + 12, worked by hand */
    roundtrip(640, 480, 1920, 0, 0, 1, 1, 1);
    roundtrip(640, 480, 1920, 5, 7, 2, 3, 1);
    roundtrip(640, 480, 1920, 10, 100, 300, 1, 1);
    roundtrip(640, 480, 1920, 639, 479, 1, 1, 1);          /* the last pixel */
    roundtrip(640, 480, 1933, 20, 30, 100, 50, 1);         /* padded rows */
    roundtrip(640, 480, 1920, 3, 4, 200, 120, 2);          /* 72120 raw bytes: two blocks */
    roundtrip(640, 480, 1920, 0, 0, 640, 480, 15);         /* the whole frame */
}

/* Block-size boundaries: raw = ch * (1 + 3 cw). */
static void test_block_boundaries(void) {
    roundtrip(1500, 20, 4500, 7, 3, 1456, 15, 1);          /* 15 * 4369 = 65535: one full block */
    roundtrip(21845, 1, 3 * 21845, 0, 0, 21845, 1, 2);     /* 65536 = 65535 + 1 */
    roundtrip(1500, 40, 4500, 0, 5, 1456, 30, 2);          /* 131070 = 2 * 65535 */
}

static void test_refusals(void) {
    const size_t need = crop_png_size(10, 10);
    CHECK_EQ_INT(crop_png_size(0, 5), 0);
    CHECK_EQ_INT(crop_png_size(5, 0), 0);
    CHECK_EQ_INT(crop_png_size(-1, 3), 0);
    CHECK_EQ_INT(crop_png_size(3, -1), 0);
    struct { int w, h, stride, x0, y0, cw, ch; } T[] = {
        { 640, 480, 1920, 0, 0, 0, 10 },        /* cw 0 */
        { 640, 480, 1920, 0, 0, 10, 0 },        /* ch 0 */
        { 640, 480, 1920, -1, 0, 10, 10 },      /* left of the frame */
        { 640, 480, 1920, 0, -1, 10, 10 },      /* above it */
        { 640, 480, 1920, 631, 0, 10, 10 },     /* one pixel too far right */
        { 640, 480, 1920, 0, 471, 10, 10 },     /* one pixel too far down */
        { 640, 480, 1920, 0, 0, 641, 10 },      /* wider than the frame */
        { 640, 480, 1920, 0, 0, 10, 481 },      /* taller than the frame */
        { 640, 480, 1919, 0, 0, 10, 10 },       /* stride under 3 * w */
        { 0, 480, 1920, 0, 0, 10, 10 },         /* empty frame */
        { 640, 0, 1920, 0, 0, 10, 10 },
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        memset(g_out, CANARY, 4096);
        CHECK_EQ_INT(crop_encode_png(g_src, T[i].w, T[i].h, T[i].stride, T[i].x0, T[i].y0,
                                     T[i].cw, T[i].ch, g_out, OUT_SZ), 0);
        CHECK(g_out[0] == CANARY && g_out[need - 1] == CANARY);   /* nothing written */
    }
    memset(g_out, CANARY, 4096);
    CHECK_EQ_INT(crop_encode_png(g_src, 640, 480, 1920, 0, 0, 10, 10, g_out, need - 1), 0);
    CHECK(g_out[0] == CANARY && g_out[need - 1] == CANARY);       /* too small: nothing written */
    CHECK_EQ_INT(crop_encode_png(g_src, 640, 480, 1920, 0, 0, 10, 10, g_out, 0), 0);
    CHECK_EQ_INT(crop_encode_png(NULL, 640, 480, 1920, 0, 0, 10, 10, g_out, need), 0);
    CHECK_EQ_INT(crop_encode_png(g_src, 640, 480, 1920, 0, 0, 10, 10, NULL, need), 0);
    CHECK_EQ_INT(crop_encode_png(g_src, 640, 480, 1920, 0, 0, 10, 10, g_out, need), need);
}

/* The reader above must have teeth: damaging any single byte of a valid PNG makes it fail. */
static void test_reader_rejects_damage(void) {
    const size_t n = crop_encode_png(g_src, 640, 480, 1920, 4, 4, 3, 2, g_out, OUT_SZ);
    CHECK(n > 0 && decode(g_out, n).ok);
    int missed = 0;
    for (size_t i = 0; i < n; i++) {
        g_out[i] ^= 0x55;
        missed += decode(g_out, n).ok;
        g_out[i] ^= 0x55;
    }
    CHECK_EQ_INT(missed, 0);
    CHECK(!decode(g_out, n - 1).ok);                       /* truncated */
}

/* A known 5 x 4 crop of an 8 x 6 frame: pixel (x, y) = (10 + 20 x, 20 + 30 y, 30 + x + y). */
static void write_sample(const char *path) {
    uint8_t frame[8 * 6 * 3];
    for (int y = 0; y < 6; y++) {
        for (int x = 0; x < 8; x++) {
            frame[(y * 8 + x) * 3 + 0] = (uint8_t)(10 + 20 * x);
            frame[(y * 8 + x) * 3 + 1] = (uint8_t)(20 + 30 * y);
            frame[(y * 8 + x) * 3 + 2] = (uint8_t)(30 + x + y);
        }
    }
    const size_t n = crop_encode_png(frame, 8, 6, 24, 2, 1, 5, 4, g_out, OUT_SZ);
    CHECK(n > 0);
    FILE *f = fopen(path, "wb");
    if (f != NULL) {
        CHECK_EQ_INT(fwrite(g_out, 1, n, f), n);
        fclose(f);
    }
}

int main(int argc, char **argv) {
    init_tables();
    test_shapes();
    test_block_boundaries();
    test_refusals();
    test_reader_rejects_damage();
    if (argc > 1) {
        write_sample(argv[1]);
    }
    return UT_DONE();
}
