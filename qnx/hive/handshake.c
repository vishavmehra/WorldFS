/* qnx/hive/handshake.c -- the three-message pre-shared-key handshake (pure; see hive.h). */
#include <string.h>

#include "../tree/sha256.h"
#include "hive.h"

#define HS_NONE      0u
#define HS_INI_READY 1u              /* start_initiator done          */
#define HS_INI_SENT  2u              /* M1 written, waiting for M2    */
#define HS_RESP_READY 3u             /* start_responder done          */
#define HS_RESP_GOT_M1 4u            /* M1 read, waiting for the key  */
#define HS_RESP_SENT_M2 5u           /* M2 written, waiting for M3    */
#define HS_DONE      6u
#define HS_FAILED    7u

#define LABEL_VERSION   "wfs-hive-v1"
#define LABEL_INITIATOR "wfs-hive-v1 initiator"
#define LABEL_RESPONDER "wfs-hive-v1 responder"
#define LABEL_KEYS      "wfs-hive-v1 keys"

static const uint8_t MAGIC[3] = {'W', 'H', 1};     /* then the message type */
_Static_assert(sizeof LABEL_INITIATOR == sizeof LABEL_RESPONDER, "proof() uses one label length");

void hive_hs_wipe(hive_hs_t *hs) {
    hive_wipe(hs, sizeof *hs);
}

/* A wrong or malformed message from the peer: forget everything and stay failed. */
static int fail(hive_hs_t *hs, int rc) {
    hive_hs_wipe(hs);
    hs->state = HS_FAILED;
    return rc;
}

static int nonzero(const uint8_t *p, size_t n) {
    uint8_t any = 0;
    for (size_t i = 0; i < n; i++) {
        any |= p[i];
    }
    return any != 0;
}

/* The length of a NUL-terminated name, up to one past the longest allowed. */
static size_t name_len(const char *s) {
    size_t n = 0;
    while (n <= WFS_HIVE_ID_MAX && s[n] != '\0') {
        n++;
    }
    return n;
}

static void put_id(hive_hs_t *hs, int mine, const char *id, size_t n) {
    char *dst = mine ? hs->id_me : hs->id_peer;
    memcpy(dst, id, n);
    dst[n] = '\0';
    if (mine) {
        hs->id_me_len = (uint8_t)n;
    } else {
        hs->id_peer_len = (uint8_t)n;
    }
}

static int check_psk(const uint8_t *psk, size_t len) {
    return psk != NULL && len >= WFS_HIVE_PSK_MIN && len <= WFS_HIVE_PSK_MAX;
}

static void hello_header(uint8_t *p, uint8_t type) {
    memcpy(p, MAGIC, sizeof MAGIC);
    p[3] = type;
}

static int header_ok(const uint8_t *p, uint8_t type) {
    return memcmp(p, MAGIC, sizeof MAGIC) == 0 && p[3] == type;
}

/* th = SHA-256(label, len(id_i) id_i, len(id_r) id_r, nonce_i, nonce_r): what both sides proved. */
static void transcript(const hive_hs_t *hs, uint8_t th[SHA256_DIGEST_LEN]) {
    const char *id_i = hs->initiator ? hs->id_me : hs->id_peer;
    const char *id_r = hs->initiator ? hs->id_peer : hs->id_me;
    uint8_t li = hs->initiator ? hs->id_me_len : hs->id_peer_len;
    uint8_t lr = hs->initiator ? hs->id_peer_len : hs->id_me_len;
    const uint8_t *n_i = hs->initiator ? hs->nonce_me : hs->nonce_peer;
    const uint8_t *n_r = hs->initiator ? hs->nonce_peer : hs->nonce_me;
    sha256_ctx_t c;
    sha256_init(&c);
    sha256_update(&c, LABEL_VERSION, sizeof LABEL_VERSION - 1);
    sha256_update(&c, &li, 1);
    sha256_update(&c, id_i, li);
    sha256_update(&c, &lr, 1);
    sha256_update(&c, id_r, lr);
    sha256_update(&c, n_i, HIVE_NONCE_LEN);
    sha256_update(&c, n_r, HIVE_NONCE_LEN);
    sha256_final(&c, th);
}

static void proof(const hive_hs_t *hs, const uint8_t th[SHA256_DIGEST_LEN], int initiator_proof,
                  uint8_t out[HIVE_PROOF_LEN]) {
    const char *label = initiator_proof ? LABEL_INITIATOR : LABEL_RESPONDER;
    hmac_sha256(hs->psk, hs->psk_len, label, sizeof LABEL_INITIATOR - 1, th, SHA256_DIGEST_LEN,
                out);
}

