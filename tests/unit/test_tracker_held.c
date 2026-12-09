// SOURCES: qnx/scene/tracker.c qnx/scene/verify.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/eyes/sanitize.c
/* tests/unit/test_tracker_held.c -- carrying an object and verifying the move, through the
 * tracker, the scene model and the verification predicate. Sequences of the lane brief:
 *   (a) grasp, carry (hidden or moving with the tool), release in the tote: same id and name;
 *   (b) dropped mid-carry and seen elsewhere: verification fails honestly;
 *   (c) never seen again within the window: fails;
 *   (e) the arm still hides the object at release: verification waits, inside the window.
 * (d), the same-class neighbour, and the calls on their own are in test_tracker_pin.c.
 * Camera at 20 Hz. Expected poses are worked out by hand from the layout in held_sim.h. */
#include "held_sim.h"

/* ---- (a) carried, released, found again --------------------------------------------------- */

static void test_a_same_id_and_name_after_the_carry(void) {
    sim_reset();
    uint32_t id = settle_gear(0.55, -0.20);
    CHECK_EQ_INT(id, FIRST_ID);
    grasp_and_lift(id, 0.55, -0.20);
    const double top[3] = {0.55, -0.20, 0.25};
    const double over[3] = {0.80, 0.20, 0.25};
    const double down[3] = {0.80, 0.20, TOTE_Z + GRIP_DZ};
    carry(id, top, over, 2.0, 0);                      /* hidden by the arm the whole way */
    carry(id, over, down, 1.0, 1);                     /* then visible, riding with the tool */
    CHECK_EQ_INT(n_used(), 1);                         /* no second object was born */

    wfs_pose_t where = pose_at(0.80, 0.20, TOTE_Z);
    uint64_t t_rel = g_t_ns;
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, t_rel), 0);
    wfs_verify_t v;
    wfs_verify_result_t r;
    scene_verify_start(&v, id, TOTE, &where, t_rel);

    /* the arm withdraws: 0.2 s with the gear hidden, then it is seen 1 mm off the expected pose */
    wfs_detection_t d = gear_at(0.801, 0.199, TOTE_Z);
    int verified_at = -1;
    for (int i = 1; i <= 30 && verified_at < 0; i++) {
        int visible = i > 4;
        frame(visible ? &d : NULL, visible ? 1 : 0, NULL, NULL);
        wfs_scene_params_t p;
        memset(&p, 0, sizeof p);
        p.t_frame_ns = g_t_ns;
        scene_model_build(&g_scene, &g_tr, g_places, 2, g_names, 2, NULL, &p);
        int s = scene_verify_move(&v, &g_scene, g_t_ns, &r);
        if (!visible) {
            CHECK_EQ_INT(s, WFS_VERIFY_NOT_YET);       /* waiting, not failing */
        }
        if (s == WFS_VERIFY_VERIFIED) {
            verified_at = i;
        }
        CHECK(s != WFS_VERIFY_FAILED);
    }
    CHECK(verified_at > 4);
    CHECK(verified_at > 0 && (uint64_t)verified_at * 50000000ULL < WINDOW_NS);

    const wfs_object_t *o = scene_object(id);
    CHECK(o != NULL);
    if (o != NULL) {
        CHECK_EQ_INT(o->id, FIRST_ID);
        CHECK_STR_EQ(o->name, "gear");             /* the name table maps id to name: unchanged */
        CHECK_STR_EQ(o->cls, "gear");
        CHECK_EQ_INT(o->parent_id, TOTE);
        CHECK_NEAR(o->pose.p[0], 0.80, 0.003);
        CHECK_NEAR(o->pose.p[1], 0.20, 0.003);
    }
    CHECK_EQ_INT(n_used(), 1);
    CHECK_EQ_INT(g_tr.next_id, FIRST_ID + 1);          /* no id was spent on a stand-in */
    CHECK(track(id) != NULL && track(id)->pinned == 0);   /* the pin ended at the match */
}

/* ---- (b) it fell on the way ---------------------------------------------------------------- */

/* The arm closes on the gear, but it slips out at the top of the lift and lands at (0.62, -0.05).
 * The arm does not know: it carries the idea of the gear over the tote and lets go. */
