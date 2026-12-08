// SOURCES: qnx/scene/verify.c
/* tests/unit/test_scene_verify.c -- the move-verification predicate on hand-built scenes.
 * Every expected status and reason is written out by hand from verify.h's decision table.
 * Times are nanoseconds; T0 is the release instant the caller passes to scene_verify_start. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "../../qnx/scene/verify.h"
#include "ut.h"

#define MS        1000000ULL
#define T0        (5000ULL * MS)
#define WINDOW    ((uint64_t)WFS_VERIFY_TIMEOUT_MS * MS)
#define OBJ       10u
#define TOTE      2u
#define BENCH     1u

static wfs_scene_t g_s;
static wfs_verify_t g_v;
static wfs_verify_result_t g_r;
static const wfs_pose_t EXPECTED = { {0.80, 0.20, 0.025}, {1.0, 0.0, 0.0, 0.0} };

static void scene_clear(uint64_t frame_ns) {
    memset(&g_s, 0, sizeof g_s);
    g_s.version = WFS_SCENE_VERSION;
    g_s.t_frame_ns = frame_ns;
}

static wfs_object_t *add_obj(uint32_t id, uint32_t parent, uint32_t state, double x, double y,
                             double z, uint64_t t_seen_ns) {
    wfs_object_t *o = &g_s.objects[g_s.n_objects++];
    o->id = id;
    o->parent_id = parent;
    o->state = state;
    o->pose.p[0] = x; o->pose.p[1] = y; o->pose.p[2] = z;
    o->pose.q[0] = 1.0;
    o->t_seen_ns = t_seen_ns;
    return o;
}

static void begin(void) {
    scene_verify_start(&g_v, OBJ, TOTE, &EXPECTED, T0);
}

/* The object, as the camera sees it at frame_ns, at offset dx metres from the expected pose. */
static void seen_at(uint64_t frame_ns, uint32_t parent, uint32_t state, double dx) {
    scene_clear(frame_ns);
    add_obj(OBJ, parent, state, EXPECTED.p[0] + dx, EXPECTED.p[1], EXPECTED.p[2], frame_ns);
}

static int judge(uint64_t now_ns) {
    return scene_verify_move(&g_v, &g_s, now_ns, &g_r);
}

/* ---- the good path ------------------------------------------------------------------------ */

static void test_verified_after_the_needed_frames(void) {
    begin();
    for (uint32_t k = 1; k <= WFS_VERIFY_FRAMES; k++) {
        seen_at(T0 + k * 40 * MS, TOTE, ST_RESTING, 0.001);
        int want = k < WFS_VERIFY_FRAMES ? WFS_VERIFY_NOT_YET : WFS_VERIFY_VERIFIED;
        CHECK_EQ_INT(judge(T0 + k * 40 * MS), want);
        CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_NONE);
    }
    CHECK_EQ_INT(g_r.where_known, 1);
    CHECK_NEAR(g_r.dist_m, 0.001, 1e-12);
    CHECK_NEAR(g_r.where.p[0], 0.801, 1e-12);
    CHECK_EQ_INT(g_r.where_parent, TOTE);
}

static void test_a_frame_counts_once(void) {
    begin();
    seen_at(T0 + 40 * MS, TOTE, ST_RESTING, 0.0);
    judge(T0 + 40 * MS);
    judge(T0 + 41 * MS);                         /* the same frame again */
    judge(T0 + 42 * MS);
    CHECK_EQ_INT(g_v.frames_ok, 1);
    seen_at(T0 + 80 * MS, TOTE, ST_RESTING, 0.0);
    judge(T0 + 80 * MS);
    CHECK_EQ_INT(g_v.frames_ok, 2);
}

static void test_frames_must_be_consecutive(void) {
    begin();
    seen_at(T0 + 40 * MS, TOTE, ST_RESTING, 0.0);
    judge(T0 + 40 * MS);
    scene_clear(T0 + 80 * MS);                   /* hidden again */
    add_obj(OBJ, TOTE, ST_OCCLUDED, EXPECTED.p[0], EXPECTED.p[1], EXPECTED.p[2], T0 + 40 * MS);
    CHECK_EQ_INT(judge(T0 + 80 * MS) == WFS_VERIFY_VERIFIED, 0);
    CHECK_EQ_INT(g_v.frames_ok, 0);
}

static void test_tolerance_edge(void) {
    begin();
    seen_at(T0 + 40 * MS, TOTE, ST_RESTING, WFS_VERIFY_TOL_M - 0.0005);
    int s = judge(T0 + 40 * MS);
    CHECK(s == WFS_VERIFY_VERIFIED || (WFS_VERIFY_FRAMES > 1 && s == WFS_VERIFY_NOT_YET));
    begin();
    seen_at(T0 + 40 * MS, TOTE, ST_RESTING, WFS_VERIFY_TOL_M + 0.0005);
    CHECK_EQ_INT(judge(T0 + 40 * MS), WFS_VERIFY_FAILED);
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_NOT_CONFIRMED);
}

