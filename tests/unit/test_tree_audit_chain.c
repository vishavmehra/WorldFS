// SOURCES: qnx/tree/audit_chain.c qnx/tree/sha256.c qnx/tree/audit.c
/* tests/unit/test_tree_audit_chain.c -- the signed audit log (P1-23).
 *
 * What is checked:
 *   - sealing keeps every P0 field where it was: the sealed line is the audit_format() line, a
 *     space, "chain=" and 64 hex digits, so a parser of the P0 line finds its fields unmoved;
 *   - the tag is exactly SHA-256(prev || line), worked out here with sha256.c from the line text
 *     (keyed: HMAC), so the format is the one audit_chain.h states, not just self-consistent;
 *   - a log of 40 lines verifies; changing one byte of any line, deleting a line, inserting one,
 *     swapping two, dropping the chain field, or cutting a tag short each name the first bad line;
 *   - the wrong key, or no key on a keyed log, fails at line 1;
 *   - a restart resumes onto the last tag and the next line chains on; a broken log is not resumed.
 * Lines come from audit_format() with the real record type. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/audit.h"
#include "../../qnx/tree/audit_chain.h"
#include "ut.h"

#define NLINES 40
#define LOGMAX (NLINES * 400)

static const uint8_t KEY[] = "a-test-key-not-a-real-secret";

static char g_log[LOGMAX];
static size_t g_len;

static void make_rec(audit_rec_t *r, int i) {
    static const char *const OPS[] = {"mv", "rm", "chmod", "stop"};
    memset(r, 0, sizeof *r);
    r->when = (wfs_civil_t){2026, 12, 12, 10, i % 60, (i * 7) % 60, 330};
    r->user = (i % 3) ? "vishav" : "agent";
    r->result = (audit_result_e)(i % 3);
    r->op = OPS[i % 4];
    r->src = "shelf/gear";
    r->dst = (i % 4 == 0) ? "orders/1042" : "";
    r->dur_s = (i % 2) ? 8.2 : -1.0;
    r->errname = (i % 3 == 1) ? "EFBIG" : "";
}

/* Builds NLINES sealed lines into g_log; returns the P0 text of line 3 in *p0 for comparison. */
static void build(const uint8_t *key, size_t klen, char *p0, size_t p0n) {
    audit_chain_t c;
    audit_chain_init(&c, key, klen);
    g_len = 0;
    for (int i = 0; i < NLINES; i++) {
        audit_rec_t r;
        char line[320], sealed[400];
        make_rec(&r, i);
        CHECK(audit_format(line, sizeof line, &r) > 0);
        if (i == 3 && p0 != NULL) {
            snprintf(p0, p0n, "%s", line);
        }
        int n = audit_chain_seal(&c, line, sealed, sizeof sealed);
        CHECK(n > 0);
        g_len += (size_t)snprintf(g_log + g_len, LOGMAX - g_len, "%s\n", sealed);
    }
    CHECK_EQ_INT(c.n, NLINES);
}

static int verify(const char *text, size_t len, const uint8_t *key, size_t klen,
                  audit_verify_t *v) {
    return audit_verify_log(text, len, key, klen, v);
}

static void test_format_is_p0_plus_one_field(void) {
    char p0[320];
    build(NULL, 0, p0, sizeof p0);
    const char *nl3 = g_log;
    for (int i = 0; i < 3; i++) {
        nl3 = strchr(nl3, '\n') + 1;
    }
    size_t n = (size_t)(strchr(nl3, '\n') - nl3);
    size_t body = audit_chain_body_len(nl3, n);
    CHECK_EQ_INT(body, strlen(p0));
    CHECK(strncmp(nl3, p0, body) == 0);                 /* every P0 field, in place */
    CHECK_EQ_INT(n, strlen(p0) + AUDIT_CHAIN_FIELD_LEN);
    CHECK(strncmp(nl3 + body, " chain=", 7) == 0);
    for (size_t i = body + 7; i < n; i++) {             /* lower-case hex only */
        CHECK((nl3[i] >= '0' && nl3[i] <= '9') || (nl3[i] >= 'a' && nl3[i] <= 'f'));
    }
}

