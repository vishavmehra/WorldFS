// SOURCES: qnx/tree/audit_seal.c qnx/tree/audit_chain.c qnx/tree/sha256.c
/* tests/unit/test_tree_audit_seal.c -- how wfs-tree seals its audit lines and keeps the last tag
 * (P1-23; audit_seal.h). Real files under build/, written through the same call the tree makes.
 *
 * What is checked:
 *   - a log the writer produced verifies with the chain checker, plain and keyed (and a keyed log
 *     fails without the key), and its tag record holds the last tag and the line count;
 *   - a restart carries on from the last tag and the log still verifies end to end;
 *   - lines cut off the end are seen at the next start (CUT) and the old record is kept;
 *   - a changed line, a torn last line and a line too long are BROKEN: the log is moved aside with
 *     its tag, a new chain starts, and nothing is chained onto a bad log;
 *   - a log from before sealing is moved aside without a fault;
 *   - a line that did not reach the disk does not move the chain; a line that cannot be sealed is
 *     written unsealed so the verifier names it;
 *   - the key file: missing is a plain chain, empty or too long is a fault, and the key is never
 *     written into the log or the tag. */
#include <dirent.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/audit_seal.h"
#include "ut.h"

#define P "build/test_audit_seal_"
#define BIG 20000

static char g_buf[BIG];

static void rm_all(const char *base) {      /* the log, its tag and anything set aside */
    DIR *d = opendir("build");
    struct dirent *e;
    char path[300];
    if (d == NULL) {
        return;
    }
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, base + 6, strlen(base + 6)) == 0) {   /* skip "build/" */
            snprintf(path, sizeof path, "build/%s", e->d_name);
            remove(path);
        }
    }
    closedir(d);
}

static int count_aside(const char *prefix) {  /* files in build/ whose name starts with prefix */
    DIR *d = opendir("build");
    struct dirent *e;
    int n = 0;
    if (d == NULL) {
        return 0;
    }
    while ((e = readdir(d)) != NULL) {
        n += strncmp(e->d_name, prefix + 6, strlen(prefix + 6)) == 0;
    }
    closedir(d);
    return n;
}

static size_t slurp(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    size_t n = 0;
    if (f != NULL) {
        n = fread(buf, 1, cap, f);
        fclose(f);
    }
    return n;
}

static void put(const char *path, const char *text, size_t len) {
    FILE *f = fopen(path, "wb");
    if (f != NULL) {
        fwrite(text, 1, len, f);
        fclose(f);
    }
}

static void line_n(char *out, size_t cap, int i) {
    snprintf(out, cap, "2026-12-12 10:00:%02d +05:30 vishav ok mv shelf/gear orders/%d\n", i % 60, i);
}

/* Appends k lines the way the tree does: one audit_seal_write each, to a log opened for append. */
static int append(audit_seal_t *s, const char *log, int first, int k) {
    FILE *fp = fopen(log, "ab");
    int rc = 0;
    if (fp == NULL) {
        return -1;
    }
    for (int i = first; i < first + k; i++) {
        char l[160];
        line_n(l, sizeof l, i);
        rc |= audit_seal_write(s, fp, l, strlen(l));
    }
    fclose(fp);
    return rc;
}

static int verify(const char *log, const uint8_t *key, size_t key_len, audit_verify_t *v) {
    size_t n = slurp(log, g_buf, sizeof g_buf);
    return audit_verify_log(g_buf, n, key, key_len, v);
}

static int read_tag_file(const char *log, uint8_t tag[SHA256_DIGEST_LEN], uint64_t *n) {
    char path[160], rec[200];
    size_t got;
    snprintf(path, sizeof path, "%s.tag", log);
    got = slurp(path, rec, sizeof rec);
    CHECK_EQ_INT((long long)got, AUDIT_TAG_REC_LEN);          /* always the same size */
    return audit_tag_parse(rec, got, tag, n);
}

