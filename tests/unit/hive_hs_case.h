/* tests/unit/hive_hs_case.h -- one whole hive handshake, run step by step, with room to tamper with
 * any of the three messages on the way. Shared by test_hive_handshake.c and test_hive_attack.c. */
#ifndef WFS_HIVE_HS_CASE_H
#define WFS_HIVE_HS_CASE_H

#include <stdint.h>
#include <string.h>

#include "../../qnx/hive/hive.h"

typedef struct {
    int            msg;          /* 1, 2 or 3: which message to change; 0 for none          */
    size_t         byte;         /* byte to change ...                                      */
    uint8_t        xor_mask;     /* ... by xor with this                                    */
    size_t         len;          /* if not 0: the message length handed on instead          */
    int            zero_len;     /* the message length handed on is 0                       */
    const uint8_t *replace;      /* if not NULL: len bytes that take the message's place    */
    int            reflect;      /* message 3 only: the responder's own proof, sent back    */
} edit_t;

typedef struct {
    const char *id_i, *peer_i, *id_r;
    uint8_t     psk_i[WFS_HIVE_PSK_MAX], psk_r[WFS_HIVE_PSK_MAX];
    size_t      len_i, len_r;
    uint8_t     ni[HIVE_NONCE_LEN], nr[HIVE_NONCE_LEN];
    edit_t      edit;
    uint8_t     m[3][160];       /* what went on the wire, after any change */
    size_t      ml[3];
    char        peer_seen[WFS_HIVE_ID_MAX + 2];   /* hive_hs_peer() on the responder after M1 */
    hive_hs_t   hi, hr;
    hive_session_t si, sr;
} hs_case_t;

/* The values the reference script (and the golden constants) use. */
static inline void hs_defaults(hs_case_t *c) {
    memset(c, 0, sizeof *c);
    c->id_i = "alpha";
    c->peer_i = "bravo";
    c->id_r = "bravo";
    for (int i = 0; i < 32; i++) {
        c->psk_i[i] = c->psk_r[i] = (uint8_t)i;
        c->ni[i] = (uint8_t)(1 + i);
        c->nr[i] = (uint8_t)(0x80 + i);
    }
    c->len_i = c->len_r = 32;
}

static inline void hs_apply(hs_case_t *c, int k) {
    const edit_t *e = &c->edit;
    if (e->msg != k) {
        return;
    }
    if (e->len > 0 || e->zero_len) {
        c->ml[k - 1] = e->len;
    }
    if (e->replace != NULL) {
        memcpy(c->m[k - 1], e->replace, e->len);
    }
    if (e->reflect) {
        memcpy(c->m[2] + 4, c->m[1] + 4 + HIVE_NONCE_LEN, HIVE_PROOF_LEN);
    }
    if (e->xor_mask != 0) {
        c->m[k - 1][e->byte] ^= e->xor_mask;
    }
}

/* Runs the five steps; returns 0 if all succeed, else the first step's return code. */
static inline int hs_run(hs_case_t *c) {
    size_t n;
    int rc;
    memset(c->m, 0, sizeof c->m);
    memset(&c->hi, 0, sizeof c->hi);
    memset(&c->hr, 0, sizeof c->hr);
    memset(&c->si, 0, sizeof c->si);
    memset(&c->sr, 0, sizeof c->sr);
    c->peer_seen[0] = '\0';
    if ((rc = hive_hs_start_initiator(&c->hi, c->id_i, c->peer_i, c->psk_i, c->len_i,
                                      c->ni)) != 0 ||
        (rc = hive_hs_start_responder(&c->hr, c->id_r, c->nr)) != 0 ||
        (rc = hive_hs_initiator_hello(&c->hi, c->m[0], sizeof c->m[0], &c->ml[0])) != 0) {
        return rc;
    }
    hs_apply(c, 1);
    if ((rc = hive_hs_responder_read_hello(&c->hr, c->m[0], c->ml[0])) != 0) {
        return rc;
    }
    if (hive_hs_peer(&c->hr) != NULL) {
        size_t k = strlen(hive_hs_peer(&c->hr));
        memcpy(c->peer_seen, hive_hs_peer(&c->hr), k);
        c->peer_seen[k] = '\0';
    }
    if ((rc = hive_hs_responder_reply(&c->hr, c->psk_r, c->len_r, c->m[1], sizeof c->m[1],
                                      &c->ml[1])) != 0) {
        return rc;
    }
    hs_apply(c, 2);
    if ((rc = hive_hs_initiator_finish(&c->hi, c->m[1], c->ml[1], c->m[2], sizeof c->m[2], &n,
                                       &c->si)) != 0) {
        return rc;
    }
    c->ml[2] = n;
    hs_apply(c, 3);
    return hive_hs_responder_finish(&c->hr, c->m[2], c->ml[2], &c->sr);
}

static inline int hex_val(char ch) {
    return ch >= 'a' ? ch - 'a' + 10 : ch - '0';
}

/* 1 if the n bytes at p are the hex string (lower case, 2n characters). */
static inline int hex_is(const uint8_t *p, size_t n, const char *hex) {
    if (strlen(hex) != 2 * n) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (p[i] != (uint8_t)(hex_val(hex[2 * i]) * 16 + hex_val(hex[2 * i + 1]))) {
            return 0;
        }
    }
    return 1;
}

/* 1 if the needle appears anywhere inside the haystack. */
static inline int contains(const void *hay, size_t hn, const uint8_t *needle, size_t nn) {
    const uint8_t *h = hay;
    for (size_t i = 0; i + nn <= hn; i++) {
        if (memcmp(h + i, needle, nn) == 0) {
            return 1;
        }
    }
    return 0;
}

/* A handshake struct that has been wiped: every byte is zero except the state word. */
static inline int hs_is_wiped(const hive_hs_t *hs) {
    hive_hs_t copy, zero;
    memcpy(&copy, hs, sizeof copy);
    memset(&zero, 0, sizeof zero);
    copy.state = 0;
    return memcmp(&copy, &zero, sizeof zero) == 0;
}

#endif /* WFS_HIVE_HS_CASE_H */
