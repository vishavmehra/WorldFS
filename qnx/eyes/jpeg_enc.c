/* qnx/eyes/jpeg_enc.c -- baseline JPEG encoder (pure C; contract in jpeg_enc.h). */
#include "jpeg_enc.h"

/* ---- Output: bytes and bits, bounded by the caller's buffer ---- */

typedef struct {
    uint8_t *p, *end;
    int      err;       /* set once the buffer ran out; every later write is dropped */
    uint32_t acc;       /* the low nbits bits are pending, most recent bit last      */
    int      nbits;
} enc_out_t;

typedef struct {
    uint16_t code[256];
    uint8_t  size[256];  /* 0 = the symbol has no code */
} enc_huff_t;

typedef struct {
    enc_out_t  o;
    enc_huff_t huff[4];  /* indexed like jpeg_enc_spec */
    uint8_t    qt[2][64];  /* luma and chroma, natural order, 1..255 */
    float      cs[64];   /* cs[u * 8 + x]: the orthonormal DCT basis, row u, sample x */
    int        pred[3];  /* DC predictors: Y, Cb, Cr */
} enc_t;

static void put_byte(enc_out_t *o, unsigned b) {
    if (o->err || o->p >= o->end) {
        o->err = 1;
        return;
    }
    *o->p++ = (uint8_t)b;
}

static void put16(enc_out_t *o, unsigned v) {
    put_byte(o, v >> 8);
    put_byte(o, v & 0xffu);
}

static void put_bits(enc_out_t *o, unsigned code, int len) {
    o->acc = (o->acc << len) | (code & ((1u << len) - 1u));
    o->nbits += len;
    while (o->nbits >= 8) {
        unsigned b = (o->acc >> (o->nbits - 8)) & 0xffu;
        put_byte(o, b);
        if (b == 0xffu) {
            put_byte(o, 0);   /* byte stuffing: a data 0xFF is never taken for a marker */
        }
        o->nbits -= 8;
    }
}

/* ---- Tables ---- */

static void huff_build(enc_huff_t *h, const jpeg_enc_spec_t *s) {
    unsigned code = 0;
    unsigned k = 0;
    for (int i = 0; i < 256; i++) {
        h->code[i] = 0;
        h->size[i] = 0;
    }
    for (int l = 1; l <= 16; l++) {
        for (int i = 0; i < s->bits[l - 1]; i++, k++) {
            h->code[s->vals[k]] = (uint16_t)code;
            h->size[s->vals[k]] = (uint8_t)l;
            code++;
        }
        code <<= 1;
    }
}

/* libjpeg's quality scaling of a standard table; a baseline file keeps 8-bit steps. */
static void qt_scale(uint8_t out[64], const uint8_t base[64], int quality) {
    int scale = quality < 50 ? 5000 / quality : 200 - 2 * quality;
    for (int i = 0; i < 64; i++) {
        int v = (base[i] * scale + 50) / 100;
        out[i] = (uint8_t)(v < 1 ? 1 : (v > 255 ? 255 : v));
    }
}

/* cos(m * pi / 16) for m = 0..8; the rest of the basis follows by symmetry. */
static void basis_build(float cs[64]) {
    static const float t[9] = { 1.0f, 0.98078528f, 0.92387953f, 0.83146961f, 0.70710678f,
                                0.55557023f, 0.38268343f, 0.19509032f, 0.0f };
    for (int u = 0; u < 8; u++) {
        for (int x = 0; x < 8; x++) {
            int m = ((2 * x + 1) * u) % 32;
            if (m > 16) {
                m = 32 - m;
            }
            float c = m > 8 ? -t[16 - m] : t[m];
            cs[u * 8 + x] = (u == 0 ? 0.35355339f : 0.5f) * c;
        }
    }
}

/* ---- One block: DCT, quantise, Huffman ---- */

static void fdct8(const float cs[64], const float in[64], float out[64]) {
    float tmp[64];
    for (int y = 0; y < 8; y++) {
        for (int u = 0; u < 8; u++) {
            float s = 0.0f;
            for (int x = 0; x < 8; x++) {
                s += cs[u * 8 + x] * in[y * 8 + x];
            }
            tmp[y * 8 + u] = s;
        }
    }
    for (int u = 0; u < 8; u++) {
        for (int v = 0; v < 8; v++) {
            float s = 0.0f;
            for (int y = 0; y < 8; y++) {
                s += cs[v * 8 + y] * tmp[y * 8 + u];
            }
            out[v * 8 + u] = s;
        }
    }
}

static int bit_length(int v) {
    unsigned a = v < 0 ? (unsigned)-v : (unsigned)v;
    int n = 0;
    while (a) {
        n++;
        a >>= 1;
    }
    return n;
}

