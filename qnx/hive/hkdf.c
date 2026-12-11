/* qnx/hive/hkdf.c -- HKDF with HMAC-SHA-256 (RFC 5869; pure, see crypto.h).
 * The hash is L26's qnx/tree/sha256.c. */
#include "crypto.h"

#include <string.h>

#include "../tree/sha256.h"

void hkdf_extract(const uint8_t *salt, size_t salt_len, const uint8_t *ikm, size_t ikm_len,
                  uint8_t prk[HKDF_HASH_LEN]) {
    static const uint8_t zeros[HKDF_HASH_LEN] = {0};
    if (salt == NULL || salt_len == 0) {         /* RFC 5869 2.2: no salt is HashLen zero bytes */
        salt = zeros;
        salt_len = sizeof zeros;
    }
    hmac_sha256(salt, salt_len, ikm, ikm == NULL ? 0 : ikm_len, NULL, 0, prk);
}

int hkdf_expand(const uint8_t prk[HKDF_HASH_LEN], const uint8_t *info, size_t info_len,
                uint8_t *okm, size_t okm_len) {
    uint8_t t[HKDF_HASH_LEN], tail[HKDF_INFO_MAX + 1];
    size_t have = 0, prev = 0;
    uint8_t counter = 1;
    if (prk == NULL || okm == NULL || okm_len == 0 || okm_len > HKDF_OKM_MAX ||
        info_len > HKDF_INFO_MAX || (info_len > 0 && info == NULL)) {
        return HIVE_ERR_ARG;
    }
    if (info_len > 0) {
        memcpy(tail, info, info_len);
    }
    while (have < okm_len) {                     /* T(n) = HMAC(PRK, T(n-1) | info | n) */
        size_t take = okm_len - have < HKDF_HASH_LEN ? okm_len - have : HKDF_HASH_LEN;
        tail[info_len] = counter++;
        hmac_sha256(prk, HKDF_HASH_LEN, t, prev, tail, info_len + 1, t);
        memcpy(okm + have, t, take);
        have += take;
        prev = HKDF_HASH_LEN;
    }
    hive_wipe(t, sizeof t);
    return HIVE_OK;
}
