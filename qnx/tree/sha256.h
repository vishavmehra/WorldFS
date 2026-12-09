/* qnx/tree/sha256.h -- SHA-256 (FIPS 180-4) and HMAC-SHA-256 (RFC 2104) in plain C (pure).
 *
 * The QNX side has no crypto library (constraints 2: zero third-party libraries), so the signed
 * audit log (P1-23) brings its own. No allocation, no OS call, no globals. Tested against the
 * FIPS 180-4 example messages and the RFC 4231 test cases (tests/unit/test_tree_sha256.c).
 * Not constant-time: the data hashed is a log the reader may read anyway, and the key never
 * leaves the process that holds it. Do not reuse this where timing could leak a secret compare.
 */
#ifndef WFS_SHA256_H
#define WFS_SHA256_H

#include <stddef.h>
#include <stdint.h>

#define SHA256_DIGEST_LEN 32
#define SHA256_HEX_LEN    65     /* 64 lower-case hex digits and the NUL */

typedef struct {
    uint32_t h[8];
    uint64_t total;              /* bytes fed so far                        */
    uint8_t  buf[64];            /* the block being filled                  */
    size_t   used;               /* bytes of buf in use, always below 64    */
} sha256_ctx_t;

void sha256_init(sha256_ctx_t *c);
void sha256_update(sha256_ctx_t *c, const void *data, size_t len);
/* Pads, writes the digest and wipes the context: it must be init-ed again to be reused. */
void sha256_final(sha256_ctx_t *c, uint8_t out[SHA256_DIGEST_LEN]);
void sha256_hash(const void *data, size_t len, uint8_t out[SHA256_DIGEST_LEN]);

/* HMAC-SHA-256 of the two parts a and b joined (b may be NULL with blen 0). Any key length. */
void hmac_sha256(const uint8_t *key, size_t klen, const void *a, size_t alen, const void *b,
                 size_t blen, uint8_t out[SHA256_DIGEST_LEN]);

/* 64 lower-case hex digits and a NUL. */
void sha256_to_hex(const uint8_t digest[SHA256_DIGEST_LEN], char out[SHA256_HEX_LEN]);
/* The reverse: exactly 64 hex digits (either case), nothing after. 0, or -1 on any other text. */
int sha256_from_hex(const char *hex, size_t len, uint8_t out[SHA256_DIGEST_LEN]);

#endif /* WFS_SHA256_H */
