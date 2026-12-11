/* qnx/eyes/handpub.c -- the hand verdict of each depth frame into the hand block (pure; see
 * handpub.h). */
#include <stddef.h>

#include "handpub.h"

/* Static: about 1.8 MB (hand.h). */
static wfs_hand_t g_hand;
static wfs_hand_block_t *g_block;
static eyes_person_fn g_fn;
static void *g_user;

/* The detector that ships: background difference on depth (hand.c), the arm left out by the
 * capsules of the arm's joint angles. */
static int builtin(void *user, const wfs_frame_in_t *in, uint32_t *px) {
    (void)user;
    wfs_capsule_t caps[WFS_FRAME_ARM_NCAPS];
    wfs_hand_in_t hin = { in->depth_mm, in->w, in->h, in->k, in->cam_to_bench, NULL, 0 };
    if (in->arm_q != NULL) {
        hin.ncaps = frame_arm_capsules(in->arm_q, caps, WFS_FRAME_ARM_NCAPS);
        hin.caps = caps;
    }
    wfs_hand_stats_t st;
    int r = hand_observe(&g_hand, &hin, &st);
    if (px != NULL) *px = st.px_max;
    return r;
}

void eyes_hand_attach(wfs_hand_block_t *b) {
    g_block = b;
}

void eyes_person_use(eyes_person_fn fn, void *user) {
    g_fn = fn;
    g_user = user;
}

void eyes_hand_frame(const wfs_frame_in_t *in, uint64_t t_ns) {
    if (g_block == NULL || in == NULL || in->depth_mm == NULL) return;
    uint32_t px = 0;
    int r = g_fn != NULL ? g_fn(g_user, in, &px) : builtin(NULL, in, &px);
    if (r >= 0) wfs_hand_publish(g_block, t_ns, r, px);
}
