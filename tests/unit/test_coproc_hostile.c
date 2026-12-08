// SOURCES: qnx/eyes/coproc_common.c qnx/eyes/coproc_label.c qnx/eyes/coproc_detect.c
/* tests/unit/test_coproc_hostile.c -- hostile replies to the coprocessor line protocol.
 * The coprocessor is untrusted input (docs/prompts.md 0.3): every case below is a line a broken
 * or malicious peer could send. Each must come back BAD with the output left zeroed, or, where
 * the grammar allows it, be accepted and bounded. Good replies and the request side are in
 * test_coproc_proto.c. Expected values are written out by hand. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../qnx/eyes/coproc_proto.h"
#include "ut.h"

static int parse_n(const char *s, size_t n, uint32_t id, wfs_coproc_label_t *o) {
    return coproc_parse_label_reply(s, n, id, o);
}

static int parse(const char *s, uint32_t id, wfs_coproc_label_t *o) {
    return parse_n(s, strlen(s), id, o);
}

/* True if the line (id 7 wanted) is BAD and the output was left zeroed. The output is filled
 * with 0xAB first, so "left alone" cannot pass for "zeroed". */
static int is_bad_n(const char *s, size_t n) {
    static const wfs_coproc_label_t zero;
    wfs_coproc_label_t o;

    memset(&o, 0xAB, sizeof o);
    return parse_n(s, n, 7, &o) == WFS_COPROC_KIND_BAD && memcmp(&o, &zero, sizeof o) == 0;
}

