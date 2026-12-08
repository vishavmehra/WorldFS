/* qnx/eyes/jpeg_huff.c -- baseline JPEG: bit reader, Huffman tables, the entropy decode of one
 * block, and the integer inverse DCT (pure, no allocation, no file-scope data).
 *
 * The input is hostile. The bit reader never reads past `end`; a table index is checked before
 * it is used; arithmetic that a corrupt stream could push out of range is done in 64 bits or
 * clamped first, so no signed overflow happens on any input. */
#include <string.h>

#include "jpeg.h"

/* ---- Bit reader ------------------------------------------------------------------------------ */

void jpeg_bits_init(jpeg_bits_t *b, const uint8_t *p, const uint8_t *end) {
    b->p = p;
    b->end = end;
    b->acc = 0;
    b->nbits = 0;
    b->marker = 0;
}

/* Tops the accumulator up to more than 24 bits, or until a marker or the end of the data stops
 * it. 0xFF 0x00 is a data byte 0xFF; 0xFF 0xFF... are fill bytes; 0xFF then anything else is a
 * marker, which is never consumed: p is left on the 0xFF just before the marker byte. */
static void bits_fill(jpeg_bits_t *b) {
    while (b->nbits <= 24 && b->marker == 0) {
        if (b->p >= b->end) {
            b->marker = JPEG_M_END;
            break;
        }
        uint32_t c = *b->p;
        if (c == 0xFF) {
            const uint8_t *q = b->p + 1;
            while (q < b->end && *q == 0xFF) {
                q++;
            }
            if (q >= b->end) {
                b->p = q;
                b->marker = JPEG_M_END;
                break;
            }
            if (*q != 0x00) {
                b->marker = *q;
                b->p = q - 1;
                break;
            }
            b->p = q + 1;
        } else {
            b->p++;
        }
        b->acc = (b->acc << 8) | c;
        b->nbits += 8;
    }
}

static int bits_get(jpeg_bits_t *b, int n) {   /* n in 1..16; -1 when the data ran out */
    if (b->nbits < n) {
        bits_fill(b);
        if (b->nbits < n) {
            return -1;
        }
    }
    b->nbits -= n;
    return (int)((b->acc >> b->nbits) & ((1u << n) - 1u));
}

/* Why the entropy data stopped: the input ended, or a marker came where data was needed. */
static int bits_err(const jpeg_bits_t *b) {
    return b->marker == JPEG_M_END ? JPEG_E_TRUNCATED : JPEG_E_MARKER;
}

int jpeg_bits_sync(jpeg_bits_t *b, int *marker) {
    if (b->nbits >= 8) {
        return JPEG_E_DATA;      /* whole bytes the scan did not use: junk before the marker */
    }
    b->nbits = 0;
    b->acc = 0;
    if (b->marker == 0) {
        const uint8_t *q = b->p;
        if (q >= b->end) {
            return JPEG_E_TRUNCATED;
        }
        if (*q != 0xFF) {
            return JPEG_E_DATA;
        }
        while (q < b->end && *q == 0xFF) {
            q++;
        }
        if (q >= b->end) {
            return JPEG_E_TRUNCATED;
        }
        if (*q == 0x00) {
            return JPEG_E_DATA;
        }
        b->marker = *q;
        b->p = q - 1;
    }
    if (b->marker == JPEG_M_END) {
        return JPEG_E_TRUNCATED;
    }
    *marker = b->marker;
    return JPEG_OK;
}

/* ---- Huffman tables -------------------------------------------------------------------------- */

