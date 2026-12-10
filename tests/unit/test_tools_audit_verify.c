// SOURCES: qnx/tree/audit_chain.c qnx/tree/sha256.c qnx/tree/audit.c qnx/tree/audit_seal.c
/* tests/unit/test_tools_audit_verify.c -- the program behind `wfs audit verify` (P1-23).
 *
 * The log under test is written the way the tree writes it: audit_format() makes each P0 line,
 * audit_chain_seal() adds the chain field, one line each. The tool's own logic is audit_run(), which
 * fills caller buffers; this test includes its source (without main) and calls it as main does. Each
 * tamper case is made on a copy of the file: a line changed, a line removed, two lines swapped, a
 * line inserted, the end cut off. The tool must say which line breaks. Files go under build/host/. */
#include <stdio.h>
#include <string.h>

#define WFS_AUDIT_NO_MAIN
#include "../../qnx/tools/wfs_audit_verify.c"
#include "../../qnx/tree/audit.h"
#include "../../qnx/tree/audit_seal.h"
#include "ut.h"

#define NLINES 12
#define LINE_MAX_LEN 512

static char OUT[WFS_AUDIT_OUT_MAX];
static char ERR[256];
static char LINES[NLINES + 2][LINE_MAX_LEN];     /* the sealed lines, as written                    */
static char LAST_HEX[SHA256_HEX_LEN];            /* the last tag of the untouched log               */
static const uint8_t KEY[] = "a site key, 32 bytes of anything";
static const char *const LOG = "build/host/audit_v.log";
static const char *const KEYFILE = "build/host/audit_v.key";

static int run(int argc, const char *const *argv) {
    return audit_run(argc, (char **)(void *)argv, OUT, sizeof OUT, ERR, sizeof ERR);
}

static void write_file(const char *path, const void *data, size_t len) {
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK_EQ_INT((int)fwrite(data, 1, len, f), (int)len);
        fclose(f);
    }
}

/* Writes lines[0..n) to LOG, one per line. */
static void write_log(char (*lines)[LINE_MAX_LEN], int n) {
    FILE *f = fopen(LOG, "wb");
    CHECK(f != NULL);
    if (f == NULL) {
        return;
    }
    for (int i = 0; i < n; i++) {
        fputs(lines[i], f);
        fputc('\n', f);
    }
    fclose(f);
}

/* Makes NLINES audit lines the way the tree does and seals them; key NULL = plain chain. */
static void make_log(const uint8_t *key, size_t klen) {
    static const char *const USERS[] = {"vishav", "alex", "agent"};
    static const char *const SRC[] = {"shelf/upper/gear", "bench/motor", "bench/apple"};
    static const char *const DST[] = {"orders/1042", "shelf/top", "orders/1043/apple"};
    audit_chain_t c;
    audit_verify_t v;
    audit_chain_init(&c, key, klen);
    for (int i = 0; i < NLINES; i++) {
        audit_rec_t r = {{2026, 12, 10, 9, i, 7, 330}, USERS[i % 3],
                         (i % 4 == 2) ? AUDIT_REFUSED : AUDIT_OK, "mv", SRC[i % 3], DST[i % 3],
                         (i % 4 == 2) ? -1.0 : 3.0 + i, (i % 4 == 2) ? "EFBIG" : NULL};
        char p0[LINE_MAX_LEN];
        CHECK(audit_format(p0, sizeof p0, &r) > 0);
        CHECK(audit_chain_seal(&c, p0, LINES[i], LINE_MAX_LEN) > 0);
    }
    write_log(LINES, NLINES);
    char buf[16 * LINE_MAX_LEN];
    size_t used = 0;
    for (int i = 0; i < NLINES; i++) {
        used += (size_t)snprintf(buf + used, sizeof buf - used, "%s\n", LINES[i]);
    }
    CHECK_EQ_INT(audit_verify_log(buf, used, key, klen, &v), 0);
    sha256_to_hex(v.last, LAST_HEX);
}

typedef enum { T_CHANGE, T_REMOVE, T_SWAP, T_INSERT } tamper_e;

