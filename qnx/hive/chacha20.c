/* qnx/hive/chacha20.c -- ChaCha20 (RFC 8439 2.3 and 2.4; pure, see crypto.h). */
#include "crypto.h"

static uint32_t rotl(uint32_t x, unsigned n) {
    return (x << n) | (x >> (32u - n));
}

static uint32_t get_le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* RFC 8439 2.1: the quarter round on four words of the state. */
static void quarter(uint32_t *x, int a, int b, int c, int d) {
    x[a] += x[b]; x[d] ^= x[a]; x[d] = rotl(x[d], 16);
    x[c] += x[d]; x[b] ^= x[c]; x[b] = rotl(x[b], 12);
    x[a] += x[b]; x[d] ^= x[a]; x[d] = rotl(x[d], 8);
    x[c] += x[d]; x[b] ^= x[c]; x[b] = rotl(x[b], 7);
}

void chacha20_block(const uint8_t key[CHACHA20_KEY_LEN], uint32_t counter,
                    const uint8_t nonce[CHACHA20_NONCE_LEN], uint8_t out[CHACHA20_BLOCK_LEN]) {
    uint32_t s[16], x[16];
    s[0] = 0x61707865u;          /* "expand 32-byte k" */
    s[1] = 0x3320646eu;
    s[2] = 0x79622d32u;
    s[3] = 0x6b206574u;
    for (int i = 0; i < 8; i++) {
        s[4 + i] = get_le32(key + 4 * i);
    }
    s[12] = counter;
    for (int i = 0; i < 3; i++) {
        s[13 + i] = get_le32(nonce + 4 * i);
    }
    for (int i = 0; i < 16; i++) {
        x[i] = s[i];
    }
    for (int round = 0; round < 10; round++) {       /* 20 rounds: a column and a diagonal each */
        quarter(x, 0, 4, 8, 12);
        quarter(x, 1, 5, 9, 13);
        quarter(x, 2, 6, 10, 14);
        quarter(x, 3, 7, 11, 15);
        quarter(x, 0, 5, 10, 15);
        quarter(x, 1, 6, 11, 12);
        quarter(x, 2, 7, 8, 13);
        quarter(x, 3, 4, 9, 14);
    }
    for (int i = 0; i < 16; i++) {
        put_le32(out + 4 * i, x[i] + s[i]);
    }
    hive_wipe(s, sizeof s);
    hive_wipe(x, sizeof x);
}

int chacha20_xor(const uint8_t key[CHACHA20_KEY_LEN], uint32_t counter,
                 const uint8_t nonce[CHACHA20_NONCE_LEN], const uint8_t *in, uint8_t *out,
                 size_t len) {
    uint8_t ks[CHACHA20_BLOCK_LEN];
    uint64_t blocks;
    if (key == NULL || nonce == NULL || (len > 0 && (in == NULL || out == NULL))) {
        return HIVE_ERR_ARG;
    }
    blocks = ((uint64_t)len + CHACHA20_BLOCK_LEN - 1) / CHACHA20_BLOCK_LEN;
    if ((uint64_t)counter + blocks > 0x100000000ull) {   /* would reuse block 0 of the same key */
        return HIVE_ERR_ARG;
    }
    for (size_t off = 0; off < len; off += CHACHA20_BLOCK_LEN, counter++) {
        size_t n = len - off < CHACHA20_BLOCK_LEN ? len - off : CHACHA20_BLOCK_LEN;
        chacha20_block(key, counter, nonce, ks);
        for (size_t i = 0; i < n; i++) {
            out[off + i] = (uint8_t)(in[off + i] ^ ks[i]);
        }
    }
    hive_wipe(ks, sizeof ks);
    return HIVE_OK;
}
