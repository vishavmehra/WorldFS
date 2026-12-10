// SOURCES: qnx/hive/aead.c qnx/hive/chacha20.c qnx/hive/poly1305.c qnx/hive/mem.c
/* tests/unit/test_hive_aead.c -- AEAD_CHACHA20_POLY1305 against RFC 8439: the example of 2.8.2
 * (sealed, and opened) and the decryption example of A.5. The data was cut out of the RFC text by
 * a script, not typed. Then what a link needs from it: any flipped bit in the ciphertext, the tag or
 * the associated data is refused and nothing is decrypted; a wrong key or nonce is refused; in place
 * works; empty messages work; and the length and null checks. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/hive/crypto.h"
#include "ut.h"

static size_t unhex(const char *h, uint8_t *out, size_t cap) {
    size_t n = strlen(h) / 2;
    if (n > cap) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned v = 0;
        for (int k = 0; k < 2; k++) {
            char ch = h[2 * i + k];
            v = v * 16 + (unsigned)(ch >= 'a' ? ch - 'a' + 10 : ch >= 'A' ? ch - 'A' + 10 : ch - '0');
        }
        out[i] = (uint8_t)v;
    }
    return n;
}

#define BUF 400

/* RFC 8439 2.8.2 */
static const char *const E_PT =
        "4c616469657320616e642047656e746c656d656e206f662074686520636c6173"
        "73206f66202739393a204966204920636f756c64206f6666657220796f75206f"
        "6e6c79206f6e652074697020666f7220746865206675747572652c2073756e73"
        "637265656e20776f756c642062652069742e";
static const char *const E_AAD = "50515253c0c1c2c3c4c5c6c7";
static const char *const E_KEY =
        "808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f";
static const char *const E_NONCE = "070000004041424344454647";
static const char *const E_CT =
        "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6"
        "3dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
        "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
        "3ff4def08e4b7a9de576d26586cec64b6116";
static const char *const E_TAG = "1ae10b594f09e26a7e902ecbd0600691";

/* RFC 8439 A.5: key, nonce, aad, ciphertext, tag, plaintext */
static const char *const A5[] = {
    "1c9240a5eb55d38af333888604f6b5f0473917c1402b80099dca5cbc207075c0",
    "000000000102030405060708",
    "f33388860000000000004e91",
    "64a0861575861af460f062c79be643bd5e805cfd345cf389f108670ac76c8cb2"
    "4c6cfc18755d43eea09ee94e382d26b0bdb7b73c321b0100d4f03b7f355894cf"
    "332f830e710b97ce98c8a84abd0b948114ad176e008d33bd60f982b1ff37c855"
    "9797a06ef4f0ef61c186324e2b3506383606907b6a7c02b0f9f6157b53c867e4"
    "b9166c767b804d46a59b5216cde7a4e99040c5a40433225ee282a1b0a06c523e"
    "af4534d7f83fa1155b0047718cbc546a0d072b04b3564eea1b422273f548271a"
    "0bb2316053fa76991955ebd63159434ecebb4e466dae5a1073a6727627097a10"
    "49e617d91d361094fa68f0ff77987130305beaba2eda04df997b714d6c6f2c29"
    "a6ad5cb4022b02709b",
    "eead9d67890cbb22392336fea1851f38",
    "496e7465726e65742d4472616674732061726520647261667420646f63756d65"
    "6e74732076616c696420666f722061206d6178696d756d206f6620736978206d"
    "6f6e74687320616e64206d617920626520757064617465642c207265706c6163"
    "65642c206f72206f62736f6c65746564206279206f7468657220646f63756d65"
    "6e747320617420616e792074696d652e20497420697320696e617070726f7072"
    "6961746520746f2075736520496e7465726e65742d4472616674732061732072"
    "65666572656e6365206d6174657269616c206f7220746f206369746520746865"
    "6d206f74686572207468616e206173202fe2809c776f726b20696e2070726f67"
    "726573732e2fe2809d"
};