/* A copy of the sealed lines with line `at` (1-based) tampered with, written to LOG. Returns the
 * number of lines written. */
static int tamper(tamper_e how, int at) {
    static char T[NLINES + 2][LINE_MAX_LEN];
    int n = 0;
    for (int i = 0; i < NLINES; i++) {
        memcpy(T[i], LINES[i], LINE_MAX_LEN);
    }
    n = NLINES;
    int k = at - 1;
    switch (how) {
    case T_CHANGE: {                 /* one letter of the user name; the chain field stays */
        char *u = strchr(T[k], ' ');
        CHECK(u != NULL);
        if (u != NULL) {
            u[1] = (u[1] == 'X') ? 'Y' : 'X';
        }
        break;
    }
    case T_REMOVE:
        for (int i = k; i + 1 < n; i++) {
            memcpy(T[i], T[i + 1], LINE_MAX_LEN);
        }
        n--;
        break;
    case T_SWAP: {
        char tmp[LINE_MAX_LEN];
        memcpy(tmp, T[k], LINE_MAX_LEN);
        memcpy(T[k], T[k + 1], LINE_MAX_LEN);
        memcpy(T[k + 1], tmp, LINE_MAX_LEN);
        break;
    }
    case T_INSERT:                   /* a second copy of line `at` right after it: a replayed line */
        for (int i = n; i > k; i--) {
            memcpy(T[i], T[i - 1], LINE_MAX_LEN);
        }
        n++;
        break;
    }
    write_log(T, n);
    return n;
}

static void expect_broken_at(int rc, int line) {
    char head[160], tail[160];
    CHECK_EQ_INT(rc, 1);
    snprintf(head, sizeof head, "%s:%d: error: audit log BROKEN at line %d: the tag does not match\n",
             LOG, line, line);
    CHECK(strncmp(OUT, head, strlen(head)) == 0);
    if (line == 1) {
        snprintf(tail, sizeof tail, "Line 1 was changed, or the log does not start at the "
                 "beginning of the chain.\n");
    } else {
        snprintf(tail, sizeof tail, "Lines 1 to %d are intact. Line %d was changed, or a line was "
                 "removed or moved just before it.\n", line - 1, line);
    }
    CHECK_STR_EQ(OUT + strlen(head), tail);
    CHECK_STR_EQ(ERR, "");
}

static void run_cases(const char *const *base_args, int nbase) {
    const char *argv[8];
    int argc;
    /* The log as sealed passes, whole. */
    write_log(LINES, NLINES);
    for (int i = 0; i < nbase; i++) argv[i] = base_args[i];
    argc = nbase;
    CHECK_EQ_INT(run(argc, argv), 0);
    CHECK(strstr(OUT, "audit log ok: 12 lines\n") != NULL);
    CHECK(strncmp(OUT, LOG, strlen(LOG)) == 0);
    CHECK_STR_EQ(ERR, "");
    /* A line changed: that line. */
    for (int at = 1; at <= NLINES; at += 4) {
        tamper(T_CHANGE, at);
        expect_broken_at(run(argc, argv), at);
    }
    /* A line removed: the line that took its place (the first after the gap). */
    for (int at = 1; at < NLINES; at += 5) {
        CHECK_EQ_INT(tamper(T_REMOVE, at), NLINES - 1);
        expect_broken_at(run(argc, argv), at);
    }
    /* The last line removed: nothing after it to break, so the chain verifies (see -t). */
    CHECK_EQ_INT(tamper(T_REMOVE, NLINES), NLINES - 1);
    CHECK_EQ_INT(run(argc, argv), 0);
    CHECK(strstr(OUT, "audit log ok: 11 lines\n") != NULL);
    /* Two lines swapped: the earlier of the two. */
    for (int at = 1; at < NLINES; at += 3) {
        tamper(T_SWAP, at);
        expect_broken_at(run(argc, argv), at);
    }
    /* A line inserted (a replayed copy of line 5, right after it): the copy, line 6. */
    CHECK_EQ_INT(tamper(T_INSERT, 5), NLINES + 1);
    expect_broken_at(run(argc, argv), 6);
    /* The end cut off: caught only with the last tag kept elsewhere. */
    CHECK_EQ_INT(tamper(T_REMOVE, NLINES), NLINES - 1);
    argv[argc] = "-t";
    argv[argc + 1] = LAST_HEX;
    CHECK_EQ_INT(run(argc + 2, argv), 1);
    CHECK(strstr(OUT, "error: the chain verifies, but its last tag is ") != NULL);
    CHECK(strstr(OUT, "Lines were cut off the end or added.\n") != NULL);
    CHECK(strstr(OUT, LAST_HEX) == NULL);                    /* it names the tag it found      */
    write_log(LINES, NLINES);
    CHECK_EQ_INT(run(argc + 2, argv), 0);                    /* the right tag passes           */
    CHECK(strstr(OUT, "audit log ok: 12 lines\n") != NULL);
}