static void test_stacked_in_the_destination(void) {
    begin();
    scene_clear(T0 + 40 * MS);
    add_obj(11, TOTE, ST_RESTING, 0.80, 0.20, 0.01, T0 + 40 * MS);        /* the one below */
    add_obj(OBJ, 11, ST_RESTING, EXPECTED.p[0], EXPECTED.p[1], EXPECTED.p[2], T0 + 40 * MS);
    int s = judge(T0 + 40 * MS);
    CHECK(s == WFS_VERIFY_VERIFIED || (WFS_VERIFY_FRAMES > 1 && s == WFS_VERIFY_NOT_YET));
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_NONE);

    /* a tower deeper than the parent chain is followed: not trusted to be in the tote */
    begin();
    scene_clear(T0 + 40 * MS);
    add_obj(21, TOTE, ST_RESTING, 0.80, 0.20, 0.01, T0 + 40 * MS);
    add_obj(22, 21, ST_RESTING, 0.80, 0.20, 0.02, T0 + 40 * MS);
    add_obj(23, 22, ST_RESTING, 0.80, 0.20, 0.03, T0 + 40 * MS);
    add_obj(24, 23, ST_RESTING, 0.80, 0.20, 0.04, T0 + 40 * MS);
    add_obj(OBJ, 24, ST_RESTING, EXPECTED.p[0], EXPECTED.p[1], EXPECTED.p[2], T0 + 40 * MS);
    CHECK_EQ_INT(judge(T0 + 40 * MS), WFS_VERIFY_FAILED);
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_SLIPPED);

    /* a loop in the parent ids must end, not hang */
    begin();
    scene_clear(T0 + 40 * MS);
    add_obj(31, 32, ST_RESTING, 0.1, 0.1, 0.0, T0 + 40 * MS);
    add_obj(32, 31, ST_RESTING, 0.1, 0.1, 0.0, T0 + 40 * MS);
    add_obj(OBJ, 31, ST_RESTING, EXPECTED.p[0], EXPECTED.p[1], EXPECTED.p[2], T0 + 40 * MS);
    CHECK_EQ_INT(judge(T0 + 40 * MS), WFS_VERIFY_FAILED);
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_SLIPPED);
}

/* ---- not seen: wait, then lost ------------------------------------------------------------ */

static void test_unseen_waits_then_fails_lost(void) {
    begin();
    scene_clear(T0 + 100 * MS);
    add_obj(OBJ, TOTE, ST_OCCLUDED, EXPECTED.p[0], EXPECTED.p[1], EXPECTED.p[2], T0 - 30 * MS);
    CHECK_EQ_INT(judge(T0 + 100 * MS), WFS_VERIFY_NOT_YET);
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_NONE);
    CHECK_EQ_INT(g_r.where_known, 0);
    CHECK_EQ_INT(judge(T0 + WINDOW - 1 * MS), WFS_VERIFY_NOT_YET);     /* one ms inside */
    CHECK_EQ_INT(judge(T0 + WINDOW), WFS_VERIFY_FAILED);               /* the window is over */
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_LOST);
    CHECK_STR_EQ(scene_verify_why_name(g_r.why), "lost");
}

static void test_expected_is_not_seen(void) {
    /* A RESTING object whose last sighting is the release instant or earlier was not seen after
     * the move, whatever its pose says. The tracker stamps t_seen while the arm holds it. */
    begin();
    scene_clear(T0 + 100 * MS);
    add_obj(OBJ, TOTE, ST_RESTING, EXPECTED.p[0], EXPECTED.p[1], EXPECTED.p[2], T0);
    CHECK_EQ_INT(judge(T0 + 100 * MS), WFS_VERIFY_NOT_YET);
    scene_clear(T0 + 100 * MS);
    add_obj(OBJ, TOTE, ST_HELD, EXPECTED.p[0], EXPECTED.p[1], EXPECTED.p[2], T0 + 90 * MS);
    CHECK_EQ_INT(judge(T0 + 100 * MS), WFS_VERIFY_NOT_YET); /* still held: not a sighting */
    scene_clear(T0); /* a frame of the release instant */
    add_obj(OBJ, TOTE, ST_RESTING, EXPECTED.p[0], EXPECTED.p[1], EXPECTED.p[2], T0 + 5 * MS);
    CHECK_EQ_INT(judge(T0 + 100 * MS), WFS_VERIFY_NOT_YET); /* frame not after the start */
}

static void test_object_missing_from_the_scene(void) {
    begin();
    scene_clear(T0 + 100 * MS);
    add_obj(99, BENCH, ST_RESTING, 0.1, 0.1, 0.0, T0 + 100 * MS);      /* some other object */
    CHECK_EQ_INT(judge(T0 + 100 * MS), WFS_VERIFY_FAILED);
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_LOST);
    scene_clear(T0 + 100 * MS);                                         /* empty scene */
    CHECK_EQ_INT(judge(T0 + 100 * MS), WFS_VERIFY_FAILED);
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_LOST);
}