static void test_a_new_log_is_sealed_and_tagged(void) {
    const char *log = P "new.log";
    audit_seal_t s;
    audit_verify_t v;
    uint8_t tag[SHA256_DIGEST_LEN];
    uint64_t n = 0;
    rm_all(log);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_OK);   /* no key: plain */
    CHECK_EQ_INT(append(&s, log, 0, 5), 0);
    CHECK_EQ_INT(verify(log, NULL, 0, &v), 0);
    CHECK_EQ_INT((long long)v.lines, 5);
    CHECK_EQ_INT(read_tag_file(log, tag, &n), 0);
    CHECK_EQ_INT((long long)n, 5);
    CHECK(memcmp(tag, v.last, sizeof tag) == 0);       /* the record is the log's last tag */
    audit_seal_close(&s);
    rm_all(log);
}

static void test_a_restart_carries_on(void) {
    const char *log = P "restart.log";
    audit_seal_t s;
    audit_verify_t v;
    uint8_t tag[SHA256_DIGEST_LEN];
    uint64_t n = 0;
    rm_all(log);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_OK);
    CHECK_EQ_INT(append(&s, log, 0, 3), 0);
    audit_seal_close(&s);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_OK);   /* the tree restarts */
    CHECK_EQ_INT((long long)s.chain.n, 3);
    CHECK_EQ_INT(append(&s, log, 3, 4), 0);
    CHECK_EQ_INT(verify(log, NULL, 0, &v), 0);          /* one unbroken chain across the restart */
    CHECK_EQ_INT((long long)v.lines, 7);
    CHECK_EQ_INT(read_tag_file(log, tag, &n), 0);
    CHECK_EQ_INT((long long)n, 7);
    CHECK_EQ_INT(count_aside(P "restart.log."), 1);      /* only the tag: nothing set aside */
    audit_seal_close(&s);
    rm_all(log);
}

static void test_a_keyed_log_needs_its_key(void) {
    const char *log = P "keyed.log", *keyf = P "keyed.key";
    static const char KEY[] = "a-test-key-not-a-real-secret";
    audit_seal_t s;
    audit_verify_t v;
    char all[BIG];
    rm_all(log);
    rm_all(keyf);
    put(keyf, KEY, strlen(KEY));
    CHECK_EQ_INT(audit_seal_open(&s, log, keyf), AUDIT_SEAL_OK);
    CHECK_EQ_INT(append(&s, log, 0, 4), 0);
    CHECK_EQ_INT(verify(log, (const uint8_t *)KEY, strlen(KEY), &v), 0);
    CHECK_EQ_INT(verify(log, NULL, 0, &v), -1);          /* no key on a keyed log fails ... */
    CHECK_EQ_INT((long long)v.bad_line, 1);
    CHECK_EQ_INT(verify(log, (const uint8_t *)"another-key", 11, &v), -1);   /* ... so does the wrong key */
    /* The key is read once and never written out. */
    size_t n = slurp(log, all, sizeof all - 1);
    all[n] = '\0';
    CHECK(strstr(all, KEY) == NULL);
    n = slurp(P "keyed.log.tag", all, sizeof all - 1);
    all[n] = '\0';
    CHECK(strstr(all, KEY) == NULL);
    audit_seal_close(&s);
    /* A restart with the same key carries on; with a different key the old log does not verify. */
    CHECK_EQ_INT(audit_seal_open(&s, log, keyf), AUDIT_SEAL_OK);
    CHECK_EQ_INT((long long)s.chain.n, 4);
    audit_seal_close(&s);
    put(keyf, "a-different-key", 15);
    CHECK_EQ_INT(audit_seal_open(&s, log, keyf), AUDIT_SEAL_BROKEN_MOVED);
    audit_seal_close(&s);
    rm_all(log);
    rm_all(keyf);
}

