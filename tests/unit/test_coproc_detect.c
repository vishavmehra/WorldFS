// SOURCES: qnx/eyes/coproc_common.c qnx/eyes/coproc_label.c qnx/eyes/coproc_detect.c
/* tests/unit/test_coproc_detect.c -- the DETECT verb, QNX side: the request line, the DETS head
 * and the DET lines (grammar pinned by Opus, server side in lane L17). Golden lines, the limits
 * at both edges, every proper prefix of every golden line. The refusals are in
 * test_coproc_detect_hostile.c, the random hostile lines in test_coproc_detect_fuzz.c.
 * Expected values are written out by hand. */
#include "test_coproc_detect.h"

/* ---- the request ------------------------------------------------------------------------- */

static void test_format_detect(void) {
    char b[64];
    int n;

    n = coproc_format_detect(b, sizeof b, 123, 640, 480, 1234);
    CHECK_EQ_INT(n, (int)strlen(GOLDEN_DETECT_REQ));
    CHECK_STR_EQ(b, GOLDEN_DETECT_REQ);
    n = coproc_format_detect(b, sizeof b, 0, 1, 1, 1);
    CHECK_EQ_INT(n, (int)strlen(GOLDEN_DETECT_REQ_MIN));
    CHECK_STR_EQ(b, GOLDEN_DETECT_REQ_MIN);
    n = coproc_format_detect(b, sizeof b, WFS_COPROC_ID_MAX, WFS_COPROC_FRAME_MAX,
                             WFS_COPROC_FRAME_MAX, WFS_COPROC_JPEG_MAX);
    CHECK_EQ_INT(n, (int)strlen(GOLDEN_DETECT_REQ_MAX));
    CHECK_STR_EQ(b, GOLDEN_DETECT_REQ_MAX);
}

static void test_format_detect_limits(void) {
    char b[64];

    CHECK_EQ_INT(WFS_COPROC_JPEG_MAX, 1048576u);          /* the pinned values, written out */
    CHECK_EQ_INT(WFS_COPROC_DET_MAX, 16);
    CHECK_EQ_INT(WFS_COPROC_FRAME_MAX, 4096);
    /* one past each limit, and one inside it */
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1000000000u, 640, 480, 10), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 999999999u, 640, 480, 10),
                 (int)strlen("DETECT 999999999 640 480 10\n"));
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 0, 480, 10), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 4097, 480, 10), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 640, 0, 10), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 640, 4097, 10), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, -1, 480, 10), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 640, -1, 10), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, -2147483647 - 1, 480, 10), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 640, 2147483647, 10), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 640, 480, 0), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 640, 480, 1048577u), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 640, 480, 4294967295u), -1);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 4096, 1, 1048576u),
                 (int)strlen("DETECT 1 4096 1 1048576\n"));
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 1, 4096, 1),
                 (int)strlen("DETECT 1 1 4096 1\n"));
    /* a refusal leaves an empty string, never half a line */
    memset(b, 'x', sizeof b);
    CHECK_EQ_INT(coproc_format_detect(b, sizeof b, 1, 0, 480, 10), -1);
    CHECK_STR_EQ(b, "");
}

static void test_format_detect_buffer(void) {
    char b[40];
    size_t need = strlen(GOLDEN_DETECT_REQ) + 1;          /* the line and its NUL */

    memset(b, 'x', sizeof b);
    CHECK_EQ_INT(coproc_format_detect(b, need, 123, 640, 480, 1234), (int)need - 1);
    CHECK_STR_EQ(b, GOLDEN_DETECT_REQ);
    memset(b, 'x', sizeof b);
    CHECK_EQ_INT(coproc_format_detect(b, need - 1, 123, 640, 480, 1234), -1);   /* no NUL room */
    CHECK_STR_EQ(b, "");
    CHECK_EQ_INT(coproc_format_detect(b, 1, 123, 640, 480, 1234), -1);
    CHECK_STR_EQ(b, "");
    CHECK_EQ_INT(coproc_format_detect(b, 0, 123, 640, 480, 1234), -1);
    CHECK_EQ_INT(coproc_format_detect(NULL, 40, 123, 640, 480, 1234), -1);
}

/* ---- the DETS head ----------------------------------------------------------------------- */

