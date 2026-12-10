// SOURCES: qnx/eyes/intake.c qnx/eyes/intake_colour.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c qnx/eyes/framerec.c qnx/eyes/jpeg_enc.c qnx/eyes/jpeg_enc_tab.c qnx/eyes/sockline.c qnx/common/math3d.c
/* tests/unit/test_eyes_intake.c -- one camera record read off a socket (intake.c), through the
 * scripted socket of eyes_sock_script.h.
 *
 * What matters: the header is judged before any other byte is read (a lying length cannot make
 * the reader take more than the header from the stream), a short or damaged stream is -1 so the
 * caller closes and reconnects, a JPEG that does not decode costs the colour and not the frame,
 * and the deadlines are the ones config says. The records are built by rgb_rec.h, independently
 * of framerec.c, and parsed by the real parser. */
#include <stdint.h>
#include <string.h>

#include "eyes_sock_script.h"
#include "rgb_rec.h"
#include "../../qnx/eyes/eyes.h"
#include "../../qnx/eyes/jpeg_enc.h"
#include "ut.h"

static eyes_frame_t g_frame;
static cam_t g_cam;

static size_t record_len(int has_depth) {
    return FRAMEREC_HDR_BYTES + RGB_REC_COLOR_LEN + (has_depth ? RGB_REC_DEPTH_LEN : 0u);
}

/* Builds a record in g_recbuf (rgb_rec.h) with depth value mm in its first pixels. */
static size_t build(int has_depth, uint16_t mm) {
    framerec_t rec;
    CHECK_EQ_INT(make_rec_at(&g_cam, has_depth, 9, 5000000000ULL, &rec), FRAMEREC_OK);
    if (has_depth) {
        uint8_t *d = g_recbuf + FRAMEREC_HDR_BYTES + RGB_REC_COLOR_LEN;
        d[0] = (uint8_t)(mm & 0xFF);
        d[1] = (uint8_t)(mm >> 8);
    }
    return record_len(has_depth);
}

static void test_depth_record(void) {
    script_net_reset();
    size_t n = build(1, 1234);
    script_net_script(g_recbuf, n);
    g_net.step_ns = 1000;
    CHECK_EQ_INT(eyes_intake_read(3, &g_frame), 0);
    CHECK_EQ_INT(g_frame.rec.has_depth, 1);
    CHECK_EQ_INT(g_frame.rec.hdr.seq, 9);
    CHECK_EQ_INT(g_frame.rec.hdr.width, WFS_CAM_W);
    CHECK(g_frame.depth_mm != NULL);
    CHECK_EQ_INT(g_frame.depth_mm[0], 1234);
    CHECK_EQ_INT(g_frame.jpeg_len, RGB_REC_COLOR_LEN);
    /* the 16 filler JPEG bytes do not decode: no colour, but the frame stands */
    CHECK(g_frame.jpeg != NULL);
    CHECK(g_frame.rgb == NULL);
    CHECK_EQ_INT((long long)g_net.in_pos, (long long)n);       /* the whole record was consumed */
}

/* A record with no depth: the colour is all there is, so a picture that cannot be read refuses
 * the frame (intake_colour.h) instead of passing an empty one on. */
static void test_jpeg_only_record_needs_a_picture(void) {
    script_net_reset();
    size_t n = build(0, 0);
    script_net_script(g_recbuf, n);
    CHECK_EQ_INT(eyes_intake_read(3, &g_frame), -1);
    CHECK_EQ_INT((long long)g_net.in_pos, (long long)n);       /* it was read, then refused */
}

static uint8_t g_img[(size_t)WFS_CAM_W * WFS_CAM_H * 3u];
static uint8_t g_stream[FRAMEREC_MAX_RECORD_BYTES];