static void test_the_key_file(void) {
    const char *log = P "keyfile.log", *keyf = P "keyfile.key";
    audit_seal_t s;
    char big[WFS_AUDIT_SEAL_KEY_MAX + 8];
    rm_all(log);
    put(keyf, "", 0);                                    /* empty: a fault, plain chain */
    CHECK_EQ_INT(audit_seal_open(&s, log, keyf), AUDIT_SEAL_KEY_BAD);
    CHECK_EQ_INT((long long)s.key_len, 0);
    audit_seal_close(&s);
    rm_all(log);
    memset(big, 'k', sizeof big);                        /* one byte too long */
    put(keyf, big, WFS_AUDIT_SEAL_KEY_MAX + 1);
    CHECK_EQ_INT(audit_seal_open(&s, log, keyf), AUDIT_SEAL_KEY_BAD);
    audit_seal_close(&s);
    rm_all(log);
    put(keyf, big, WFS_AUDIT_SEAL_KEY_MAX);              /* exactly the limit is fine */
    CHECK_EQ_INT(audit_seal_open(&s, log, keyf), AUDIT_SEAL_OK);
    CHECK_EQ_INT((long long)s.key_len, WFS_AUDIT_SEAL_KEY_MAX);
    audit_seal_close(&s);
    rm_all(log);
    rm_all(keyf);
}

static void test_lines_cut_off_the_end_are_seen(void) {
    const char *log = P "cut.log";
    audit_seal_t s;
    audit_verify_t v;
    size_t n, keep = 0;
    int lines = 0;
    rm_all(log);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_OK);
    CHECK_EQ_INT(append(&s, log, 0, 6), 0);
    audit_seal_close(&s);
    n = slurp(log, g_buf, sizeof g_buf);                /* keep the first 4 lines */
    for (keep = 0; keep < n && lines < 4; keep++) {
        lines += g_buf[keep] == '\n';
    }
    put(log, g_buf, keep);
    CHECK_EQ_INT(verify(log, NULL, 0, &v), 0);          /* the file alone still verifies ... */
    CHECK_EQ_INT((long long)v.lines, 4);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_CUT);   /* ... the tag says no */
    CHECK(AUDIT_SEAL_IS_DEGRADED(AUDIT_SEAL_CUT));
    CHECK_EQ_INT(count_aside(P "cut.log.tag.cut-"), 1);  /* the old record is kept as evidence */
    CHECK_EQ_INT((long long)s.chain.n, 4);               /* it carries on from what is on disk */
    CHECK_EQ_INT(append(&s, log, 4, 2), 0);
    CHECK_EQ_INT(verify(log, NULL, 0, &v), 0);
    CHECK_EQ_INT((long long)v.lines, 6);
    audit_seal_close(&s);
    rm_all(log);
}

static void test_a_log_that_was_emptied_or_replaced(void) {
    const char *log = P "gone.log";
    audit_seal_t s;
    rm_all(log);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_OK);
    CHECK_EQ_INT(append(&s, log, 0, 3), 0);
    audit_seal_close(&s);
    remove(log);                                          /* deleted: the tag remembers 3 lines */
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_CUT);
    audit_seal_close(&s);
    rm_all(log);
    /* Another log of the same length with the same chain rules but other lines: not the log the
     * tag was kept for. Both verify alone; only the tag tells them apart. */
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_OK);
    CHECK_EQ_INT(append(&s, log, 0, 3), 0);
    audit_seal_close(&s);
    {
        audit_seal_t other;
        const char *log2 = P "gone2.log";
        size_t n;
        rm_all(log2);
        CHECK_EQ_INT(audit_seal_open(&other, log2, P "no-such-key"), AUDIT_SEAL_OK);
        CHECK_EQ_INT(append(&other, log2, 10, 3), 0);
        audit_seal_close(&other);
        n = slurp(log2, g_buf, sizeof g_buf);
        put(log, g_buf, n);                               /* swap the log under its old tag */
        rm_all(log2);
    }
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_CUT);
    audit_seal_close(&s);
    rm_all(log);
}

static void test_a_changed_line_moves_the_log_aside(void) {
    const char *log = P "bad.log";
    audit_seal_t s;
    audit_verify_t v;
    size_t n;
    rm_all(log);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_OK);
    CHECK_EQ_INT(append(&s, log, 0, 5), 0);
    audit_seal_close(&s);
    n = slurp(log, g_buf, sizeof g_buf);
    g_buf[n / 2] ^= 1;                                   /* change one byte in the middle */
    put(log, g_buf, n);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_BROKEN_MOVED);
    CHECK(AUDIT_SEAL_IS_DEGRADED(AUDIT_SEAL_BROKEN_MOVED));
    CHECK_EQ_INT(count_aside(P "bad.log.broken-"), 2);   /* the log and its tag, together */
    CHECK_EQ_INT((long long)slurp(log, g_buf, sizeof g_buf), 0);      /* the live log is a new one */
    CHECK_EQ_INT((long long)s.chain.n, 0);               /* nothing is chained onto the bad one */
    CHECK_EQ_INT(append(&s, log, 0, 3), 0);
    CHECK_EQ_INT(verify(log, NULL, 0, &v), 0);
    CHECK_EQ_INT((long long)v.lines, 3);
    audit_seal_close(&s);
    rm_all(log);
}