static void test_rfc_2_8_2_seal_and_open(void) {
    uint8_t key[32], nonce[12], aad[16], pt[BUF], ct[BUF], tag[16], out[BUF + 16], back[BUF];
    size_t n = unhex(E_PT, pt, sizeof pt), aad_len = unhex(E_AAD, aad, sizeof aad);
    CHECK(n == 114 && aad_len == 12);
    CHECK(unhex(E_KEY, key, sizeof key) == 32);
    CHECK(unhex(E_NONCE, nonce, sizeof nonce) == 12);
    CHECK(unhex(E_CT, ct, sizeof ct) == n);
    CHECK(unhex(E_TAG, tag, sizeof tag) == 16);
    CHECK(hive_aead_seal(key, nonce, aad, aad_len, pt, n, out) == HIVE_OK);
    CHECK(memcmp(out, ct, n) == 0);
    CHECK(memcmp(out + n, tag, 16) == 0);
    memset(back, 0, sizeof back);
    CHECK(hive_aead_open(key, nonce, aad, aad_len, out, n + 16, back) == HIVE_OK);
    CHECK(memcmp(back, pt, n) == 0);
}

static void test_rfc_a5_decryption(void) {
    uint8_t key[32], nonce[12], aad[16], ct[300], tag[16], pt[300], in[320], got[300];
    size_t n = unhex(A5[3], ct, sizeof ct), aad_len = unhex(A5[2], aad, sizeof aad);
    CHECK(n == 265 && aad_len == 12);
    CHECK(unhex(A5[0], key, sizeof key) == 32);
    CHECK(unhex(A5[1], nonce, sizeof nonce) == 12);
    CHECK(unhex(A5[4], tag, sizeof tag) == 16);
    CHECK(unhex(A5[5], pt, sizeof pt) == n);
    memcpy(in, ct, n);
    memcpy(in + n, tag, 16);
    CHECK(hive_aead_open(key, nonce, aad, aad_len, in, n + 16, got) == HIVE_OK);
    CHECK(memcmp(got, pt, n) == 0);
}

/* Flip every single bit of the sealed message and of the aad: each must be refused, and the output
 * buffer must be left as it was (the tag is checked before any byte is decrypted). */
static void test_any_flipped_bit_is_refused_and_nothing_is_decrypted(void) {
    uint8_t key[32], nonce[12], aad[12], pt[BUF], sealed[BUF + 16], work[BUF + 16], out[BUF];
    size_t n = unhex(E_PT, pt, sizeof pt), aad_len = unhex(E_AAD, aad, sizeof aad);
    unhex(E_KEY, key, sizeof key);
    unhex(E_NONCE, nonce, sizeof nonce);
    CHECK(hive_aead_seal(key, nonce, aad, aad_len, pt, n, sealed) == HIVE_OK);
    for (size_t i = 0; i < n + 16; i++) {
        for (int bit = 0; bit < 8; bit++) {
            memcpy(work, sealed, n + 16);
            work[i] ^= (uint8_t)(1u << bit);
            memset(out, 0x5a, sizeof out);
            if (hive_aead_open(key, nonce, aad, aad_len, work, n + 16, out) != HIVE_ERR_AUTH) {
                CHECK(0 && "a flipped ciphertext or tag bit was accepted");
            }
            CHECK(out[0] == 0x5a && out[n - 1] == 0x5a);       /* untouched */
        }
    }
    for (size_t i = 0; i < aad_len; i++) {
        uint8_t bad[12];
        memcpy(bad, aad, aad_len);
        bad[i] ^= 0x80;
        CHECK(hive_aead_open(key, nonce, bad, aad_len, sealed, n + 16, out) == HIVE_ERR_AUTH);
    }
    CHECK(hive_aead_open(key, nonce, aad, aad_len - 1, sealed, n + 16, out) == HIVE_ERR_AUTH);
    CHECK(hive_aead_open(key, nonce, NULL, 0, sealed, n + 16, out) == HIVE_ERR_AUTH);
    CHECK(hive_aead_open(key, nonce, aad, aad_len, sealed, n + 15, out) == HIVE_ERR_AUTH);   /* cut */
}

static void test_wrong_key_and_wrong_nonce_are_refused(void) {
    uint8_t key[32], nonce[12], aad[12], pt[BUF], sealed[BUF + 16], out[BUF];
    size_t n = unhex(E_PT, pt, sizeof pt), aad_len = unhex(E_AAD, aad, sizeof aad);
    unhex(E_KEY, key, sizeof key);
    unhex(E_NONCE, nonce, sizeof nonce);
    CHECK(hive_aead_seal(key, nonce, aad, aad_len, pt, n, sealed) == HIVE_OK);
    for (int i = 0; i < 32; i++) {
        uint8_t k2[32];
        memcpy(k2, key, 32);
        k2[i] ^= 1;
        CHECK(hive_aead_open(k2, nonce, aad, aad_len, sealed, n + 16, out) == HIVE_ERR_AUTH);
    }
    for (int i = 0; i < 12; i++) {
        uint8_t n2[12];
        memcpy(n2, nonce, 12);
        n2[i] ^= 1;
        CHECK(hive_aead_open(key, n2, aad, aad_len, sealed, n + 16, out) == HIVE_ERR_AUTH);
    }
}