#define CHECK_BAD(s) do { UT_CHECKS++; if (!is_bad_n((s), strlen(s))) { UT_FAIL_HEAD(); \
    fprintf(stderr, "expected BAD: %s\n", #s); } } while (0)

/* An OK reply for id 7 with the given conf text, mass text and so on; returns the kind. */
static int ok_with(const char *label, const char *conf, const char *fragile, const char *mass,
                   wfs_coproc_label_t *o) {
    char line[512];
    snprintf(line, sizeof line, "OK 7 %s %s %s %s\n", label, conf, fragile, mass);
    return parse(line, 7, o);
}

/* ---- replies that are hostile ------------------------------------------------------------ */

static void test_empty_and_missing(void) {
    wfs_coproc_label_t o;
    CHECK(is_bad_n("", 0));
    CHECK_BAD("\n");
    CHECK_BAD("\r\n");
    CHECK_BAD(" \n");
    CHECK_BAD("OK 7 gear 0.91 0\n");                    /* a missing field */
    CHECK_BAD("OK 7 gear 0.91\n");
    CHECK_BAD("OK 7 gear\n");
    CHECK_BAD("OK 7\n");
    CHECK_BAD("OK\n");
    CHECK_BAD("OK 7 gear 0.91 0 - x\n");                /* an extra field */
    CHECK_BAD("OK 7 gear 0.91 0 - 0.5\n");
    CHECK_BAD("OK 7 gear 0.91 0 - - - - - -\n");        /* more fields than the splitter keeps */
    CHECK_BAD("OK 7 gear 0.91 0 - \n");                 /* a trailing space is an empty field */
    CHECK_BAD("OK  7 gear 0.91 0 -\n");                 /* so is a doubled one */
    CHECK_BAD(" OK 7 gear 0.91 0 -\n");
    CHECK_BAD("OK 7 gear 0.91 0 -\t\n");
    CHECK_BAD("OK\t7 gear 0.91 0 -\n");
    CHECK_BAD("NONE\n");
    CHECK_BAD("NONE 7 extra\n");
    CHECK_BAD("NONE 7 \n");
    CHECK_BAD("ok 7 gear 0.91 0 -\n");                  /* keywords are upper case */
    CHECK_BAD("OKAY 7 gear 0.91 0 -\n");
    CHECK_BAD("HELLO 7\n");
    CHECK_BAD("CMDS 1\n");
    CHECK_BAD("PONG replay rp1=1,rp3=1,rp4=1\n");       /* a PONG is not a label reply */
    CHECK_EQ_INT(coproc_parse_label_reply(NULL, 5, 7, &o), WFS_COPROC_KIND_BAD);
    CHECK_EQ_INT(coproc_parse_label_reply("OK", 2, 7, NULL), WFS_COPROC_KIND_BAD);
}

static void test_id_mismatch(void) {
    wfs_coproc_label_t o;
    CHECK_EQ_INT(parse("OK 8 gear 0.91 0 -\n", 7, &o), WFS_COPROC_KIND_BAD);
    CHECK_EQ_INT(o.kind, WFS_COPROC_KIND_BAD);
    CHECK_EQ_INT(o.id, 0);                                /* nothing of the reply is kept */
    CHECK_STR_EQ(o.label, "");
    CHECK_EQ_INT(parse("NONE 8\n", 7, &o), WFS_COPROC_KIND_BAD);
    CHECK_EQ_INT(parse("OK 7 gear 0.91 0 -\n", 8, &o), WFS_COPROC_KIND_BAD);
    CHECK_EQ_INT(parse("OK 0 gear 0.91 0 -\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK_BAD("OK 07 gear 0.91 0 -\n");                   /* the id is canonical decimal */
    CHECK_BAD("OK +7 gear 0.91 0 -\n");
    CHECK_BAD("OK -7 gear 0.91 0 -\n");
    CHECK_BAD("OK 7.0 gear 0.91 0 -\n");
    CHECK_BAD("OK 0x7 gear 0.91 0 -\n");
    CHECK_BAD("OK x gear 0.91 0 -\n");
    CHECK_BAD("OK 4294967303 gear 0.91 0 -\n");           /* 7 + 2^32 must not wrap to 7 */
    CHECK_BAD("OK 1000000007 gear 0.91 0 -\n");           /* ten digits: the server never sends */
    CHECK_BAD("NONE 07\n");
    CHECK_BAD("NONE -7\n");
}

static void test_label_hostile(void) {
    wfs_coproc_label_t o;
    char line[1100];
    char big[1024];

    /* length: exactly WFS_LABEL_MAX is fine, one more is not */
    CHECK_EQ_INT(ok_with("abcdefghijklmnopqrstuvwxyzabcdef", "0.9", "0", "-", &o),
                 WFS_COPROC_KIND_OK);                                    /* 32 bytes */
    CHECK_EQ_INT((int)strlen(o.label), 32);
    CHECK_BAD("OK 7 abcdefghijklmnopqrstuvwxyzabcdefg 0.9 0 -\n");        /* 33 bytes */
    memset(big, 'a', 1000);
    big[1000] = '\0';
    snprintf(line, sizeof line, "OK 7 %s 0.9 0 -\n", big);                /* 1000 bytes */
    CHECK(is_bad_n(line, strlen(line)));

    /* the parser keeps printable text as it came; making it a name is the glue's job
     * (sanitize_make_name). These two are accepted verbatim, so the glue must never use a
     * label as a path before sanitising it. */
    CHECK_EQ_INT(ok_with("../x", "0.9", "0", "-", &o), WFS_COPROC_KIND_OK);
    CHECK_STR_EQ(o.label, "../x");
    CHECK_EQ_INT(ok_with("a/b", "0.9", "0", "-", &o), WFS_COPROC_KIND_OK);
    CHECK_STR_EQ(o.label, "a/b");
    CHECK_EQ_INT(ok_with("%s%n", "0.9", "0", "-", &o), WFS_COPROC_KIND_OK);   /* just text */
    CHECK_STR_EQ(o.label, "%s%n");

    /* a space splits the label into two fields: one too many */
    CHECK_BAD("OK 7 a b 0.9 0 -\n");
    CHECK_BAD("OK 7 red apple 0.9 0 -\n");

    /* control bytes, DEL and bytes above 0x7E */
    CHECK_BAD("OK 7 ge\x01r 0.9 0 -\n");
    CHECK_BAD("OK 7 ge\x1br 0.9 0 -\n");
    CHECK_BAD("OK 7 ge\tr 0.9 0 -\n");
    CHECK_BAD("OK 7 ge\x7fr 0.9 0 -\n");
    CHECK_BAD("OK 7 ge\x80r 0.9 0 -\n");
    CHECK_BAD("OK 7 ge\xc3\xa9r 0.9 0 -\n");
    CHECK_BAD("OK 7 ge\rr 0.9 0 -\n");
    CHECK_BAD("OK 7 ge\nr 0.9 0 -\n");

    /* an embedded NUL: the length says the line goes on past it */
    {
        static const char nul[] = "OK 7 ge\0ar 0.9 0 -\n";
        CHECK(is_bad_n(nul, sizeof nul - 1));
        static const char nul2[] = "OK 7 gear 0.9 0 -\0\n";
        CHECK(is_bad_n(nul2, sizeof nul2 - 1));
        static const char nul3[] = "OK 7 gear 0.9 0 -\n\0";
        CHECK(is_bad_n(nul3, sizeof nul3 - 1));
        static const char nul4[] = "\0OK 7 gear 0.9 0 -\n";
        CHECK(is_bad_n(nul4, sizeof nul4 - 1));
    }
}

static void test_conf_hostile(void) {
    wfs_coproc_label_t o;

    CHECK_EQ_INT(ok_with("gear", "0.91", "0", "-", &o), WFS_COPROC_KIND_OK);
    CHECK_NEAR(o.conf, 0.91, 1e-12);
    CHECK_EQ_INT(ok_with("gear", "1", "0", "-", &o), WFS_COPROC_KIND_OK);
    CHECK_NEAR(o.conf, 1.0, 0.0);
    CHECK_EQ_INT(ok_with("gear", "2", "0", "-", &o), WFS_COPROC_KIND_OK);     /* clamped down */
    CHECK_NEAR(o.conf, 1.0, 0.0);
    CHECK_EQ_INT(ok_with("gear", "1E2", "0", "-", &o), WFS_COPROC_KIND_OK);
    CHECK_NEAR(o.conf, 1.0, 0.0);
    CHECK_EQ_INT(ok_with("gear", "-1", "0", "-", &o), WFS_COPROC_KIND_OK);    /* clamped up */
    CHECK_NEAR(o.conf, 0.0, 0.0);
    CHECK_EQ_INT(coproc_label_usable(&o), 0);
    CHECK_EQ_INT(ok_with("gear", "-0", "0", "-", &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(signbit(o.conf) != 0, 0);                                    /* not -0.0 */
    CHECK_EQ_INT(ok_with("gear", "+0.5", "0", "-", &o), WFS_COPROC_KIND_OK);
    CHECK_NEAR(o.conf, 0.5, 0.0);

    CHECK_BAD("OK 7 gear nan 0 -\n");
    CHECK_BAD("OK 7 gear NaN 0 -\n");
    CHECK_BAD("OK 7 gear inf 0 -\n");
    CHECK_BAD("OK 7 gear -inf 0 -\n");
    CHECK_BAD("OK 7 gear Infinity 0 -\n");
    CHECK_BAD("OK 7 gear 1e309 0 -\n");                  /* overflows to infinity */
    CHECK_BAD("OK 7 gear -1e309 0 -\n");
    CHECK_BAD("OK 7 gear 0x1p-1 0 -\n");                 /* hex float */
    CHECK_BAD("OK 7 gear 0,5 0 -\n");
    CHECK_BAD("OK 7 gear 0.5.5 0 -\n");
    CHECK_BAD("OK 7 gear 1e 0 -\n");
    CHECK_BAD("OK 7 gear . 0 -\n");
    CHECK_BAD("OK 7 gear - 0 -\n");
    CHECK_BAD("OK 7 gear 0.5abc 0 -\n");
    CHECK_BAD("OK 7 gear 0.9999999999999999999999999 0 -\n");     /* longer than 24 characters */
    CHECK_BAD("OK 7 gear true 0 -\n");
}

static void test_fragile_hostile(void) {
    wfs_coproc_label_t o;
    CHECK_EQ_INT(ok_with("gear", "0.9", "1", "-", &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.fragile, 1);
    CHECK_EQ_INT(ok_with("gear", "0.9", "0", "-", &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.fragile, 0);
    CHECK_BAD("OK 7 gear 0.9 2 -\n");
    CHECK_BAD("OK 7 gear 0.9 -1 -\n");
    CHECK_BAD("OK 7 gear 0.9 01 -\n");
    CHECK_BAD("OK 7 gear 0.9 00 -\n");
    CHECK_BAD("OK 7 gear 0.9 true -\n");
    CHECK_BAD("OK 7 gear 0.9 1.0 -\n");
    CHECK_BAD("OK 7 gear 0.9  -\n");                      /* empty field */
}

static void test_mass_hostile(void) {
    wfs_coproc_label_t o;

    CHECK_EQ_INT(ok_with("gear", "0.9", "0", "-", &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.has_mass, 0);
    CHECK_NEAR(o.mass_kg, 0.0, 0.0);
    CHECK_EQ_INT(ok_with("gear", "0.9", "0", "0.310", &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.has_mass, 1);
    CHECK_NEAR(o.mass_kg, 0.31, 1e-12);
    CHECK_EQ_INT(ok_with("gear", "0.9", "0", "50", &o), WFS_COPROC_KIND_OK);      /* the bound */
    CHECK_NEAR(o.mass_kg, WFS_COPROC_MASS_MAX_KG, 0.0);
    CHECK_EQ_INT(ok_with("gear", "0.9", "0", "1e-9", &o), WFS_COPROC_KIND_OK);    /* tiny, > 0 */
    CHECK_EQ_INT(o.has_mass, 1);

    CHECK_BAD("OK 7 gear 0.9 0 -0\n");
    CHECK_BAD("OK 7 gear 0.9 0 0\n");
    CHECK_BAD("OK 7 gear 0.9 0 0.0\n");
    CHECK_BAD("OK 7 gear 0.9 0 -5\n");
    CHECK_BAD("OK 7 gear 0.9 0 -0.001\n");
    CHECK_BAD("OK 7 gear 0.9 0 inf\n");
    CHECK_BAD("OK 7 gear 0.9 0 nan\n");
    CHECK_BAD("OK 7 gear 0.9 0 1e9\n");
    CHECK_BAD("OK 7 gear 0.9 0 50.0001\n");
    CHECK_BAD("OK 7 gear 0.9 0 1e309\n");
    CHECK_BAD("OK 7 gear 0.9 0 --\n");
    CHECK_BAD("OK 7 gear 0.9 0 -.\n");
    CHECK_BAD("OK 7 gear 0.9 0 0.1.2\n");
    CHECK_BAD("OK 7 gear 0.9 0 none\n");
    CHECK_BAD("OK 7 gear 0.9 0 null\n");
    CHECK_BAD("OK 7 gear 0.9 0 0.31kg\n");
}

/* The parser is handed (pointer, length) and must not look past length, nor rely on a NUL. */
static void test_no_read_past_len(void) {
    wfs_coproc_label_t o;
    static const char a[] = "OK 7 gear 0.91 0 0.3170";
    static const char b[] = "NONE 79";
    static const char c[] = "OK 7 gear 0.91 0 -\nOK 8 x 1 0 -\n";   /* two lines in one buffer */

    CHECK_EQ_INT(parse_n(a, 22, 7, &o), WFS_COPROC_KIND_OK);        /* "0.317", not "0.3170" */
    CHECK_NEAR(o.mass_kg, 0.317, 1e-12);
    CHECK_EQ_INT(parse_n(a, 21, 7, &o), WFS_COPROC_KIND_OK);        /* "0.31" */
    CHECK_NEAR(o.mass_kg, 0.31, 1e-12);
    CHECK_EQ_INT(parse_n(b, 6, 7, &o), WFS_COPROC_KIND_NONE);       /* id 7, not 79 */
    CHECK_EQ_INT(o.id, 7);
    CHECK_EQ_INT(parse_n(b, 7, 7, &o), WFS_COPROC_KIND_BAD);        /* id 79 */
    CHECK_EQ_INT(parse_n(c, 19, 7, &o), WFS_COPROC_KIND_OK);        /* first line only */
    CHECK_EQ_INT(parse_n(c, strlen(c), 7, &o), WFS_COPROC_KIND_BAD);   /* a newline mid-line */
    CHECK_EQ_INT(parse_n(a, 4, 7, &o), WFS_COPROC_KIND_BAD);        /* cut mid-line: "OK 7" */
}

static void test_overlong_line(void) {
    char line[1024];
    int n;

    /* a line the server could never send: every field fine, the whole too long to look at */
    n = snprintf(line, sizeof line, "OK 7 gear 0.91 0 - %*s\n", 300, "x");
    CHECK(n > (int)WFS_COPROC_REPLY_MAX);
    CHECK(is_bad_n(line, (size_t)n));
    /* the cap itself: an ERR reason is free text, so only the cap bounds it. The limit is on the
     * whole line, newline included. */
    {
        wfs_coproc_label_t o;
        char e[400];
        memset(e, 'x', sizeof e);
        memcpy(e, "ERR ", 4);
        e[WFS_COPROC_REPLY_MAX - 1] = '\n';
        CHECK_EQ_INT(parse_n(e, WFS_COPROC_REPLY_MAX, 7, &o), WFS_COPROC_KIND_ERR);   /* 256 */
        memset(e, 'x', sizeof e);
        memcpy(e, "ERR ", 4);
        e[WFS_COPROC_REPLY_MAX] = '\n';
        CHECK_EQ_INT(parse_n(e, WFS_COPROC_REPLY_MAX + 1, 7, &o), WFS_COPROC_KIND_BAD);   /* 257 */
    }
    /* the longest honest reply is far below the cap */
    CHECK(strlen("OK 999999999 abcdefghijklmnopqrstuvwxyzabcdef 0.99 1 49.999\r\n")
          < WFS_COPROC_REPLY_MAX);
}

int main(void) {
    test_empty_and_missing();
    test_id_mismatch();
    test_label_hostile();
    test_conf_hostile();
    test_fragile_hostile();
    test_mass_hostile();
    test_no_read_past_len();
    test_overlong_line();
    return UT_DONE();
}