/* Writes the symbol, then the n low bits of the value (one's complement when negative). */
static void put_symbol(enc_t *e, const enc_huff_t *h, int sym, int v) {
    int n = bit_length(v);
    if (h->size[sym] == 0) {
        e->o.err = 1;   /* cannot happen with the clamps below; refuse rather than corrupt */
        return;
    }
    put_bits(&e->o, h->code[sym], h->size[sym]);
    if (n > 0) {
        put_bits(&e->o, (unsigned)(v < 0 ? v - 1 : v), n);
    }
}

static int round_clamp(float v, int lim) {
    int r = (int)(v >= 0.0f ? v + 0.5f : v - 0.5f);
    return r < -lim ? -lim : (r > lim ? lim : r);
}

/* in: 64 level-shifted samples. tab 0 = luma, 1 = chroma; ci is the DC predictor to use. */
static void put_block(enc_t *e, const float in[64], int tab, int ci) {
    float f[64];
    int q[64];
    const uint8_t *qt = e->qt[tab];
    const enc_huff_t *dc = &e->huff[JPEG_ENC_DC_LUMA + tab];
    const enc_huff_t *ac = &e->huff[JPEG_ENC_AC_LUMA + tab];
    fdct8(e->cs, in, f);
    for (int k = 0; k < 64; k++) {
        int n = jpeg_enc_zigzag[k];
        q[k] = round_clamp(f[n] / (float)qt[n], k == 0 ? 1024 : 1023);
    }
    int diff = q[0] - e->pred[ci];
    e->pred[ci] = q[0];
    put_symbol(e, dc, bit_length(diff), diff);
    int run = 0;
    for (int k = 1; k < 64; k++) {
        if (q[k] == 0) {
            run++;
            continue;
        }
        for (; run > 15; run -= 16) {
            put_symbol(e, ac, 0xf0, 0);   /* ZRL: sixteen zeros */
        }
        put_symbol(e, ac, (run << 4) | bit_length(q[k]), q[k]);
        run = 0;
    }
    if (run > 0) {
        put_symbol(e, ac, 0x00, 0);       /* EOB */
    }
}

/* ---- MCUs: pixels to level-shifted samples ---- */

static const uint8_t *pixel_at(const uint8_t *rgb, int w, int h, int stride, int x, int y) {
    x = x < w ? x : w - 1;
    y = y < h ? y : h - 1;
    return rgb + (size_t)y * (size_t)stride + (size_t)x * 3u;
}

static void mcu_gray(enc_t *e, const uint8_t *rgb, int w, int h, int stride, int x0, int y0) {
    float b[64];
    for (int j = 0; j < 8; j++) {
        for (int i = 0; i < 8; i++) {
            const uint8_t *p = pixel_at(rgb, w, h, stride, x0 + i, y0 + j);
            b[j * 8 + i] = 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2] - 128.0f;
        }
    }
    put_block(e, b, 0, 0);
}

static void mcu_color(enc_t *e, const uint8_t *rgb, int w, int h, int stride, int x0, int y0) {
    float y[256], cb[64], cr[64], b[64];
    for (int i = 0; i < 64; i++) {
        cb[i] = 0.0f;
        cr[i] = 0.0f;
    }
    for (int j = 0; j < 16; j++) {
        for (int i = 0; i < 16; i++) {
            const uint8_t *p = pixel_at(rgb, w, h, stride, x0 + i, y0 + j);
            float r = p[0], g = p[1], bl = p[2];
            y[j * 16 + i] = 0.299f * r + 0.587f * g + 0.114f * bl - 128.0f;
            /* The +128 of the chroma and its level shift cancel; each sample is a 2x2 mean. */
            cb[(j >> 1) * 8 + (i >> 1)] += 0.25f * (-0.168736f * r - 0.331264f * g + 0.5f * bl);
            cr[(j >> 1) * 8 + (i >> 1)] += 0.25f * (0.5f * r - 0.418688f * g - 0.081312f * bl);
        }
    }
    for (int blk = 0; blk < 4; blk++) {   /* the four luma blocks, left to right, top to bottom */
        int bx = (blk & 1) * 8, by = (blk >> 1) * 8;
        for (int j = 0; j < 8; j++) {
            for (int i = 0; i < 8; i++) {
                b[j * 8 + i] = y[(by + j) * 16 + bx + i];
            }
        }
        put_block(e, b, 0, 0);
    }
    put_block(e, cb, 1, 1);
    put_block(e, cr, 1, 2);
}

/* ---- Headers ---- */

