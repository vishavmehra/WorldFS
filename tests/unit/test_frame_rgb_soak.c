// SOURCES: qnx/eyes/frame_rgb.c qnx/eyes/plane_ray.c qnx/eyes/framerec.c qnx/eyes/sanitize.c
// SOURCES: qnx/common/math3d.c
/* tests/unit/test_frame_rgb_soak.c -- boxes to desk detections: bad arguments, and a soak.
 *
 * Every argument error with the exact code it must give, the stats zeroed and the output left
 * alone; then a seeded random soak that checks the invariants no case list can: the counters
 * always add up, nothing is written past the maximum, every written field is in range, the input
 * order is kept, and the same call twice gives the same bytes. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rgb_rec.h"
#include "ut.h"

static void test_argument_errors(void) {
    named_cam_t nc[5];
    cams(nc);
    framerec_t rec, depth;
    CHECK_EQ_INT(make_rec(&nc[0].cam, 0, &rec), FRAMEREC_OK);
    CHECK_EQ_INT(make_rec(&nc[0].cam, 1, &depth), FRAMEREC_OK);
    const wfs_coproc_det_t b = mkbox("b", 0.9, 290, 300, 350, 390);
    wfs_detection_t out[2], canary[2];
    memset(out, 0xCD, sizeof out);
    memcpy(canary, out, sizeof out);
    frame_rgb_stats_t st;
    const double nan = NAN;
    framerec_t bad;

#define REFUSED(code, call) do { \
        memset(&st, 0xFF, sizeof st); \
        CHECK_EQ_INT((call), (code)); \
        CHECK_EQ_INT(st.n_boxes + st.n_kept + st.n_drop_bad_box + st.n_drop_over_max, 0); \
        CHECK(memcmp(out, canary, sizeof out) == 0); \
    } while (0)
#define DET(r, z, desk, boxes, n, o, mx) frame_rgb_detect(r, z, desk, boxes, n, o, mx, &st)

    REFUSED(FRAME_RGB_ERR_ARGS, DET(NULL, 0.0, &BIG_DESK, &b, 1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, NULL, &b, 1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &BIG_DESK, NULL, 1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &BIG_DESK, &b, 1, NULL, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &BIG_DESK, &b, -1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &BIG_DESK, &b, 1, out, -1));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, nan, &BIG_DESK, &b, 1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, INFINITY, &BIG_DESK, &b, 1, out, 2));
    const wfs_desk_rect_t inv_x = {1, -1, -1, 1}, inv_y = {-1, 1, 1, -1};
    const wfs_desk_rect_t nan_r = {-1, nan, 1, 1}, inf_r = {-1, -1, INFINITY, 1};
    const wfs_desk_rect_t inf_x0 = {-INFINITY, -1, 1, 1}, inf_y0 = {-1, -INFINITY, 1, 1};
    const wfs_desk_rect_t inf_y1 = {-1, -1, 1, INFINITY}, nan_x1 = {-1, -1, nan, 1};
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &inv_x, &b, 1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &inv_y, &b, 1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &nan_r, &b, 1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &inf_r, &b, 1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &inf_x0, &b, 1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &inf_y0, &b, 1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &inf_y1, &b, 1, out, 2));
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&rec, 0.0, &nan_x1, &b, 1, out, 2));
    /* A record this module cannot use, field by field. */
    bad = rec; bad.hdr.width = 0;
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&bad, 0.0, &BIG_DESK, &b, 1, out, 2));
    bad = rec; bad.hdr.height = 0;
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&bad, 0.0, &BIG_DESK, &b, 1, out, 2));
    bad = rec; bad.hdr.fx = 0.0f;
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&bad, 0.0, &BIG_DESK, &b, 1, out, 2));
    bad = rec; bad.hdr.fy = -1.0f;
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&bad, 0.0, &BIG_DESK, &b, 1, out, 2));
    bad = rec; bad.hdr.cx = (float)nan;
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&bad, 0.0, &BIG_DESK, &b, 1, out, 2));
    bad = rec; bad.hdr.cam_pose.p[2] = nan;
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&bad, 0.0, &BIG_DESK, &b, 1, out, 2));
    bad = rec; memset(bad.hdr.cam_pose.q, 0, sizeof bad.hdr.cam_pose.q);
    REFUSED(FRAME_RGB_ERR_ARGS, DET(&bad, 0.0, &BIG_DESK, &b, 1, out, 2));
    /* A record with depth is for the other path. */
    REFUSED(FRAME_RGB_ERR_DEPTH, DET(&depth, 0.0, &BIG_DESK, &b, 1, out, 2));
    CHECK_EQ_INT(frame_has_depth(&depth), 1);
    /* An empty list is not an error, and stats are optional. */
    CHECK_EQ_INT(frame_rgb_detect(&rec, 0.0, &BIG_DESK, NULL, 0, NULL, 0, NULL), 0);
#undef REFUSED
#undef DET
}

static uint32_t g_rng = 0x2545F491u;
static uint32_t rnd(void) {
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}
static int rint_(int lo, int hi) { return lo + (int)(rnd() % (uint32_t)(hi - lo + 1)); }