/* keys = HKDF(salt = th, ikm = PSK): 32 bytes each way. */
static void derive(const hive_hs_t *hs, const uint8_t th[SHA256_DIGEST_LEN], hive_session_t *s) {
    uint8_t prk[HKDF_HASH_LEN], okm[2 * HIVE_AEAD_KEY_LEN];
    hkdf_extract(th, SHA256_DIGEST_LEN, hs->psk, hs->psk_len, prk);
    (void)hkdf_expand(prk, (const uint8_t *)LABEL_KEYS, sizeof LABEL_KEYS - 1, okm, sizeof okm);
    memset(s, 0, sizeof *s);
    memcpy(s->k_send, okm + (hs->initiator ? 0 : HIVE_AEAD_KEY_LEN), HIVE_AEAD_KEY_LEN);
    memcpy(s->k_recv, okm + (hs->initiator ? HIVE_AEAD_KEY_LEN : 0), HIVE_AEAD_KEY_LEN);
    s->limit = WFS_HIVE_RECORD_LIMIT;
    s->state = HIVE_S_OPEN;
    hive_wipe(prk, sizeof prk);
    hive_wipe(okm, sizeof okm);
}

/* ---- initiator ---------------------------------------------------------------------------- */

int hive_hs_start_initiator(hive_hs_t *hs, const char *me, const char *peer, const uint8_t *psk,
                            size_t psk_len, const uint8_t nonce[HIVE_NONCE_LEN]) {
    size_t ln, lp;
    if (hs == NULL || me == NULL || peer == NULL || nonce == NULL || !check_psk(psk, psk_len)) {
        return HIVE_ERR_ARG;
    }
    ln = name_len(me);
    lp = name_len(peer);
    if (!hive_id_valid(me, ln) || !hive_id_valid(peer, lp) ||
        (ln == lp && memcmp(me, peer, ln) == 0) || !nonzero(nonce, HIVE_NONCE_LEN)) {
        return HIVE_ERR_ARG;
    }
    hive_hs_wipe(hs);
    hs->initiator = 1;
    put_id(hs, 1, me, ln);
    put_id(hs, 0, peer, lp);
    memcpy(hs->nonce_me, nonce, HIVE_NONCE_LEN);
    memcpy(hs->psk, psk, psk_len);
    hs->psk_len = (uint8_t)psk_len;
    hs->state = HS_INI_READY;
    return HIVE_OK;
}

int hive_hs_initiator_hello(hive_hs_t *hs, uint8_t *out, size_t cap, size_t *out_len) {
    size_t n;
    if (hs == NULL || out == NULL || out_len == NULL) {
        return HIVE_ERR_ARG;
    }
    if (hs->state != HS_INI_READY) {
        return HIVE_ERR_STATE;
    }
    n = 5 + hs->id_me_len + HIVE_NONCE_LEN;
    if (cap < n) {
        return HIVE_ERR_SHORT;
    }
    hello_header(out, 1);
    out[4] = hs->id_me_len;
    memcpy(out + 5, hs->id_me, hs->id_me_len);
    memcpy(out + 5 + hs->id_me_len, hs->nonce_me, HIVE_NONCE_LEN);
    hs->state = HS_INI_SENT;
    *out_len = n;
    return HIVE_OK;
}

int hive_hs_initiator_finish(hive_hs_t *hs, const uint8_t *m2, size_t m2_len, uint8_t *m3,
                             size_t m3_cap, size_t *m3_len, hive_session_t *s) {
    uint8_t th[SHA256_DIGEST_LEN], want[HIVE_PROOF_LEN];
    if (hs == NULL || m2 == NULL || m3 == NULL || m3_len == NULL || s == NULL) {
        return HIVE_ERR_ARG;
    }
    if (hs->state != HS_INI_SENT) {
        return HIVE_ERR_STATE;
    }
    if (m3_cap < HIVE_M3_LEN) {
        return HIVE_ERR_SHORT;
    }
    if (m2_len != HIVE_M2_LEN || !header_ok(m2, 2) || !nonzero(m2 + 4, HIVE_NONCE_LEN)) {
        return fail(hs, HIVE_ERR_FORMAT);
    }
    memcpy(hs->nonce_peer, m2 + 4, HIVE_NONCE_LEN);
    transcript(hs, th);
    proof(hs, th, 0, want);
    if (!hive_ct_equal(want, m2 + 4 + HIVE_NONCE_LEN, HIVE_PROOF_LEN)) {
        hive_wipe(want, sizeof want);
        return fail(hs, HIVE_ERR_AUTH);                /* wrong key, wrong name, or not the peer */
    }
    hello_header(m3, 3);
    proof(hs, th, 1, m3 + 4);
    derive(hs, th, s);
    hive_wipe(want, sizeof want);
    hive_hs_wipe(hs);
    hs->state = HS_DONE;
    *m3_len = HIVE_M3_LEN;
    return HIVE_OK;
}