/* The first tag, worked out by hand from the rule in audit_chain.h. */
static void test_first_tag_follows_the_rule(void) {
    audit_chain_t c;
    char out[200], hex[SHA256_HEX_LEN];
    uint8_t zero[SHA256_DIGEST_LEN] = {0}, want[SHA256_DIGEST_LEN];
    const char *line =
        "2026-12-12T10:41:07+05:30 vishav ok      mv shelf/gear -> orders/1042 8.2 s";
    sha256_ctx_t h;
    sha256_init(&h);
    sha256_update(&h, zero, sizeof zero);
    sha256_update(&h, line, strlen(line));
    sha256_final(&h, want);
    sha256_to_hex(want, hex);
    audit_chain_init(&c, NULL, 0);
    CHECK(audit_chain_seal(&c, line, out, sizeof out) > 0);
    CHECK_STR_EQ(out + strlen(line) + AUDIT_CHAIN_LABEL_LEN, hex);
    /* the second line chains on the first tag */
    uint8_t t2[SHA256_DIGEST_LEN];
    sha256_init(&h);
    sha256_update(&h, want, sizeof want);
    sha256_update(&h, "b", 1);
    sha256_final(&h, t2);
    sha256_to_hex(t2, hex);
    CHECK(audit_chain_seal(&c, "b", out, sizeof out) > 0);
    CHECK_STR_EQ(out + 1 + AUDIT_CHAIN_LABEL_LEN, hex);
    /* keyed: HMAC over the same two parts, which differs from the plain tag */
    audit_chain_t k;
    uint8_t mac[SHA256_DIGEST_LEN];
    audit_chain_init(&k, KEY, sizeof KEY - 1);
    hmac_sha256(KEY, sizeof KEY - 1, zero, sizeof zero, "b", 1, mac);
    sha256_to_hex(mac, hex);
    CHECK(audit_chain_seal(&k, "b", out, sizeof out) > 0);
    CHECK_STR_EQ(out + 1 + AUDIT_CHAIN_LABEL_LEN, hex);
}

static void test_good_log_passes(void) {
    audit_verify_t v;
    build(NULL, 0, NULL, 0);
    CHECK_EQ_INT(verify(g_log, g_len, NULL, 0, &v), 0);
    CHECK_EQ_INT(v.lines, NLINES);
    CHECK_EQ_INT(v.bad_line, 0);
    build(KEY, sizeof KEY - 1, NULL, 0);
    CHECK_EQ_INT(verify(g_log, g_len, KEY, sizeof KEY - 1, &v), 0);
    CHECK_EQ_INT(v.lines, NLINES);
    char text[80];
    CHECK(audit_verify_text(&v, text, sizeof text) > 0);
    CHECK_STR_EQ(text, "audit log ok: 40 lines\n");
    CHECK_EQ_INT(verify("", 0, NULL, 0, &v), 0);        /* an empty log has nothing to break */
    CHECK_EQ_INT(v.lines, 0);
}

/* Start of line k (1-based) in g_log. */
static size_t line_at(int k) {
    size_t p = 0;
    for (int i = 1; i < k; i++) {
        p = (size_t)(strchr(g_log + p, '\n') - g_log) + 1;
    }
    return p;
}

static void test_every_one_byte_edit_is_found(void) {
    char copy[LOGMAX];
    audit_verify_t v;
    /* Flip one byte in the body of every line in turn: that line is the first bad one. */
    for (int k = 1; k <= NLINES; k++) {
        build(KEY, sizeof KEY - 1, NULL, 0);
        memcpy(copy, g_log, g_len);
        copy[line_at(k) + 30] ^= 0x01;                  /* inside the user or result field */
        CHECK_EQ_INT(verify(copy, g_len, KEY, sizeof KEY - 1, &v), -1);
        CHECK_EQ_INT(v.bad_line, k);
        CHECK_EQ_INT(v.code, AUDIT_VERIFY_MISMATCH);
        CHECK_EQ_INT(v.lines, k - 1);
    }
}

