// SOURCES: qnx/eyes/coproc_client.c qnx/eyes/detect.c qnx/eyes/coproc_detect.c qnx/eyes/coproc_common.c qnx/eyes/coproc_label.c qnx/eyes/sockline.c
/* tests/unit/test_eyes_coproc_io.c -- the two exchanges wfs-eyes has with the coprocessor, over
 * the scripted socket of eyes_sock_script.h: LABEL's round trip (coproc_client.c) and DETECT
 * (detect.c). The reply is text from another machine: a short, over-long, mismatched or
 * half-sent reply must end the exchange with -1 or NONE and never hand back a half-filled box. */
#include <stdint.h>
#include <string.h>

#include "eyes_sock_script.h"
#include "../../qnx/eyes/eyes.h"
#include "ut.h"

#define ID 123u

static void script_str(const char *s) {
    script_net_script(s, strlen(s));
}

static void test_roundtrip(void) {
    char reply[64];
    script_net_reset();
    script_str("OK 5 gear 0.9 0 -\nrest");
    uint64_t t0 = g_net.now_ns;
    int n = eyes_coproc_roundtrip(7, "LABEL 5\nPNG", 11, reply, sizeof reply - 1);
    CHECK_EQ_INT(n, 17);
    reply[n] = '\0';
    CHECK_STR_EQ(reply, "OK 5 gear 0.9 0 -");
    CHECK_EQ_INT((long long)g_net.out_len, 11);
    CHECK(memcmp(g_net.out, "LABEL 5\nPNG", 11) == 0);
    CHECK_EQ_INT((long long)(g_net.last_deadline_ns - t0), (long long)WFS_COPROC_TIMEOUT_MS * 1000000LL);
    CHECK_EQ_INT((long long)g_net.in_pos, 18);              /* nothing after the line end is eaten */

    script_str("this line is far too long\n");
    CHECK_EQ_INT(eyes_coproc_roundtrip(7, "x", 1, reply, 8), -1);
    script_str("no newline before the end");
    CHECK_EQ_INT(eyes_coproc_roundtrip(7, "x", 1, reply, 60), -1);
    script_net_script(NULL, 0);
    CHECK_EQ_INT(eyes_coproc_roundtrip(7, "x", 1, reply, 60), -1);   /* silent peer: the deadline */
    script_str("OK\n");
    g_net.send_fails = 1;
    CHECK_EQ_INT(eyes_coproc_roundtrip(7, "x", 1, reply, 60), -1);
    CHECK_EQ_INT((long long)g_net.in_pos, 0);               /* a failed send reads nothing */
}

static void test_connect(void) {
    script_net_reset();
    uint64_t t0 = g_net.now_ns;
    CHECK_EQ_INT(eyes_coproc_connect("10.0.2.2", 47004), 7);
    CHECK_EQ_INT((long long)(g_net.connect_deadline_ns - t0),
                 (long long)WFS_EYES_CONNECT_TIMEOUT_MS * 1000000LL);
    g_net.connect_fd = -1;
    CHECK_EQ_INT(eyes_coproc_connect("10.0.2.2", 47004), -1);
}

static eyes_frame_t g_frame;
static uint8_t g_jpeg[1234];
static wfs_coproc_det_t g_dets[WFS_COPROC_DET_MAX];

static void frame_reset(void) {
    memset(&g_frame, 0, sizeof g_frame);
    memset(g_jpeg, 0xAB, sizeof g_jpeg);
    g_frame.rec.hdr.width = 640;
    g_frame.rec.hdr.height = 480;
    g_frame.jpeg = g_jpeg;
    g_frame.jpeg_len = sizeof g_jpeg;
    memset(g_dets, 0x55, sizeof g_dets);
}

static void test_detect_answer(void) {
    int n = -1;
    script_net_reset();
    frame_reset();
    script_str("DETS 123 2\n"
               "DET 123 0 gear 0.91 120 80 220 190\n"
               "DET 123 1 bracket 0.88 300 200 360 280\n");
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_ANSWER);
    CHECK_EQ_INT(n, 2);
    CHECK_STR_EQ(g_dets[0].label, "gear");
    CHECK_EQ_INT(g_dets[0].x0, 120);
    CHECK_EQ_INT(g_dets[1].x1, 360);
    CHECK_EQ_INT(g_dets[1].y1, 280);
    /* the request line, then the JPEG exactly as received */
    const char *line = "DETECT 123 640 480 1234\n";
    CHECK_EQ_INT((long long)g_net.out_len, (long long)(strlen(line) + sizeof g_jpeg));
    CHECK(memcmp(g_net.out, line, strlen(line)) == 0);
    CHECK(memcmp(g_net.out + strlen(line), g_jpeg, sizeof g_jpeg) == 0);

    script_str("DETS 123 0\n");                              /* an answer: nothing there */
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_ANSWER);
    CHECK_EQ_INT(n, 0);
}

static void test_detect_none_and_failures(void) {
    int n = -1;
    script_net_reset();
    frame_reset();
    script_str("NONE 123\n");
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_NONE);
    CHECK_EQ_INT(n, 0);

    script_str("ERR model unavailable\n");
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_FAIL);
    script_str("DETS 124 0\n");                              /* another request's answer */
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_FAIL);
    script_net_script(NULL, 0);                                /* nothing comes before the deadline */
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_FAIL);
    script_str("DETS 123 3\nDET 123 0 gear 0.91 120 80 220 190\n");   /* two lines missing */
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_FAIL);
    CHECK_EQ_INT(n, 0);
    for (int i = 0; i < 3; i++) CHECK_EQ_INT(g_dets[i].kind, 0);   /* nothing half-filled is left */
}

static void test_detect_one_bad_line_drops_all(void) {
    int n = -1;
    script_net_reset();
    frame_reset();
    script_str("DETS 123 2\n"
               "DET 123 0 gear 0.91 120 80 220 190\n"
               "DET 123 1 bracket 0.88 300 200 360 999\n");     /* y1 beyond the frame */
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_FAIL);
    CHECK_EQ_INT(n, 0);
    CHECK_EQ_INT(g_dets[0].kind, 0);                          /* the good box is dropped too */
    CHECK_EQ_INT(g_dets[0].x0, 0);

    /* a head that promises more boxes than the caller has room for */
    script_str("DETS 123 3\n");
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, 2, &n), EYES_DETECT_FAIL);
    /* an over-long line is not read to its end */
    char big[WFS_COPROC_REPLY_MAX + 40];
    memset(big, 'a', sizeof big);
    big[sizeof big - 1] = '\n';
    script_net_script(big, sizeof big);
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_FAIL);
}

static void test_detect_unsendable(void) {
    int n = -1;
    script_net_reset();
    frame_reset();
    g_frame.jpeg = NULL;
    script_str("NONE 123\n");
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_FAIL);
    CHECK_EQ_INT((long long)g_net.out_len, 0);                /* nothing was sent */
    frame_reset();
    g_net.send_fails = 1;
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_FAIL);
    frame_reset();
    g_net.send_fails = 0;
    g_frame.rec.hdr.width = 0;                                /* a frame the protocol cannot carry */
    CHECK_EQ_INT(eyes_coproc_detect(7, ID, &g_frame, g_dets, WFS_COPROC_DET_MAX, &n), EYES_DETECT_FAIL);
}

int main(void) {
    test_roundtrip();
    test_connect();
    test_detect_answer();
    test_detect_none_and_failures();
    test_detect_one_bad_line_drops_all();
    test_detect_unsendable();
    return UT_DONE();
}
