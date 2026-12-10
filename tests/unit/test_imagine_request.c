// SOURCES: qnx/imagine/imagine.c qnx/referee/stability.c qnx/referee/why.c
/* Imagination, the asking half (P1-5): which placements are worth a physics rollout, and the
 * request that carries one to the host. The wire layout is pinned here, field by field, because
 * host/plant/imagine.py reads it with a struct format string (tests/py/test_imagine_rollout.py
 * checks that string against the same numbers). */
#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

#include "ut.h"
#include "whatif_world.h"
#include "../../qnx/imagine/imagine.h"

static wfs_scene_t g_sc;
static wfs_msg_imagine_req_t g_rq;

static void setup(void) {
    ww_world(&g_sc);
}

static void test_layout(void) {
    CHECK_EQ_INT(offsetof(wfs_msg_imagine_req_t, n_static), 8);
    CHECK_EQ_INT(offsetof(wfs_msg_imagine_req_t, n_bodies), 12);
    CHECK_EQ_INT(offsetof(wfs_msg_imagine_req_t, dst_id), 16);
    CHECK_EQ_INT(offsetof(wfs_msg_imagine_req_t, friction), 24);
    CHECK_EQ_INT(offsetof(wfs_msg_imagine_req_t, sim_s), 32);
    CHECK_EQ_INT(offsetof(wfs_msg_imagine_req_t, box), 40);
    CHECK_EQ_INT(offsetof(wfs_msg_imagine_req_t, body), 40 + 6 * 80);
    CHECK_EQ_INT(offsetof(wfs_imagine_body_t, size), 8);
    CHECK_EQ_INT(offsetof(wfs_imagine_body_t, mass_kg), 88);
    CHECK_EQ_INT(offsetof(wfs_msg_imagine_reply_t, err), 8);
    CHECK_EQ_INT(offsetof(wfs_msg_imagine_reply_t, t_sim_s), 16);
    CHECK_EQ_INT(offsetof(wfs_msg_imagine_reply_t, res), 24);
    CHECK_EQ_INT(WFS_MSG_IMAGINE_REQ, 0x0444);
    CHECK_EQ_INT(WFS_MSG_IMAGINE_REPLY, 0x0445);
}

/* ---- imagine_risk --------------------------------------------------------------------------- */

static unsigned risk(uint32_t obj, uint32_t dst, double x, double y, double z) {
    wfs_pose_t at = ww_pose(x, y, z);
    return imagine_risk(&g_sc, obj, dst, &at);
}

static void test_an_ordinary_part_is_not_risky(void) {
    setup();
    CHECK_EQ_INT(risk(W_GEAR, W_BENCH, 0.40, 0.00, 0.32), 0);
    CHECK_EQ_INT(risk(W_NUT, W_BIN, 0.60, -0.40, 0.315), 0);
    CHECK_EQ_INT(risk(W_GEAR, W_TOTE, 0.20, -0.30, 0.22), 0);
}

static void test_thin_tall_things(void) {
    setup();
    CHECK(risk(W_BOLT, W_SHELF, 0.30, 0.20, 0.43) & IMAGINE_RISK_THIN);    /* 2 x 2 x 6 cm */
    wfs_object_t *g = ww_obj(&g_sc, W_GEAR);
    g->size[2] = 0.12;                                                     /* 6 x 6 x 12: aspect 2 */
    CHECK(!(risk(W_GEAR, W_BENCH, 0.40, 0.0, 0.36) & IMAGINE_RISK_THIN));  /* not over the limit */
    g->size[2] = 0.13;
    CHECK(risk(W_GEAR, W_BENCH, 0.40, 0.0, 0.36) & IMAGINE_RISK_THIN);
    g->shape = SHAPE_CYLINDER;                                             /* r 3 cm, h 13 cm */
    g->size[0] = g->size[1] = 0.03;
    CHECK(risk(W_GEAR, W_BENCH, 0.40, 0.0, 0.36) & IMAGINE_RISK_THIN);
}

