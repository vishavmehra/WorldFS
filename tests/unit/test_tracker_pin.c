// SOURCES: qnx/scene/tracker.c qnx/scene/verify.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/eyes/sanitize.c
/* tests/unit/test_tracker_pin.c -- sequence (d) of the lane brief, a same-class object already
 * in the tote (no identity swap), and tracker_attach / tracker_detach on their own: poses,
 * refusals, the pin and its priority. Layout and helpers are in held_sim.h. */
#include "held_sim.h"

/* ---- (d) a gear that was already in the tote ---------------------------------------------- */

/* Gear 100 on the bench, gear 101 in the tote at x = 0.75. Gear 100 is placed 5 cm from it. */
static uint32_t setup_two_gears(void) {
    sim_reset();
    wfs_detection_t d[2] = { gear_at(0.55, -0.20, GEAR_Z), gear_at(0.75, 0.20, TOTE_Z) };
    frames(WFS_TRACK_CONFIRM_HITS + 20, d, 2);
    CHECK(track(FIRST_ID) != NULL && track(FIRST_ID + 1) != NULL);
    CHECK_NEAR(track(FIRST_ID)->pose.p[0], 0.55, 1e-6);       /* 100 is the bench gear */
    CHECK_NEAR(track(FIRST_ID + 1)->pose.p[0], 0.75, 1e-6);
    grasp_and_lift(FIRST_ID, 0.55, -0.20);
    const double top[3] = {0.55, -0.20, 0.25}, over[3] = {0.80, 0.20, 0.25};
    carry(FIRST_ID, top, over, 2.0, 0);
    return FIRST_ID;
}

static void test_d_no_identity_swap_when_both_are_seen(void) {
    uint32_t id = setup_two_gears();
    wfs_pose_t where = pose_at(0.80, 0.20, TOTE_Z);
    uint64_t t_rel = g_t_ns;
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, t_rel), 0);
    wfs_verify_t v;
    wfs_verify_result_t r;
    scene_verify_start(&v, id, TOTE, &where, t_rel);

    wfs_detection_t d[2] = { gear_at(0.7505, 0.2005, TOTE_Z), gear_at(0.7995, 0.1995, TOTE_Z) };
    int status = WFS_VERIFY_NOT_YET;
    for (int i = 1; i <= 20 && status == WFS_VERIFY_NOT_YET; i++) {
        frame(d, 2, NULL, NULL);
        scene_object(id);
        status = scene_verify_move(&v, &g_scene, g_t_ns, &r);
    }
    CHECK_EQ_INT(status, WFS_VERIFY_VERIFIED);
    CHECK_NEAR(track(id)->pose.p[0], 0.80, 0.003);      /* the moved gear is at the new spot */
    CHECK_NEAR(track(FIRST_ID + 1)->pose.p[0], 0.75, 0.003);   /* the old one did not move */
    CHECK_EQ_INT(track(FIRST_ID + 1)->state, ST_RESTING);
    CHECK_EQ_INT(n_used(), 2);
    CHECK_STR_EQ(scene_object(id)->name, "gear");
    CHECK_STR_EQ(scene_object(FIRST_ID + 1)->name, "gear.2");
}

/* The planner's pose is 3 cm toward the old gear, so the pinned pose is nearer to it (2 cm) than
 * to the moved gear's own detection (3 cm). Greedy matching gives the old gear its own
 * detection first; the released gear takes what is left. */
static void test_d_planner_error_toward_the_neighbour(void) {
    uint32_t id = setup_two_gears();
    wfs_pose_t where = pose_at(0.77, 0.20, TOTE_Z);
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, g_t_ns), 0);
    wfs_detection_t d[2] = { gear_at(0.80, 0.20, TOTE_Z), gear_at(0.75, 0.20, TOTE_Z) };
    frames(20, d, 2);
    CHECK_NEAR(track(id)->pose.p[0], 0.80, 0.003);
    CHECK_NEAR(track(FIRST_ID + 1)->pose.p[0], 0.75, 0.003);
    CHECK_EQ_INT(n_used(), 2);
}

