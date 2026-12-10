/* qnx/hive/poly1305.c -- Poly1305 (RFC 8439 2.5; pure, see crypto.h).
 * 26-bit limbs in 32-bit words and 64-bit products, the layout of the public-domain poly1305-donna
 * 32-bit code, so no 128-bit type is needed and the arithmetic has no branch on secret data. */
#include "crypto.h"

#include <string.h>

static uint32_t get_le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

void poly1305_init(poly1305_ctx_t *c, const uint8_t key[POLY1305_KEY_LEN]) {
    /* r, clamped as RFC 8439 2.5 says, as five 26-bit limbs */
    c->r[0] = get_le32(key + 0) & 0x3ffffffu;
    c->r[1] = (get_le32(key + 3) >> 2) & 0x3ffff03u;
    c->r[2] = (get_le32(key + 6) >> 4) & 0x3ffc0ffu;
    c->r[3] = (get_le32(key + 9) >> 6) & 0x3f03fffu;
    c->r[4] = (get_le32(key + 12) >> 8) & 0x00fffffu;
    for (int i = 0; i < 5; i++) {
        c->h[i] = 0;
    }
    for (int i = 0; i < 4; i++) {
        c->pad[i] = get_le32(key + 16 + 4 * i);
    }
    c->leftover = 0;
    c->final = 0;
}

/* h = (h + block) * r mod 2^130 - 5 for each whole 16-byte block of m. */
static void blocks(poly1305_ctx_t *c, const uint8_t *m, size_t bytes) {
    const uint32_t hibit = c->final ? 0 : (1u << 24);     /* the 2^128 bit of a whole block */
    const uint32_t r0 = c->r[0], r1 = c->r[1], r2 = c->r[2], r3 = c->r[3], r4 = c->r[4];
    const uint32_t s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    uint32_t h0 = c->h[0], h1 = c->h[1], h2 = c->h[2], h3 = c->h[3], h4 = c->h[4];
    uint64_t d0, d1, d2, d3, d4;
    uint32_t t;

    while (bytes >= 16) {
        h0 += get_le32(m + 0) & 0x3ffffffu;
        h1 += (get_le32(m + 3) >> 2) & 0x3ffffffu;
        h2 += (get_le32(m + 6) >> 4) & 0x3ffffffu;
        h3 += (get_le32(m + 9) >> 6) & 0x3ffffffu;
        h4 += (get_le32(m + 12) >> 8) | hibit;

        d0 = (uint64_t)h0 * r0 + (uint64_t)h1 * s4 + (uint64_t)h2 * s3 + (uint64_t)h3 * s2 +
             (uint64_t)h4 * s1;
        d1 = (uint64_t)h0 * r1 + (uint64_t)h1 * r0 + (uint64_t)h2 * s4 + (uint64_t)h3 * s3 +
             (uint64_t)h4 * s2;
        d2 = (uint64_t)h0 * r2 + (uint64_t)h1 * r1 + (uint64_t)h2 * r0 + (uint64_t)h3 * s4 +
             (uint64_t)h4 * s3;
        d3 = (uint64_t)h0 * r3 + (uint64_t)h1 * r2 + (uint64_t)h2 * r1 + (uint64_t)h3 * r0 +
             (uint64_t)h4 * s4;
        d4 = (uint64_t)h0 * r4 + (uint64_t)h1 * r3 + (uint64_t)h2 * r2 + (uint64_t)h3 * r1 +
             (uint64_t)h4 * r0;

        t = (uint32_t)(d0 >> 26); h0 = (uint32_t)d0 & 0x3ffffffu;
        d1 += t; t = (uint32_t)(d1 >> 26); h1 = (uint32_t)d1 & 0x3ffffffu;
        d2 += t; t = (uint32_t)(d2 >> 26); h2 = (uint32_t)d2 & 0x3ffffffu;
        d3 += t; t = (uint32_t)(d3 >> 26); h3 = (uint32_t)d3 & 0x3ffffffu;
        d4 += t; t = (uint32_t)(d4 >> 26); h4 = (uint32_t)d4 & 0x3ffffffu;
        h0 += t * 5; t = h0 >> 26; h0 &= 0x3ffffffu;
        h1 += t;

        m += 16;
        bytes -= 16;
    }
    c->h[0] = h0; c->h[1] = h1; c->h[2] = h2; c->h[3] = h3; c->h[4] = h4;
}

