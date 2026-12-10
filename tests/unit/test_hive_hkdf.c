// SOURCES: qnx/hive/hkdf.c qnx/hive/mem.c qnx/tree/sha256.c
/* tests/unit/test_hive_hkdf.c -- HKDF-SHA-256 against RFC 5869 Appendix A, test cases 1 to 3 (the
 * other four use SHA-1). The table was cut out of the RFC text by a script. Then the limits: the
 * output length, the info length, an empty salt, and that a shorter output is a prefix of a longer
 * one (so the keys the hive splits off one expansion do not depend on how much is asked for). */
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

typedef struct { const char *ikm, *salt, *info, *prk; unsigned len; const char *okm; } hkdf_vec_t;

/* RFC 5869 A.1, A.2, A.3 */
static const hkdf_vec_t VECS[] = {
    {"0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b",
     "000102030405060708090a0b0c",
     "f0f1f2f3f4f5f6f7f8f9",
     "077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5",
     42u,
     "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf"
     "34007208d5b887185865"},
    {"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"
     "202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f"
     "404142434445464748494a4b4c4d4e4f",
     "606162636465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f"
     "808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f"
     "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf",
     "b0b1b2b3b4b5b6b7b8b9babbbcbdbebfc0c1c2c3c4c5c6c7c8c9cacbcccdcecf"
     "d0d1d2d3d4d5d6d7d8d9dadbdcdddedfe0e1e2e3e4e5e6e7e8e9eaebecedeeef"
     "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff",
     "06a6b88c5853361a06104c9ceb35b45cef760014904671014a193f40c15fc244",
     82u,
     "b11e398dc80327a1c8e7f78c596a49344f012eda2d4efad8a050cc4c19afa97c"
     "59045a99cac7827271cb41c65e590e09da3275600c2f09b8367793a9aca3db71"
     "cc30c58179ec3e87c14c01d5c1f3434f1d87"},
    {"0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b",
     "",
     "",
     "19ef24a32c717b167f33a91d6f648bdf96596776afdb6377ac434c1c293ccb04",
     42u,
     "8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d"
     "9d201395faa4b61a96c8"},
};

#define N(a) (sizeof(a) / sizeof((a)[0]))

static void test_rfc_5869_cases(void) {
    for (size_t i = 0; i < N(VECS); i++) {
        uint8_t ikm[96], salt[96], info[96], prk[32], want_prk[32], okm[96], want_okm[96];
        size_t ikm_n = unhex(VECS[i].ikm, ikm, sizeof ikm);
        size_t salt_n = unhex(VECS[i].salt, salt, sizeof salt);
        size_t info_n = unhex(VECS[i].info, info, sizeof info);
        CHECK(ikm_n > 0);
        CHECK(unhex(VECS[i].prk, want_prk, sizeof want_prk) == 32);
        CHECK(unhex(VECS[i].okm, want_okm, sizeof want_okm) == VECS[i].len);
        hkdf_extract(salt, salt_n, ikm, ikm_n, prk);
        CHECK(memcmp(prk, want_prk, 32) == 0);
        CHECK(hkdf_expand(prk, info, info_n, okm, VECS[i].len) == HIVE_OK);
        CHECK(memcmp(okm, want_okm, VECS[i].len) == 0);
    }
    CHECK(N(VECS) == 3);
}

static void test_empty_salt_is_thirty_two_zero_bytes(void) {
    uint8_t ikm[22], a[32], b[32], zeros[32] = {0};
    memset(ikm, 0x0b, sizeof ikm);
    hkdf_extract(NULL, 0, ikm, sizeof ikm, a);
    hkdf_extract(zeros, 32, ikm, sizeof ikm, b);
    CHECK(memcmp(a, b, 32) == 0);
}

static void test_a_short_output_is_a_prefix_of_a_long_one(void) {
    uint8_t prk[32], info[5] = {1, 2, 3, 4, 5}, big[255 * 32], small[70];
    memset(prk, 0x42, sizeof prk);
    CHECK(hkdf_expand(prk, info, sizeof info, big, sizeof big) == HIVE_OK);   /* 255 blocks: the most */
    for (size_t n = 1; n <= sizeof small; n++) {
        CHECK(hkdf_expand(prk, info, sizeof info, small, n) == HIVE_OK);
        CHECK(memcmp(small, big, n) == 0);
    }
    CHECK(hkdf_expand(prk, info, 4, small, 32) == HIVE_OK);                   /* info changes it */
    CHECK(memcmp(small, big, 32) != 0);
}

static void test_limits_and_null_pointers(void) {
    uint8_t prk[32] = {0}, info[HKDF_INFO_MAX + 1] = {0}, out[8];
    static uint8_t huge[255 * 32 + 1];
    CHECK(hkdf_expand(prk, info, HKDF_INFO_MAX, out, 8) == HIVE_OK);
    CHECK(hkdf_expand(prk, info, HKDF_INFO_MAX + 1, out, 8) == HIVE_ERR_ARG);
    CHECK(hkdf_expand(prk, info, 0, out, 0) == HIVE_ERR_ARG);
    CHECK(hkdf_expand(prk, info, 0, huge, 255 * 32 + 1) == HIVE_ERR_ARG);
    CHECK(hkdf_expand(NULL, info, 0, out, 8) == HIVE_ERR_ARG);
    CHECK(hkdf_expand(prk, info, 0, NULL, 8) == HIVE_ERR_ARG);
    CHECK(hkdf_expand(prk, NULL, 3, out, 8) == HIVE_ERR_ARG);
    CHECK(hkdf_expand(prk, NULL, 0, out, 8) == HIVE_OK);                      /* no info is fine */
}

int main(void) {
    test_rfc_5869_cases();
    test_empty_salt_is_thirty_two_zero_bytes();
    test_a_short_output_is_a_prefix_of_a_long_one();
    test_limits_and_null_pointers();
    return UT_DONE();
}