/* The moved gear is hidden by the arm; the old gear is plainly visible 2.5 cm from the pinned
 * pose. The released gear must not be given the old gear's blob. */
static void test_d_hidden_released_gear_does_not_take_the_neighbours_blob(void) {
    uint32_t id = setup_two_gears();
    wfs_pose_t where = pose_at(0.775, 0.20, TOTE_Z);
    uint64_t t_rel = g_t_ns;
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, t_rel), 0);
    wfs_verify_t v;
    wfs_verify_result_t r;
    scene_verify_start(&v, id, TOTE, &where, t_rel);

    wfs_detection_t old_gear = gear_at(0.75, 0.20, TOTE_Z);
    for (int i = 1; i <= 8; i++) {
        frame(&old_gear, 1, NULL, always_blocked);
        scene_object(id);
        CHECK_EQ_INT(scene_verify_move(&v, &g_scene, g_t_ns, &r), WFS_VERIFY_NOT_YET);
    }
    CHECK_EQ_INT(track(id)->state, ST_OCCLUDED);
    CHECK_NEAR(track(id)->pose.p[0], 0.775, 1e-9);      /* it kept its pinned pose */
    CHECK_NEAR(track(FIRST_ID + 1)->pose.p[0], 0.75, 1e-6);
    CHECK_EQ_INT(n_used(), 2);

    wfs_detection_t both[2] = { old_gear, gear_at(0.775, 0.20, TOTE_Z) };
    int status = WFS_VERIFY_NOT_YET;
    for (int i = 1; i <= 10 && status == WFS_VERIFY_NOT_YET; i++) {
        frame(both, 2, NULL, NULL);
        scene_object(id);
        status = scene_verify_move(&v, &g_scene, g_t_ns, &r);
    }
    CHECK_EQ_INT(status, WFS_VERIFY_VERIFIED);          /* the arm moved away, the gear was there */
    CHECK_NEAR(track(id)->pose.p[0], 0.775, 0.003);
    CHECK_NEAR(track(FIRST_ID + 1)->pose.p[0], 0.75, 0.003);
}

/* ---- the calls on their own ---------------------------------------------------------------- */

static void test_attach_follows_the_tool_in_position_and_orientation(void) {
    sim_reset();
    uint32_t id = settle_gear(0.50, 0.00);
    wfs_pose_t grasp = pose_at(0.50, 0.00, 0.20);
    wfs_pose_t obj = pose_at(0.53, 0.00, 0.16);   /* offset (0.03, 0, -0.04) in the tool frame */
    CHECK_EQ_INT(tracker_attach(&g_tr, id, &grasp, &obj), 0);
    CHECK_EQ_INT(track(id)->state, ST_HELD);
    CHECK_NEAR(track(id)->pose.p[0], 0.53, 1e-12);      /* at the object pose at once */

    const double z[3] = {0, 0, 1};
    wfs_pose_t tool = pose_at(0.40, 0.10, 0.30);
    math3d_make_quat(z, 1.5707963267948966, tool.q);   /* the hand turned 90 degrees about z */
    frame(NULL, 0, &tool, NULL);
    /* Rz(90) takes (0.03, 0, -0.04) to (0, 0.03, -0.04) */
    CHECK_NEAR(track(id)->pose.p[0], 0.40, 1e-9);
    CHECK_NEAR(track(id)->pose.p[1], 0.13, 1e-9);
    CHECK_NEAR(track(id)->pose.p[2], 0.26, 1e-9);
    CHECK_NEAR(math3d_angle_quat(track(id)->pose.q, tool.q), 0.0, 1e-9);

    frame(NULL, 0, NULL, NULL);                         /* no tool pose this frame: stays put */
    CHECK_NEAR(track(id)->pose.p[1], 0.13, 1e-9);
    CHECK_EQ_INT(track(id)->state, ST_HELD);

    wfs_pose_t grasp2 = pose_at(0.40, 0.10, 0.30);      /* a re-grasp fixes a new offset */
    wfs_pose_t obj2 = pose_at(0.40, 0.10, 0.27);
    CHECK_EQ_INT(tracker_attach(&g_tr, id, &grasp2, &obj2), 0);
    wfs_pose_t tool2 = pose_at(0.50, 0.10, 0.30);
    frame(NULL, 0, &tool2, NULL);
    CHECK_NEAR(track(id)->pose.p[2], 0.27, 1e-9);
    CHECK_NEAR(track(id)->pose.p[0], 0.50, 1e-9);
}