static void test_plain_chain(void) {
    make_log(NULL, 0);
    const char *base[] = {"wfs-audit", "verify", LOG};
    run_cases(base, 3);
}

static void test_keyed_chain(void) {
    write_file(KEYFILE, KEY, sizeof KEY - 1);
    make_log(KEY, sizeof KEY - 1);
    const char *base[] = {"wfs-audit", "verify", "-k", KEYFILE, LOG};
    run_cases(base, 5);
    /* A keyed log without its key, or with another one, is broken from its first line. */
    write_log(LINES, NLINES);
    const char *nokey[] = {"wfs-audit", "verify", LOG};
    expect_broken_at(run(3, nokey), 1);
    write_file("build/host/audit_v.other", "another key", 11);
    const char *wrong[] = {"wfs-audit", "verify", "-k", "build/host/audit_v.other", LOG};
    expect_broken_at(run(5, wrong), 1);
    /* The key file's bytes count, all of them: a newline at its end is a different key. */
    write_file("build/host/audit_v.nl", "a site key, 32 bytes of anything\n", sizeof KEY);
    const char *nl[] = {"wfs-audit", "verify", "-k", "build/host/audit_v.nl", LOG};
    expect_broken_at(run(5, nl), 1);
}

static void test_a_line_without_a_chain_field(void) {
    make_log(NULL, 0);
    FILE *f = fopen(LOG, "ab");
    CHECK(f != NULL);
    if (f != NULL) {
        fputs("2026-12-10T10:00:00+05:30 alex   ok      rm bench/apple\n", f);
        fclose(f);
    }
    const char *argv[] = {"wfs-audit", "verify", LOG};
    CHECK_EQ_INT(run(3, argv), 1);
    CHECK(strstr(OUT, ":13: error: audit log BROKEN at line 13: the line has no chain field\n") !=
          NULL);
    CHECK(strstr(OUT, "Lines 1 to") == NULL);
}

/* The tag after the first k lines of LINES, as a record file holding k lines' worth of count. */
static void write_record(const char *path, int k, int count) {
    char buf[16 * LINE_MAX_LEN], rec[AUDIT_TAG_REC_LEN + 1];
    size_t used = 0;
    audit_verify_t v;
    for (int i = 0; i < k; i++) {
        used += (size_t)snprintf(buf + used, sizeof buf - used, "%s\n", LINES[i]);
    }
    CHECK_EQ_INT(audit_verify_log(buf, used, NULL, 0, &v), 0);
    audit_tag_format(v.last, (uint64_t)count, rec);
    write_file(path, rec, AUDIT_TAG_REC_LEN);
}