int jpeg_huff_build(jpeg_huff_t *t, const uint8_t counts[16], const uint8_t *vals, unsigned total) {
    t->defined = 0;
    if (total > 256) {
        return JPEG_E_HUFF;
    }
    int32_t code = 0;
    unsigned k = 0;
    t->maxcode[0] = -1;
    t->valoff[0] = 0;
    for (int l = 1; l <= 16; l++) {
        const unsigned n = counts[l - 1];
        if (n == 0) {
            t->maxcode[l] = -1;
            t->valoff[l] = 0;
        } else {
            t->valoff[l] = (int32_t)k - code;
            code += (int32_t)n;
            k += n;
            /* Canonical codes must fit their length, and the all-ones code is reserved, so
             * "one past the last code" has to stay below 2^l. This is what refuses an
             * over-subscribed table. */
            if (code >= (1 << l)) {
                return JPEG_E_HUFF;
            }
            t->maxcode[l] = code - 1;
        }
        code <<= 1;
    }
    if (k != total) {
        return JPEG_E_HUFF;
    }
    memcpy(t->val, vals, total);
    t->nvals = (uint16_t)total;
    t->defined = 1;
    return JPEG_OK;
}

/* One Huffman symbol. Looks at the next 16 bits (zero-padded when the data is about to end) and
 * walks the lengths. -1: the data ran out. -2: no code matches. */
static int huff_sym(jpeg_bits_t *b, const jpeg_huff_t *h) {
    if (b->nbits < 16) {
        bits_fill(b);
    }
    const int avail = b->nbits;
    const uint32_t win = avail >= 16 ? (b->acc >> (avail - 16)) & 0xFFFFu
                                     : (b->acc << (16 - avail)) & 0xFFFFu;
    for (int l = 1; l <= 16; l++) {
        const int32_t code = (int32_t)(win >> (16 - l));
        if (code <= h->maxcode[l]) {
            if (l > avail) {
                return -1;
            }
            b->nbits -= l;
            const int32_t idx = code + h->valoff[l];
            if (idx < 0 || idx >= (int32_t)h->nvals) {
                return -2;
            }
            return h->val[idx];
        }
    }
    return avail < 16 ? -1 : -2;
}

static int32_t extend(int v, int s) {
    return v < (1 << (s - 1)) ? v - (1 << s) + 1 : v;
}

int jpeg_block_decode(jpeg_bits_t *b, const jpeg_huff_t *dc, const jpeg_huff_t *ac,
                      const uint16_t qt[64], const uint8_t zz[64], int32_t *pred,
                      int32_t coef[64]) {
    memset(coef, 0, 64 * sizeof coef[0]);
    int sym = huff_sym(b, dc);
    if (sym < 0) {
        return sym == -1 ? bits_err(b) : JPEG_E_DATA;
    }
    if (sym > 11) {
        return JPEG_E_DATA;      /* 8-bit baseline: the largest DC difference has 11 bits */
    }
    int32_t diff = 0;
    if (sym > 0) {
        const int v = bits_get(b, sym);
        if (v < 0) {
            return bits_err(b);
        }
        diff = extend(v, sym);
    }
    /* The clamp only matters for a corrupt stream: it keeps the product below in 32 bits. */
    int32_t p = *pred + diff;
    p = p > 32767 ? 32767 : (p < -32768 ? -32768 : p);
    *pred = p;
    coef[0] = p * (int32_t)qt[0];

    for (int k = 1; k < 64;) {
        sym = huff_sym(b, ac);
        if (sym < 0) {
            return sym == -1 ? bits_err(b) : JPEG_E_DATA;
        }
        const int run = sym >> 4;
        const int size = sym & 15;
        if (size == 0) {
            if (run == 0) {
                break;                       /* EOB */
            }
            if (run != 15) {
                return JPEG_E_DATA;          /* EOBn belongs to progressive scans */
            }
            k += 16;                         /* ZRL: sixteen zeros, then a coefficient must follow */
            if (k > 63) {
                return JPEG_E_DATA;
            }
            continue;
        }
        k += run;
        if (k > 63 || size > 10) {
            return JPEG_E_DATA;
        }
        const int v = bits_get(b, size);
        if (v < 0) {
            return bits_err(b);
        }
        coef[zz[k]] = extend(v, size) * (int32_t)qt[k];
        k++;
    }
    return JPEG_OK;
}

/* ---- Integer inverse DCT: the libjpeg "islow" algorithm --------------------------------------- */