static void test_attach_and_detach_refuse_what_they_cannot_do(void) {
    sim_reset();
    uint32_t id = settle_gear(0.50, 0.00);
    wfs_pose_t tool = pose_at(0.5, 0.0, 0.05), obj = pose_at(0.5, 0.0, 0.015);
    wfs_pose_t where = pose_at(0.6, 0.0, 0.015);

    CHECK_EQ_INT(tracker_attach(&g_tr, 999, &tool, &obj), -1);        /* no such id */
    CHECK_EQ_INT(tracker_attach(&g_tr, 0, &tool, &obj), -1);          /* 0 means no id */
    CHECK_EQ_INT(tracker_attach(&g_tr, id, NULL, &obj), -1);
    CHECK_EQ_INT(tracker_attach(&g_tr, id, &tool, NULL), -1);
    CHECK_EQ_INT(track(id)->state, ST_RESTING);                       /* nothing changed */
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, g_t_ns), -1);      /* not held */
    CHECK_EQ_INT(tracker_detach(&g_tr, 999, &where, g_t_ns), -1);

    wfs_detection_t tentative = gear_at(0.30, 0.30, GEAR_Z);          /* seen once: no id yet */
    frame(&tentative, 1, NULL, NULL);
    CHECK_EQ_INT(tracker_attach(&g_tr, g_tr.next_id, &tool, &obj), -1);

    CHECK_EQ_INT(tracker_attach(&g_tr, id, &tool, &obj), 0);
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, g_t_ns), 0);
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, g_t_ns), -1);      /* already released */

    frames(2 * 20 * 6, NULL, 0);                                     /* unseen for 6 s: LOST */
    CHECK(track(id) != NULL && track(id)->state == ST_LOST);
    CHECK_EQ_INT(tracker_attach(&g_tr, id, &tool, &obj), -1);
}

static void test_detach_without_a_pose_keeps_the_carried_pose(void) {
    sim_reset();
    uint32_t id = settle_gear(0.50, 0.00);
    wfs_pose_t tool = pose_at(0.50, 0.00, 0.05), obj = pose_at(0.50, 0.00, 0.015);
    CHECK_EQ_INT(tracker_attach(&g_tr, id, &tool, &obj), 0);
    wfs_pose_t t2 = pose_at(0.70, 0.10, 0.30);
    frame(NULL, 0, &t2, NULL);
    CHECK_EQ_INT(tracker_detach(&g_tr, id, NULL, g_t_ns), 0);
    CHECK_NEAR(track(id)->pose.p[0], 0.70, 1e-9);
    CHECK_NEAR(track(id)->pose.p[2], 0.265, 1e-9);
    CHECK_NEAR(track(id)->var[0], WFS_TRACK_R_POS, 1e-12);
    CHECK(track(id)->t_moved_ns == g_t_ns);
}