static void put_dqt(enc_t *e, int tab) {
    put_byte(&e->o, (unsigned)tab);   /* 8-bit precision, table id */
    for (int k = 0; k < 64; k++) {
        put_byte(&e->o, e->qt[tab][jpeg_enc_zigzag[k]]);
    }
}

static void put_dht(enc_out_t *o, int idx) {
    const jpeg_enc_spec_t *s = &jpeg_enc_spec[idx];
    put_byte(o, (unsigned)(((idx >> 1) << 4) | (idx & 1)));   /* class (0 DC, 1 AC), id */
    for (int i = 0; i < 16; i++) {
        put_byte(o, s->bits[i]);
    }
    for (int i = 0; i < s->n; i++) {
        put_byte(o, s->vals[i]);
    }
}

static void put_headers(enc_t *e, int w, int h, int gray) {
    enc_out_t *o = &e->o;
    int nc = gray ? 1 : 3;
    int ntab = gray ? 1 : 2;
    static const uint8_t jfif[] = { 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0 };
    put16(o, 0xffd8);                                 /* SOI */
    put16(o, 0xffe0);                                 /* APP0 */
    put16(o, 2 + sizeof jfif);
    for (size_t i = 0; i < sizeof jfif; i++) {
        put_byte(o, jfif[i]);
    }
    put16(o, 0xffdb);                                 /* DQT */
    put16(o, (unsigned)(2 + 65 * ntab));
    for (int t = 0; t < ntab; t++) {
        put_dqt(e, t);
    }
    put16(o, 0xffc0);                                 /* SOF0 */
    put16(o, (unsigned)(8 + 3 * nc));
    put_byte(o, 8);
    put16(o, (unsigned)h);
    put16(o, (unsigned)w);
    put_byte(o, (unsigned)nc);
    for (int c = 0; c < nc; c++) {
        put_byte(o, (unsigned)(c + 1));
        put_byte(o, c == 0 && !gray ? 0x22u : 0x11u);   /* luma 2x2 in colour, else 1x1 */
        put_byte(o, c == 0 ? 0u : 1u);
    }
    put16(o, 0xffc4);                                 /* DHT */
    unsigned len = 2;
    for (int t = 0; t < 4; t++) {
        if (!gray || (t & 1) == 0) {
            len += 17u + jpeg_enc_spec[t].n;
        }
    }
    put16(o, len);
    for (int t = 0; t < 4; t++) {
        if (!gray || (t & 1) == 0) {
            put_dht(o, t);
        }
    }
    put16(o, 0xffda);                                 /* SOS */
    put16(o, (unsigned)(6 + 2 * nc));
    put_byte(o, (unsigned)nc);
    for (int c = 0; c < nc; c++) {
        put_byte(o, (unsigned)(c + 1));
        put_byte(o, c == 0 ? 0x00u : 0x11u);          /* DC table, AC table */
    }
    put_byte(o, 0);
    put_byte(o, 63);
    put_byte(o, 0);
}

/* ---- Public ---- */

size_t jpeg_encode(const uint8_t *rgb, int w, int h, int stride, int quality, int gray,
                   uint8_t *out, size_t out_sz) {
    if (!rgb || !out || out_sz == 0 || w < 1 || h < 1 || w > JPEG_ENC_MAX_DIM ||
        h > JPEG_ENC_MAX_DIM || stride < 3 * w || quality < 1 || quality > 100) {
        return 0;
    }
    enc_t e;
    e.o.p = out;
    e.o.end = out + out_sz;
    e.o.err = 0;
    e.o.acc = 0;
    e.o.nbits = 0;
    e.pred[0] = e.pred[1] = e.pred[2] = 0;
    for (int t = 0; t < 4; t++) {
        huff_build(&e.huff[t], &jpeg_enc_spec[t]);
    }
    qt_scale(e.qt[0], jpeg_enc_qt_luma, quality);
    qt_scale(e.qt[1], jpeg_enc_qt_chroma, quality);
    basis_build(e.cs);
    put_headers(&e, w, h, gray);
    int mcu = gray ? 8 : 16;
    for (int y0 = 0; y0 < h && !e.o.err; y0 += mcu) {
        for (int x0 = 0; x0 < w && !e.o.err; x0 += mcu) {
            if (gray) {
                mcu_gray(&e, rgb, w, h, stride, x0, y0);
            } else {
                mcu_color(&e, rgb, w, h, stride, x0, y0);
            }
        }
    }
    if (e.o.nbits > 0) {
        put_bits(&e.o, 0x7fu, 8 - e.o.nbits);   /* pad the last byte with ones */
    }
    put16(&e.o, 0xffd9);                          /* EOI */
    return e.o.err ? 0 : (size_t)(e.o.p - out);
}