static void test_soak(void) {
    named_cam_t nc[5];
    cams(nc);
    framerec_t recs[5];
    for (int i = 0; i < 5; i++) {
        CHECK_EQ_INT(make_rec(&nc[i].cam, 0, &recs[i]), FRAMEREC_OK);
    }
    static const double z0s[5] = {-0.10, 0.0, 0.03, 0.20, 0.50};
    static const double confs[8] = {NAN, -1.0, 0.3, 0.5, 0.9, 1.0, 1.5, INFINITY};
    uint32_t total[R_N] = {0};
    for (int it = 0; it < 4000; it++) {
        const framerec_t *rec = &recs[rnd() % 5];
        const double z0 = z0s[rnd() % 5];
        wfs_desk_rect_t desk = {-2, -2, 2, 2};
        if (rnd() % 2) {
            desk = (wfs_desk_rect_t){0.1 * rint_(0, 5), -0.1 * rint_(0, 4), 0.2 + 0.1 * rint_(0, 6),
                                     0.1 * rint_(0, 4)};
            desk.y1 = fmax(desk.y1, desk.y0);
            desk.x1 = fmax(desk.x1, desk.x0);
        }
        const int n = rint_(0, 12), mx = rint_(0, 8);
        wfs_coproc_det_t boxes[12];
        for (int i = 0; i < n; i++) {
            char name[8];
            snprintf(name, sizeof name, "B%02d", i);          /* upper case in, lower case out */
            const int x0 = rint_(-3, 560), y0 = rint_(-3, 400);
            const int wd = rint_(1, 120), ht = rint_(1, 120);
            boxes[i] = mkbox(name, confs[rnd() % 8], x0, y0, x0 + wd, y0 + ht);
            if (rnd() % 16 == 0) {
                boxes[i].x1 = boxes[i].x0 - rint_(0, 2);          /* not a box */
            } else if (rnd() % 8 == 0) {
                boxes[i].y1 = 480;                                /* reaches the last row */
                boxes[i].y0 = 480 - ht;
            }
        }
        wfs_detection_t o1[8], o2[8];
        frame_rgb_stats_t s1, s2;
        memset(o1, 0xCD, sizeof o1);
        memset(o2, 0xCD, sizeof o2);
        const int rc = frame_rgb_detect(rec, z0, &desk, boxes, n, o1, mx, &s1);
        CHECK_EQ_INT(frame_rgb_detect(rec, z0, &desk, boxes, n, o2, mx, &s2), rc);
        CHECK(rc >= 0 && rc <= mx && rc <= n);
        CHECK_EQ_INT(s1.n_kept, rc);
        CHECK_EQ_INT(s1.n_boxes, n);
        CHECK(sum_ok(&s1));
        CHECK(s1.n_side_clipped <= s1.n_kept);
        CHECK(memcmp(&s1, &s2, sizeof s1) == 0);                  /* no state between calls */
        CHECK(memcmp(o1, o2, sizeof o1) == 0);
        wfs_detection_t canary[8];
        memset(canary, 0xCD, sizeof canary);
        CHECK(memcmp(&o1[rc], &canary[rc], (size_t)(8 - rc) * sizeof o1[0]) == 0);
        int prev = -1;
        for (int i = 0; i < rc; i++) {
            const wfs_detection_t *d = &o1[i];
            CHECK(isfinite(d->centre[0]) && isfinite(d->centre[1]) && isfinite(d->size[0]));
            CHECK(d->centre[0] >= desk.x0 && d->centre[0] <= desk.x1);
            CHECK(d->centre[1] >= desk.y0 && d->centre[1] <= desk.y1);
            CHECK_NEAR(d->centre[2], z0, 0.0);
            CHECK(d->size[0] > 0.0 && d->size[0] == d->size[1] && d->size[2] == 0.0);
            CHECK_EQ_INT(d->height_unknown, 1);
            CHECK_EQ_INT(d->shape, SHAPE_BOX);
            CHECK(d->confidence >= (float)WFS_LABEL_CONF_MIN && d->confidence <= 1.0f);
            CHECK(d->label[WFS_CLASS_LEN - 1] == '\0' && d->label[0] == 'b');
            for (const char *ch = d->label; *ch != '\0'; ch++) {
                CHECK((*ch >= 'a' && *ch <= 'z') || (*ch >= '0' && *ch <= '9') || *ch == '-');
            }
            CHECK(d->color_rgb[0] == 0 && d->color_rgb[1] == 0 && d->color_rgb[2] == 0);
            const int idx = d->label[1] * 10 + d->label[2] - 11 * '0';
            CHECK(idx > prev && idx < n);                         /* the input order is kept */
            prev = idx;
        }
        for (int r = 0; r < R_N; r++) {
            total[r] += cnt(&s1, r);
        }
    }
    /* The soak is not vacuous: every outcome happened. */
    for (int r = 0; r < R_N; r++) {
        CHECK(total[r] > 20);
    }
    printf("  soak: kept %u, bad %u, low %u, below %u, parallel %u, behind %u, clip %u, "
           "outside %u, over max %u\n", total[R_KEPT], total[R_BAD], total[R_LOW], total[R_BELOW],
           total[R_PAR], total[R_BEHIND], total[R_CLIP], total[R_OUT], total[R_OVER]);
}

int main(void) {
    test_argument_errors();
    test_soak();
    return UT_DONE();
}