static void test_a_tag_record(void) {
    const char *rec = "build/host/audit_v.rec";
    const char *at_rec[] = {"wfs-audit", "verify", "-t", "@build/host/audit_v.rec", LOG};
    make_log(NULL, 0);
    /* The record of the whole log: it matches, and the report says so. */
    write_record(rec, NLINES, NLINES);
    CHECK_EQ_INT(run(5, at_rec), 0);
    CHECK(strstr(OUT, "audit log ok: 12 lines, tag record matches line 12\n") != NULL);
    /* The tree kept writing after the record was read: lines added after it are fine, counted. */
    write_record(rec, 9, 9);
    CHECK_EQ_INT(run(5, at_rec), 0);
    CHECK(strstr(OUT, "tag record matches line 9 (3 lines were added after it)\n") != NULL);
    /* Lines cut off the end: the chain verifies and only the record shows it. */
    write_record(rec, NLINES, NLINES);
    write_log(LINES, 8);
    CHECK_EQ_INT(run(5, at_rec), 1);
    CHECK(strstr(OUT, "the log has 8 lines and its tag record says 12. Lines were cut off the end.")
          != NULL);
    /* The same count, but not the log the record was kept for. */
    write_log(LINES, NLINES);
    write_record(rec, 6, 12);                         /* a record whose line 12 tag is not the log's */
    CHECK_EQ_INT(run(5, at_rec), 1);
    CHECK(strstr(OUT, "line 12 does not carry the tag in the tag record") != NULL);
    /* Without -t, "<log>.tag" is used when it is there, and left alone when it is not. */
    const char *plain[] = {"wfs-audit", "verify", LOG};
    write_record("build/host/audit_v.log.tag", NLINES, NLINES);
    CHECK_EQ_INT(run(3, plain), 0);
    CHECK(strstr(OUT, "tag record matches line 12") != NULL);
    write_log(LINES, 8);
    CHECK_EQ_INT(run(3, plain), 1);
    CHECK(strstr(OUT, "Lines were cut off the end.") != NULL);
    remove("build/host/audit_v.log.tag");
    CHECK_EQ_INT(run(3, plain), 0);                   /* no record: nothing to compare, as before */
    CHECK(strstr(OUT, "tag record") == NULL);
    /* A record that is not one, or a named one that is missing, is an error, not a pass. */
    write_file("build/host/audit_v.log.tag", "not a tag record\n", 17);
    CHECK_EQ_INT(run(3, plain), 5);
    CHECK(strstr(ERR, "not a tag record:") != NULL);
    remove("build/host/audit_v.log.tag");
    const char *gone[] = {"wfs-audit", "verify", "-t", "@build/host/audit_v.nope", LOG};
    CHECK_EQ_INT(run(5, gone), 5);
    CHECK(strstr(ERR, "cannot read build/host/audit_v.nope") != NULL);
    /* A broken chain is reported as broken before any record is looked at. */
    write_record(rec, NLINES, NLINES);
    (void)tamper(T_CHANGE, 5);
    CHECK_EQ_INT(run(5, at_rec), 1);
    CHECK(strstr(OUT, "BROKEN at line 5") != NULL);
    /* A hex tag still works as before, and "-t" with neither hex nor @file is a usage error. */
    const char *hex[] = {"wfs-audit", "verify", "-t", LAST_HEX, LOG};
    write_log(LINES, NLINES);
    CHECK_EQ_INT(run(5, hex), 0);
    const char *junk[] = {"wfs-audit", "verify", "-t", "zz", LOG};
    CHECK_EQ_INT(run(5, junk), 3);
    remove(rec);
}

/* The log the tree itself writes: audit_seal_write() with its tag record beside it. `wfs audit
 * verify` with no -t finds "<log>.tag" and compares; lines cut off the end are then seen. */
static void test_the_trees_own_log(void) {
    const char *log = "build/host/audit_v.tree";
    audit_seal_t sl;
    FILE *fp;
    char l[200], cutbuf[8192];
    size_t n, keep = 0;
    int lines = 0;
    remove(log);
    remove("build/host/audit_v.tree.tag");
    CHECK_EQ_INT(audit_seal_open(&sl, log, "build/host/audit_v.no-key"), AUDIT_SEAL_OK);
    fp = fopen(log, "ab");
    CHECK(fp != NULL);
    for (int i = 0; fp != NULL && i < 6; i++) {
        snprintf(l, sizeof l, "2026-12-10T10:00:0%d+05:30 vishav ok      mv a b\n", i);
        CHECK_EQ_INT(audit_seal_write(&sl, fp, l, strlen(l)), 0);
    }
    if (fp != NULL) {
        fclose(fp);
    }
    const char *argv[] = {"wfs-audit", "verify", log};
    CHECK_EQ_INT(run(3, argv), 0);
    CHECK(strstr(OUT, "audit log ok: 6 lines, tag record matches line 6\n") != NULL);
    fp = fopen(log, "rb");                              /* an editor drops the last two lines */
    n = fp != NULL ? fread(cutbuf, 1, sizeof cutbuf, fp) : 0;
    if (fp != NULL) {
        fclose(fp);
    }
    for (keep = 0; keep < n && lines < 4; keep++) {
        lines += cutbuf[keep] == '\n';
    }
    write_file(log, cutbuf, keep);
    CHECK_EQ_INT(run(3, argv), 1);
    CHECK(strstr(OUT, "the log has 4 lines and its tag record says 6") != NULL);
    audit_seal_close(&sl);
    remove(log);
    remove("build/host/audit_v.tree.tag");
}