static void test_head_golden(void) {
    wfs_coproc_dets_t o;

    memset(&o, 0xAB, sizeof o);
    CHECK_EQ_INT(head(GOLDEN_DETS_3, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.kind, WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.id, ID);
    CHECK_EQ_INT(o.k, 3);
    CHECK_EQ_INT(head(GOLDEN_DETS_0, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.k, 0);
    CHECK_EQ_INT(head(GOLDEN_DETS_16, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.k, 16);
    CHECK_EQ_INT(head("DETS 123 3\r\n", &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.k, 3);
    CHECK_EQ_INT(head("DETS 123 3", &o), WFS_COPROC_KIND_OK);           /* terminator optional */
    CHECK_EQ_INT(head(GOLDEN_NONE, &o), WFS_COPROC_KIND_NONE);
    CHECK_EQ_INT(o.id, ID);
    CHECK_EQ_INT(o.k, 0);
    CHECK_EQ_INT(head(GOLDEN_ERR, &o), WFS_COPROC_KIND_ERR);
    CHECK_STR_EQ(o.reason, "model unavailable");
    CHECK_EQ_INT(o.id, 0);
    CHECK_EQ_INT(head("ERR x\n", &o), WFS_COPROC_KIND_ERR);
    CHECK_STR_EQ(o.reason, "x");
    CHECK_EQ_INT(head("ERR abcdefghijklmnopqrstuvwxyzabcdefghij\n", &o), WFS_COPROC_KIND_ERR);
    CHECK_EQ_INT((int)strlen(o.reason), WFS_LABEL_MAX);                 /* cut to fit the log */
}

static void test_head_count_boundary(void) {
    wfs_coproc_dets_t o;

    CHECK_EQ_INT(head("DETS 123 16\n", &o), WFS_COPROC_KIND_OK);        /* k = DET_MAX */
    CHECK_EQ_INT(o.k, WFS_COPROC_DET_MAX);
    HEAD_BAD("DETS 123 17\n");                                          /* k = DET_MAX + 1 */
    HEAD_BAD("DETS 123 18\n");
    HEAD_BAD("DETS 123 99\n");
    HEAD_BAD("DETS 123 100\n");
    HEAD_BAD("DETS 123 4294967296\n");
    HEAD_BAD("DETS 123 999999999\n");
    HEAD_BAD("DETS 123 1000000000\n");                                  /* ten digits */
    HEAD_BAD("DETS 123 -1\n");
    HEAD_BAD("DETS 123 +1\n");
    HEAD_BAD("DETS 123 01\n");
    HEAD_BAD("DETS 123 00\n");
    HEAD_BAD("DETS 123 1.0\n");
    HEAD_BAD("DETS 123 1e1\n");
    HEAD_BAD("DETS 123 0x3\n");
    HEAD_BAD("DETS 123 three\n");
    HEAD_BAD("DETS 123 nan\n");
    HEAD_BAD("DETS 123 -0\n");
}

/* ---- one DET line ------------------------------------------------------------------------ */

static void test_det_golden(void) {
    wfs_coproc_det_t o;

    memset(&o, 0xAB, sizeof o);
    CHECK_EQ_INT(det(GOLDEN_DET_GEAR, 0, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.kind, WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.id, ID);
    CHECK_EQ_INT(o.index, 0);
    CHECK_STR_EQ(o.label, "gear");
    CHECK_NEAR(o.conf, 0.91, 1e-12);
    CHECK_EQ_INT(o.x0, 120);
    CHECK_EQ_INT(o.y0, 80);
    CHECK_EQ_INT(o.x1, 220);
    CHECK_EQ_INT(o.y1, 190);
    CHECK_EQ_INT(det(GOLDEN_DET_BRACKET, 1, &o), WFS_COPROC_KIND_OK);
    CHECK_STR_EQ(o.label, "bracket");
    CHECK_NEAR(o.conf, 0.88, 1e-12);
    CHECK(o.x0 == 300 && o.y0 == 200 && o.x1 == 360 && o.y1 == 280);
    CHECK_EQ_INT(det(GOLDEN_DET_APPLE, 2, &o), WFS_COPROC_KIND_OK);
    CHECK_STR_EQ(o.label, "apple");
    CHECK(o.index == 2 && o.x0 == 400 && o.y0 == 300 && o.x1 == 438 && o.y1 == 338);
    CHECK_EQ_INT(det("DET 123 0 gear 0.91 120 80 220 190\r\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(det("DET 123 0 gear 0.91 120 80 220 190", 0, &o), WFS_COPROC_KIND_OK);
}

static void test_det_boundaries(void) {
    wfs_coproc_det_t o;

    /* a box touching the right and bottom edge, and the whole frame */
    CHECK_EQ_INT(det(GOLDEN_DET_BEARING, 15, &o), WFS_COPROC_KIND_OK);
    CHECK_NEAR(o.conf, 1.0, 0.0);
    CHECK(o.x0 == 600 && o.y0 == 400 && o.x1 == W && o.y1 == H);
    CHECK_EQ_INT(det("DET 123 0 a 0.5 0 0 640 480\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK(o.x0 == 0 && o.y0 == 0 && o.x1 == W && o.y1 == H);
    DET_BAD_WH("DET 123 0 a 0.5 0 0 640 480\n", 639, 480);     /* the frame one pixel smaller */
    DET_BAD_WH("DET 123 0 a 0.5 0 0 640 480\n", 640, 479);
    CHECK_EQ_INT(coproc_parse_det_line("DET 123 0 a 0.5 0 0 639 479\n", 28, ID, 0, 639, 479, &o),
                 WFS_COPROC_KIND_OK);
    /* the smallest box is one pixel, in every corner */
    CHECK_EQ_INT(det(GOLDEN_DET_VIAL, 3, &o), WFS_COPROC_KIND_OK);
    CHECK(o.x0 == 0 && o.y0 == 0 && o.x1 == 1 && o.y1 == 1);
    CHECK_EQ_INT(det("DET 123 0 a 0.5 639 479 640 480\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(det("DET 123 0 a 0.5 639 0 640 1\n", 0, &o), WFS_COPROC_KIND_OK);
    /* the biggest frame */
    CHECK_EQ_INT(coproc_parse_det_line("DET 123 0 a 1 0 0 4096 4096\n", 28, ID, 0, 4096, 4096, &o),
                 WFS_COPROC_KIND_OK);
    CHECK(o.x1 == 4096 && o.y1 == 4096);
    DET_BAD_WH("DET 123 0 a 1 0 0 4096 4096\n", 4097, 4096 + 1);   /* a frame the verb refuses */
    /* the last index a reply can have */
    CHECK_EQ_INT(coproc_parse_det_line("DET 123 15 a 0.5 1 1 2 2\n", 25, ID, 15, W, H, &o),
                 WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(o.index, 15);
    DET_BAD_I("DET 123 16 a 0.5 1 1 2 2\n", 16);               /* index DET_MAX is never valid */
    /* conf: both ends, and spellings of them */
    CHECK_EQ_INT(det("DET 123 0 a 0 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK_NEAR(o.conf, 0.0, 0.0);
    CHECK_EQ_INT(det("DET 123 0 a 1 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK_NEAR(o.conf, 1.0, 0.0);
    CHECK_EQ_INT(det("DET 123 0 a 0.00 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK_NEAR(o.conf, 0.0, 0.0);
    CHECK_EQ_INT(det("DET 123 0 a 1.00 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK_NEAR(o.conf, 1.0, 0.0);
    CHECK_EQ_INT(det("DET 123 0 a 1.0 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(det("DET 123 0 a 0.9999999999999999 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(det("DET 123 0 a -0 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(signbit(o.conf) != 0, 0);                     /* -0 is stored as +0 */
    CHECK_EQ_INT(det("DET 123 0 a 5e-1 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);
    CHECK_NEAR(o.conf, 0.5, 0.0);
    CHECK_EQ_INT(det("DET 123 0 a 1e-300 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);   /* tiny */
    DET_BAD("DET 123 0 a 1.0000000000000002 1 1 2 2\n");       /* the next double above 1 */
    DET_BAD("DET 123 0 a 1.01 1 1 2 2\n");
    DET_BAD("DET 123 0 a 2 1 1 2 2\n");
    DET_BAD("DET 123 0 a -0.01 1 1 2 2\n");
    DET_BAD("DET 123 0 a -1 1 1 2 2\n");
    DET_BAD("DET 123 0 a 1e1 1 1 2 2\n");
}

/* ---- every proper prefix of every golden line -------------------------------------------- */

/* A line cut anywhere short of its terminator is BAD (a line that stops after a digit is not
 * the line the peer meant); the line with only the terminator removed is the one valid cut.
 * The golden lines are picked so that no shorter prefix is itself a grammatical line: the
 * caller decides what a line is only after it has read the "\n". */
static void prefixes_of_det(const char *line, uint32_t i, size_t term) {
    size_t len = strlen(line);

    for (size_t cut = 0; cut < len; cut++) {
        wfs_coproc_det_t o;
        int want_ok = cut == len - term;
        int kind = coproc_parse_det_line(line, cut, ID, i, W, H, &o);

        CHECK_EQ_INT(kind, want_ok ? WFS_COPROC_KIND_OK : WFS_COPROC_KIND_BAD);
        if (!want_ok) {
            CHECK(det_bad_n(line, cut, i, W, H));
        }
    }
    CHECK_EQ_INT(coproc_parse_det_line(line, len, ID, i, W, H, &(wfs_coproc_det_t){0}),
                 WFS_COPROC_KIND_OK);
}

static void prefixes_of_head(const char *line, size_t term, int kind) {
    size_t len = strlen(line);

    for (size_t cut = 0; cut < len; cut++) {
        wfs_coproc_dets_t o;
        int want_ok = cut == len - term;
        int got = coproc_parse_dets_head(line, cut, ID, &o);

        CHECK_EQ_INT(got, want_ok ? kind : WFS_COPROC_KIND_BAD);
        if (!want_ok) {
            CHECK(head_bad_n(line, cut));
        }
    }
}

static void test_truncation(void) {
    prefixes_of_det(GOLDEN_DET_GEAR, 0, 1);
    prefixes_of_det(GOLDEN_DET_BRACKET, 1, 1);
    prefixes_of_det(GOLDEN_DET_APPLE, 2, 1);
    prefixes_of_det(GOLDEN_DET_VIAL, 3, 1);
    prefixes_of_det(GOLDEN_DET_BEARING, 15, 1);
    prefixes_of_det("DET 123 0 gear 0.91 120 80 220 190\r\n", 0, 2);
    prefixes_of_head(GOLDEN_DETS_3, 1, WFS_COPROC_KIND_OK);
    prefixes_of_head(GOLDEN_DETS_0, 1, WFS_COPROC_KIND_OK);
    prefixes_of_head(GOLDEN_NONE, 1, WFS_COPROC_KIND_NONE);
    prefixes_of_head("DETS 123 3\r\n", 2, WFS_COPROC_KIND_OK);
    prefixes_of_head("NONE 123\r\n", 2, WFS_COPROC_KIND_NONE);
    /* ERR is free text, so any cut after "ERR x" is another valid reason: only the short cuts
     * are BAD. The reason a cut line carries is just a shorter reason. */
    {
        wfs_coproc_dets_t o;
        CHECK(head_bad_n("ERR model", 3));                      /* "ERR" alone */
        CHECK(head_bad_n("ERR model", 4));                      /* "ERR " */
        CHECK_EQ_INT(coproc_parse_dets_head("ERR model", 5, ID, &o), WFS_COPROC_KIND_ERR);
        CHECK_STR_EQ(o.reason, "m");
    }
    /* the one honest exception: a cut can land on another valid line. "DETS 123 16" cut after
     * the "1" is "DETS 123 1". Nothing in the bytes tells the two apart; the "\n" does. */
    {
        wfs_coproc_dets_t o;
        CHECK_EQ_INT(coproc_parse_dets_head(GOLDEN_DETS_16, 10, ID, &o), WFS_COPROC_KIND_OK);
        CHECK_EQ_INT(o.k, 1);
        CHECK_EQ_INT(coproc_parse_dets_head(GOLDEN_DETS_16, 11, ID, &o), WFS_COPROC_KIND_OK);
        CHECK_EQ_INT(o.k, 16);
    }
}

/* The parsers get (pointer, length) and must not look past length, nor rely on a NUL. */
static void test_no_read_past_len(void) {
    wfs_coproc_dets_t h;
    wfs_coproc_det_t d;
    static const char a[] = "DETS 123 33";                      /* length 10 is "DETS 123 3" */
    static const char b[] = "DET 123 0 gear 0.91 120 80 220 1905";

    CHECK_EQ_INT(coproc_parse_dets_head(a, 10, ID, &h), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(h.k, 3);
    CHECK_EQ_INT(coproc_parse_dets_head(a, 11, ID, &h), WFS_COPROC_KIND_BAD);       /* k = 33 */
    CHECK_EQ_INT(coproc_parse_det_line(b, 34, ID, 0, W, H, &d), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(d.y1, 190);                                    /* "190", not "1905" */
    CHECK_EQ_INT(coproc_parse_det_line(b, 35, ID, 0, W, H, &d), WFS_COPROC_KIND_BAD);   /* 1905 */
    CHECK_EQ_INT(coproc_parse_det_line(b, 33, ID, 0, W, H, &d), WFS_COPROC_KIND_BAD);   /* "19" */
}

static void test_overlong_line(void) {
    char line[400];
    wfs_coproc_dets_t h;

    memset(line, 'x', sizeof line);
    memcpy(line, "ERR ", 4);
    line[WFS_COPROC_REPLY_MAX - 1] = '\n';
    CHECK_EQ_INT(coproc_parse_dets_head(line, WFS_COPROC_REPLY_MAX, ID, &h), WFS_COPROC_KIND_ERR);
    memset(line, 'x', sizeof line);
    memcpy(line, "ERR ", 4);
    line[WFS_COPROC_REPLY_MAX] = '\n';
    CHECK_EQ_INT(coproc_parse_dets_head(line, WFS_COPROC_REPLY_MAX + 1, ID, &h),
                 WFS_COPROC_KIND_BAD);
    /* the longest honest DET line is far below the cap */
    CHECK(strlen("DET 999999999 15 abcdefghijklmnopqrstuvwxyzabcdef 1.00 4096 4096 4096 4096\r\n")
          < WFS_COPROC_REPLY_MAX);
}

int main(void) {
    test_format_detect();
    test_format_detect_limits();
    test_format_detect_buffer();
    test_head_golden();
    test_head_count_boundary();
    test_det_golden();
    test_det_boundaries();
    test_truncation();
    test_no_read_past_len();
    test_overlong_line();
    return UT_DONE();
}