/* ---- responder ---------------------------------------------------------------------------- */

int hive_hs_start_responder(hive_hs_t *hs, const char *me, const uint8_t nonce[HIVE_NONCE_LEN]) {
    size_t ln;
    if (hs == NULL || me == NULL || nonce == NULL) {
        return HIVE_ERR_ARG;
    }
    ln = name_len(me);
    if (!hive_id_valid(me, ln) || !nonzero(nonce, HIVE_NONCE_LEN)) {
        return HIVE_ERR_ARG;
    }
    hive_hs_wipe(hs);
    hs->initiator = 0;
    put_id(hs, 1, me, ln);
    memcpy(hs->nonce_me, nonce, HIVE_NONCE_LEN);
    hs->state = HS_RESP_READY;
    return HIVE_OK;
}

int hive_hs_responder_read_hello(hive_hs_t *hs, const uint8_t *m1, size_t m1_len) {
    size_t idl;
    if (hs == NULL || m1 == NULL) {
        return HIVE_ERR_ARG;
    }
    if (hs->state != HS_RESP_READY) {
        return HIVE_ERR_STATE;
    }
    if (m1_len < 5 || !header_ok(m1, 1)) {
        return fail(hs, HIVE_ERR_FORMAT);
    }
    idl = m1[4];
    if (idl == 0 || idl > WFS_HIVE_ID_MAX || m1_len != 5 + idl + HIVE_NONCE_LEN ||
        !hive_id_valid((const char *)m1 + 5, idl) || !nonzero(m1 + 5 + idl, HIVE_NONCE_LEN) ||
        (idl == hs->id_me_len && memcmp(m1 + 5, hs->id_me, idl) == 0)) {
        return fail(hs, HIVE_ERR_FORMAT);
    }
    put_id(hs, 0, (const char *)m1 + 5, idl);
    memcpy(hs->nonce_peer, m1 + 5 + idl, HIVE_NONCE_LEN);
    hs->state = HS_RESP_GOT_M1;
    return HIVE_OK;
}

const char *hive_hs_peer(const hive_hs_t *hs) {
    if (hs == NULL || hs->id_peer_len == 0 || hs->state == HS_FAILED || hs->state == HS_DONE) {
        return NULL;
    }
    return hs->id_peer;
}

int hive_hs_responder_reply(hive_hs_t *hs, const uint8_t *psk, size_t psk_len, uint8_t *m2,
                            size_t m2_cap, size_t *m2_len) {
    uint8_t th[SHA256_DIGEST_LEN];
    if (hs == NULL || m2 == NULL || m2_len == NULL || !check_psk(psk, psk_len)) {
        return HIVE_ERR_ARG;
    }
    if (hs->state != HS_RESP_GOT_M1) {
        return HIVE_ERR_STATE;
    }
    if (m2_cap < HIVE_M2_LEN) {
        return HIVE_ERR_SHORT;
    }
    memcpy(hs->psk, psk, psk_len);
    hs->psk_len = (uint8_t)psk_len;
    transcript(hs, th);
    hello_header(m2, 2);
    memcpy(m2 + 4, hs->nonce_me, HIVE_NONCE_LEN);
    proof(hs, th, 0, m2 + 4 + HIVE_NONCE_LEN);
    hs->state = HS_RESP_SENT_M2;
    *m2_len = HIVE_M2_LEN;
    return HIVE_OK;
}

int hive_hs_responder_finish(hive_hs_t *hs, const uint8_t *m3, size_t m3_len, hive_session_t *s) {
    uint8_t th[SHA256_DIGEST_LEN], want[HIVE_PROOF_LEN];
    if (hs == NULL || m3 == NULL || s == NULL) {
        return HIVE_ERR_ARG;
    }
    if (hs->state != HS_RESP_SENT_M2) {
        return HIVE_ERR_STATE;
    }
    if (m3_len != HIVE_M3_LEN || !header_ok(m3, 3)) {
        return fail(hs, HIVE_ERR_FORMAT);
    }
    transcript(hs, th);
    proof(hs, th, 1, want);
    if (!hive_ct_equal(want, m3 + 4, HIVE_PROOF_LEN)) {
        hive_wipe(want, sizeof want);
        return fail(hs, HIVE_ERR_AUTH);
    }
    derive(hs, th, s);
    hive_wipe(want, sizeof want);
    hive_hs_wipe(hs);
    hs->state = HS_DONE;
    return HIVE_OK;
}
