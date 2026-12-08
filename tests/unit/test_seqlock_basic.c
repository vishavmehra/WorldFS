// SOURCES:
/* tests/unit/test_seqlock_basic.c -- single-thread behaviour of the scene sequence lock. */
#include <string.h>

#include "seqlock.h"
#include "ut.h"

static wfs_scene_t g_shared;   /* stands in for the mapped block */
static wfs_scene_t g_src, g_dst;

static void test_roundtrip(void) {
    memset(&g_shared, 0, sizeof g_shared);
    memset(&g_src, 0, sizeof g_src);
    g_src.version = WFS_SCENE_VERSION;
    g_src.t_frame_ns = 123456789ULL;
    g_src.n_objects = 2;
    g_src.objects[1].id = 77;
    g_src.objects[1].pose.p[2] = 0.25;
    g_src.seq = 99;   /* must NOT reach the shared block: only begin/end own seq */

    wfs_seqlock_write_scene(&g_shared, &g_src);
    CHECK_EQ_INT(g_shared.seq, 2);
    CHECK_EQ_INT(g_shared.version, WFS_SCENE_VERSION);
    CHECK_EQ_INT(g_shared.objects[1].id, 77);

    memset(&g_dst, 0xAB, sizeof g_dst);
    CHECK_EQ_INT(wfs_seqlock_read_scene(&g_shared, &g_dst), 0);
    CHECK_EQ_INT(g_dst.seq, 2);
    CHECK_EQ_INT(g_dst.t_frame_ns, 123456789LL);
    CHECK_EQ_INT(g_dst.n_objects, 2);
    CHECK_EQ_INT(g_dst.objects[1].id, 77);
    CHECK_NEAR(g_dst.objects[1].pose.p[2], 0.25, 0.0);

    wfs_seqlock_write_scene(&g_shared, &g_src);
    CHECK_EQ_INT(g_shared.seq, 4);   /* two steps per publish */
}

static void test_writer_in_progress(void) {
    wfs_seqlock_write_begin(&g_shared.seq);
    CHECK_EQ_INT(g_shared.seq & 1u, 1);
    /* A stuck writer must not hang the reader: bounded retries, then -1. */
    CHECK_EQ_INT(wfs_seqlock_read_scene(&g_shared, &g_dst), -1);
    wfs_seqlock_write_end(&g_shared.seq);
    CHECK_EQ_INT(g_shared.seq & 1u, 0);
    CHECK_EQ_INT(wfs_seqlock_read_scene(&g_shared, &g_dst), 0);
}

static void test_wraparound(void) {
    g_shared.seq = 0xFFFFFFFEu;
    wfs_seqlock_write_scene(&g_shared, &g_src);
    CHECK_EQ_INT(g_shared.seq, 0);   /* odd 0xFFFFFFFF, then even 0 */
    CHECK_EQ_INT(wfs_seqlock_read_scene(&g_shared, &g_dst), 0);
}

int main(void) {
    test_roundtrip();
    test_writer_in_progress();
    test_wraparound();
    return UT_DONE();
}