static void test_edits_that_are_not_a_flip(void) {
    char copy[LOGMAX];
    audit_verify_t v;
    build(NULL, 0, NULL, 0);
    size_t a = line_at(10), b = line_at(11), c = line_at(12), d = line_at(13);

    /* Delete line 11: line 12 no longer chains on line 10, so 12 (now 11) is the first bad. */
    memcpy(copy, g_log, b);
    memcpy(copy + b, g_log + c, g_len - c);
    CHECK_EQ_INT(verify(copy, g_len - (c - b), NULL, 0, &v), -1);
    CHECK_EQ_INT(v.bad_line, 11);

    /* Insert a copy of line 10 after itself. */
    memcpy(copy, g_log, b);
    memcpy(copy + b, g_log + a, b - a);
    memcpy(copy + b + (b - a), g_log + b, g_len - b);
    CHECK_EQ_INT(verify(copy, g_len + (b - a), NULL, 0, &v), -1);
    CHECK_EQ_INT(v.bad_line, 11);

    /* Swap lines 11 and 12. */
    memcpy(copy, g_log, g_len);
    memcpy(copy + b, g_log + c, d - c);
    memcpy(copy + b + (d - c), g_log + b, c - b);
    CHECK_EQ_INT(verify(copy, g_len, NULL, 0, &v), -1);
    CHECK_EQ_INT(v.bad_line, 11);

    /* Drop the chain field of line 5: no chain; line 5 is the bad one. */
    size_t e = line_at(5), f = line_at(6);
    memcpy(copy, g_log, e);
    memcpy(copy + e, g_log + e, f - e - 1 - AUDIT_CHAIN_FIELD_LEN);
    size_t keep = e + (f - e - 1 - AUDIT_CHAIN_FIELD_LEN);
    memcpy(copy + keep, g_log + f - 1, g_len - (f - 1));
    CHECK_EQ_INT(verify(copy, g_len - AUDIT_CHAIN_FIELD_LEN, NULL, 0, &v), -1);
    CHECK_EQ_INT(v.bad_line, 5);
    CHECK_EQ_INT(v.code, AUDIT_VERIFY_NO_CHAIN);

    /* A tag cut short, a tag with a non-hex digit, an empty line in the middle. */
    memcpy(copy, g_log, g_len);
    copy[f - 2] = '\n';
    memmove(copy + f - 1, copy + f, g_len - f);
    CHECK_EQ_INT(verify(copy, g_len - 1, NULL, 0, &v), -1);
    CHECK_EQ_INT(v.bad_line, 5);
    CHECK_EQ_INT(v.code, AUDIT_VERIFY_BAD_TAG);
    memcpy(copy, g_log, g_len);
    copy[f - 3] = 'g';
    CHECK_EQ_INT(verify(copy, g_len, NULL, 0, &v), -1);
    CHECK_EQ_INT(v.code, AUDIT_VERIFY_BAD_TAG);
    memcpy(copy, g_log, a);
    copy[a] = '\n';
    memcpy(copy + a + 1, g_log + a, g_len - a);
    CHECK_EQ_INT(verify(copy, g_len + 1, NULL, 0, &v), -1);
    CHECK_EQ_INT(v.bad_line, 10);
    CHECK_EQ_INT(v.code, AUDIT_VERIFY_NO_CHAIN);
}

/* The honest limit, written down as a test: lines cut off the END still verify. */
static void test_tail_cut_is_not_seen_but_last_tag_shows_it(void) {
    audit_verify_t full, cut;
    build(NULL, 0, NULL, 0);
    CHECK_EQ_INT(verify(g_log, g_len, NULL, 0, &full), 0);
    size_t at = line_at(31);
    CHECK_EQ_INT(verify(g_log, at, NULL, 0, &cut), 0);
    CHECK_EQ_INT(cut.lines, 30);
    CHECK(memcmp(full.last, cut.last, sizeof full.last) != 0);   /* an anchored tag would differ */
}

static void test_keys(void) {
    audit_verify_t v;
    build(KEY, sizeof KEY - 1, NULL, 0);
    static const uint8_t OTHER[] = "another-key";
    CHECK_EQ_INT(verify(g_log, g_len, OTHER, sizeof OTHER - 1, &v), -1);
    CHECK_EQ_INT(v.bad_line, 1);
    CHECK_EQ_INT(verify(g_log, g_len, NULL, 0, &v), -1);         /* a keyed log needs its key */
    CHECK_EQ_INT(v.bad_line, 1);
    CHECK_EQ_INT(verify(g_log, g_len, KEY, 0, &v), -1);          /* key_len 0 is "no key"     */
    build(NULL, 0, NULL, 0);
    CHECK_EQ_INT(verify(g_log, g_len, KEY, sizeof KEY - 1, &v), -1);
    char text[80];
    CHECK(audit_verify_text(&v, text, sizeof text) > 0);
    CHECK_STR_EQ(text, "audit log BROKEN at line 1: the tag does not match\n");
}