static void test_close_to_an_edge(void) {
    setup();
    /* the shelf is 0.40 x 0.30 around (0.30, 0.20): its right edge is at x = 0.50 */
    CHECK(!(risk(W_GEAR, W_SHELF, 0.45, 0.20, 0.42) & IMAGINE_RISK_EDGE));
    CHECK(risk(W_GEAR, W_SHELF, 0.485, 0.20, 0.42) & IMAGINE_RISK_EDGE);   /* overhangs by 15 mm */
    CHECK(risk(W_GEAR, W_SHELF, 0.52, 0.20, 0.42) & IMAGINE_RISK_EDGE);    /* off it altogether */
    /* a tote and a stack have no edge to judge */
    CHECK(!(risk(W_GEAR, W_TOTE, 0.30, -0.30, 0.22) & IMAGINE_RISK_EDGE));

    /* the margin is measured in the place's own frame: turned a quarter, its long side runs
     * along y, so 0.14 m to the side is near an edge only when the place is turned */
    wfs_pose_t beside = ww_pose(0.30 + 0.14, 0.20, 0.42);
    CHECK(!(imagine_risk(&g_sc, W_GEAR, W_SHELF, &beside) & IMAGINE_RISK_EDGE));
    g_sc.places[0].pose.q[0] = sqrt(0.5);
    g_sc.places[0].pose.q[3] = sqrt(0.5);
    CHECK(imagine_risk(&g_sc, W_GEAR, W_SHELF, &beside) & IMAGINE_RISK_EDGE);
}

static void test_stacking_fragile_and_rolling(void) {
    setup();
    CHECK(risk(W_NUT, W_GEAR, 0.25, 0.20, 0.46) & IMAGINE_RISK_STACK);
    ww_obj(&g_sc, W_NUT)->fragile = 1;
    CHECK(risk(W_NUT, W_BENCH, 0.40, 0.0, 0.32) & IMAGINE_RISK_FRAGILE);
    CHECK(!(risk(W_GEAR, W_BENCH, 0.40, 0.0, 0.32) & IMAGINE_RISK_FRAGILE));

    wfs_object_t *ball = ww_obj(&g_sc, W_BOLT);
    ball->shape = SHAPE_SPHERE;
    ball->size[0] = ball->size[1] = ball->size[2] = 0.02;
    CHECK(risk(W_BOLT, W_BENCH, 0.40, 0.0, 0.32) & IMAGINE_RISK_ROLLS);
    CHECK(!(risk(W_BOLT, W_TOTE, 0.20, -0.30, 0.22) & IMAGINE_RISK_ROLLS));   /* walls hold it */
    CHECK(!(risk(W_BOLT, W_BENCH, 0.40, 0.0, 0.32) & IMAGINE_RISK_THIN));
}

static void test_risk_of_what_cannot_be_judged(void) {
    setup();
    wfs_pose_t at = ww_pose(0.40, 0.0, 0.32);
    CHECK_EQ_INT(imagine_risk(NULL, W_GEAR, W_BENCH, &at), 0);
    CHECK_EQ_INT(imagine_risk(&g_sc, W_GEAR, W_BENCH, NULL), 0);
    CHECK_EQ_INT(imagine_risk(&g_sc, 999, W_BENCH, &at), 0);
    CHECK_EQ_INT(imagine_risk(&g_sc, W_GEAR, 999, &at), 0);
    ww_place(&g_sc, 77, 0, "zone", 0.1, 0.1, 0.0, 0.1, 0.1)->is_zone = 1;
    ww_obj(&g_sc, W_BOLT)->fragile = 1;
    CHECK_EQ_INT(imagine_risk(&g_sc, W_BOLT, 77, &at), 0);       /* a zone is a rule, not a surface */
    ww_obj(&g_sc, W_BOLT)->state = ST_LOST;
    CHECK_EQ_INT(imagine_risk(&g_sc, W_BOLT, W_BENCH, &at), 0);
}

/* ---- imagine_build -------------------------------------------------------------------------- */

