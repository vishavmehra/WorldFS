// SOURCES: qnx/imagine/imagine.c qnx/referee/stability.c qnx/referee/why.c
/* Imagination, the answering half (P1-5): the host's measurements turned into a verdict. The rule
 * the tests hold: an answer can only add a refusal to an approved placement. Anything unusable is
 * NO_ANSWER, which leaves the geometric verdict alone, and the thresholds are strict ("more than"),
 * so a body exactly at a limit is not refused. */
#include <errno.h>
#include <math.h>
#include <string.h>

#include "ut.h"
#include "whatif_world.h"
#include "../../qnx/imagine/imagine.h"

static wfs_scene_t g_sc;
static wfs_msg_imagine_req_t g_rq;
static wfs_msg_imagine_reply_t g_rp;
static wfs_imagine_verdict_t g_v;

/* A request for the gear onto the shelf with two neighbours (the nut, and one more), and the reply
 * of a run in which nothing happened. */
static void setup(void) {
    ww_world(&g_sc);
    ww_box(&g_sc, 50, W_SHELF, "washer", 0.03, 0.03, 0.01, 0.30, 0.30, 0.405, 0.01);
    wfs_pose_t at = ww_pose(0.28, 0.20, 0.42);
    imagine_build(&g_sc, W_GEAR, W_SHELF, &at, 7, &g_rq);
    memset(&g_rp, 0, sizeof g_rp);
    wfs_hdr_init(&g_rp.hdr, (uint16_t)WFS_MSG_IMAGINE_REPLY, 7);
    g_rp.n_bodies = g_rq.n_bodies;
    g_rp.t_sim_s = WFS_IMAGINE_SIM_S;
}

static int judge(void) {
    memset(&g_v, 0x55, sizeof g_v);
    return imagine_judge(&g_sc, &g_rq, &g_rp, &g_v);
}

static void test_a_quiet_run_is_ok(void) {
    setup();
    CHECK_EQ_INT(g_rq.n_bodies, 3);                              /* gear, nut, washer */
    CHECK_EQ_INT(judge(), IMAGINE_OK);
    CHECK_EQ_INT(g_v.err, 0);
    CHECK_STR_EQ(g_v.check, "");
    CHECK_STR_EQ(g_v.why, "");
}

static void test_the_object_falls_tips_slides_or_rolls(void) {
    setup();
    g_rp.res[0].drop_m = 0.04;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK_EQ_INT(g_v.err, ENOSPC);
    CHECK_STR_EQ(g_v.check, "stability");
    CHECK_STR_EQ(g_v.why, "gear would fall off shelf. A simulated placement dropped it 40 mm.\n");

    setup();
    g_rp.res[0].tilt_rad = 0.35;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK_STR_EQ(g_v.why, "gear would tip over on shelf. A simulated placement tilted it 20 "
                          "degrees.\n");

    setup();
    g_rp.res[0].moved_m = 0.05;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK_STR_EQ(g_v.why, "gear would slide off its place on shelf. A simulated placement moved "
                          "it 50 mm.\n");

    setup();
    g_rp.res[0].speed_mps = 0.2;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK_STR_EQ(g_v.why, "gear would keep rolling on shelf. It was still moving at 200 mm/s "
                          "after a simulated placement.\n");
    CHECK_STR_EQ(g_v.check, "stability");
    CHECK_EQ_INT(g_v.err, ENOSPC);
}

static void test_the_object_comes_first_and_the_worst_is_named(void) {
    setup();
    g_rp.res[0].drop_m = 0.05;
    g_rp.res[0].tilt_rad = 1.0;
    g_rp.res[0].moved_m = 0.30;
    g_rp.res[1].moved_m = 0.20;                                  /* the nut moved too */
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK(strstr(g_v.why, "fall off") != NULL);                  /* a fall outranks the rest */
    CHECK(strstr(g_v.why, "nut") == NULL);

    g_rp.res[0].drop_m = 0.0;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK(strstr(g_v.why, "tip over") != NULL);
    g_rp.res[0].tilt_rad = 0.0;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK(strstr(g_v.why, "slide off") != NULL);
    g_rp.res[0].moved_m = 0.0;                                   /* only the neighbour is left */
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK_STR_EQ(g_v.why, "Placing gear on shelf would disturb nut in a simulated placement.\n");
}

