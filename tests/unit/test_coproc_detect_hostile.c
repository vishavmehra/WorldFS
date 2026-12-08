// SOURCES: qnx/eyes/coproc_common.c qnx/eyes/coproc_label.c qnx/eyes/coproc_detect.c
/* tests/unit/test_coproc_detect_hostile.c -- every refusal of the DETECT replies: a DETS head
 * or a DET line that a broken or malicious peer could send. Each must come back BAD with the
 * output left zeroed. The good lines are in test_coproc_detect.c. */
#include "test_coproc_detect.h"

static void test_head_refusals(void) {
    wfs_coproc_dets_t o;

    CHECK(head_bad_n("", 0));
    HEAD_BAD("\n");
    HEAD_BAD("\r\n");
    HEAD_BAD(" \n");
    HEAD_BAD("DETS\n");                                   /* missing fields */
    HEAD_BAD("DETS 123\n");
    HEAD_BAD("DETS 123 \n");                              /* a trailing space is an empty field */
    HEAD_BAD("DETS  123 3\n");
    HEAD_BAD(" DETS 123 3\n");
    HEAD_BAD("DETS 123 3 \n");
    HEAD_BAD("DETS 123 3 0\n");                           /* an extra field */
    HEAD_BAD("DETS 123 3 x y z\n");
    HEAD_BAD("DETS 124 3\n");                             /* the wrong id */
    HEAD_BAD("DETS 12 3\n");
    HEAD_BAD("DETS 1230 3\n");
    HEAD_BAD("DETS 0123 3\n");
    HEAD_BAD("DETS +123 3\n");
    HEAD_BAD("DETS 123.0 3\n");
    HEAD_BAD("DETS 4294967419 3\n");                      /* 123 + 2^32 must not wrap to 123 */
    HEAD_BAD("dets 123 3\n");
    HEAD_BAD("DETS: 123 3\n");
    HEAD_BAD("DET 123 3\n");
    HEAD_BAD("OK 123 3\n");
    HEAD_BAD("OK 123 gear 0.9 0 -\n");                    /* a LABEL reply is not a DETS head */
    HEAD_BAD("PONG replay rp1=1,rp3=1,rp4=1\n");
    HEAD_BAD("DETS 123 3\tx\n");
    HEAD_BAD("DETS 123 3\r");                             /* a lone CR */
    HEAD_BAD("DETS 123 3\r\r\n");
    HEAD_BAD("DETS 123 3\n\n");                           /* a newline inside the line */
    HEAD_BAD("DETS 123 3\nDET 123 0 a 0.5 0 0 1 1\n");    /* two lines in one buffer */
    HEAD_BAD("NONE\n");
    HEAD_BAD("NONE 124\n");
    HEAD_BAD("NONE 123 x\n");
    HEAD_BAD("NONE 123 \n");
    HEAD_BAD("NONE 0123\n");
    HEAD_BAD("ERR\n");                                    /* ERR with no reason */
    HEAD_BAD("ERR \n");
    HEAD_BAD("ERR  x\n");
    HEAD_BAD("ERRx\n");
    HEAD_BAD("ERROR x\n");
    HEAD_BAD("DETS 123 3\x01\n");
    HEAD_BAD("DETS 123 3\x7f\n");
    HEAD_BAD("DETS 123 3\x80\n");
    {
        static const char nul[] = "DETS 123 3\0\n";
        CHECK(head_bad_n(nul, sizeof nul - 1));
    }
    CHECK_EQ_INT(coproc_parse_dets_head(NULL, 5, ID, &o), WFS_COPROC_KIND_BAD);
    CHECK_EQ_INT(coproc_parse_dets_head("DETS 123 3", 10, ID, NULL), WFS_COPROC_KIND_BAD);
    CHECK_EQ_INT(coproc_parse_dets_head("DETS 123 3\n", 11, 124, &o), WFS_COPROC_KIND_BAD);
}