static void test_a_torn_or_overlong_line_is_broken(void) {
    const char *log = P "torn.log";
    audit_seal_t s;
    size_t n;
    rm_all(log);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_OK);
    CHECK_EQ_INT(append(&s, log, 0, 3), 0);
    audit_seal_close(&s);
    n = slurp(log, g_buf, sizeof g_buf);
    put(log, g_buf, n - 10);                             /* the crash cut the last line short */
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_BROKEN_MOVED);
    audit_seal_close(&s);
    rm_all(log);
    memset(g_buf, 'x', 3000);                            /* a line longer than the tree writes */
    g_buf[3000] = '\n';
    put(log, g_buf, 3001);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_BROKEN_MOVED);
    audit_seal_close(&s);
    rm_all(log);
}

static void test_a_log_from_before_sealing_is_not_a_fault(void) {
    const char *log = P "old.log";
    static const char OLD[] = "2026-12-12 10:00:00 +05:30 vishav ok mv a b\n"
                              "2026-12-12 10:00:01 +05:30 vishav ok mv b c\n";
    audit_seal_t s;
    audit_verify_t v;
    rm_all(log);
    put(log, OLD, strlen(OLD));
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_UNSEALED_MOVED);
    CHECK(!AUDIT_SEAL_IS_DEGRADED(AUDIT_SEAL_UNSEALED_MOVED));
    CHECK_EQ_INT(count_aside(P "old.log.unsealed-"), 1);
    CHECK_EQ_INT(append(&s, log, 0, 2), 0);
    CHECK_EQ_INT(verify(log, NULL, 0, &v), 0);
    audit_seal_close(&s);
    rm_all(log);
}

static void test_a_line_that_did_not_reach_the_disk(void) {
    const char *log = P "ro.log";
    audit_seal_t s;
    FILE *ro;
    uint8_t before[SHA256_DIGEST_LEN];
    rm_all(log);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_OK);
    CHECK_EQ_INT(append(&s, log, 0, 2), 0);
    memcpy(before, s.chain.prev, sizeof before);
    ro = fopen(log, "rb");                               /* a stream the line cannot be written to */
    CHECK(ro != NULL);
    CHECK_EQ_INT(audit_seal_write(&s, ro, "x ok mv a b\n", 12), -1);
    fclose(ro);
    CHECK_EQ_INT((long long)s.chain.n, 2);               /* the chain did not move on */
    CHECK(memcmp(before, s.chain.prev, sizeof before) == 0);
    audit_seal_close(&s);
    rm_all(log);
}

static void test_a_line_that_cannot_be_sealed_is_still_written(void) {
    const char *log = P "ctl.log";
    audit_seal_t s;
    audit_verify_t v;
    FILE *fp;
    rm_all(log);
    CHECK_EQ_INT(audit_seal_open(&s, log, P "no-such-key"), AUDIT_SEAL_OK);
    CHECK_EQ_INT(append(&s, log, 0, 2), 0);
    fp = fopen(log, "ab");
    CHECK(fp != NULL);
    CHECK_EQ_INT(audit_seal_write(&s, fp, "a line with a \001 in it\n", 22), -1);   /* degraded */
    fclose(fp);
    CHECK_EQ_INT(verify(log, NULL, 0, &v), -1);          /* the log shows the gap ... */
    CHECK_EQ_INT((long long)v.bad_line, 3);              /* ... at that line */
    CHECK_EQ_INT((long long)s.chain.n, 2);
    audit_seal_close(&s);
    rm_all(log);
}

