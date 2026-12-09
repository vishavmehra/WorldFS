// SOURCES: qnx/tree/audit.c
/* tests/unit/test_tree_audit.c -- audit lines against the literal examples in docs/content.md
 * section 7.2. */
#include <errno.h>
#include <string.h>

#include "../../qnx/tree/audit.h"
#include "ut.h"

static wfs_civil_t at(int mo, int d, int h, int mi, int s, int off) {
    wfs_civil_t c = { 2026, mo, d, h, mi, s, off };
    return c;
}

static void expect(const audit_rec_t *rec, const char *want) {
    char buf[512];
    int n = audit_format(buf, sizeof buf, rec);
    CHECK_EQ_INT(n, (int)strlen(want));
    CHECK_STR_EQ(buf, want);
}

static void test_content_md_examples(void) {
    audit_rec_t a = { at(12, 12, 10, 41, 7, 330), "vishav", AUDIT_OK, "mv", "shelf/gear",
                      "orders/1042", 8.2, NULL };
    audit_rec_t b = { at(12, 12, 10, 42, 19, 330), "vishav", AUDIT_REFUSED, "mv", "bench/motor",
                      "shelf/top", -1.0, "EFBIG" };
    audit_rec_t c = { at(12, 12, 10, 43, 2, 330), "vishav", AUDIT_REFUSED, "mv", "shelf/solvent",
                      "orders/1042", -1.0, "EACCES" };
    audit_rec_t d = { at(12, 12, 10, 47, 31, 330), "agent", AUDIT_FAILED, "mv", "bench/apple",
                      "inbox", 3.1, "ECANCELED" };

    expect(&a, "2026-12-12T10:41:07+05:30 vishav ok      mv shelf/gear -> orders/1042 8.2 s");
    expect(&b, "2026-12-12T10:42:19+05:30 vishav refused mv bench/motor -> shelf/top EFBIG");
    expect(&c, "2026-12-12T10:43:02+05:30 vishav refused mv shelf/solvent -> orders/1042 EACCES");
    expect(&d, "2026-12-12T10:47:31+05:30 agent  failed  mv bench/apple -> inbox 3.1 s ECANCELED");
}

static void test_offsets_and_options(void) {
    audit_rec_t r = { at(1, 2, 3, 4, 5, 0), "lead", AUDIT_OK, "chmod", "shelf/gear", NULL, -1.0,
                      NULL };

    expect(&r, "2026-01-02T03:04:05+00:00 lead   ok      chmod shelf/gear");   /* no dst, no time */
    r.when.utc_off_min = -480;
    expect(&r, "2026-01-02T03:04:05-08:00 lead   ok      chmod shelf/gear");
    r.when.utc_off_min = 345;                                                  /* +05:45 */
    r.dst = "";
    r.dur_s = 0.0;
    expect(&r, "2026-01-02T03:04:05+05:45 lead   ok      chmod shelf/gear 0.0 s");
    r.user = "administrator";                                                  /* wider than 6 */
    r.dur_s = 12.34;
    expect(&r, "2026-01-02T03:04:05+05:45 administrator ok      chmod shelf/gear 12.3 s");
}

static void test_hostile_fields(void) {
    audit_rec_t r = { at(1, 2, 3, 4, 5, 0), "ev\nil", AUDIT_REFUSED, "mv\r", "a\tb",
                      "c\x01" "d", -1.0, "E\n" };
    char buf[512];

    audit_format(buf, sizeof buf, &r);
    CHECK(strchr(buf, '\n') == NULL && strchr(buf, '\r') == NULL && strchr(buf, '\t') == NULL);
    CHECK(strstr(buf, "ev?il  refused mv? a?b -> c?d E?") != NULL);
}

/* SEC-07: a name from a client never puts raw UTF-8 or an escape sequence into the log. */
static void test_no_high_bytes(void) {
    audit_rec_t r = { at(1, 2, 3, 4, 5, 0), "caf\xC3\xA9", AUDIT_REFUSED, "mv\x1b[2J",
                      "g\xE2\x82\xAC" "ar", "\x80\xFF" "x", -1.0, "E\xF0\x9F\x98\x80" };
    char buf[512];

    audit_format(buf, sizeof buf, &r);
    CHECK(strstr(buf, "caf??  refused mv?[2J g???ar -> ??x E????") != NULL);
    for (const char *p = buf; *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;
        CHECK(c >= 0x20 && c < 0x7F);                  /* only printable ASCII in the line */
    }
}

static void test_bad_input(void) {
    audit_rec_t r = { at(1, 2, 3, 4, 5, 0), "u", AUDIT_OK, "mv", "a", "b", -1.0, NULL };
    char buf[32];

    CHECK_EQ_INT(audit_format(buf, sizeof buf, NULL), 0);
    CHECK_STR_EQ(buf, "");
    CHECK_EQ_INT(audit_format(NULL, 10, &r), 0);
    CHECK_EQ_INT(audit_format(buf, 0, &r), 0);
    r.result = (audit_result_e)9;
    CHECK_EQ_INT(audit_format(buf, sizeof buf, &r), 0);
    CHECK_STR_EQ(buf, "");
    r.result = AUDIT_OK;
    CHECK_EQ_INT(audit_format(buf, sizeof buf, &r), 31);                /* cut to the buffer */
    CHECK_EQ_INT((int)strlen(buf), 31);
    r.user = NULL;
    r.src = NULL;
    CHECK(audit_format(buf, sizeof buf, &r) > 0);                       /* NULL fields are empty */
}

static void test_words_and_errno_names(void) {
    CHECK_STR_EQ(audit_result_word(AUDIT_OK), "ok");
    CHECK_STR_EQ(audit_result_word(AUDIT_REFUSED), "refused");
    CHECK_STR_EQ(audit_result_word(AUDIT_FAILED), "failed");
    CHECK(audit_result_word((audit_result_e)5) == NULL);

    /* filesystem-spec 8.1: every errno in the table has a name. */
    static const struct { int err; const char *name; } t[] = {
        { ENOENT, "ENOENT" }, { EACCES, "EACCES" }, { EPERM, "EPERM" }, { EMLINK, "EMLINK" },
        { EEXIST, "EEXIST" }, { ENOTDIR, "ENOTDIR" }, { EINVAL, "EINVAL" }, { EFBIG, "EFBIG" },
        { ENOSPC, "ENOSPC" }, { ERANGE, "ERANGE" }, { EHOSTUNREACH, "EHOSTUNREACH" },
        { ENOTEMPTY, "ENOTEMPTY" }, { EBUSY, "EBUSY" }, { ESTALE, "ESTALE" }, { EIO, "EIO" },
        { ECANCELED, "ECANCELED" }, { EROFS, "EROFS" }, { EAGAIN, "EAGAIN" }, { EINTR, "EINTR" },
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        CHECK_STR_EQ(audit_errno_name(t[i].err), t[i].name);
    }
    CHECK(audit_errno_name(0) == NULL);
    CHECK(audit_errno_name(-5) == NULL);
}

int main(void) {
    test_content_md_examples();
    test_offsets_and_options();
    test_hostile_fields();
    test_no_high_bytes();
    test_bad_input();
    test_words_and_errno_names();
    return UT_DONE();
}