static void test_a_far_blob_is_not_taken_by_the_pinned_track(void) {
    sim_reset();
    uint32_t id = settle_gear(0.50, 0.00);
    wfs_pose_t tool = pose_at(0.50, 0.00, 0.05), obj = pose_at(0.50, 0.00, 0.015);
    wfs_pose_t where = pose_at(0.80, 0.20, TOTE_Z);
    CHECK_EQ_INT(tracker_attach(&g_tr, id, &tool, &obj), 0);
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, g_t_ns), 0);
    wfs_detection_t far_gear = gear_at(0.80 - 0.15, 0.20, TOTE_Z);   /* 15 cm: outside the gate */
    frames(WFS_TRACK_CONFIRM_HITS, &far_gear, 1);
    CHECK_EQ_INT(track(id)->state, ST_OCCLUDED);
    CHECK(track(id + 1) != NULL);                                     /* it became a new object */
    CHECK_EQ_INT(n_used(), 2);
}

/* Two stale tracks, one blob exactly between them. A plain tie goes to the lower index; a
 * released object gets the blob. */
static void test_pinned_track_wins_a_tie(void) {
    for (int pinned = 0; pinned < 2; pinned++) {
        sim_reset();
        wfs_detection_t d[2] = { gear_at(0.60, 0.00, GEAR_Z), gear_at(0.64, 0.00, GEAR_Z) };
        frames(WFS_TRACK_CONFIRM_HITS + 5, d, 2);
        CHECK(track(FIRST_ID) != NULL && track(FIRST_ID + 1) != NULL);
        if (pinned) {
            wfs_pose_t tool = pose_at(0.64, 0.0, 0.05), obj = pose_at(0.64, 0.0, GEAR_Z);
            CHECK_EQ_INT(tracker_attach(&g_tr, FIRST_ID + 1, &tool, &obj), 0);
            CHECK_EQ_INT(tracker_detach(&g_tr, FIRST_ID + 1, &obj, g_t_ns), 0);
        }
        wfs_detection_t mid = gear_at(0.62, 0.00, GEAR_Z);
        frame(&mid, 1, NULL, NULL);
        int first_got_it = track(FIRST_ID)->state != ST_OCCLUDED;
        int second_got_it = track(FIRST_ID + 1)->state != ST_OCCLUDED;
        CHECK_EQ_INT(first_got_it, pinned ? 0 : 1);
        CHECK_EQ_INT(second_got_it, pinned ? 1 : 0);
        CHECK_EQ_INT(n_used(), 2);
    }
}

static void test_the_pin_expires(void) {
    sim_reset();
    uint32_t id = settle_gear(0.50, 0.00);
    wfs_pose_t tool = pose_at(0.50, 0.00, 0.05), obj = pose_at(0.50, 0.00, 0.015);
    CHECK_EQ_INT(tracker_attach(&g_tr, id, &tool, &obj), 0);
    uint64_t t_rel = g_t_ns;
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &obj, t_rel), 0);
    frames(20, NULL, 0);                                  /* 1.0 s: inside the window */
    CHECK_EQ_INT(track(id)->pinned, 1);
    frames(11, NULL, 0);                                  /* 1.55 s: past it */
    CHECK(g_t_ns > t_rel + WINDOW_NS);
    CHECK_EQ_INT(track(id)->pinned, 0);
    wfs_detection_t d = gear_at(0.50, 0.00, GEAR_Z);   /* a late sighting still matches, plainly */
    frames(2, &d, 1);
    CHECK_EQ_INT(track(id)->state == ST_OCCLUDED, 0);
    CHECK_EQ_INT(n_used(), 1);
}

int main(void) {
    test_d_no_identity_swap_when_both_are_seen();
    test_d_planner_error_toward_the_neighbour();
    test_d_hidden_released_gear_does_not_take_the_neighbours_blob();
    test_attach_follows_the_tool_in_position_and_orientation();
    test_attach_and_detach_refuse_what_they_cannot_do();
    test_detach_without_a_pose_keeps_the_carried_pose();
    test_a_far_blob_is_not_taken_by_the_pinned_track();
    test_pinned_track_wins_a_tie();
    test_the_pin_expires();
    return UT_DONE();
}
