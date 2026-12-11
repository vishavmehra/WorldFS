/* qnx/tree/audit_chain.h -- the signed audit log: a hash chain over audit lines (P1-23, pure).
 *
 * audit_format() writes the line of docs/content.md 7.2. Sealing appends ONE field to it and
 * touches nothing before it, so every parser of the P0 line (the helper's report, the dashboard)
 * still finds each field where it was:
 *
 *   <P0 line> chain=<64 hex>          (a space, "chain=", the tag)
 *
 * The tag of line i is  T_i = SHA-256(T_(i-1) || line_i)  where T_0 is 32 zero bytes and line_i
 * is the P0 line without the chain field and without the newline. With a key it is
 * HMAC-SHA-256(key, T_(i-1) || line_i) instead, so nobody without the key can rewrite a line and
 * recompute the tags after it. What this proves, and what it does not:
 *   - Editing, inserting, reordering or deleting a line in the MIDDLE breaks every tag after it:
 *     the verifier names the first bad line.
 *   - Without a key, someone who can write the file can recompute the tags. That is tamper
 *     EVIDENCE against a careless edit only. With a key it is evidence against an editor who
 *     does not have the key.
 *   - Cutting lines off the END is not visible from the file: keep the last tag somewhere else
 *     (audit_verify_t.last) and compare, or the log looks shorter, not tampered with.
 * No allocation, no OS call. The key is borrowed: the caller keeps it alive and never logs it.
 */
#ifndef WFS_AUDIT_CHAIN_H
#define WFS_AUDIT_CHAIN_H

#include <stddef.h>
#include <stdint.h>

#include "sha256.h"

#define AUDIT_CHAIN_LABEL      " chain="
#define AUDIT_CHAIN_LABEL_LEN  7
#define AUDIT_CHAIN_FIELD_LEN  (AUDIT_CHAIN_LABEL_LEN + 2 * SHA256_DIGEST_LEN)

typedef struct {
    uint8_t        prev[SHA256_DIGEST_LEN];   /* tag of the last line sealed; zeros at the start */
    uint64_t       n;                         /* lines sealed or verified so far                 */
    const uint8_t *key;                       /* NULL or key_len 0: plain hash chain             */
    size_t         key_len;
} audit_chain_t;

typedef enum {
    AUDIT_VERIFY_OK = 0,
    AUDIT_VERIFY_NO_CHAIN,    /* the line has no chain field (or is empty)               */
    AUDIT_VERIFY_BAD_TAG,     /* a chain field that is not exactly 64 hex digits         */
    AUDIT_VERIFY_MISMATCH     /* the tag is well formed but is not the one this line has */
} audit_verify_code_e;

typedef struct {
    uint64_t lines;                           /* lines that passed                            */
    uint64_t bad_line;                        /* 1-based number of the first bad line, else 0 */
    int      code;                            /* audit_verify_code_e                          */
    uint8_t  last[SHA256_DIGEST_LEN];         /* tag of the last good line (zeros if none)    */
} audit_verify_t;

/* A fresh chain at T_0. key may be NULL (key_len 0). */
void audit_chain_init(audit_chain_t *c, const uint8_t *key, size_t key_len);

/* Copies line (NUL-terminated, no newline) to out and appends the chain field, then moves the
 * chain on. Returns the length written, or -1 and leaves the chain as it was when line is NULL,
 * holds a control character (a newline would end the line early, SEC-07), already ends in a chain
 * field, or out (n bytes) cannot hold the line, the field and the NUL. */
int audit_chain_seal(audit_chain_t *c, const char *line, char *out, size_t n);

/* Length of line without its chain field: len when it has none. */
size_t audit_chain_body_len(const char *line, size_t len);

/* Checks a whole log (len bytes of newline-ended lines; a last line without a newline counts).
 * key as in audit_chain_init. Returns 0 when every line passes, else -1; *out (may be NULL)
 * says how far it got and which line failed. An empty log passes with 0 lines. */
int audit_verify_log(const char *text, size_t len, const uint8_t *key, size_t key_len,
                     audit_verify_t *out);

/* Restart: verifies the log and, if it passes, moves c to its last tag so the next line seals
 * onto it. A bad log returns -1 with c unchanged and *v saying why; the tree then keeps writing
 * to a NEW log segment and sets the degraded flag (FS-123) rather than chain onto a broken one. */
int audit_chain_resume(audit_chain_t *c, const char *text, size_t len, audit_verify_t *v);

/* The verifier's one-line report, for `wfs` and the log: "audit log ok: 120 lines" or
 * "audit log BROKEN at line 7: the tag does not match". Returns the length. */
int audit_verify_text(const audit_verify_t *v, char *buf, size_t n);

/* The tag record the tree keeps beside the log (audit_seal.h, `<log>.tag`): the tag of the last
 * line that reached the disk and how many lines that is, "<64 hex> <20 digits>" and a newline.
 * It is always AUDIT_TAG_REC_LEN bytes, so the tree rewrites it in place and a reader never sees
 * a short one. `wfs audit verify` compares the log with it, which is what shows lines cut off
 * the end. */
#define AUDIT_TAG_REC_LEN  (2 * SHA256_DIGEST_LEN + 1 + 20 + 1)

/* Writes the record and a NUL (AUDIT_TAG_REC_LEN + 1 bytes). */
void audit_tag_format(const uint8_t tag[SHA256_DIGEST_LEN], uint64_t n,
                      char out[AUDIT_TAG_REC_LEN + 1]);

/* Reads a record: 64 hex digits, one space, a decimal count, then optionally a newline (and
 * nothing else). 0, or -1 for any other text. */
int audit_tag_parse(const char *rec, size_t len, uint8_t tag[SHA256_DIGEST_LEN], uint64_t *n);

#endif /* WFS_AUDIT_CHAIN_H */