static void test_build_onto_a_surface(void) {
    setup();
    wfs_pose_t at = ww_pose(0.27, 0.20, 0.43);
    memset(&g_rq, 0xAA, sizeof g_rq);                             /* fully written, not patched */
    CHECK_EQ_INT(imagine_build(&g_sc, W_BOLT, W_SHELF, &at, 41, &g_rq), 0);
    CHECK_EQ_INT(g_rq.hdr.type, WFS_MSG_IMAGINE_REQ);
    CHECK_EQ_INT(g_rq.hdr.version, WFS_IPC_VERSION);
    CHECK_EQ_INT(g_rq.hdr.req_id, 41);
    CHECK_EQ_INT(g_rq.dst_id, W_SHELF);
    CHECK_EQ_INT(g_rq._pad0, 0);
    CHECK_NEAR(g_rq.friction, WFS_IMAGINE_FRICTION, 0);
    CHECK_NEAR(g_rq.sim_s, WFS_IMAGINE_SIM_S, 0);
    /* a slab under the shelf's top */
    CHECK_EQ_INT(g_rq.n_static, 1);
    CHECK_NEAR(g_rq.box[0].p[2], 0.40 - WFS_IMAGINE_SLAB_M * 0.5, 1e-12);
    CHECK_NEAR(g_rq.box[0].half[0], 0.20, 1e-12);
    CHECK_NEAR(g_rq.box[0].half[1], 0.15, 1e-12);
    CHECK_NEAR(g_rq.box[0].half[2], WFS_IMAGINE_SLAB_M * 0.5, 1e-12);
    CHECK_NEAR(g_rq.box[1].half[0], 0.0, 0);                     /* unused slots are zero */
    /* the bolt at the pose it was given, then the gear and the nut, nearest first */
    CHECK_EQ_INT(g_rq.n_bodies, 3);
    CHECK_EQ_INT(g_rq.body[0].id, W_BOLT);
    CHECK_EQ_INT(g_rq.body[0].shape, SHAPE_BOX);
    CHECK_NEAR(g_rq.body[0].p[0], 0.27, 1e-12);
    CHECK_NEAR(g_rq.body[0].p[2], 0.43, 1e-12);
    CHECK_NEAR(g_rq.body[0].size[2], 0.06, 1e-12);
    CHECK_NEAR(g_rq.body[0].mass_kg, 0.03, 1e-12);
    CHECK_EQ_INT(g_rq.body[1].id, W_GEAR);
    CHECK_NEAR(g_rq.body[1].p[0], 0.25, 1e-12);                  /* where the scene has it */
    CHECK_EQ_INT(g_rq.body[2].id, W_NUT);
    CHECK_EQ_INT(g_rq.body[3].id, 0);
}

static void test_build_into_a_tote(void) {
    setup();
    wfs_pose_t at = ww_pose(0.20, -0.30, 0.22);
    CHECK_EQ_INT(imagine_build(&g_sc, W_GEAR, W_TOTE, &at, 1, &g_rq), 0);
    CHECK_EQ_INT(g_rq.n_static, 5);                              /* floor and four walls */
    CHECK_NEAR(g_rq.box[0].p[2] + g_rq.box[0].half[2], 0.20, 1e-12);        /* rim less depth */
    for (int i = 1; i < 5; i++) {
        CHECK_NEAR(g_rq.box[i].p[2] - g_rq.box[i].half[2], 0.20, 1e-12);
        CHECK_NEAR(g_rq.box[i].p[2] + g_rq.box[i].half[2], 0.30, 1e-12);     /* up to the rim */
    }
    CHECK_NEAR(g_rq.box[1].p[0], 0.20 + 0.15 - WFS_IMAGINE_WALL_M * 0.5, 1e-12);
    CHECK_NEAR(g_rq.box[4].p[1], -0.30 - 0.10 + WFS_IMAGINE_WALL_M * 0.5, 1e-12);
    CHECK_EQ_INT(g_rq.n_bodies, 1);                              /* nothing else is in the tote */
    ww_obj(&g_sc, W_NUT)->parent_id = W_TOTE;
    ww_obj(&g_sc, W_NUT)->pose = ww_pose(0.24, -0.30, 0.215);
    CHECK_EQ_INT(imagine_build(&g_sc, W_GEAR, W_TOTE, &at, 1, &g_rq), 0);
    CHECK_EQ_INT(g_rq.n_bodies, 2);
    CHECK_EQ_INT(g_rq.body[1].id, W_NUT);
}