static void test_in_place_and_empty_messages(void) {
    uint8_t key[32] = {1, 2, 3}, nonce[12] = {4, 5}, buf[64], tag_only[16], aad[3] = {7, 8, 9};
    memset(buf, 0, sizeof buf);
    memcpy(buf, "in place please", 15);
    CHECK(hive_aead_seal(key, nonce, aad, 3, buf, 15, buf) == HIVE_OK);       /* pt == out */
    CHECK(memcmp(buf, "in place please", 15) != 0);
    CHECK(hive_aead_open(key, nonce, aad, 3, buf, 31, buf) == HIVE_OK);       /* in == pt */
    CHECK(memcmp(buf, "in place please", 15) == 0);
    /* nothing to seal: the sealed message is the tag alone, and it still authenticates the aad */
    CHECK(hive_aead_seal(key, nonce, aad, 3, NULL, 0, tag_only) == HIVE_OK);
    CHECK(hive_aead_open(key, nonce, aad, 3, tag_only, 16, NULL) == HIVE_OK);
    CHECK(hive_aead_open(key, nonce, aad, 2, tag_only, 16, NULL) == HIVE_ERR_AUTH);
    CHECK(hive_aead_seal(key, nonce, NULL, 0, NULL, 0, tag_only) == HIVE_OK);
    CHECK(hive_aead_open(key, nonce, NULL, 0, tag_only, 16, NULL) == HIVE_OK);
}

static void test_lengths_and_null_pointers(void) {
    uint8_t key[32] = {0}, nonce[12] = {0}, in[32] = {0}, out[48];
    CHECK(hive_aead_open(key, nonce, NULL, 0, in, 15, out) == HIVE_ERR_ARG);   /* shorter than a tag */
    CHECK(hive_aead_open(key, nonce, NULL, 0, in, 0, out) == HIVE_ERR_ARG);
    CHECK(hive_aead_seal(NULL, nonce, NULL, 0, in, 4, out) == HIVE_ERR_ARG);
    CHECK(hive_aead_seal(key, NULL, NULL, 0, in, 4, out) == HIVE_ERR_ARG);
    CHECK(hive_aead_seal(key, nonce, NULL, 0, in, 4, NULL) == HIVE_ERR_ARG);
    CHECK(hive_aead_seal(key, nonce, NULL, 3, in, 4, out) == HIVE_ERR_ARG);    /* aad_len without aad */
    CHECK(hive_aead_seal(key, nonce, NULL, 0, NULL, 4, out) == HIVE_ERR_ARG);  /* pt_len without pt */
    CHECK(hive_aead_seal(key, nonce, NULL, 0, in, (size_t)HIVE_AEAD_MAX_LEN + 1, out) == HIVE_ERR_ARG);
    CHECK(hive_aead_open(NULL, nonce, NULL, 0, in, 20, out) == HIVE_ERR_ARG);
    CHECK(hive_aead_open(key, NULL, NULL, 0, in, 20, out) == HIVE_ERR_ARG);
    CHECK(hive_aead_open(key, nonce, NULL, 0, NULL, 20, out) == HIVE_ERR_ARG);
    CHECK(hive_aead_open(key, nonce, NULL, 0, in, 20, NULL) == HIVE_ERR_ARG);  /* plaintext, no buffer */
    CHECK(hive_aead_open(key, nonce, NULL, 4, in, 20, out) == HIVE_ERR_ARG);   /* aad_len without aad */
}

int main(void) {
    test_rfc_2_8_2_seal_and_open();
    test_rfc_a5_decryption();
    test_any_flipped_bit_is_refused_and_nothing_is_decrypted();
    test_wrong_key_and_wrong_nonce_are_refused();
    test_in_place_and_empty_messages();
    test_lengths_and_null_pointers();
    return UT_DONE();
}