/* A real 640 x 480 JPEG in a record without depth: decoded, and the frame carries it. */
static void test_jpeg_only_record_with_picture(void) {
    script_net_reset();
    for (size_t i = 0; i < sizeof g_img; i += 3) {
        g_img[i] = 200; g_img[i + 1] = 100; g_img[i + 2] = 50;
    }
    framerec_t rec;
    CHECK_EQ_INT(make_rec_at(&g_cam, 0, 4, 7000000000ULL, &rec), FRAMEREC_OK);
    memcpy(g_stream, g_recbuf, FRAMEREC_HDR_BYTES);
    size_t jl = jpeg_encode(g_img, WFS_CAM_W, WFS_CAM_H, 3 * WFS_CAM_W, 80, 0,
                            g_stream + FRAMEREC_HDR_BYTES, sizeof g_stream - FRAMEREC_HDR_BYTES);
    CHECK(jl > 100);
    rec_put(g_stream + 24, (uint64_t)jl, 4);                   /* color_len */
    script_net_script(g_stream, FRAMEREC_HDR_BYTES + jl);
    CHECK_EQ_INT(eyes_intake_read(3, &g_frame), 0);
    CHECK_EQ_INT(g_frame.rec.has_depth, 0);
    CHECK(g_frame.depth_mm == NULL);                           /* a webcam sends no depth */
    CHECK_EQ_INT((long long)g_frame.jpeg_len, (long long)jl);
    CHECK(g_frame.rgb != NULL);
    if (g_frame.rgb != NULL) {
        CHECK(abs(g_frame.rgb[0] - 200) <= 8 && abs(g_frame.rgb[1] - 100) <= 8 &&
              abs(g_frame.rgb[2] - 50) <= 8);
    }
    CHECK_EQ_INT((long long)g_net.in_pos, (long long)(FRAMEREC_HDR_BYTES + jl));
}

static void test_deadline_is_one_for_the_record(void) {
    script_net_reset();
    size_t n = build(1, 1);
    script_net_script(g_recbuf, n);
    uint64_t t0 = g_net.now_ns;
    CHECK_EQ_INT(eyes_intake_read(3, &g_frame), 0);
    CHECK_EQ_INT((long long)(g_net.last_deadline_ns - t0),
                 (long long)WFS_EYES_FRAME_TIMEOUT_MS * 1000000LL);
}

static void test_short_stream(void) {
    script_net_reset();
    size_t n = build(1, 1);
    script_net_script(g_recbuf, n - 1);                          /* the last depth byte never comes */
    CHECK_EQ_INT(eyes_intake_read(3, &g_frame), -1);
    script_net_script(g_recbuf, FRAMEREC_HDR_BYTES - 1);         /* not even a whole header */
    CHECK_EQ_INT(eyes_intake_read(3, &g_frame), -1);
    script_net_script(NULL, 0);
    CHECK_EQ_INT(eyes_intake_read(3, &g_frame), -1);           /* closed */
}

static void test_bad_header_reads_nothing_more(void) {
    script_net_reset();
    size_t n = build(1, 1);
    g_recbuf[0] ^= 0xFF;                                       /* the magic */
    script_net_script(g_recbuf, n);
    CHECK_EQ_INT(eyes_intake_read(3, &g_frame), -1);
    CHECK_EQ_INT((long long)g_net.in_pos, (long long)FRAMEREC_HDR_BYTES);
    g_recbuf[0] ^= 0xFF;

    /* A colour length beyond the largest credible JPEG: refused from the header alone, so the
     * 1.5 MB buffers are never asked to take it. */
    rec_put(g_recbuf + 24, (uint64_t)FRAMEREC_MAX_JPEG_BYTES + 1u, 4);
    script_net_script(g_recbuf, n);
    CHECK_EQ_INT(eyes_intake_read(3, &g_frame), -1);
    CHECK_EQ_INT((long long)g_net.in_pos, (long long)FRAMEREC_HDR_BYTES);
}

static void test_connect_deadline(void) {
    script_net_reset();
    uint64_t t0 = g_net.now_ns;
    CHECK_EQ_INT(eyes_intake_connect("10.0.2.2", 47003), 7);
    CHECK_EQ_INT((long long)(g_net.connect_deadline_ns - t0),
                 (long long)WFS_EYES_CONNECT_TIMEOUT_MS * 1000000LL);
    g_net.connect_fd = -1;
    CHECK_EQ_INT(eyes_intake_connect("10.0.2.2", 47003), -1);
}

int main(void) {
    const double down[3] = { 0.0, 0.0, -1.0 };
    g_cam = make_cam(0.5, 0.0, 1.2, down, 0.0);
    test_depth_record();
    test_jpeg_only_record_needs_a_picture();
    test_jpeg_only_record_with_picture();
    test_deadline_is_one_for_the_record();
    test_short_stream();
    test_bad_header_reads_nothing_more();
    test_connect_deadline();
    return UT_DONE();
}
