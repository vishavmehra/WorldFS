/* qnx/tree/audit_chain.c -- the signed audit log (pure; see audit_chain.h). */
#include "audit_chain.h"

#include <stdio.h>
#include <string.h>

void audit_chain_init(audit_chain_t *c, const uint8_t *key, size_t key_len) {
    memset(c, 0, sizeof *c);
    c->key = (key != NULL && key_len > 0) ? key : NULL;
    c->key_len = (c->key != NULL) ? key_len : 0;
}

/* T_i from the previous tag and the line body. */
static void next_tag(const audit_chain_t *c, const char *body, size_t len,
                     uint8_t out[SHA256_DIGEST_LEN]) {
    if (c->key != NULL) {
        hmac_sha256(c->key, c->key_len, c->prev, sizeof c->prev, body, len, out);
        return;
    }
    sha256_ctx_t h;
    sha256_init(&h);
    sha256_update(&h, c->prev, sizeof c->prev);
    sha256_update(&h, body, len);
    sha256_final(&h, out);
}

/* Where the chain field starts in line[0..len): the LAST " chain=" followed by exactly 64
 * characters to the end. Returns len when there is no " chain=" at all, and len + 1 when there is
 * one that is not followed by exactly 64 characters (a malformed field). */
static size_t field_start(const char *line, size_t len) {
    size_t at = len;
    for (size_t i = 0; i + AUDIT_CHAIN_LABEL_LEN <= len; i++) {
        if (memcmp(line + i, AUDIT_CHAIN_LABEL, AUDIT_CHAIN_LABEL_LEN) == 0) {
            at = i;
        }
    }
    if (at == len) {
        return len;
    }
    return (len - at == AUDIT_CHAIN_FIELD_LEN) ? at : len + 1;
}

size_t audit_chain_body_len(const char *line, size_t len) {
    size_t at = (line != NULL) ? field_start(line, len) : len;
    return at <= len ? at : len;
}

int audit_chain_seal(audit_chain_t *c, const char *line, char *out, size_t n) {
    if (c == NULL || line == NULL || out == NULL) {
        return -1;
    }
    size_t len = strlen(line);
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)line[i];
        if (ch < 0x20 || ch == 0x7F) {
            return -1;
        }
    }
    /* A body that already ends in a whole chain field is a line sealed twice: a caller bug. Any
     * other " chain=" inside the body is harmless, because the verifier strips only the LAST. */
    if (field_start(line, len) < len || len + AUDIT_CHAIN_FIELD_LEN + 1 > n) {
        return -1;
    }
    uint8_t tag[SHA256_DIGEST_LEN];
    next_tag(c, line, len, tag);
    memcpy(out, line, len);
    memcpy(out + len, AUDIT_CHAIN_LABEL, AUDIT_CHAIN_LABEL_LEN);
    sha256_to_hex(tag, out + len + AUDIT_CHAIN_LABEL_LEN);
    memcpy(c->prev, tag, sizeof tag);
    c->n++;
    return (int)(len + AUDIT_CHAIN_FIELD_LEN);
}

/* Checks one line against the chain state c and, if it passes, moves c on. */
static int verify_line(audit_chain_t *c, const char *line, size_t len) {
    size_t at = field_start(line, len);
    uint8_t want[SHA256_DIGEST_LEN], have[SHA256_DIGEST_LEN];
    if (at == len) {
        return AUDIT_VERIFY_NO_CHAIN;
    }
    if (at > len) {
        return AUDIT_VERIFY_BAD_TAG;
    }
    if (sha256_from_hex(line + at + AUDIT_CHAIN_LABEL_LEN, 2 * SHA256_DIGEST_LEN, have) != 0) {
        return AUDIT_VERIFY_BAD_TAG;
    }
    next_tag(c, line, at, want);
    if (memcmp(want, have, sizeof want) != 0) {
        return AUDIT_VERIFY_MISMATCH;
    }
    memcpy(c->prev, want, sizeof want);
    c->n++;
    return AUDIT_VERIFY_OK;
}

int audit_verify_log(const char *text, size_t len, const uint8_t *key, size_t key_len,
                     audit_verify_t *out) {
    audit_chain_t c;
    audit_verify_t v;
    size_t pos = 0;
    memset(&v, 0, sizeof v);
    audit_chain_init(&c, key, key_len);
    if (text == NULL && len > 0) {
        v.bad_line = 1;
        v.code = AUDIT_VERIFY_NO_CHAIN;
    }
    while (v.bad_line == 0 && pos < len) {
        size_t end = pos;
        while (end < len && text[end] != '\n') {
            end++;
        }
        int code = verify_line(&c, text + pos, end - pos);
        if (code != AUDIT_VERIFY_OK) {
            v.bad_line = c.n + 1;
            v.code = code;
            break;
        }
        pos = end + 1;
    }
    v.lines = c.n;
    memcpy(v.last, c.prev, sizeof v.last);
    if (out != NULL) {
        *out = v;
    }
    return v.bad_line == 0 ? 0 : -1;
}

int audit_chain_resume(audit_chain_t *c, const char *text, size_t len, audit_verify_t *v) {
    audit_verify_t local;
    audit_verify_t *r = (v != NULL) ? v : &local;
    if (c == NULL || audit_verify_log(text, len, c->key, c->key_len, r) != 0) {
        return -1;
    }
    memcpy(c->prev, r->last, sizeof c->prev);
    c->n = r->lines;
    return 0;
}

int audit_verify_text(const audit_verify_t *v, char *buf, size_t n) {
    static const char *const WHY[] = {
        "ok", "the line has no chain field", "the chain field is not 64 hex digits",
        "the tag does not match"};
    if (v == NULL || buf == NULL || n == 0) {
        return -1;
    }
    if (v->bad_line == 0) {
        return snprintf(buf, n, "audit log ok: %llu lines\n", (unsigned long long)v->lines);
    }
    return snprintf(buf, n, "audit log BROKEN at line %llu: %s\n",
                    (unsigned long long)v->bad_line,
                    (unsigned)v->code < 4u ? WHY[v->code] : "unknown fault");
}

void audit_tag_format(const uint8_t tag[SHA256_DIGEST_LEN], uint64_t n,
                      char out[AUDIT_TAG_REC_LEN + 1]) {
    char hex[SHA256_HEX_LEN];
    sha256_to_hex(tag, hex);
    snprintf(out, AUDIT_TAG_REC_LEN + 1, "%s %020llu\n", hex, (unsigned long long)n);
}

int audit_tag_parse(const char *rec, size_t len, uint8_t tag[SHA256_DIGEST_LEN], uint64_t *n) {
    uint64_t v = 0;
    size_t i;
    if (rec == NULL || tag == NULL || n == NULL) {
        return -1;
    }
    if (len > 0 && rec[len - 1] == '\n') {
        len--;
    }
    if (len < 2 * SHA256_DIGEST_LEN + 2 || len > 2 * SHA256_DIGEST_LEN + 1 + 20 ||
        rec[2 * SHA256_DIGEST_LEN] != ' ' ||
        sha256_from_hex(rec, 2 * SHA256_DIGEST_LEN, tag) != 0) {
        return -1;
    }
    for (i = 2 * SHA256_DIGEST_LEN + 1; i < len; i++) {
        uint64_t d = (uint64_t)(rec[i] - '0');
        if (rec[i] < '0' || rec[i] > '9' || v > UINT64_MAX / 10u ||
            (v == UINT64_MAX / 10u && d > UINT64_MAX % 10u)) {
            return -1;
        }
        v = v * 10u + d;
    }
    *n = v;
    return 0;
}