static void test_a_neighbour_that_moves_or_tilts(void) {
    setup();
    g_rp.res[2].tilt_rad = 0.2;                                  /* the washer */
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK_EQ_INT(g_v.err, ENOSPC);
    CHECK_STR_EQ(g_v.check, "stability");
    CHECK(strstr(g_v.why, "disturb washer") != NULL);
    setup();
    g_rp.res[1].moved_m = 0.02;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK(strstr(g_v.why, "disturb nut") != NULL);
}

/* A tall thing that topples lowers its centre, and a sentence that says it "fell off" the bench
 * would be wrong; only a drop beyond its own height, or one with no tilt, is a fall. */
static void test_a_topple_is_not_a_fall(void) {
    setup();
    ww_obj(&g_sc, W_GEAR)->size[2] = 0.14;                       /* tall and thin, as built below */
    g_rq.body[0].size[2] = 0.14;
    g_rp.res[0].tilt_rad = 1.5;
    g_rp.res[0].drop_m = 0.06;                                   /* lying flat now: under 0.14 */
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK(strstr(g_v.why, "tip over") != NULL);
    g_rp.res[0].drop_m = 0.30;                                   /* more than its height: it fell */
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK(strstr(g_v.why, "fall off") != NULL);
    g_rp.res[0].tilt_rad = 0.05;                                 /* upright all the way down */
    g_rp.res[0].drop_m = 0.06;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK(strstr(g_v.why, "fall off") != NULL);

    /* a sphere's height is its diameter */
    setup();
    g_rq.body[0].shape = SHAPE_SPHERE;
    g_rq.body[0].size[0] = g_rq.body[0].size[1] = g_rq.body[0].size[2] = 0.04;
    g_rp.res[0].tilt_rad = 1.0;
    g_rp.res[0].drop_m = 0.08;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK(strstr(g_v.why, "tip over") != NULL);
    g_rp.res[0].drop_m = 0.0801;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK(strstr(g_v.why, "fall off") != NULL);
}

/* "More than" is the rule: a value exactly at a limit does not refuse, a hair over does. */
static void test_the_limits_are_strict(void) {
    setup();
    g_rp.res[0].moved_m = WFS_IMAGINE_MOVED_M;
    g_rp.res[0].tilt_rad = WFS_IMAGINE_TILT_RAD;
    g_rp.res[0].drop_m = WFS_IMAGINE_DROP_M;
    g_rp.res[0].speed_mps = WFS_IMAGINE_SPEED_MPS;
    g_rp.res[1].moved_m = WFS_IMAGINE_NEIGHBOUR_M;
    g_rp.res[1].tilt_rad = WFS_IMAGINE_NEIGHBOUR_RAD;
    g_rp.res[2].moved_m = WFS_IMAGINE_NEIGHBOUR_M;
    CHECK_EQ_INT(judge(), IMAGINE_OK);
    g_rp.res[0].moved_m = nextafter(WFS_IMAGINE_MOVED_M, 1.0);
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    g_rp.res[0].moved_m = 0.0;
    g_rp.res[1].tilt_rad = nextafter(WFS_IMAGINE_NEIGHBOUR_RAD, 1.0);
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    /* a body that ended higher than it began (negative drop) is not a fall */
    setup();
    g_rp.res[0].drop_m = -0.5;
    CHECK_EQ_INT(judge(), IMAGINE_OK);
}