static void test_b_dropped_far_away_fails_lost(void) {
    sim_reset();
    uint32_t id = settle_gear(0.55, -0.20);
    grasp_and_lift(id, 0.55, -0.20);
    wfs_detection_t fallen = gear_at(0.62, -0.05, GEAR_Z);
    frames(WFS_TRACK_CONFIRM_HITS + 2, &fallen, 1);     /* the camera sees a gear on the bench */
    const wfs_track_t *stray = track(FIRST_ID + 1);
    CHECK(stray != NULL);                               /* it is a new object: id 101 */
    CHECK(stray != NULL && fabs(stray->pose.p[0] - 0.62) < 1e-6);
    CHECK_EQ_INT(track(id)->state, ST_HELD);

    wfs_pose_t where = pose_at(0.80, 0.20, TOTE_Z);
    uint64_t t_rel = g_t_ns;
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, t_rel), 0);
    wfs_verify_t v;
    wfs_verify_result_t r;
    scene_verify_start(&v, id, TOTE, &where, t_rel);

    int status = WFS_VERIFY_NOT_YET;
    int frames_run = 0;
    for (int i = 1; i <= 40 && status == WFS_VERIFY_NOT_YET; i++) {
        frame(&fallen, 1, NULL, NULL);
        frames_run = i;
        scene_object(id);
        status = scene_verify_move(&v, &g_scene, g_t_ns, &r);
        if (status == WFS_VERIFY_NOT_YET) {
            CHECK((uint64_t)i * 50000000ULL < WINDOW_NS);
        }
    }
    CHECK_EQ_INT(status, WFS_VERIFY_FAILED);
    CHECK_EQ_INT(r.why, WFS_VERIFY_WHY_LOST);
    CHECK_EQ_INT(frames_run, WFS_VERIFY_TIMEOUT_MS / 50);   /* at the window's end, not before */
    /* identities stayed put: 100 was not handed the stray blob, 101 stayed where it fell */
    CHECK(track(id)->state == ST_OCCLUDED && fabs(track(id)->pose.p[0] - 0.80) < 1e-9);
    CHECK(track(FIRST_ID + 1) != NULL && fabs(track(FIRST_ID + 1)->pose.p[0] - 0.62) < 1e-3);
    CHECK_EQ_INT(n_used(), 2);
}

/* It slips out over the tote's edge and lands 3.6 cm from the placement pose, on the bench.
 * That is inside the pin gate, so the camera hands it back its own id, and the verification
 * says where it really is. */
static void test_b_dropped_near_by_fails_slipped(void) {
    sim_reset();
    uint32_t id = settle_gear(0.55, -0.20);
    grasp_and_lift(id, 0.55, -0.20);
    const double top[3] = {0.55, -0.20, 0.25}, over[3] = {0.80, 0.255, 0.25};
    carry(id, top, over, 2.0, 0);

    wfs_pose_t where = pose_at(0.80, 0.255, TOTE_Z);   /* inside the tote's opening */
    uint64_t t_rel = g_t_ns;
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, t_rel), 0);
    wfs_verify_t v;
    wfs_verify_result_t r;
    scene_verify_start(&v, id, TOTE, &where, t_rel);

    wfs_detection_t d = gear_at(0.80, 0.29, GEAR_Z);   /* just outside the opening (y > 0.275) */
    int status = WFS_VERIFY_NOT_YET;
    for (int i = 1; i <= 30 && status == WFS_VERIFY_NOT_YET; i++) {
        frame(&d, 1, NULL, NULL);
        scene_object(id);
        status = scene_verify_move(&v, &g_scene, g_t_ns, &r);
        CHECK(status != WFS_VERIFY_VERIFIED);
    }
    CHECK_EQ_INT(status, WFS_VERIFY_FAILED);
    CHECK_EQ_INT(r.why, WFS_VERIFY_WHY_SLIPPED);
    CHECK_EQ_INT(r.where_known, 1);
    CHECK_EQ_INT(r.where_parent, BENCH);
    CHECK_NEAR(r.where.p[1], 0.29, 0.004);
    CHECK_EQ_INT(n_used(), 1);                          /* the same object, found where it is */
    CHECK_EQ_INT(g_tr.next_id, FIRST_ID + 1);
}

