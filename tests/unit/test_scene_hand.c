// SOURCES:
/* qnx/scene/scene_hand.h: the flag that wfs-scene publishes from wfs-eyes' per-frame verdicts. */
#include "ut.h"
#include "../../qnx/scene/scene_hand.h"

#define MS 1000000ull

static scene_hand_t h;
static wfs_hand_block_t b;
static uint64_t now;

/* one frame from the eyes every 33 ms, hand or not; returns the flag after the look */
static int frame(int present) {
    now += 33 * MS;
    b.t_frame_ns = now;
    b.present = (uint32_t)present;
    return scene_hand_step(&h, &b, now);
}

static void fresh(void) {
    memset(&h, 0, sizeof h);
    memset(&b, 0, sizeof b);
    now = 5000 * MS;
}

static void test_turns_on_after_two_frames(void) {
    fresh();
    CHECK_EQ_INT(frame(0), 0);
    CHECK_EQ_INT(frame(1), 0);                    /* one is a glint */
    CHECK_EQ_INT(frame(1), 1);
    CHECK_EQ_INT(frame(1), 1);
}

static void test_a_glint_never_turns_it_on(void) {
    fresh();
    for (int i = 0; i < 20; i++) CHECK_EQ_INT(frame(i % 2), 0);
}

static void test_holds_through_a_gap_then_clears(void) {
    fresh();
    frame(1);
    frame(1);
    for (int i = 0; i < 10; i++) CHECK_EQ_INT(frame(0), 1);   /* 330 ms with nothing: still there */
    int n = 0;
    while (frame(0)) n++;                                     /* the hold runs out */
    CHECK(n >= 5 && n <= 10);                                 /* about 600 ms of 33 ms frames */
    CHECK_EQ_INT(frame(1), 0);                                /* and it needs two hits again */
    CHECK_EQ_INT(frame(1), 1);
}

static void test_a_silent_block_does_not_hold_the_flag(void) {
    fresh();
    frame(1);
    frame(1);
    CHECK_EQ_INT(scene_hand_step(&h, &b, now + 300 * MS), 1);   /* the eyes said nothing new */
    CHECK_EQ_INT(scene_hand_step(&h, &b, now + 700 * MS), 0);
    CHECK_EQ_INT(scene_hand_step(&h, NULL, now + 800 * MS), 0); /* block unreadable */
}

static void test_the_block_with_no_frame_yet_says_nothing(void) {
    fresh();
    CHECK_EQ_INT(scene_hand_step(&h, &b, now), 0);
    b.present = 1;                                    /* a leftover, but t_frame_ns is still 0 */
    CHECK_EQ_INT(scene_hand_step(&h, &b, now + MS), 0);
}

static void test_scene_fields(void) {
    static wfs_scene_t s;
    fresh();
    frame(1);
    frame(1);
    scene_hand_apply(&s, &h);
#if WFS_SCENE_VERSION >= 4
    CHECK_EQ_INT(s.hand_present, 1);
    CHECK_EQ_INT(s.t_hand_ns, now);
    CHECK_EQ_INT(scene_hand_fresh(&s, now + 100 * MS), 1);
    CHECK_EQ_INT(scene_hand_fresh(&s, now + 1500 * MS), 0);   /* an old flag is not used */
    CHECK_EQ_INT(scene_hand_fresh(&s, now - 1), 0);           /* from the future: not trusted */
    s.hand_present = 0;
    CHECK_EQ_INT(scene_hand_fresh(&s, now), 0);
#else
    CHECK_EQ_INT(scene_hand_fresh(&s, now), 0);               /* a scene without the fields */
#endif
}

int main(void) {
    test_turns_on_after_two_frames();
    test_a_glint_never_turns_it_on();
    test_holds_through_a_gap_then_clears();
    test_a_silent_block_does_not_hold_the_flag();
    test_the_block_with_no_frame_yet_says_nothing();
    test_scene_fields();
    return UT_DONE();
}