static void test_sealing_off_is_a_plain_write(void) {
    audit_seal_t s;
    FILE *fp;
    const char *log = P "off.log";
    rm_all(log);
    memset(&s, 0, sizeof s);                             /* never opened: on is 0 */
    fp = fopen(log, "wb");
    CHECK(fp != NULL);
    CHECK_EQ_INT(audit_seal_write(&s, fp, "plain line\n", 11), 0);
    CHECK_EQ_INT(audit_seal_write(NULL, fp, "second\n", 7), 0);
    fclose(fp);
    CHECK_EQ_INT((long long)slurp(log, g_buf, sizeof g_buf), 18);
    CHECK_EQ_INT(audit_seal_open(NULL, log, NULL), AUDIT_SEAL_OFF);
    rm_all(log);
}

static void test_the_tag_record(void) {
    uint8_t tag[SHA256_DIGEST_LEN], back[SHA256_DIGEST_LEN];
    char rec[AUDIT_TAG_REC_LEN + 1], bad[AUDIT_TAG_REC_LEN + 8];
    uint64_t n = 0;
    for (int i = 0; i < SHA256_DIGEST_LEN; i++) {
        tag[i] = (uint8_t)(i * 7 + 1);
    }
    audit_tag_format(tag, 42, rec);
    CHECK_EQ_INT((long long)strlen(rec), AUDIT_TAG_REC_LEN);
    CHECK_EQ_INT(audit_tag_parse(rec, strlen(rec), back, &n), 0);
    CHECK_EQ_INT((long long)n, 42);
    CHECK(memcmp(tag, back, sizeof tag) == 0);
    CHECK_EQ_INT(audit_tag_parse(rec, strlen(rec) - 1, back, &n), 0);   /* newline is optional */
    audit_tag_format(tag, 18446744073709551615ULL, rec);                /* the largest count */
    CHECK_EQ_INT(audit_tag_parse(rec, strlen(rec), back, &n), 0);
    CHECK(n == 18446744073709551615ULL);
    /* Anything else is refused: short, long, no space, a non-digit, a count that overflows. */
    audit_tag_format(tag, 7, rec);
    CHECK_EQ_INT(audit_tag_parse(rec, 40, back, &n), -1);
    CHECK_EQ_INT(audit_tag_parse(rec, 0, back, &n), -1);
    CHECK_EQ_INT(audit_tag_parse(NULL, 10, back, &n), -1);
    snprintf(bad, sizeof bad, "%s", rec);
    bad[64] = '-';
    CHECK_EQ_INT(audit_tag_parse(bad, strlen(bad), back, &n), -1);
    snprintf(bad, sizeof bad, "%s", rec);
    bad[70] = 'x';
    CHECK_EQ_INT(audit_tag_parse(bad, strlen(bad), back, &n), -1);
    snprintf(bad, sizeof bad, "%.*s 99999999999999999999\n", 64, rec);          /* 2^64 or more */
    CHECK_EQ_INT(audit_tag_parse(bad, strlen(bad), back, &n), -1);
    snprintf(bad, sizeof bad, "%.*s 1 \n", 64, rec);
    CHECK_EQ_INT(audit_tag_parse(bad, strlen(bad), back, &n), -1);
    CHECK_STR_EQ(audit_seal_state_text(AUDIT_SEAL_OK), "");
    CHECK(strlen(audit_seal_state_text(AUDIT_SEAL_CUT)) > 20);
    CHECK(strlen(audit_seal_state_text(AUDIT_SEAL_OFF)) > 20);
}

int main(void) {
    test_a_new_log_is_sealed_and_tagged();
    test_a_restart_carries_on();
    test_a_keyed_log_needs_its_key();
    test_the_key_file();
    test_lines_cut_off_the_end_are_seen();
    test_a_log_that_was_emptied_or_replaced();
    test_a_changed_line_moves_the_log_aside();
    test_a_torn_or_overlong_line_is_broken();
    test_a_log_from_before_sealing_is_not_a_fault();
    test_a_line_that_did_not_reach_the_disk();
    test_a_line_that_cannot_be_sealed_is_still_written();
    test_sealing_off_is_a_plain_write();
    test_the_tag_record();
    return UT_DONE();
}