static void test_build_onto_an_object(void) {
    setup();
    wfs_pose_t at = ww_pose(0.25, 0.20, 0.465);
    CHECK_EQ_INT(imagine_build(&g_sc, W_NUT, W_GEAR, &at, 2, &g_rq), 0);
    CHECK_EQ_INT(g_rq.n_static, 1);                              /* the gear is the support */
    CHECK_NEAR(g_rq.box[0].p[0], 0.25, 1e-12);
    CHECK_NEAR(g_rq.box[0].half[0], 0.03, 1e-12);
    CHECK_NEAR(g_rq.box[0].half[2], 0.02, 1e-12);
    CHECK_EQ_INT(g_rq.body[0].id, W_NUT);
    CHECK_EQ_INT(g_rq.n_bodies, 1);
}

static void test_build_limits_and_errors(void) {
    setup();
    wfs_pose_t at = ww_pose(0.29, 0.20, 0.43);     /* the gear is 4 cm away, the nut 6 cm */
    for (uint32_t i = 0; i < 12; i++) {                          /* a crowded shelf */
        ww_box(&g_sc, 100 + i, W_SHELF, "x", 0.02, 0.02, 0.02, 0.30 + 0.01 * i, 0.30, 0.41, 0.01);
    }
    ww_box(&g_sc, 200, W_SHELF, "far", 0.02, 0.02, 0.02, 0.30, 0.20 + WFS_IMAGINE_RADIUS_M + 0.05,
           0.41, 0.01);                                          /* out of the release's reach */
    ww_box(&g_sc, 201, W_SHELF, "gone", 0.02, 0.02, 0.02, 0.30, 0.21, 0.41, 0.01)->state = ST_LOST;
    CHECK_EQ_INT(imagine_build(&g_sc, W_BOLT, W_SHELF, &at, 3, &g_rq), 0);
    CHECK_EQ_INT(g_rq.n_bodies, WFS_IMAGINE_MAX_BODIES);
    for (uint32_t i = 1; i < g_rq.n_bodies; i++) {
        CHECK(g_rq.body[i].id != 200 && g_rq.body[i].id != 201 && g_rq.body[i].id != W_BOLT);
        CHECK(hypot(g_rq.body[i].p[0] - 0.29, g_rq.body[i].p[1] - 0.20) <= WFS_IMAGINE_RADIUS_M);
    }
    /* the nearest eight went: the gear and the nut, then six of the twelve */
    CHECK_EQ_INT(g_rq.body[1].id, W_GEAR);
    CHECK_EQ_INT(g_rq.body[2].id, W_NUT);

    CHECK_EQ_INT(imagine_build(&g_sc, 999, W_SHELF, &at, 3, &g_rq), ENOENT);
    CHECK_EQ_INT(imagine_build(&g_sc, W_BOLT, 999, &at, 3, &g_rq), ENOENT);
    CHECK_EQ_INT(imagine_build(NULL, W_BOLT, W_SHELF, &at, 3, &g_rq), EINVAL);
    CHECK_EQ_INT(imagine_build(&g_sc, W_BOLT, W_SHELF, NULL, 3, &g_rq), EINVAL);
    CHECK_EQ_INT(imagine_build(&g_sc, W_BOLT, W_SHELF, &at, 3, NULL), EINVAL);
}

int main(void) {
    test_layout();
    test_an_ordinary_part_is_not_risky();
    test_thin_tall_things();
    test_close_to_an_edge();
    test_stacking_fragile_and_rolling();
    test_risk_of_what_cannot_be_judged();
    test_build_onto_a_surface();
    test_build_into_a_tote();
    test_build_onto_an_object();
    test_build_limits_and_errors();
    return UT_DONE();
}