static void test_resume(void) {
    audit_chain_t c;
    audit_verify_t v;
    char out[400];
    build(KEY, sizeof KEY - 1, NULL, 0);
    audit_chain_init(&c, KEY, sizeof KEY - 1);
    CHECK_EQ_INT(audit_chain_resume(&c, g_log, g_len, &v), 0);
    CHECK_EQ_INT(c.n, NLINES);
    int n = audit_chain_seal(&c, "2026-12-12T11:00:00+05:30 vishav ok      mv a -> b", out,
                             sizeof out);
    CHECK(n > 0);
    g_len += (size_t)snprintf(g_log + g_len, LOGMAX - g_len, "%s\n", out);   /* the new line */
    CHECK_EQ_INT(verify(g_log, g_len, KEY, sizeof KEY - 1, &v), 0);
    CHECK_EQ_INT(v.lines, NLINES + 1);
    /* A broken log is not resumed, and the chain stays as it was. */
    audit_chain_t d;
    audit_chain_init(&d, KEY, sizeof KEY - 1);
    g_log[line_at(7) + 30] ^= 1;
    CHECK_EQ_INT(audit_chain_resume(&d, g_log, g_len, &v), -1);
    CHECK_EQ_INT(v.bad_line, 7);
    CHECK_EQ_INT(d.n, 0);
}

static void test_seal_refusals(void) {
    audit_chain_t c;
    char out[200], big[120];
    audit_chain_init(&c, NULL, 0);
    const char *line = "x";
    CHECK_EQ_INT(audit_chain_seal(&c, line, out, 5), -1);        /* no room for the field    */
    CHECK_EQ_INT(c.n, 0);                                        /* and the chain did not move */
    CHECK_EQ_INT(audit_chain_seal(&c, "a\nb", out, sizeof out), -1);   /* a newline             */
    CHECK_EQ_INT(audit_chain_seal(&c, "a\tb", out, sizeof out), -1);
    CHECK_EQ_INT(audit_chain_seal(NULL, line, out, sizeof out), -1);
    CHECK_EQ_INT(audit_chain_seal(&c, NULL, out, sizeof out), -1);
    CHECK_EQ_INT(audit_chain_seal(&c, line, NULL, sizeof out), -1);
    CHECK_EQ_INT(audit_chain_seal(&c, line, out, 1 + AUDIT_CHAIN_FIELD_LEN), -1);   /* NUL room */
    CHECK_EQ_INT(audit_chain_seal(&c, line, out, 2 + AUDIT_CHAIN_FIELD_LEN),
                 1 + (int)AUDIT_CHAIN_FIELD_LEN);
    CHECK_EQ_INT(c.n, 1);
    /* sealing a sealed line is a caller bug and is refused */
    CHECK_EQ_INT(audit_chain_seal(&c, out, big, sizeof big), -1);
    /* a name that carries " chain=" is harmless: only the last field is the tag */
    audit_verify_t v;
    audit_chain_init(&c, NULL, 0);
    char log[400];
    int n = audit_chain_seal(&c, "t u ok mv a chain=zzz -> b", log, sizeof log);
    CHECK(n > 0);
    log[n] = '\n';
    CHECK_EQ_INT(verify(log, (size_t)n + 1, NULL, 0, &v), 0);
}

static void test_audit_format_untouched(void) {
    audit_rec_t r;
    char line[200];
    make_rec(&r, 0);
    r.when = (wfs_civil_t){2026, 12, 12, 10, 41, 7, 330};
    r.user = "vishav";
    r.result = AUDIT_OK;
    r.op = "mv";
    r.dst = "orders/1042";
    r.dur_s = 8.2;
    r.errname = "";
    CHECK(audit_format(line, sizeof line, &r) > 0);
    CHECK_STR_EQ(line,
                 "2026-12-12T10:41:07+05:30 vishav ok      mv shelf/gear -> orders/1042 8.2 s");
}

int main(void) {
    test_audit_format_untouched();
    test_format_is_p0_plus_one_field();
    test_first_tag_follows_the_rule();
    test_good_log_passes();
    test_every_one_byte_edit_is_found();
    test_edits_that_are_not_a_flip();
    test_tail_cut_is_not_seen_but_last_tag_shows_it();
    test_keys();
    test_resume();
    test_seal_refusals();
    return UT_DONE();
}