static void test_det_refusals(void) {
    wfs_coproc_det_t o;

    CHECK(det_bad_n("", 0, 0, W, H));
    DET_BAD("\n");
    DET_BAD("DET\n");
    DET_BAD("DET 123 0 gear 0.9 1 1 2\n");                      /* a missing field */
    DET_BAD("DET 123 0 gear 0.9 1 1\n");
    DET_BAD("DET 123 0 gear 0.9\n");
    DET_BAD("DET 123 0 gear\n");
    DET_BAD("DET 123 0 gear 0.9 1 1 2 2 3\n");                  /* an extra field */
    DET_BAD("DET 123 0 gear 0.9 1 1 2 2 x\n");
    DET_BAD("DET 123 0 gear 0.9 1 1 2 2 - - -\n");
    DET_BAD("DET 123 0 gear 0.9 1 1 2 2 3 4 5 6 7 8 9\n");      /* more than the splitter keeps */
    DET_BAD("DET 123 0 red apple 0.9 1 1 2 2\n");               /* a space splits the label */
    DET_BAD("DET 123 0  0.9 1 1 2 2\n");                        /* empty label */
    DET_BAD("DET 123 0 gear 0.9 1 1 2 2 \n");                   /* trailing space */
    DET_BAD("DET 123 0 gear 0.9  1 1 2 2\n");                   /* doubled space */
    DET_BAD(" DET 123 0 gear 0.9 1 1 2 2\n");
    DET_BAD("DET 123 0 gear 0.9 1 1 2 2\t\n");
    DET_BAD("det 123 0 gear 0.9 1 1 2 2\n");                    /* the keyword */
    DET_BAD("DETS 123 0 gear 0.9 1 1 2 2\n");
    DET_BAD("DETECT 123 0 gear 0.9 1 1 2 2\n");
    DET_BAD("OK 123 0 gear 0.9 1 1 2 2\n");
    DET_BAD("NONE 123\n");                                      /* not a DET line */
    DET_BAD("ERR x\n");
    DET_BAD("DETS 123 3\n");
    /* the id and the index */
    DET_BAD("DET 124 0 gear 0.9 1 1 2 2\n");
    DET_BAD("DET 12 0 gear 0.9 1 1 2 2\n");
    DET_BAD("DET 1230 0 gear 0.9 1 1 2 2\n");
    DET_BAD("DET 0123 0 gear 0.9 1 1 2 2\n");
    DET_BAD("DET 4294967419 0 gear 0.9 1 1 2 2\n");             /* 123 + 2^32 */
    DET_BAD_I("DET 123 0 gear 0.9 1 1 2 2\n", 1);               /* the wrong index */
    DET_BAD_I("DET 123 1 gear 0.9 1 1 2 2\n", 0);
    DET_BAD_I("DET 123 2 gear 0.9 1 1 2 2\n", 1);
    DET_BAD_I("DET 123 1 gear 0.9 1 1 2 2\n", 17);
    DET_BAD("DET 123 00 gear 0.9 1 1 2 2\n");                   /* the index is canonical */
    DET_BAD("DET 123 +0 gear 0.9 1 1 2 2\n");
    DET_BAD("DET 123 -0 gear 0.9 1 1 2 2\n");
    DET_BAD("DET 123 0.0 gear 0.9 1 1 2 2\n");
    DET_BAD("DET 123 x gear 0.9 1 1 2 2\n");
    DET_BAD("DET 123 4294967296 gear 0.9 1 1 2 2\n");           /* 2^32: must not wrap to 0 */
    DET_BAD_I("DET 123 4294967297 gear 0.9 1 1 2 2\n", 1);
    /* the frame the caller passes */
    DET_BAD_WH("DET 123 0 gear 0.9 1 1 2 2\n", 0, 480);
    DET_BAD_WH("DET 123 0 gear 0.9 1 1 2 2\n", 640, 0);
    DET_BAD_WH("DET 123 0 gear 0.9 1 1 2 2\n", -640, 480);
    DET_BAD_WH("DET 123 0 gear 0.9 1 1 2 2\n", 640, -480);
    DET_BAD_WH("DET 123 0 gear 0.9 1 1 2 2\n", 4097, 480);
    DET_BAD_WH("DET 123 0 gear 0.9 1 1 2 2\n", 640, 4097);
    DET_BAD_WH("DET 123 0 gear 0.9 1 1 2 2\n", 2147483647, 2147483647);
    CHECK_EQ_INT(coproc_parse_det_line(NULL, 5, ID, 0, W, H, &o), WFS_COPROC_KIND_BAD);
    CHECK_EQ_INT(coproc_parse_det_line("DET 123 0 a 0.5 1 1 2 2", 23, ID, 0, W, H, NULL),
                 WFS_COPROC_KIND_BAD);
}

