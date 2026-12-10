// SOURCES: qnx/eyes/hand.c qnx/eyes/armmask.c
/* qnx/eyes/hand.c on synthetic depth: a flat bench 1.1 m below an overhead camera, things put on
 * it by rectangles of pixels. The renders of the real plant are tests/py/test_hand_renders.py. */
#include <math.h>
#include <stdlib.h>
#include "ut.h"
#include "../../qnx/eyes/hand.h"
#include "../../qnx/eyes/hand_block.h"

#define SQRT_HALF 0.70710678118654752

static wfs_hand_t st;
static uint16_t depth[WFS_CAM_W * WFS_CAM_H];

/* The plant's overhead camera: 0.32 0 1.1, straight down, image right = world -y. */
static wfs_hand_in_t input(const wfs_capsule_t *caps, int n) {
    double fy = (WFS_CAM_H / 2.0) / tan(27.5 * 3.14159265358979323846 / 180.0);
    wfs_hand_in_t in = { depth, WFS_CAM_W, WFS_CAM_H, { fy, fy, 319.5, 239.5 },
                         { { 0.32, 0.0, 1.1 }, { 0.0, SQRT_HALF, -SQRT_HALF, 0.0 } }, caps, n };
    return in;
}

static void bench(void) {
    for (int i = 0; i < WFS_CAM_W * WFS_CAM_H; i++) depth[i] = 1100;
}

static void box(int u0, int v0, int u1, int v1, uint16_t mm) {      /* [u0,u1) x [v0,v1) */
    for (int v = v0; v < v1; v++) for (int u = u0; u < u1; u++) depth[v * WFS_CAM_W + u] = mm;
}

static int look(const wfs_capsule_t *caps, int n, wfs_hand_stats_t *s) {
    wfs_hand_in_t in = input(caps, n);
    return hand_observe(&st, &in, s);
}

static void learn(void) {                /* a bench with nothing on it, past the warm-up */
    hand_init(&st);
    bench();
    for (int i = 0; i < WFS_HAND_WARMUP_FRAMES; i++) CHECK_EQ_INT(look(NULL, 0, NULL), -1);
}

static void test_empty_bench(void) {
    learn();
    wfs_hand_stats_t s;
    CHECK_EQ_INT(look(NULL, 0, &s), 0);
    CHECK_EQ_INT(s.fg_px, 0);
}

static void test_hand_from_the_edge(void) {
    learn();
    box(560, 150, 640, 190, 900);                        /* a forearm, 20 cm up, from the right */
    wfs_hand_stats_t s;
    CHECK_EQ_INT(look(NULL, 0, &s), 1);
    CHECK_EQ_INT(s.px_max, 80 * 40);
    bench();
    CHECK_EQ_INT(look(NULL, 0, NULL), 0);                /* gone */
}

static void test_hand_over_the_edge_of_the_bench(void) {
    hand_init(&st);
    bench();
    box(620, 0, 640, 480, 0);                            /* no reading there: the floor, too far */
    for (int i = 0; i < WFS_HAND_WARMUP_FRAMES; i++) look(NULL, 0, NULL);
    box(560, 150, 640, 190, 900);                        /* a forearm that reaches over the edge */
    wfs_hand_stats_t s;
    CHECK_EQ_INT(look(NULL, 0, &s), 1);
    CHECK_EQ_INT(s.px_max, 80 * 40);
}

static void test_part_inside_is_not_a_hand(void) {
    learn();
    box(300, 200, 360, 260, 1000);                       /* 3600 px, 10 cm up, no edge */
    wfs_hand_stats_t s;
    CHECK_EQ_INT(look(NULL, 0, &s), 0);
    CHECK_EQ_INT(s.blobs, 1);                            /* seen, and judged not a hand */
    CHECK_EQ_INT(look(NULL, 0, NULL), 0);                /* and it stays that way */
}

static void test_small_and_shallow_are_not_hands(void) {
    learn();
    box(600, 100, 640, 110, 900);                        /* at the edge but 400 px */
    CHECK_EQ_INT(look(NULL, 0, NULL), 0);
    bench();
    box(500, 100, 640, 200, 1070);                       /* big, at the edge, 3 cm up: noise */
    CHECK_EQ_INT(look(NULL, 0, NULL), 0);
}

static void test_arm_is_left_out(void) {
    learn();
    box(540, 200, 640, 240, 900);                        /* the same forearm... */
    double fy = input(NULL, 0).k.fy;
    double x = 0.32 - (220 - 239.5) / fy * 0.9;          /* ...but a capsule of the arm runs */
    double y0 = -(540 - 319.5) / fy * 0.9, y1 = -(639 - 319.5) / fy * 0.9;   /* through it */
    wfs_capsule_t arm = { { x, y0, 0.2 }, { x, y1, 0.2 }, 0.15 };
    CHECK_EQ_INT(look(&arm, 1, NULL), 0);
    CHECK_EQ_INT(look(NULL, 0, NULL), 1);                /* without the capsule it is a hand */
}

static void test_a_hand_in_view_at_the_start_heals(void) {
    hand_init(&st);
    bench();
    box(560, 150, 640, 190, 900);                        /* there while the background is learned */
    for (int i = 0; i < WFS_HAND_WARMUP_FRAMES; i++) look(NULL, 0, NULL);
    CHECK_EQ_INT(look(NULL, 0, NULL), 0);          /* the known limit: part of the background */
    bench();
    CHECK_EQ_INT(look(NULL, 0, NULL), 0);                /* it leaves, the background recedes */
    box(560, 150, 640, 190, 900);
    CHECK_EQ_INT(look(NULL, 0, NULL), 1);                /* and now a hand is seen */
}

static void test_bad_input_has_no_verdict(void) {
    hand_init(&st);
    wfs_hand_in_t in = input(NULL, 0);
    in.depth_mm = NULL;
    CHECK_EQ_INT(hand_observe(&st, &in, NULL), -1);
    in = input(NULL, 0);
    in.w = 320;
    CHECK_EQ_INT(hand_observe(&st, &in, NULL), -1);
}

static void test_block_roundtrip(void) {
    static wfs_hand_block_t b, copy;
    b.version = WFS_HAND_VERSION;
    wfs_hand_publish(&b, 5000, 1, 3200);
    CHECK_EQ_INT(wfs_hand_read(&b, &copy), 0);
    CHECK_EQ_INT(copy.present, 1);
    CHECK_EQ_INT(copy.px, 3200);
    CHECK_EQ_INT(copy.n_frames, 1);
    b.version = 99;
    CHECK_EQ_INT(wfs_hand_read(&b, &copy), -1);
}

int main(void) {
    test_empty_bench();
    test_hand_from_the_edge();
    test_hand_over_the_edge_of_the_bench();
    test_part_inside_is_not_a_hand();
    test_small_and_shallow_are_not_hands();
    test_arm_is_left_out();
    test_a_hand_in_view_at_the_start_heals();
    test_bad_input_has_no_verdict();
    test_block_roundtrip();
    return UT_DONE();
}
