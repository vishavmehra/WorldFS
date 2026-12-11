/* qnx/hive/session.c -- encrypted records after the handshake (pure; see hive.h). */
#include <string.h>

#include "hive.h"

/* The AEAD nonce: four zero bytes and the record number, big endian. Each direction has its own
 * key, so the two counters never meet; a number is used once per key. */
static void nonce_of(uint64_t n, uint8_t nonce[HIVE_AEAD_NONCE_LEN]) {
    memset(nonce, 0, 4);
    for (int i = 0; i < 8; i++) {
        nonce[4 + i] = (uint8_t)(n >> (56 - 8 * i));
    }
}

static void kill_session(hive_session_t *s) {
    hive_wipe(s->k_send, sizeof s->k_send);
    hive_wipe(s->k_recv, sizeof s->k_recv);
    s->state = HIVE_S_DEAD;
}

void hive_session_wipe(hive_session_t *s) {
    hive_wipe(s, sizeof *s);                     /* state 0 is HIVE_S_NONE: unusable */
}

int hive_seal(hive_session_t *s, uint8_t kind, const uint8_t *payload, size_t n, uint8_t *out,
              size_t cap, size_t *out_len) {
    uint8_t nonce[HIVE_AEAD_NONCE_LEN];
    size_t body;
    if (s == NULL || out == NULL || out_len == NULL || (n > 0 && payload == NULL)) {
        return HIVE_ERR_ARG;
    }
    if (kind > HIVE_KIND_CLOSE || n > WFS_HIVE_PAYLOAD_MAX || (kind == HIVE_KIND_CLOSE && n != 0)) {
        return HIVE_ERR_ARG;
    }
    /* The peer's close ends what we hear, not what we say: an answer may follow a request that was
     * sent with its close. */
    if ((s->state != HIVE_S_OPEN && s->state != HIVE_S_CLOSED) || s->sent_close) {
        return HIVE_ERR_STATE;
    }
    if (s->n_send >= s->limit) {
        return HIVE_ERR_EXHAUSTED;
    }
    body = n + HIVE_RECORD_OVERHEAD;
    if (cap < HIVE_FRAME_HDR + body) {
        return HIVE_ERR_SHORT;
    }
    out[0] = (uint8_t)(body >> 8);
    out[1] = (uint8_t)body;
    out[HIVE_FRAME_HDR] = kind;
    if (n > 0) {
        memcpy(out + HIVE_FRAME_HDR + 1, payload, n);
    }
    nonce_of(s->n_send, nonce);                  /* the length bytes are the associated data */
    if (hive_aead_seal(s->k_send, nonce, out, HIVE_FRAME_HDR, out + HIVE_FRAME_HDR, 1 + n,
                       out + HIVE_FRAME_HDR) != HIVE_OK) {
        return HIVE_ERR_ARG;
    }
    s->n_send++;
    if (kind == HIVE_KIND_CLOSE) {
        s->sent_close = 1;
    }
    *out_len = HIVE_FRAME_HDR + body;
    return HIVE_OK;
}

int hive_open(hive_session_t *s, uint8_t *body, size_t body_len, uint8_t *kind, uint8_t **payload,
              size_t *payload_len) {
    uint8_t nonce[HIVE_AEAD_NONCE_LEN], aad[HIVE_FRAME_HDR];
    if (s == NULL || body == NULL || kind == NULL || payload == NULL || payload_len == NULL) {
        return HIVE_ERR_ARG;
    }
    if (s->state != HIVE_S_OPEN) {
        return HIVE_ERR_STATE;
    }
    if (body_len < HIVE_RECORD_OVERHEAD || body_len > HIVE_BODY_MAX) {
        kill_session(s);
        return HIVE_ERR_FORMAT;
    }
    if (s->n_recv >= s->limit) {                 /* the peer went past what one key may carry */
        kill_session(s);
        return HIVE_ERR_EXHAUSTED;
    }
    aad[0] = (uint8_t)(body_len >> 8);
    aad[1] = (uint8_t)body_len;
    nonce_of(s->n_recv, nonce);
    if (hive_aead_open(s->k_recv, nonce, aad, sizeof aad, body, body_len, body) != HIVE_OK) {
        kill_session(s);                         /* altered, repeated, dropped or reordered */
        return HIVE_ERR_AUTH;
    }
    s->n_recv++;
    if (body[0] > HIVE_KIND_CLOSE ||
        (body[0] == HIVE_KIND_CLOSE && body_len != HIVE_RECORD_OVERHEAD)) {
        kill_session(s);                         /* authentic, but not something we ever send */
        return HIVE_ERR_FORMAT;
    }
    *kind = body[0];
    *payload = body + 1;
    *payload_len = body_len - HIVE_RECORD_OVERHEAD;
    if (body[0] == HIVE_KIND_CLOSE) {
        s->state = HIVE_S_CLOSED;
    }
    return HIVE_OK;
}