static void test_an_unusable_answer_keeps_the_geometric_verdict(void) {
    setup();
    g_rp.res[0].drop_m = 0.5;                  /* would refuse, if the answer were taken */

    g_rp.err = EIO;
    CHECK_EQ_INT(judge(), IMAGINE_NO_ANSWER);
    CHECK_EQ_INT(g_v.err, 0);                  /* and the verdict is cleared, not left as it was */
    CHECK_STR_EQ(g_v.why, "");
    CHECK_STR_EQ(g_v.check, "");
    g_rp.err = 0;

    g_rp.n_bodies = g_rq.n_bodies - 1;
    CHECK_EQ_INT(judge(), IMAGINE_NO_ANSWER);
    g_rp.n_bodies = g_rq.n_bodies + 1;
    CHECK_EQ_INT(judge(), IMAGINE_NO_ANSWER);
    g_rp.n_bodies = g_rq.n_bodies;

    g_rp.hdr.req_id = 8;                       /* somebody else's answer */
    CHECK_EQ_INT(judge(), IMAGINE_NO_ANSWER);
    g_rp.hdr.req_id = 7;
    g_rp.hdr.type = (uint16_t)WFS_MSG_IMAGINE_REQ;
    CHECK_EQ_INT(judge(), IMAGINE_NO_ANSWER);
    g_rp.hdr.type = (uint16_t)WFS_MSG_IMAGINE_REPLY;
    g_rp.hdr.version = (uint16_t)(WFS_IPC_VERSION + 1);
    CHECK_EQ_INT(judge(), IMAGINE_NO_ANSWER);
    g_rp.hdr.version = WFS_IPC_VERSION;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);    /* once it is whole again, it is read */

    g_rq.n_bodies = 0;
    g_rp.n_bodies = 0;
    CHECK_EQ_INT(judge(), IMAGINE_NO_ANSWER);
    g_rq.n_bodies = WFS_IMAGINE_MAX_BODIES + 1;
    g_rp.n_bodies = WFS_IMAGINE_MAX_BODIES + 1;
    CHECK_EQ_INT(judge(), IMAGINE_NO_ANSWER);  /* never reads past the table */
}

static void test_a_diverged_run_says_nothing(void) {
    setup();
    g_rp.res[1].speed_mps = NAN;
    CHECK_EQ_INT(judge(), IMAGINE_NO_ANSWER);
    setup();
    g_rp.res[0].drop_m = INFINITY;
    CHECK_EQ_INT(judge(), IMAGINE_NO_ANSWER);
    setup();
    g_rp.res[2].tilt_rad = -INFINITY;
    CHECK_EQ_INT(judge(), IMAGINE_NO_ANSWER);
}

static void test_null_arguments(void) {
    setup();
    g_rp.res[0].drop_m = 0.5;
    CHECK_EQ_INT(imagine_judge(NULL, &g_rq, &g_rp, &g_v), IMAGINE_NO_ANSWER);
    CHECK_EQ_INT(imagine_judge(&g_sc, NULL, &g_rp, &g_v), IMAGINE_NO_ANSWER);
    CHECK_EQ_INT(imagine_judge(&g_sc, &g_rq, NULL, &g_v), IMAGINE_NO_ANSWER);
    CHECK_EQ_INT(imagine_judge(&g_sc, &g_rq, &g_rp, NULL), IMAGINE_NO_ANSWER);
    CHECK_EQ_INT(g_v.err, 0);                  /* the three calls above cleared it */
}

/* Names come from the scene and may be long; the sentence is cut by the format, not overrun. */
static void test_the_sentence_is_one_line_that_fits(void) {
    setup();
    memset(g_sc.places[0].name, 'p', WFS_NAME_LEN - 1);
    memset(ww_obj(&g_sc, W_GEAR)->name, 'g', WFS_NAME_LEN - 1);
    g_rp.res[0].tilt_rad = 1.0;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    size_t n = strlen(g_v.why);
    CHECK(n > 0 && n < sizeof g_v.why);
    CHECK_EQ_INT(g_v.why[n - 1], '\n');
    CHECK(strchr(g_v.why, '\n') == &g_v.why[n - 1]);             /* exactly one newline, the last */
    CHECK_EQ_INT(strlen(g_v.check), 9);

    /* a destination or object the scene no longer has is still a sentence */
    setup();
    g_sc.n_places = 0;
    g_rp.res[0].drop_m = 0.1;
    CHECK_EQ_INT(judge(), IMAGINE_REFUSED);
    CHECK(strstr(g_v.why, "fall off the object") != NULL);
}

int main(void) {
    test_a_quiet_run_is_ok();
    test_the_object_falls_tips_slides_or_rolls();
    test_the_object_comes_first_and_the_worst_is_named();
    test_a_neighbour_that_moves_or_tilts();
    test_a_topple_is_not_a_fall();
    test_the_limits_are_strict();
    test_an_unusable_answer_keeps_the_geometric_verdict();
    test_a_diverged_run_says_nothing();
    test_null_arguments();
    test_the_sentence_is_one_line_that_fits();
    return UT_DONE();
}
