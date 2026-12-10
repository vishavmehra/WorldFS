/* qnx/hive/aead.c -- AEAD_CHACHA20_POLY1305 (RFC 8439 2.8; pure, see crypto.h). */
#include "crypto.h"

static void put_le64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) {
        p[i] = (uint8_t)(v >> (8 * i));
    }
}

/* Zeros to the next 16-byte boundary, as the construction pads aad and ciphertext. */
static void pad16(poly1305_ctx_t *p, size_t len) {
    static const uint8_t zeros[16] = {0};
    if (len % 16 != 0) {
        poly1305_update(p, zeros, 16 - len % 16);
    }
}

/* The tag over aad and ct, with the one-time key taken from block 0 of the keystream (2.6, 2.8). */
static void tag_of(const uint8_t key[HIVE_AEAD_KEY_LEN], const uint8_t nonce[HIVE_AEAD_NONCE_LEN],
                   const uint8_t *aad, size_t aad_len, const uint8_t *ct, size_t ct_len,
                   uint8_t tag[HIVE_AEAD_TAG_LEN]) {
    uint8_t block0[CHACHA20_BLOCK_LEN], lens[16];
    poly1305_ctx_t p;
    chacha20_block(key, 0, nonce, block0);
    poly1305_init(&p, block0);                   /* the first 32 bytes; the rest are dropped */
    if (aad_len > 0) {
        poly1305_update(&p, aad, aad_len);
    }
    pad16(&p, aad_len);
    if (ct_len > 0) {
        poly1305_update(&p, ct, ct_len);
    }
    pad16(&p, ct_len);
    put_le64(lens, aad_len);
    put_le64(lens + 8, ct_len);
    poly1305_update(&p, lens, sizeof lens);
    poly1305_final(&p, tag);
    hive_wipe(block0, sizeof block0);
}

int hive_aead_seal(const uint8_t key[HIVE_AEAD_KEY_LEN], const uint8_t nonce[HIVE_AEAD_NONCE_LEN],
                   const uint8_t *aad, size_t aad_len, const uint8_t *pt, size_t pt_len,
                   uint8_t *out) {
    if (key == NULL || nonce == NULL || out == NULL || (aad_len > 0 && aad == NULL) ||
        (pt_len > 0 && pt == NULL) || pt_len > HIVE_AEAD_MAX_LEN || aad_len > HIVE_AEAD_MAX_LEN) {
        return HIVE_ERR_ARG;
    }
    if (chacha20_xor(key, 1, nonce, pt, out, pt_len) != HIVE_OK) {
        return HIVE_ERR_ARG;
    }
    tag_of(key, nonce, aad, aad_len, out, pt_len, out + pt_len);
    return HIVE_OK;
}

int hive_aead_open(const uint8_t key[HIVE_AEAD_KEY_LEN], const uint8_t nonce[HIVE_AEAD_NONCE_LEN],
                   const uint8_t *aad, size_t aad_len, const uint8_t *in, size_t in_len,
                   uint8_t *pt) {
    uint8_t tag[HIVE_AEAD_TAG_LEN];
    size_t ct_len;
    int ok;
    if (key == NULL || nonce == NULL || in == NULL || (aad_len > 0 && aad == NULL) ||
        in_len < HIVE_AEAD_TAG_LEN || in_len - HIVE_AEAD_TAG_LEN > HIVE_AEAD_MAX_LEN ||
        aad_len > HIVE_AEAD_MAX_LEN || (in_len > HIVE_AEAD_TAG_LEN && pt == NULL)) {
        return HIVE_ERR_ARG;
    }
    ct_len = in_len - HIVE_AEAD_TAG_LEN;
    tag_of(key, nonce, aad, aad_len, in, ct_len, tag);
    ok = hive_ct_equal(tag, in + ct_len, HIVE_AEAD_TAG_LEN);
    hive_wipe(tag, sizeof tag);
    if (!ok) {
        return HIVE_ERR_AUTH;                     /* nothing has been decrypted */
    }
    return chacha20_xor(key, 1, nonce, in, pt, ct_len) == HIVE_OK ? HIVE_OK : HIVE_ERR_ARG;
}