static void test_clock_step_back_is_not_a_timeout(void) {
    begin();
    scene_clear(T0 + 100 * MS);
    add_obj(OBJ, TOTE, ST_OCCLUDED, EXPECTED.p[0], EXPECTED.p[1], EXPECTED.p[2], T0 - 30 * MS);
    CHECK_EQ_INT(judge(T0 - 500 * MS), WFS_VERIFY_NOT_YET);
    CHECK_EQ_INT(judge(T0), WFS_VERIFY_NOT_YET);
}

/* ---- seen, but not where it should be ---------------------------------------------------- */

static void test_seen_outside_the_destination_is_slipped(void) {
    begin();
    scene_clear(T0 + 60 * MS);
    add_obj(OBJ, BENCH, ST_RESTING, 0.80, 0.29, 0.015, T0 + 60 * MS);
    CHECK_EQ_INT(judge(T0 + 60 * MS), WFS_VERIFY_FAILED);               /* at once: it is settled */
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_SLIPPED);
    CHECK_STR_EQ(scene_verify_why_name(g_r.why), "slipped");
    CHECK_EQ_INT(g_r.where_known, 1);
    CHECK_EQ_INT(g_r.where_parent, BENCH);
    CHECK_NEAR(g_r.where.p[1], 0.29, 1e-12);
    CHECK_NEAR(g_r.dist_m, sqrt(0.09 * 0.09 + 0.01 * 0.01), 1e-9);      /* 3-D distance */
}

static void test_not_where_expected_is_not_confirmed(void) {
    begin();
    seen_at(T0 + 60 * MS, TOTE, ST_RESTING, 0.05);                      /* in the tote, 5 cm off */
    CHECK_EQ_INT(judge(T0 + 60 * MS), WFS_VERIFY_FAILED);
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_NOT_CONFIRMED);
    CHECK_STR_EQ(scene_verify_why_name(g_r.why), "not_confirmed");
    CHECK_NEAR(g_r.dist_m, 0.05, 1e-12);
    CHECK_EQ_INT(g_r.where_parent, TOTE);
}

static void test_moving_object_waits_for_the_window(void) {
    begin();
    seen_at(T0 + 60 * MS, TOTE, ST_MOVING, 0.0); /* in place, still rocking */
    CHECK_EQ_INT(judge(T0 + 60 * MS), WFS_VERIFY_NOT_YET);
    CHECK_EQ_INT(g_r.where_known, 1);
    CHECK_EQ_INT(judge(T0 + WINDOW), WFS_VERIFY_FAILED);
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_NOT_CONFIRMED);

    begin();
    seen_at(T0 + 60 * MS, BENCH, ST_MOVING, 0.0);                       /* elsewhere and rolling */
    CHECK_EQ_INT(judge(T0 + 60 * MS), WFS_VERIFY_NOT_YET);
    seen_at(T0 + 400 * MS, TOTE, ST_RESTING, 0.0); /* it came to rest in place */
    int s = judge(T0 + 400 * MS);
    CHECK(s == WFS_VERIFY_VERIFIED || (WFS_VERIFY_FRAMES > 1 && s == WFS_VERIFY_NOT_YET));
    begin();
    seen_at(T0 + 60 * MS, BENCH, ST_MOVING, 0.0);
    CHECK_EQ_INT(judge(T0 + WINDOW + 1 * MS), WFS_VERIFY_FAILED);
    CHECK_EQ_INT(g_r.why, WFS_VERIFY_WHY_SLIPPED);
}

static void test_result_is_cleared_each_call(void) {
    begin();
    seen_at(T0 + 60 * MS, BENCH, ST_RESTING, 0.0);
    judge(T0 + 60 * MS);
    CHECK_EQ_INT(g_r.where_known, 1);
    scene_clear(T0 + 100 * MS);
    add_obj(OBJ, TOTE, ST_OCCLUDED, 0.0, 0.0, 0.0, T0 - 1 * MS);
    memset(&g_r, 0xAB, sizeof g_r);
    CHECK_EQ_INT(judge(T0 + 100 * MS), WFS_VERIFY_NOT_YET);
    CHECK_EQ_INT(g_r.where_known, 0);
    CHECK_EQ_INT(g_r.why, 0);
    CHECK_EQ_INT(g_r.where_parent, 0);
    CHECK_NEAR(g_r.dist_m, 0.0, 0.0);
}

static void test_names(void) {
    CHECK_STR_EQ(scene_verify_why_name(WFS_VERIFY_WHY_NONE), "");
    CHECK_STR_EQ(scene_verify_why_name(77), "");
}

int main(void) {
    test_verified_after_the_needed_frames();
    test_a_frame_counts_once();
    test_frames_must_be_consecutive();
    test_tolerance_edge();
    test_stacked_in_the_destination();
    test_unseen_waits_then_fails_lost();
    test_expected_is_not_seen();
    test_object_missing_from_the_scene();
    test_clock_step_back_is_not_a_timeout();
    test_seen_outside_the_destination_is_slipped();
    test_not_where_expected_is_not_confirmed();
    test_moving_object_waits_for_the_window();
    test_result_is_cleared_each_call();
    test_names();
    return UT_DONE();
}
