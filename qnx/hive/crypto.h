/* qnx/hive/crypto.h -- the crypto the hive link needs, in plain C (pure: no OS call, no allocation,
 * no global). ChaCha20 (RFC 8439 2.3, 2.4), Poly1305 (RFC 8439 2.5), AEAD_CHACHA20_POLY1305
 * (RFC 8439 2.8) and HKDF-SHA-256 (RFC 5869). SHA-256 and HMAC-SHA-256 are L26's, in
 * qnx/tree/sha256.h, and are used as they are.
 *
 * Why these: QNX 8.0 has no crypto library we may link (constraints 2: zero third-party libraries),
 * and Qnet, which carried /net, is discontinued. ChaCha20-Poly1305 needs no table lookup indexed by
 * a secret, so it is constant-time in plain C; AES would not be.
 *
 * Tested against the RFC test vectors: tests/unit/test_hive_chacha.c, _poly.c, _aead.c, _hkdf.c.
 *
 * Every function checks its lengths and returns a HIVE_ERR_* code (or void when it cannot fail).
 * Buffers may be the same pointer (in place) or not overlap at all; a partial overlap is not allowed.
 */
#ifndef WFS_HIVE_CRYPTO_H
#define WFS_HIVE_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

/* Return codes, shared with hive.h. Negative so that a length or a count can be returned as >= 0. */
#define HIVE_OK              0
#define HIVE_ERR_ARG        (-1)   /* a null pointer, or a length outside what the call allows  */
#define HIVE_ERR_SHORT      (-2)   /* the output buffer is too small, or more input is needed   */
#define HIVE_ERR_FORMAT     (-3)   /* the bytes are not a message of this protocol              */
#define HIVE_ERR_AUTH       (-4)   /* a tag or proof did not verify: the peer is not who it says */
#define HIVE_ERR_STATE      (-5)   /* the call is not allowed in this state                      */
#define HIVE_ERR_EXHAUSTED  (-6)   /* the session has sent as many records as one key may carry  */

#define CHACHA20_KEY_LEN    32
#define CHACHA20_NONCE_LEN  12
#define CHACHA20_BLOCK_LEN  64
#define POLY1305_KEY_LEN    32
#define POLY1305_TAG_LEN    16
#define HIVE_AEAD_KEY_LEN   32
#define HIVE_AEAD_NONCE_LEN 12
#define HIVE_AEAD_TAG_LEN   16
#define HIVE_AEAD_MAX_LEN   0x7fffff00u   /* the most one call seals; RFC 8439 allows far more     */
#define HKDF_HASH_LEN       32
#define HKDF_INFO_MAX       128           /* the longest info string; RFC 5869 sets no limit        */
#define HKDF_OKM_MAX        (255u * HKDF_HASH_LEN)   /* RFC 5869 2.3: 255 blocks of the hash   */

/* ---- memory hygiene ----------------------------------------------------------------------- */

/* Overwrites n bytes in a way the compiler may not drop. For keys, nonces and one-time keys. */
void hive_wipe(void *p, size_t n);
/* 1 if the n bytes are equal, else 0. The time depends on n only, never on where they differ. */
int hive_ct_equal(const void *a, const void *b, size_t n);

/* ---- ChaCha20 (RFC 8439 2.3, 2.4) --------------------------------------------------------- */

/* One 64-byte keystream block for the 32-bit block counter. */
void chacha20_block(const uint8_t key[CHACHA20_KEY_LEN], uint32_t counter,
                    const uint8_t nonce[CHACHA20_NONCE_LEN], uint8_t out[CHACHA20_BLOCK_LEN]);
/* XORs len bytes of in with the keystream that starts at block `counter`, into out.
 * HIVE_ERR_ARG when a pointer is null, or when the blocks needed would run past counter 2^32-1
 * (RFC 8439 2.4: the counter is 32 bits; reusing a block would reuse keystream). */
int chacha20_xor(const uint8_t key[CHACHA20_KEY_LEN], uint32_t counter,
                 const uint8_t nonce[CHACHA20_NONCE_LEN], const uint8_t *in, uint8_t *out,
                 size_t len);

/* ---- Poly1305 (RFC 8439 2.5) -------------------------------------------------------------- */

typedef struct {
    uint32_t r[5];               /* the clamped key r, in 26-bit limbs        */
    uint32_t h[5];               /* the accumulator                           */
    uint32_t pad[4];             /* the key's s half                          */
    size_t   leftover;           /* bytes in buf, below 16                    */
    uint8_t  buf[16];
    uint8_t  final;              /* set while the last short block is run     */
} poly1305_ctx_t;

/* The key is one-time: never use the same key for two messages. */
void poly1305_init(poly1305_ctx_t *c, const uint8_t key[POLY1305_KEY_LEN]);
void poly1305_update(poly1305_ctx_t *c, const void *data, size_t len);
/* Writes the tag and wipes the context. */
void poly1305_final(poly1305_ctx_t *c, uint8_t tag[POLY1305_TAG_LEN]);

/* ---- AEAD_CHACHA20_POLY1305 (RFC 8439 2.8) ------------------------------------------------ */

/* Seals pt_len bytes: out gets pt_len bytes of ciphertext then the 16-byte tag, so it must hold
 * pt_len + 16. pt and out may be the same pointer. The nonce must never repeat under one key. */
int hive_aead_seal(const uint8_t key[HIVE_AEAD_KEY_LEN], const uint8_t nonce[HIVE_AEAD_NONCE_LEN],
                   const uint8_t *aad, size_t aad_len, const uint8_t *pt, size_t pt_len,
                   uint8_t *out);
/* Opens in (ciphertext then tag, in_len bytes; in_len - 16 bytes of plaintext come out). The tag is
 * checked before any byte is decrypted: HIVE_ERR_AUTH leaves out untouched. in and pt may be the
 * same pointer. HIVE_ERR_ARG when in_len is below 16. */
int hive_aead_open(const uint8_t key[HIVE_AEAD_KEY_LEN], const uint8_t nonce[HIVE_AEAD_NONCE_LEN],
                   const uint8_t *aad, size_t aad_len, const uint8_t *in, size_t in_len,
                   uint8_t *pt);

/* ---- HKDF-SHA-256 (RFC 5869) -------------------------------------------------------------- */

/* PRK = HMAC(salt, ikm). An empty salt (salt_len 0) is the 32 zero bytes the RFC names. */
void hkdf_extract(const uint8_t *salt, size_t salt_len, const uint8_t *ikm, size_t ikm_len,
                  uint8_t prk[HKDF_HASH_LEN]);
/* okm_len bytes of output keying material. HIVE_ERR_ARG when okm_len is 0 or above HKDF_OKM_MAX, or
 * info_len is above HKDF_INFO_MAX. */
int hkdf_expand(const uint8_t prk[HKDF_HASH_LEN], const uint8_t *info, size_t info_len,
                uint8_t *okm, size_t okm_len);

#endif /* WFS_HIVE_CRYPTO_H */
