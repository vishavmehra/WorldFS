// SOURCES: qnx/tree/sha256.c
/* tests/unit/test_tree_sha256.c -- SHA-256 against the FIPS 180-4 example messages, HMAC-SHA-256
 * against RFC 4231 test cases 1, 2, 3 and 6, and the update-in-pieces and hex helpers.
 * The expected digests are the published ones; the same strings were also computed with Python's
 * hashlib and hmac on the host when this test was written. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/tree/sha256.h"
#include "ut.h"

static void hash_is(const void *msg, size_t len, const char *want) {
    uint8_t d[SHA256_DIGEST_LEN];
    char hex[SHA256_HEX_LEN];
    sha256_hash(msg, len, d);
    sha256_to_hex(d, hex);
    CHECK_STR_EQ(hex, want);
}

static void test_fips_vectors(void) {
    hash_is("", 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    hash_is("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const char *m448 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    hash_is(m448, strlen(m448),
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    const char *m896 = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnop"
                       "jklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    hash_is(m896, strlen(m896),
            "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
}

/* One million 'a', fed in odd-sized pieces so every buffer boundary is crossed. */
static void test_million_a(void) {
    sha256_ctx_t c;
    uint8_t d[SHA256_DIGEST_LEN];
    char hex[SHA256_HEX_LEN], chunk[997];
    size_t left = 1000000;
    memset(chunk, 'a', sizeof chunk);
    sha256_init(&c);
    while (left > 0) {
        size_t n = left < sizeof chunk ? left : sizeof chunk;
        sha256_update(&c, chunk, n);
        left -= n;
    }
    sha256_final(&c, d);
    sha256_to_hex(d, hex);
    CHECK_STR_EQ(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

/* Every message length 0..130 hashed whole and one byte at a time must agree: the padding
 * branch at 55, 56, 63, 64 and 119, 120 bytes is where hand-written SHA-256 goes wrong. */
static void test_split_equals_whole(void) {
    uint8_t msg[130];
    for (size_t i = 0; i < sizeof msg; i++) {
        msg[i] = (uint8_t)(i * 7 + 3);
    }
    for (size_t n = 0; n <= sizeof msg; n++) {
        uint8_t whole[SHA256_DIGEST_LEN], piece[SHA256_DIGEST_LEN];
        sha256_ctx_t c;
        sha256_hash(msg, n, whole);
        sha256_init(&c);
        for (size_t i = 0; i < n; i++) {
            sha256_update(&c, msg + i, 1);
        }
        sha256_final(&c, piece);
        CHECK(memcmp(whole, piece, sizeof whole) == 0);
    }
}

static void hmac_is(const uint8_t *key, size_t klen, const void *msg, size_t mlen,
                    const char *want) {
    uint8_t d[SHA256_DIGEST_LEN];
    char hex[SHA256_HEX_LEN];
    hmac_sha256(key, klen, msg, mlen, NULL, 0, d);
    sha256_to_hex(d, hex);
    CHECK_STR_EQ(hex, want);
}

static void test_hmac_rfc4231(void) {
    uint8_t k20[20], k131[131], dd[50];
    memset(k20, 0x0b, sizeof k20);
    hmac_is(k20, sizeof k20, "Hi There", 8,
            "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    hmac_is((const uint8_t *)"Jefe", 4, "what do ya want for nothing?", 28,
            "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    memset(k20, 0xaa, sizeof k20);
    memset(dd, 0xdd, sizeof dd);
    hmac_is(k20, sizeof k20, dd, sizeof dd,
            "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");
    memset(k131, 0xaa, sizeof k131);       /* key longer than the block: hashed first */
    const char *big = "Test Using Larger Than Block-Size Key - Hash Key First";
    hmac_is(k131, sizeof k131, big, strlen(big),
            "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
}

/* The two-part form is the same as one joined message. */
static void test_hmac_two_parts(void) {
    uint8_t whole[SHA256_DIGEST_LEN], two[SHA256_DIGEST_LEN];
    const char *key = "k";
    hmac_sha256((const uint8_t *)key, 1, "abcdef", 6, NULL, 0, whole);
    hmac_sha256((const uint8_t *)key, 1, "abc", 3, "def", 3, two);
    CHECK(memcmp(whole, two, sizeof whole) == 0);
}

static void test_hex(void) {
    uint8_t d[SHA256_DIGEST_LEN], back[SHA256_DIGEST_LEN];
    char hex[SHA256_HEX_LEN];
    sha256_hash("abc", 3, d);
    sha256_to_hex(d, hex);
    CHECK_EQ_INT(sha256_from_hex(hex, 64, back), 0);
    CHECK(memcmp(d, back, sizeof d) == 0);
    hex[3] = 'A';                                   /* upper case is accepted */
    CHECK_EQ_INT(sha256_from_hex(hex, 64, back), 0);
    CHECK_EQ_INT(sha256_from_hex(hex, 63, back), -1);
    CHECK_EQ_INT(sha256_from_hex(hex, 65, back), -1);
    hex[10] = 'g';
    CHECK_EQ_INT(sha256_from_hex(hex, 64, back), -1);
    CHECK_EQ_INT(sha256_from_hex(NULL, 64, back), -1);
}

int main(void) {
    test_fips_vectors();
    test_million_a();
    test_split_equals_whole();
    test_hmac_rfc4231();
    test_hmac_two_parts();
    test_hex();
    return UT_DONE();
}
