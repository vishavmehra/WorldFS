// SOURCES: qnx/tree/audit_chain.c qnx/tree/sha256.c qnx/tree/audit.c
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
    test_usage_and_unreadable();
    test_an_empty_log_and_a_long_one();
    return UT_DONE();
}
