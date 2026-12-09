// SOURCES: qnx/tree/props_obj.c qnx/common/logring.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c
/* tests/unit/test_tree_image.c -- .image.jpg (feature C8): the gate on thumbnail bytes from another
 * process, and the read at an offset. Real JPEG files come from the decoder's own test set. */
#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "../../qnx/tree/props_obj.h"
#include "jpeg_cases.gen.h"
#include "ut.h"

/* SOI, a comment of pad bytes, a one-component baseline frame header of h x w, EOI. */
static size_t make(uint8_t *out, unsigned w, unsigned h, size_t pad) {
    size_t n = 0;

    out[n++] = 0xFF; out[n++] = 0xD8;
    if (pad > 0) {
        out[n++] = 0xFF; out[n++] = 0xFE;
        out[n++] = (uint8_t)((pad + 2) >> 8); out[n++] = (uint8_t)(pad + 2);
        memset(out + n, 'c', pad);
        n += pad;
    }
    out[n++] = 0xFF; out[n++] = 0xC0; out[n++] = 0x00; out[n++] = 0x0B; out[n++] = 8;
    out[n++] = (uint8_t)(h >> 8); out[n++] = (uint8_t)h;
    out[n++] = (uint8_t)(w >> 8); out[n++] = (uint8_t)w;
    out[n++] = 1; out[n++] = 1; out[n++] = 0x11; out[n++] = 0;
    out[n++] = 0xFF; out[n++] = 0xD9;
    return n;
}

static uint8_t g_buf[WFS_THUMB_MAX_BYTES + 64];

static void test_real_files(void) {
    uint8_t jpg[16384];
    int accepted = 0;

    for (int i = 0; i < JC_NCASES; i++) {
        size_t n = jc_unhex(JC_CASES[i].jpeg_hex, jpg, sizeof jpg);
        int want = (n <= WFS_THUMB_MAX_BYTES && JC_CASES[i].w <= WFS_THUMB_MAX_PX &&
                    JC_CASES[i].h <= WFS_THUMB_MAX_PX) ? 0 : EINVAL;

        if (props_check_image(jpg, n) != want) {
            fprintf(stderr, "case %s (%zu bytes)\n", JC_CASES[i].name, n);
        }
        CHECK_EQ_INT(props_check_image(jpg, n), want);
        accepted += (want == 0);
    }
    CHECK(accepted > 0);                                  /* the set holds files the gate takes */
}

static void test_bounds(void) {
    size_t n = make(g_buf, 128, 128, 0);

    CHECK_EQ_INT(props_check_image(g_buf, n), 0);                       /* the largest side */
    n = make(g_buf, 1, 1, 0);
    CHECK_EQ_INT(props_check_image(g_buf, n), 0);
    n = make(g_buf, 129, 64, 0);
    CHECK_EQ_INT(props_check_image(g_buf, n), EINVAL);                  /* too wide */
    n = make(g_buf, 64, 129, 0);
    CHECK_EQ_INT(props_check_image(g_buf, n), EINVAL);                  /* too tall */
    n = make(g_buf, 0, 64, 0);
    /* zero width: the decoder says so */
    CHECK_EQ_INT(props_check_image(g_buf, n), EINVAL);
    n = make(g_buf, 64, 0, 0);
    CHECK_EQ_INT(props_check_image(g_buf, n), EINVAL);

    /* Bytes: a file of exactly WFS_THUMB_MAX_BYTES passes, one more does not. The frame header
     * and markers take 17 bytes and the comment's own marker and length 4 more. */
    n = make(g_buf, 64, 64, WFS_THUMB_MAX_BYTES - 21);
    CHECK_EQ_INT(n, WFS_THUMB_MAX_BYTES);
    CHECK_EQ_INT(props_check_image(g_buf, n), 0);
    n = make(g_buf, 64, 64, WFS_THUMB_MAX_BYTES - 21 + 1);
    CHECK_EQ_INT(n, WFS_THUMB_MAX_BYTES + 1);
    CHECK_EQ_INT(props_check_image(g_buf, n), EINVAL);
}

static void test_not_a_jpeg(void) {
    size_t n = make(g_buf, 32, 32, 0);
    uint8_t png[16] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 0, 0, 0, 0xFF, 0xD9 };

    CHECK_EQ_INT(props_check_image(g_buf, n), 0);
    CHECK_EQ_INT(props_check_image(NULL, n), EINVAL);
    CHECK_EQ_INT(props_check_image(g_buf, 0), EINVAL);                  /* empty */
    CHECK_EQ_INT(props_check_image(g_buf, 3), EINVAL);
    /* PNG, though it ends FF D9 */
    CHECK_EQ_INT(props_check_image(png, sizeof png), EINVAL);

    CHECK_EQ_INT(props_check_image(g_buf, n - 1), EINVAL);              /* cut: no end marker */
    CHECK_EQ_INT(props_check_image(g_buf, n - 2), EINVAL);

    g_buf[0] = 0x00;                                                    /* no start marker */
    CHECK_EQ_INT(props_check_image(g_buf, n), EINVAL);
    n = make(g_buf, 32, 32, 0);
    g_buf[2] = 0xFF; g_buf[3] = 0xC2;                                   /* progressive frame */
    CHECK_EQ_INT(props_check_image(g_buf, n), EINVAL);
    n = make(g_buf, 32, 32, 0);
    g_buf[4 + 2] = 12;                                                  /* 12-bit samples */
    CHECK_EQ_INT(props_check_image(g_buf, n), EINVAL);
}

static void test_read(void) {
    uint8_t out[64];
    size_t n = make(g_buf, 32, 32, 0);

    CHECK_EQ_INT(props_read_image(g_buf, n, 0, out, sizeof out), n);    /* whole file in one read */
    CHECK(memcmp(out, g_buf, n) == 0);

    CHECK_EQ_INT(props_read_image(g_buf, n, 0, out, 5), 5);             /* cat reads in blocks */
    CHECK(memcmp(out, g_buf, 5) == 0);
    CHECK_EQ_INT(props_read_image(g_buf, n, 5, out, 4), 4);
    CHECK(memcmp(out, g_buf + 5, 4) == 0);
    CHECK_EQ_INT(props_read_image(g_buf, n, n - 2, out, 8), 2);         /* a short last read */
    CHECK(out[0] == 0xFF && out[1] == 0xD9);
    /* at the end: end of file */
    CHECK_EQ_INT(props_read_image(g_buf, n, n, out, 8), 0);
    CHECK_EQ_INT(props_read_image(g_buf, n, n + 1000, out, 8), 0);      /* past it */
    CHECK_EQ_INT(props_read_image(g_buf, n, UINT64_MAX, out, 8), 0);
    CHECK_EQ_INT(props_read_image(g_buf, n, 0, out, 0), 0);
    CHECK_EQ_INT(props_read_image(NULL, n, 0, out, 8), 0);
    CHECK_EQ_INT(props_read_image(g_buf, n, 0, NULL, 8), 0);
}

int main(void) {
    test_real_files();
    test_bounds();
    test_not_a_jpeg();
    test_read();
    return UT_DONE();
}
