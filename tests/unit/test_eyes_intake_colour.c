// SOURCES: qnx/eyes/intake_colour.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c
/* tests/unit/test_eyes_intake_colour.c -- SEC-89: the colour section is used only at the size the
 * frame header says, and never after a decode error. */
#include <string.h>

#include "../../qnx/eyes/intake_colour.h"
#include "jpeg_cases.gen.h"
#include "ut.h"

#define CASE_17X9 8                 /* "444_q85_17x9" in jpeg_cases.gen.h */
#define CANARY    0xA5

static uint8_t g_jpeg[65536];
static uint8_t g_rgb[17 * 9 * 3 + 16];
static jpeg_scratch_t g_s;

static size_t load(int idx) {
    return jc_unhex(JC_CASES[idx].jpeg_hex, g_jpeg, sizeof g_jpeg);
}

static int run(size_t n, uint32_t hw, uint32_t hh, int has_depth, const uint8_t **out) {
    memset(g_rgb, CANARY, sizeof g_rgb);
    *out = (const uint8_t *)1;                  /* must be overwritten, NULL or the picture */
    return eyes_colour_decode(g_jpeg, n, &g_s, g_rgb, sizeof g_rgb, hw, hh, has_depth, out);
}

static void test_matching_size_is_used(void) {
    const uint8_t *out;
    size_t n = load(CASE_17X9);
    CHECK_EQ_INT(JC_CASES[CASE_17X9].w, 17);
    CHECK_EQ_INT(run(n, 17, 9, 1, &out), EYES_COLOUR_RGB);
    CHECK(out == g_rgb);
    CHECK_EQ_INT(run(n, 17, 9, 0, &out), EYES_COLOUR_RGB);
    CHECK(out == g_rgb);
}

static void test_other_size_is_refused(void) {
    const uint8_t *out;
    size_t n = load(CASE_17X9);
    CHECK_EQ_INT(run(n, 18, 9, 1, &out), EYES_COLOUR_REFUSE);       /* width off by one */
    CHECK(out == NULL);
    CHECK_EQ_INT(run(n, 17, 8, 1, &out), EYES_COLOUR_REFUSE);       /* height off by one */
    CHECK(out == NULL);
    CHECK_EQ_INT(run(n, 9, 17, 0, &out), EYES_COLOUR_REFUSE);       /* swapped */
    CHECK(out == NULL);
    CHECK_EQ_INT(run(n, 0, 0, 1, &out), EYES_COLOUR_REFUSE);
    CHECK(out == NULL);
}

/* A JPEG cut short does not decode; its frame header still says its size. */
static void test_decode_error_gives_no_colour(void) {
    const uint8_t *out;
    size_t n = load(CASE_17X9);
    size_t cut = n / 2;
    CHECK_EQ_INT(run(cut, 17, 9, 1, &out), EYES_COLOUR_NONE);       /* size right, data gone */
    CHECK(out == NULL);
    CHECK_EQ_INT(run(cut, 18, 9, 1, &out), EYES_COLOUR_REFUSE);     /* size wrong: refused */
    CHECK(out == NULL);
    CHECK_EQ_INT(run(cut, 17, 9, 0, &out), EYES_COLOUR_NONE);
    CHECK(out == NULL);
}

/* The buffer is too small: the decoder refuses before writing; nothing of rgb is offered. */
static void test_small_buffer(void) {
    const uint8_t *out;
    size_t n = load(CASE_17X9);
    memset(g_rgb, CANARY, sizeof g_rgb);
    out = (const uint8_t *)1;
    CHECK_EQ_INT(eyes_colour_decode(g_jpeg, n, &g_s, g_rgb, 10, 17, 9, 1, &out), EYES_COLOUR_NONE);
    CHECK(out == NULL);
    CHECK_EQ_INT(g_rgb[0], CANARY);
}

static void test_not_a_jpeg(void) {
    const uint8_t *out;
    memset(g_jpeg, 0x41, sizeof g_jpeg);
    CHECK_EQ_INT(run(64, 17, 9, 1, &out), EYES_COLOUR_NONE);        /* depth does not need it */
    CHECK(out == NULL);
    CHECK_EQ_INT(run(64, 17, 9, 0, &out), EYES_COLOUR_REFUSE);      /* no depth: nothing to go on */
    CHECK(out == NULL);
    CHECK_EQ_INT(run(0, 17, 9, 0, &out), EYES_COLOUR_REFUSE);
    CHECK(out == NULL);
    CHECK_EQ_INT(run(0, 17, 9, 1, &out), EYES_COLOUR_NONE);
    CHECK(out == NULL);
}

static void test_bad_arguments(void) {
    CHECK_EQ_INT(eyes_colour_decode(g_jpeg, 4, &g_s, g_rgb, sizeof g_rgb, 17, 9, 1, NULL),
                 EYES_COLOUR_REFUSE);
    const uint8_t *out = (const uint8_t *)1;
    CHECK_EQ_INT(eyes_colour_decode(NULL, 0, &g_s, g_rgb, sizeof g_rgb, 17, 9, 0, &out),
                 EYES_COLOUR_REFUSE);
    CHECK(out == NULL);
}

int main(void) {
    test_matching_size_is_used();
    test_other_size_is_refused();
    test_decode_error_gives_no_colour();
    test_small_buffer();
    test_not_a_jpeg();
    test_bad_arguments();
    return UT_DONE();
}