#define CONST_BITS 13
#define PASS1_BITS 2
#define FIX_0_298631336 2446
#define FIX_0_390180644 3196
#define FIX_0_541196100 4433
#define FIX_0_765366865 6270
#define FIX_0_899976223 7373
#define FIX_1_175875602 9633
#define FIX_1_501321110 12299
#define FIX_1_847759065 15137
#define FIX_1_961570560 16069
#define FIX_2_053119869 16819
#define FIX_2_562915447 20995
#define FIX_3_072711026 25172

#define MUL(x, c) ((int64_t)(x) * (c))
#define DESCALE(x, n) (((x) + ((int64_t)1 << ((n) - 1))) >> (n))

/* One 8-point inverse DCT. The outputs carry a factor 2^CONST_BITS. */
static void idct_1d(const int64_t in[8], int64_t out[8]) {
    int64_t z1 = MUL(in[2] + in[6], FIX_0_541196100);
    const int64_t e2 = z1 + MUL(in[6], -FIX_1_847759065);
    const int64_t e3 = z1 + MUL(in[2], FIX_0_765366865);
    const int64_t e0 = (in[0] + in[4]) * (1 << CONST_BITS);
    const int64_t e1 = (in[0] - in[4]) * (1 << CONST_BITS);
    const int64_t t10 = e0 + e3, t13 = e0 - e3, t11 = e1 + e2, t12 = e1 - e2;

    int64_t t0 = in[7], t1 = in[5], t2 = in[3], t3 = in[1];
    z1 = t0 + t3;
    int64_t z2 = t1 + t2, z3 = t0 + t2, z4 = t1 + t3;
    const int64_t z5 = MUL(z3 + z4, FIX_1_175875602);
    t0 = MUL(t0, FIX_0_298631336);
    t1 = MUL(t1, FIX_2_053119869);
    t2 = MUL(t2, FIX_3_072711026);
    t3 = MUL(t3, FIX_1_501321110);
    z1 = MUL(z1, -FIX_0_899976223);
    z2 = MUL(z2, -FIX_2_562915447);
    z3 = MUL(z3, -FIX_1_961570560) + z5;
    z4 = MUL(z4, -FIX_0_390180644) + z5;
    t0 += z1 + z3;
    t1 += z2 + z4;
    t2 += z2 + z3;
    t3 += z1 + z4;

    out[0] = t10 + t3; out[7] = t10 - t3;
    out[1] = t11 + t2; out[6] = t11 - t2;
    out[2] = t12 + t1; out[5] = t12 - t1;
    out[3] = t13 + t0; out[4] = t13 - t0;
}

static uint8_t clamp_sample(int64_t v) {
    v += 128;                                /* undo the level shift */
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

void jpeg_idct8(const int32_t coef[64], int32_t ws[64], uint8_t *out, int stride) {
    int64_t in[8], o[8];
    for (int c = 0; c < 8; c++) {                /* columns */
        int ac_zero = 1;
        for (int r = 0; r < 8; r++) {
            in[r] = coef[8 * r + c];
            ac_zero &= (r == 0 || in[r] == 0);
        }
        if (ac_zero) {
            for (int r = 0; r < 8; r++) {
                ws[8 * r + c] = (int32_t)(in[0] * (1 << PASS1_BITS));
            }
            continue;
        }
        idct_1d(in, o);
        for (int r = 0; r < 8; r++) {
            ws[8 * r + c] = (int32_t)DESCALE(o[r], CONST_BITS - PASS1_BITS);
        }
    }
    for (int r = 0; r < 8; r++, out += stride) {   /* rows */
        int ac_zero = 1;
        for (int c = 0; c < 8; c++) {
            in[c] = ws[8 * r + c];
            ac_zero &= (c == 0 || in[c] == 0);
        }
        if (ac_zero) {
            const uint8_t v = clamp_sample(DESCALE(in[0], PASS1_BITS + 3));
            for (int c = 0; c < 8; c++) {
                out[c] = v;
            }
            continue;
        }
        idct_1d(in, o);
        for (int c = 0; c < 8; c++) {
            out[c] = clamp_sample(DESCALE(o[c], CONST_BITS + PASS1_BITS + 3));
        }
    }
}