/* ---- (c) never seen again ------------------------------------------------------------------ */

static void test_c_not_seen_in_the_window_fails(void) {
    sim_reset();
    uint32_t id = settle_gear(0.55, -0.20);
    grasp_and_lift(id, 0.55, -0.20);
    const double top[3] = {0.55, -0.20, 0.25}, over[3] = {0.80, 0.20, 0.25};
    carry(id, top, over, 2.0, 0);

    wfs_pose_t where = pose_at(0.80, 0.20, TOTE_Z);
    uint64_t t_rel = g_t_ns;
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, t_rel), 0);
    CHECK_EQ_INT(track(id)->state, ST_OCCLUDED);       /* put down, not yet seen */
    CHECK_EQ_INT(track(id)->pinned, 1);
    CHECK(track(id)->pin_until_ns == t_rel + WINDOW_NS);
    wfs_verify_t v;
    wfs_verify_result_t r;
    scene_verify_start(&v, id, TOTE, &where, t_rel);

    int n = (int)(WINDOW_NS / 50000000ULL);            /* frames in the window */
    for (int i = 1; i <= n + 4; i++) {
        frame(NULL, 0, NULL, NULL);                    /* a clear view of an empty tote */
        scene_object(id);
        int s = scene_verify_move(&v, &g_scene, g_t_ns, &r);
        if ((uint64_t)i * 50000000ULL < WINDOW_NS) {
            CHECK_EQ_INT(s, WFS_VERIFY_NOT_YET);
        } else {
            CHECK_EQ_INT(s, WFS_VERIFY_FAILED);
            CHECK_EQ_INT(r.why, WFS_VERIFY_WHY_LOST);
        }
    }
    CHECK(track(id) != NULL && track(id)->state == ST_OCCLUDED);   /* not LOST yet: 5 s limit */
    CHECK_EQ_INT(track(id)->pinned, 0);                 /* the priority ended with the window */
}

/* ---- (e) the arm still hides it at release ------------------------------------------------- */

static void test_e_occluded_at_release_waits_inside_the_window(void) {
    sim_reset();
    uint32_t id = settle_gear(0.55, -0.20);
    grasp_and_lift(id, 0.55, -0.20);
    const double top[3] = {0.55, -0.20, 0.25}, over[3] = {0.80, 0.20, 0.25};
    carry(id, top, over, 2.0, 0);

    wfs_pose_t where = pose_at(0.80, 0.20, TOTE_Z);
    uint64_t t_rel = g_t_ns;
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, t_rel), 0);
    wfs_verify_t v;
    wfs_verify_result_t r;
    scene_verify_start(&v, id, TOTE, &where, t_rel);

    /* the gripper hangs over the tote for 1.0 s (20 frames), the view is blocked */
    for (int i = 1; i <= 20; i++) {
        frame(NULL, 0, NULL, always_blocked);
        scene_object(id);
        CHECK_EQ_INT(scene_verify_move(&v, &g_scene, g_t_ns, &r), WFS_VERIFY_NOT_YET);
        CHECK_EQ_INT(r.why, WFS_VERIFY_WHY_NONE);
        CHECK_EQ_INT(track(id)->state, ST_OCCLUDED);
    }
    /* then the arm is gone and the gear is seen: 1.0 s + 0.05 s is inside the 1.5 s window */
    wfs_detection_t d = gear_at(0.80, 0.20, TOTE_Z);
    int status = WFS_VERIFY_NOT_YET;
    for (int i = 21; i <= 25 && status == WFS_VERIFY_NOT_YET; i++) {
        frame(&d, 1, NULL, NULL);
        scene_object(id);
        status = scene_verify_move(&v, &g_scene, g_t_ns, &r);
        CHECK((uint64_t)i * 50000000ULL < WINDOW_NS);
    }
    CHECK_EQ_INT(status, WFS_VERIFY_VERIFIED);
    CHECK_EQ_INT(n_used(), 1);
}

int main(void) {
    test_a_same_id_and_name_after_the_carry();
    test_b_dropped_far_away_fails_lost();
    test_b_dropped_near_by_fails_slipped();
    test_c_not_seen_in_the_window_fails();
    test_e_occluded_at_release_waits_inside_the_window();
    return UT_DONE();
}