void poly1305_update(poly1305_ctx_t *c, const void *data, size_t len) {
    const uint8_t *m = data;
    if (c->leftover > 0) {                           /* top up the partial block first */
        size_t want = 16 - c->leftover;
        if (want > len) {
            want = len;
        }
        memcpy(c->buf + c->leftover, m, want);
        c->leftover += want;
        m += want;
        len -= want;
        if (c->leftover < 16) {
            return;
        }
        blocks(c, c->buf, 16);
        c->leftover = 0;
    }
    if (len >= 16) {
        size_t whole = len & ~(size_t)15;
        blocks(c, m, whole);
        m += whole;
        len -= whole;
    }
    if (len > 0) {
        memcpy(c->buf, m, len);
        c->leftover = len;
    }
}

void poly1305_final(poly1305_ctx_t *c, uint8_t tag[POLY1305_TAG_LEN]) {
    uint32_t h0, h1, h2, h3, h4, g0, g1, g2, g3, g4, t, mask;
    uint64_t f;

    if (c->leftover > 0) {                           /* the short last block: a 1 byte, then zeros */
        c->buf[c->leftover++] = 1;
        while (c->leftover < 16) {
            c->buf[c->leftover++] = 0;
        }
        c->final = 1;
        blocks(c, c->buf, 16);
    }
    h0 = c->h[0]; h1 = c->h[1]; h2 = c->h[2]; h3 = c->h[3]; h4 = c->h[4];

    t = h1 >> 26; h1 &= 0x3ffffffu;                  /* fully carry h */
    h2 += t; t = h2 >> 26; h2 &= 0x3ffffffu;
    h3 += t; t = h3 >> 26; h3 &= 0x3ffffffu;
    h4 += t; t = h4 >> 26; h4 &= 0x3ffffffu;
    h0 += t * 5; t = h0 >> 26; h0 &= 0x3ffffffu;
    h1 += t;

    g0 = h0 + 5; t = g0 >> 26; g0 &= 0x3ffffffu;     /* g = h + 5 - 2^130 */
    g1 = h1 + t; t = g1 >> 26; g1 &= 0x3ffffffu;
    g2 = h2 + t; t = g2 >> 26; g2 &= 0x3ffffffu;
    g3 = h3 + t; t = g3 >> 26; g3 &= 0x3ffffffu;
    g4 = h4 + t - (1u << 26);

    mask = (g4 >> 31) - 1;                           /* all ones when h >= p, so take g */
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0;
    h1 = (h1 & mask) | g1;
    h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3;
    h4 = (h4 & mask) | g4;

    h0 = (h0 | (h1 << 26)) & 0xffffffffu;            /* h mod 2^128, as four 32-bit words */
    h1 = ((h1 >> 6) | (h2 << 20)) & 0xffffffffu;
    h2 = ((h2 >> 12) | (h3 << 14)) & 0xffffffffu;
    h3 = ((h3 >> 18) | (h4 << 8)) & 0xffffffffu;

    f = (uint64_t)h0 + c->pad[0]; h0 = (uint32_t)f;  /* tag = (h + s) mod 2^128 */
    f = (uint64_t)h1 + c->pad[1] + (f >> 32); h1 = (uint32_t)f;
    f = (uint64_t)h2 + c->pad[2] + (f >> 32); h2 = (uint32_t)f;
    f = (uint64_t)h3 + c->pad[3] + (f >> 32); h3 = (uint32_t)f;
    put_le32(tag + 0, h0);
    put_le32(tag + 4, h1);
    put_le32(tag + 8, h2);
    put_le32(tag + 12, h3);

    hive_wipe(c, sizeof *c);
}