static void test_usage_and_unreadable(void) {
    const char *none[] = {"wfs-audit"};
    CHECK_EQ_INT(run(1, none), 3);
    CHECK(strstr(ERR, "usage: wfs audit verify") == ERR);
    CHECK_STR_EQ(OUT, "");
    const char *help[] = {"wfs-audit", "-h"};
    CHECK_EQ_INT(run(2, help), 0);
    CHECK(strstr(OUT, "usage: wfs audit verify") == OUT);
    const char *bad_word[] = {"wfs-audit", "check", LOG};
    CHECK_EQ_INT(run(3, bad_word), 3);
    const char *bad_opt[] = {"wfs-audit", "verify", "-z", LOG};
    CHECK_EQ_INT(run(4, bad_opt), 3);
    const char *two[] = {"wfs-audit", "verify", "a", "b"};
    CHECK_EQ_INT(run(4, two), 3);
    const char *k_no_arg[] = {"wfs-audit", "verify", "-k"};
    CHECK_EQ_INT(run(3, k_no_arg), 3);
    const char *bad_tag[] = {"wfs-audit", "verify", "-t", "abc", LOG};
    CHECK_EQ_INT(run(5, bad_tag), 3);
    CHECK(strstr(ERR, "the last tag must be 64 hex digits") != NULL);
    const char *nofile[] = {"wfs-audit", "verify", "build/host/no_such_audit.log"};
    CHECK_EQ_INT(run(3, nofile), 5);
    CHECK_STR_EQ(ERR, "wfs audit: cannot read build/host/no_such_audit.log\n");
    CHECK_STR_EQ(OUT, "");
    make_log(NULL, 0);
    const char *nokey[] = {"wfs-audit", "verify", "-k", "build/host/no_such.key", LOG};
    CHECK_EQ_INT(run(5, nokey), 5);
    CHECK(strstr(ERR, "cannot read build/host/no_such.key") != NULL);
    /* An empty key would check a plain chain and pass the wrong log: refused. */
    write_file("build/host/audit_v.empty", "", 0);
    const char *emptykey[] = {"wfs-audit", "verify", "-k", "build/host/audit_v.empty", LOG};
    CHECK_EQ_INT(run(5, emptykey), 5);
    CHECK(strstr(ERR, "the key is empty or too long") != NULL);
}

static void test_an_empty_log_and_a_long_one(void) {
    write_file(LOG, "", 0);
    const char *argv[] = {"wfs-audit", "verify", LOG};
    CHECK_EQ_INT(run(3, argv), 0);
    CHECK(strstr(OUT, "audit log ok: 0 lines\n") != NULL);
    static char big[WFS_AUDIT_VERIFY_MAX_BYTES + 2];
    memset(big, 'x', sizeof big);
    write_file(LOG, big, WFS_AUDIT_VERIFY_MAX_BYTES + 1u);
    CHECK_EQ_INT(run(3, argv), 5);
    CHECK(strstr(ERR, "too long to verify whole:") != NULL);
}

int main(void) {
    test_plain_chain();
    test_keyed_chain();
    test_a_line_without_a_chain_field();
    test_a_tag_record();
    test_the_trees_own_log();
    test_usage_and_unreadable();
    test_an_empty_log_and_a_long_one();
    return UT_DONE();
}