static void test_det_label(void) {
    wfs_coproc_det_t o;
    char line[160];

    snprintf(line, sizeof line, "DET 123 0 %s 0.9 1 1 2 2\n", "abcdefghijklmnopqrstuvwxyzabcdef");
    CHECK_EQ_INT(det(line, 0, &o), WFS_COPROC_KIND_OK);          /* 32 bytes */
    CHECK_EQ_INT((int)strlen(o.label), WFS_LABEL_MAX);
    snprintf(line, sizeof line, "DET 123 0 %s 0.9 1 1 2 2\n", "abcdefghijklmnopqrstuvwxyzabcdefg");
    CHECK(det_bad_n(line, strlen(line), 0, W, H));               /* 33 bytes */
    CHECK_EQ_INT(det("DET 123 0 ../x 0.9 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);    /* verbatim */
    CHECK_STR_EQ(o.label, "../x");
    CHECK_EQ_INT(det("DET 123 0 %s%n 0.9 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);    /* just text */
    CHECK_STR_EQ(o.label, "%s%n");
    CHECK_EQ_INT(det("DET 123 0 1 0.9 1 1 2 2\n", 0, &o), WFS_COPROC_KIND_OK);   /* "1" a label */
    CHECK_STR_EQ(o.label, "1");
    DET_BAD("DET 123 0 ge\x01r 0.9 1 1 2 2\n");                  /* control, DEL, high bytes */
    DET_BAD("DET 123 0 ge\x1br 0.9 1 1 2 2\n");
    DET_BAD("DET 123 0 ge\tr 0.9 1 1 2 2\n");
    DET_BAD("DET 123 0 ge\x7fr 0.9 1 1 2 2\n");
    DET_BAD("DET 123 0 ge\x80r 0.9 1 1 2 2\n");
    DET_BAD("DET 123 0 ge\xc3\xa9r 0.9 1 1 2 2\n");
    DET_BAD("DET 123 0 ge\rr 0.9 1 1 2 2\n");
    DET_BAD("DET 123 0 ge\nr 0.9 1 1 2 2\n");
    {
        static const char nul[] = "DET 123 0 ge\0ar 0.9 1 1 2 2\n";
        CHECK(det_bad_n(nul, sizeof nul - 1, 0, W, H));
    }
}

static void test_det_conf_and_box(void) {
    DET_BAD("DET 123 0 a nan 1 1 2 2\n");
    DET_BAD("DET 123 0 a NaN 1 1 2 2\n");
    DET_BAD("DET 123 0 a inf 1 1 2 2\n");
    DET_BAD("DET 123 0 a -inf 1 1 2 2\n");
    DET_BAD("DET 123 0 a Infinity 1 1 2 2\n");
    DET_BAD("DET 123 0 a 1e309 1 1 2 2\n");
    DET_BAD("DET 123 0 a -1e309 1 1 2 2\n");
    DET_BAD("DET 123 0 a 0x1p-1 1 1 2 2\n");                    /* hex float */
    DET_BAD("DET 123 0 a 0,5 1 1 2 2\n");
    DET_BAD("DET 123 0 a 0.5.5 1 1 2 2\n");
    DET_BAD("DET 123 0 a 1e 1 1 2 2\n");
    DET_BAD("DET 123 0 a . 1 1 2 2\n");
    DET_BAD("DET 123 0 a - 1 1 2 2\n");
    DET_BAD("DET 123 0 a 0.5abc 1 1 2 2\n");
    DET_BAD("DET 123 0 a true 1 1 2 2\n");
    DET_BAD("DET 123 0 a 0.99999999999999999999999 1 1 2 2\n");   /* 25 characters */
    /* x0 < x1 <= w and y0 < y1 <= h */
    DET_BAD("DET 123 0 a 0.5 5 5 5 9\n");                       /* zero width */
    DET_BAD("DET 123 0 a 0.5 5 5 9 5\n");                       /* zero height */
    DET_BAD("DET 123 0 a 0.5 6 5 5 9\n");                       /* x0 > x1 */
    DET_BAD("DET 123 0 a 0.5 5 6 9 5\n");                       /* y0 > y1 */
    DET_BAD("DET 123 0 a 0.5 0 0 0 0\n");
    DET_BAD("DET 123 0 a 0.5 0 0 641 480\n");                   /* x1 = w + 1 */
    DET_BAD("DET 123 0 a 0.5 0 0 640 481\n");                   /* y1 = h + 1 */
    DET_BAD("DET 123 0 a 0.5 640 0 641 1\n");
    DET_BAD("DET 123 0 a 0.5 640 0 640 1\n");                   /* x0 = w: empty and outside */
    DET_BAD("DET 123 0 a 0.5 0 480 1 480\n");
    DET_BAD("DET 123 0 a 0.5 -1 0 5 5\n");                      /* negative */
    DET_BAD("DET 123 0 a 0.5 0 -1 5 5\n");
    DET_BAD("DET 123 0 a 0.5 0 0 -1 5\n");
    DET_BAD("DET 123 0 a 0.5 0 0 5 -1\n");
    DET_BAD("DET 123 0 a 0.5 00 0 5 5\n");                      /* not canonical decimals */
    DET_BAD("DET 123 0 a 0.5 0 0 05 5\n");
    DET_BAD("DET 123 0 a 0.5 +1 0 5 5\n");
    DET_BAD("DET 123 0 a 0.5 1.0 0 5 5\n");
    DET_BAD("DET 123 0 a 0.5 1e0 0 5 5\n");
    DET_BAD("DET 123 0 a 0.5 0x1 0 5 5\n");
    DET_BAD("DET 123 0 a 0.5 1 0 5 5.5\n");
    DET_BAD("DET 123 0 a 0.5 1 0 5 five\n");
    DET_BAD("DET 123 0 a 0.5 1 0 5 4294967301\n");              /* 5 + 2^32 must not wrap to 5 */
    DET_BAD("DET 123 0 a 0.5 4294967297 0 5 5\n");              /* 1 + 2^32 */
    DET_BAD("DET 123 0 a 0.5 0 0 999999999 5\n");               /* nine digits, far too big */
    DET_BAD("DET 123 0 a 0.5 0 0 1000000000 5\n");              /* ten digits */
}

int main(void) {
    test_head_refusals();
    test_det_refusals();
    test_det_label();
    test_det_conf_and_box();
    return UT_DONE();
}
