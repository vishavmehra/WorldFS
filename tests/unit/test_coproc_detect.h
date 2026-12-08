/* tests/unit/test_coproc_detect.h -- what the DETECT tests share: the golden lines, the id and
 * frame they are written for, and BAD-with-zeroed-output checks. Included by
 * test_coproc_detect.c, test_coproc_detect_hostile.c and test_coproc_detect_fuzz.c. */
#ifndef WFS_TEST_COPROC_DETECT_H
#define WFS_TEST_COPROC_DETECT_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/coproc_proto.h"
#include "ut.h"

#define GOLDEN_DETECT_REQ      "DETECT 123 640 480 1234\n"
#define GOLDEN_DETECT_REQ_MIN  "DETECT 0 1 1 1\n"
#define GOLDEN_DETECT_REQ_MAX  "DETECT 999999999 4096 4096 1048576\n"
#define GOLDEN_DETS_3          "DETS 123 3\n"
#define GOLDEN_DETS_0          "DETS 123 0\n"
#define GOLDEN_DETS_16         "DETS 123 16\n"
#define GOLDEN_NONE            "NONE 123\n"
#define GOLDEN_ERR             "ERR model unavailable\n"
#define GOLDEN_DET_GEAR        "DET 123 0 gear 0.91 120 80 220 190\n"
#define GOLDEN_DET_BRACKET     "DET 123 1 bracket 0.88 300 200 360 280\n"
#define GOLDEN_DET_APPLE       "DET 123 2 apple 0.93 400 300 438 338\n"
#define GOLDEN_DET_VIAL        "DET 123 3 vial 0 0 0 1 1\n"
#define GOLDEN_DET_BEARING     "DET 123 15 ball-bearing 1 600 400 640 480\n"

#define ID 123u
#define W 640
#define H 480

static inline int head(const char *s, wfs_coproc_dets_t *o) {
    return coproc_parse_dets_head(s, strlen(s), ID, o);
}

static inline int det(const char *s, uint32_t i, wfs_coproc_det_t *o) {
    return coproc_parse_det_line(s, strlen(s), ID, i, W, H, o);
}

/* BAD, and the output left zeroed (it is filled with 0xAB first, so "untouched" cannot pass). */
static inline int head_bad_n(const char *s, size_t n) {
    static const wfs_coproc_dets_t zero;
    wfs_coproc_dets_t o;

    memset(&o, 0xAB, sizeof o);
    return coproc_parse_dets_head(s, n, ID, &o) == WFS_COPROC_KIND_BAD
           && memcmp(&o, &zero, sizeof o) == 0;
}

static inline int det_bad_n(const char *s, size_t n, uint32_t i, int w, int h) {
    static const wfs_coproc_det_t zero;
    wfs_coproc_det_t o;

    memset(&o, 0xAB, sizeof o);
    return coproc_parse_det_line(s, n, ID, i, w, h, &o) == WFS_COPROC_KIND_BAD
           && memcmp(&o, &zero, sizeof o) == 0;
}

#define HEAD_BAD(s) do { UT_CHECKS++; if (!head_bad_n((s), strlen(s))) { UT_FAIL_HEAD(); \
    fprintf(stderr, "expected BAD head: %s\n", #s); } } while (0)
#define DET_BAD(s) do { UT_CHECKS++; if (!det_bad_n((s), strlen(s), 0, W, H)) { UT_FAIL_HEAD(); \
    fprintf(stderr, "expected BAD det (i=0, 640x480): %s\n", #s); } } while (0)
#define DET_BAD_I(s, i) do { UT_CHECKS++; if (!det_bad_n((s), strlen(s), (i), W, H)) { \
    UT_FAIL_HEAD(); fprintf(stderr, "expected BAD det (i=%d): %s\n", (int)(i), #s); } } while (0)
#define DET_BAD_WH(s, w, h) do { UT_CHECKS++; if (!det_bad_n((s), strlen(s), 0, (w), (h))) { \
    UT_FAIL_HEAD(); fprintf(stderr, "expected BAD det (%dx%d): %s\n", (w), (h), #s); } } while (0)

#endif /* WFS_TEST_COPROC_DETECT_H */
