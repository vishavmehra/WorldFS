// SOURCES:
/* tests/contracts/c_version_reject.c -- PROTECTED contract test (docs/testing.md 3, CLAUDE.md 4.5).
 * Add-only: never delete, skip or loosen a check.
 *
 * A reader that maps a scene block with the wrong version refuses it and reports unhealthy
 * (technical-doc 3.4): it logs once, and looks again only once per WFS_SCENE_RETRY_MS. It must
 * not copy a block whose version is wrong, because that layout may be smaller than ours.
 * The same rule holds for message headers (ipc.h). */
#include <string.h>

#include "ipc.h"
#include "seqlock.h"
#include "ut.h"

#define MS(x) ((uint64_t)(x) * 1000000ull)

static wfs_scene_t g_block, g_dst;

static int dst_untouched(void) {
    const unsigned char *b = (const unsigned char *)&g_dst;
    for (size_t i = 0; i < sizeof g_dst; i++) {
        if (b[i] != 0xA5) {
            return 0;
        }
    }
    return 1;
}

static void make_block(uint32_t version) {
    memset(&g_block, 0, sizeof g_block);
    g_block.version = version;
    g_block.seq = 0;
    g_block.t_frame_ns = 123456789ull;
    g_block.n_objects = 3;
    g_block.n_places = 2;
    for (uint32_t i = 0; i < 3; i++) {
        g_block.objects[i].id = 100 + i;
        g_block.objects[i].pose.p[0] = 0.25 * (i + 1);
        g_block.objects[i].mass_kg = 0.5 + i;
    }
    g_block.places[0].id = 1;
    g_block.places[1].id = 2;
}

int main(void) {
    wfs_scene_gate_t g;
    int log_now = -1;

    /* a: a block with the next version, and a destination that must stay untouched. */
    make_block(WFS_SCENE_VERSION + 1);
    memset(&g_dst, 0xA5, sizeof g_dst);
    wfs_seqlock_init_gate(&g);

    /* b: first look at t = 0: refused, logged, unhealthy, dst untouched. */
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_block, &g_dst, MS(0), &log_now),
                 WFS_SEQLOCK_EVERSION);
    CHECK_EQ_INT(log_now, 1);
    CHECK_EQ_INT(g.healthy, 0);
    CHECK_EQ_INT(g.seen_version, WFS_SCENE_VERSION + 1);
    CHECK(dst_untouched());

    /* c: t = 0.5 s: still refused, and the log line is not repeated. */
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_block, &g_dst, MS(500), &log_now),
                 WFS_SEQLOCK_EVERSION);
    CHECK_EQ_INT(log_now, 0);
    CHECK_EQ_INT(g.healthy, 0);
    CHECK(dst_untouched());

    /* d: the writer fixes the version at t = 0.6 s. A read at t = 0.9 s must not even look. */
    g_block.version = WFS_SCENE_VERSION;
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_block, &g_dst, MS(900), &log_now),
                 WFS_SEQLOCK_EVERSION);
    CHECK_EQ_INT(log_now, 0);
    CHECK_EQ_INT(g.healthy, 0);
    CHECK(dst_untouched());

    /* e: t = 1.0 s: the retry is due; the block is read and healthy. */
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_block, &g_dst, MS(1000), &log_now), 0);
    CHECK_EQ_INT(log_now, 0);
    CHECK_EQ_INT(g.healthy, 1);
    CHECK_EQ_INT(g_dst.version, WFS_SCENE_VERSION);
    CHECK_EQ_INT(g_dst.n_objects, 3);
    CHECK_EQ_INT(g_dst.n_places, 2);
    CHECK_EQ_INT(g_dst.t_frame_ns, 123456789ll);
    CHECK_EQ_INT(memcmp(g_dst.objects, g_block.objects, 3 * sizeof g_block.objects[0]), 0);

    /* f: the version goes wrong again at t = 1.2 s: a new episode, so it logs again. */
    g_block.version = WFS_SCENE_VERSION + 1;
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_block, &g_dst, MS(1200), &log_now),
                 WFS_SEQLOCK_EVERSION);
    CHECK_EQ_INT(log_now, 1);
    CHECK_EQ_INT(g.healthy, 0);
    CHECK_EQ_INT(g.seen_version, WFS_SCENE_VERSION + 1);

    /* g: an all-zero block, no writer yet (version 0), is refused too. */
    wfs_seqlock_init_gate(&g);
    memset(&g_block, 0, sizeof g_block);
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_block, &g_dst, MS(2000), &log_now),
                 WFS_SEQLOCK_EVERSION);
    CHECK_EQ_INT(g.healthy, 0);
    CHECK_EQ_INT(g.seen_version, 0);

    /* h: message headers carry a version as well; a wrong one is not accepted. */
    wfs_msg_hdr_t h;
    wfs_hdr_init(&h, WFS_MSG_JUDGE_REQ, 7);
    CHECK(wfs_hdr_ok(&h, WFS_MSG_JUDGE_REQ));
    h.version = (uint16_t)(h.version + 1);
    CHECK(!wfs_hdr_ok(&h, WFS_MSG_JUDGE_REQ));

    return UT_DONE();
}
