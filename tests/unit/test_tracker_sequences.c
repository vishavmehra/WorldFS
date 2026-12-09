// SOURCES: qnx/scene/tracker.c qnx/eyes/sanitize.c
/* tests/unit/test_tracker_sequences.c -- scripted sequences through the tracker (master prompt
 * exit tests for lane L4). Each sequence checks the state names and that the id never changes. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "../../qnx/scene/tracker.h"
#include "math3d.h"
#include "ut.h"

#define FIRST_ID   100u
#define FRAME_S    0.05      /* 20 Hz camera in the scripts */

static wfs_tracker_t g_tr;
static uint64_t      g_t_ns;

static void sim_reset(void) {
    tracker_init(&g_tr, FIRST_ID);
    g_t_ns = 1000000000ULL;
}

static wfs_detection_t det_at(double x, double y, double z, const char *label) {
    wfs_detection_t d;
    memset(&d, 0, sizeof d);
    d.centre[0] = x; d.centre[1] = y; d.centre[2] = z;
    d.size[0] = 0.04; d.size[1] = 0.04; d.size[2] = 0.03;
    d.shape = SHAPE_BOX;
    d.color_rgb[0] = 180; d.color_rgb[1] = 40; d.color_rgb[2] = 40;
    if (label != NULL) {
        strncpy(d.label, label, sizeof d.label - 1);
        d.confidence = 0.9f;
    }
    return d;
}

static void frame(double dt_s, const wfs_detection_t *dets, uint32_t n, const wfs_pose_t *tool,
                  tracker_blocked_fn blocked) {
    wfs_tracker_frame_t f;
    g_t_ns += (uint64_t)(dt_s * 1e9);
    f.t_ns = g_t_ns; f.dets = dets; f.n_dets = n; f.tool = tool;
    f.blocked = blocked; f.blocked_ctx = NULL;
    tracker_update_frame(&g_tr, &f);
}

/* Same detections for `seconds`. */
static void run_still(double seconds, const wfs_detection_t *dets, uint32_t n,
                      const wfs_pose_t *tool, tracker_blocked_fn blocked) {
    int frames = (int)(seconds / FRAME_S + 0.5);
    for (int i = 0; i < frames; i++) {
        frame(FRAME_S, dets, n, tool, blocked);
    }
}

static int n_used(void) {
    int n = 0;
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        n += g_tr.tracks[i].used;
    }
    return n;
}

static int always_blocked(void *ctx, const double p[3]) { (void)ctx; (void)p; return 1; }

static uint32_t spawn_confirmed(const wfs_detection_t *d) {
    uint32_t want = g_tr.next_id;
    run_still(FRAME_S * WFS_TRACK_CONFIRM_HITS, d, 1, NULL, NULL);
    return tracker_find_track(&g_tr, want) != NULL ? want : 0;
}

/* ---- Sequences ------------------------------------------------------------------------------ */

static void test_confirm_after_hits(void) {
    sim_reset();
    wfs_detection_t d = det_at(0.30, 0.10, 0.015, "gear");
    for (int i = 1; i < WFS_TRACK_CONFIRM_HITS; i++) {
        frame(FRAME_S, &d, 1, NULL, NULL);
        CHECK(tracker_find_track(&g_tr, FIRST_ID) == NULL);   /* still tentative */
    }
    frame(FRAME_S, &d, 1, NULL, NULL);
    const wfs_track_t *t = tracker_find_track(&g_tr, FIRST_ID);
    CHECK(t != NULL);
    if (t != NULL) {
        CHECK_EQ_INT(t->state, ST_RESTING);
        CHECK_STR_EQ(t->cls, "gear");
        CHECK_NEAR(t->pose.p[0], 0.30, 1e-9);
    }
}

static void test_ghost_uses_no_id(void) {
    sim_reset();
    wfs_detection_t ghost = det_at(0.50, 0.00, 0.02, NULL);
    frame(FRAME_S, &ghost, 1, NULL, NULL);
    frame(FRAME_S, &ghost, 1, NULL, NULL);
    frame(FRAME_S, NULL, 0, NULL, NULL);        /* missed: tentative track is dropped */
    CHECK_EQ_INT(n_used(), 0);
    wfs_detection_t real = det_at(0.30, 0.10, 0.015, "gear");
    CHECK_EQ_INT(spawn_confirmed(&real), FIRST_ID);   /* the ghost did not consume an id */
}

static void test_occluded_then_visible(void) {
    sim_reset();
    wfs_detection_t d = det_at(0.30, 0.10, 0.015, "gear");
    uint32_t id = spawn_confirmed(&d);
    CHECK_EQ_INT(id, FIRST_ID);
    double var_seen = tracker_pos_var(tracker_find_track(&g_tr, id));

    run_still(3.0, NULL, 0, NULL, NULL);        /* hidden 3 s on a clear view: less than LOST_S */
    const wfs_track_t *t = tracker_find_track(&g_tr, id);
    CHECK(t != NULL && t->state == ST_OCCLUDED);
    CHECK(t != NULL && tracker_pos_var(t) > var_seen);   /* doubt grows while unseen */

    run_still(0.5, &d, 1, NULL, NULL);          /* visible again */
    t = tracker_find_track(&g_tr, id);
    CHECK(t != NULL && t->state == ST_RESTING);
    CHECK_EQ_INT(n_used(), 1);                  /* no second track */
    CHECK(t != NULL && tracker_pos_var(t) < 2.0 * WFS_TRACK_R_POS);
}

static void test_blocked_view_keeps_object_longer(void) {
    sim_reset();
    wfs_detection_t d = det_at(0.30, 0.10, 0.015, "gear");
    uint32_t id = spawn_confirmed(&d);
    frame(WFS_TRACK_LOST_S + 5.0, NULL, 0, NULL, always_blocked);
    CHECK_EQ_INT(tracker_find_track(&g_tr, id)->state, ST_OCCLUDED);   /* past LOST_S, blocked */
    frame(WFS_TRACK_OCCL_MAX_S - WFS_TRACK_LOST_S - 5.0 - 1.0, NULL, 0, NULL, always_blocked);
    CHECK_EQ_INT(tracker_find_track(&g_tr, id)->state, ST_OCCLUDED);   /* just inside the limit */
    frame(2.0, NULL, 0, NULL, always_blocked);
    CHECK_EQ_INT(tracker_find_track(&g_tr, id)->state, ST_LOST);       /* past OCCL_MAX_S */
}

static void test_nudged_moving_then_resting(void) {
    sim_reset();
    wfs_detection_t d = det_at(0.30, 0.10, 0.015, "gear");
    uint32_t id = spawn_confirmed(&d);
    run_still(1.0, &d, 1, NULL, NULL);
    CHECK_EQ_INT(tracker_find_track(&g_tr, id)->state, ST_RESTING);

    /* Sensor noise below the move threshold must not flip the state. */
    for (int i = 0; i < 20; i++) {
        wfs_detection_t j = det_at(0.30 + ((i & 1) ? 0.002 : -0.002), 0.10, 0.015, "gear");
        frame(FRAME_S, &j, 1, NULL, NULL);
        CHECK_EQ_INT(tracker_find_track(&g_tr, id)->state, ST_RESTING);
    }

    uint64_t t_nudge = g_t_ns;
    wfs_detection_t n = det_at(0.34, 0.10, 0.015, "gear");   /* pushed 4 cm, inside the gate */
    frame(FRAME_S, &n, 1, NULL, NULL);
    const wfs_track_t *t = tracker_find_track(&g_tr, id);
    CHECK_EQ_INT(t->state, ST_MOVING);
    CHECK(t->t_moved_ns > t_nudge);
    run_still(0.25, &n, 1, NULL, NULL);
    CHECK_EQ_INT(tracker_find_track(&g_tr, id)->state, ST_MOVING);   /* not still for STILL_S yet */
    run_still(3.0, &n, 1, NULL, NULL);
    t = tracker_find_track(&g_tr, id);
    CHECK_EQ_INT(t->state, ST_RESTING);
    CHECK_NEAR(t->pose.p[0], 0.34, 0.002);
    CHECK_EQ_INT(n_used(), 1);
}

static void test_picked_held_placed(void) {
    sim_reset();
    wfs_detection_t d = det_at(0.30, 0.00, 0.015, "gear");
    uint32_t id = spawn_confirmed(&d);
    run_still(1.0, &d, 1, NULL, NULL);

    /* Gripper arrives 10 cm above the object, closes: HOLD pulse. */
    wfs_pose_t tool;
    math3d_identity_pose(&tool);
    math3d_set_v3(tool.p, 0.30, 0.00, 0.115);
    frame(FRAME_S, &d, 1, &tool, NULL);
    CHECK_EQ_INT(tracker_set_held(&g_tr, id, 1), 0);
    frame(FRAME_S, &d, 1, &tool, NULL);
    CHECK_EQ_INT(tracker_find_track(&g_tr, id)->state, ST_HELD);

    /* Carry: the tool moves 20 cm in x and 10 cm in y; the camera sees the object with it. */
    for (int i = 1; i <= 40; i++) {
        tool.p[0] = 0.30 + 0.005 * i;
        tool.p[1] = 0.0025 * i;
        wfs_detection_t seen = det_at(tool.p[0], tool.p[1], 0.015, "gear");
        frame(FRAME_S, &seen, 1, &tool, NULL);
        const wfs_track_t *t = tracker_find_track(&g_tr, id);
        CHECK_EQ_INT(t->state, ST_HELD);
        CHECK_NEAR(t->pose.p[0], tool.p[0], 1e-9);
        CHECK_NEAR(t->pose.p[2], 0.015, 1e-9);        /* keeps its offset below the tool */
    }
    CHECK_EQ_INT(n_used(), 1);                        /* no duplicate born at the gripper */

    /* Place: release at (0.50, 0.10), object seen there. */
    CHECK_EQ_INT(tracker_set_held(&g_tr, id, 0), 0);
    wfs_detection_t at_place = det_at(0.50, 0.10, 0.015, "gear");
    frame(FRAME_S, &at_place, 1, &tool, NULL);
    const wfs_track_t *t = tracker_find_track(&g_tr, id);
    CHECK_EQ_INT(t->state, ST_MOVING);                /* the arm only just put it down */
    run_still(2.0, &at_place, 1, &tool, NULL);
    t = tracker_find_track(&g_tr, id);
    CHECK_EQ_INT(t->state, ST_RESTING);
    CHECK_NEAR(t->pose.p[0], 0.50, 0.002);
    CHECK_EQ_INT(t->id, id);
    CHECK_EQ_INT(n_used(), 1);
}

static void test_birth_near_gripper_only_when_held(void) {
    /* Control: nothing held, a blob at the gripper does spawn a (tentative) track. */
    sim_reset();
    wfs_pose_t tool;
    math3d_identity_pose(&tool);
    math3d_set_v3(tool.p, 0.50, 0.20, 0.10);
    wfs_detection_t blob = det_at(0.50, 0.20, 0.10, NULL);
    frame(FRAME_S, &blob, 1, &tool, NULL);
    CHECK_EQ_INT(n_used(), 1);

    /* With an object held, the same blob does not. */
    sim_reset();
    wfs_detection_t d = det_at(0.30, 0.00, 0.015, "gear");
    uint32_t id = spawn_confirmed(&d);
    tool.p[0] = 0.30; tool.p[1] = 0.0; tool.p[2] = 0.115;
    frame(FRAME_S, &d, 1, &tool, NULL);
    tracker_set_held(&g_tr, id, 1);
    frame(FRAME_S, &d, 1, &tool, NULL);
    wfs_detection_t arm = det_at(0.33, 0.02, 0.10, NULL);   /* within the gate of the tool */
    for (int i = 0; i < 20; i++) {
        frame(FRAME_S, &arm, 1, &tool, NULL);
    }
    CHECK_EQ_INT(n_used(), 1);
}

static void test_unseen_past_lost_limit(void) {
    sim_reset();
    wfs_detection_t d = det_at(0.30, 0.10, 0.015, "gear");
    uint32_t id = spawn_confirmed(&d);
    run_still(WFS_TRACK_LOST_S - 0.5, NULL, 0, NULL, NULL);
    CHECK_EQ_INT(tracker_find_track(&g_tr, id)->state, ST_OCCLUDED);
    run_still(1.0, NULL, 0, NULL, NULL);
    CHECK_EQ_INT(tracker_find_track(&g_tr, id)->state, ST_LOST);
    CHECK_EQ_INT(tracker_find_track(&g_tr, id)->id, id);

    /* The same place seen again later is a new object: ids are never reused. */
    uint32_t id2 = spawn_confirmed(&d);
    CHECK_EQ_INT(id2, id + 1);
    CHECK_EQ_INT(tracker_find_track(&g_tr, id)->state, ST_LOST);   /* old one stays lost */
}

static void test_detection_outside_gate_is_new_object(void) {
    sim_reset();
    wfs_detection_t d = det_at(0.30, 0.10, 0.015, "gear");
    uint32_t id = spawn_confirmed(&d);
    wfs_detection_t far = det_at(0.30 + WFS_TRACK_GATE_M + 0.02, 0.10, 0.015, "gear");
    frame(FRAME_S, &far, 1, NULL, NULL);
    CHECK_EQ_INT(n_used(), 2);                              /* tentative twin, not a match */
    CHECK_EQ_INT(tracker_find_track(&g_tr, id)->state, ST_OCCLUDED);
}

static void test_two_objects_crossing(void) {
    sim_reset();
    /* Same size, colour and label; they pass 3 cm apart at 10 cm/s. */
    wfs_detection_t a = det_at(0.20, 0.10, 0.015, "gear");
    wfs_detection_t b = det_at(0.40, 0.13, 0.015, "gear");
    uint32_t id_a = g_tr.next_id, id_b = g_tr.next_id + 1;
    for (int i = 0; i < WFS_TRACK_CONFIRM_HITS; i++) {
        wfs_detection_t both[2] = { a, b };
        frame(FRAME_S, both, 2, NULL, NULL);
    }
    CHECK(tracker_find_track(&g_tr, id_a) != NULL);
    CHECK(tracker_find_track(&g_tr, id_b) != NULL);

    for (int i = 1; i <= 40; i++) {
        a.centre[0] = 0.20 + 0.005 * i;
        b.centre[0] = 0.40 - 0.005 * i;
        wfs_detection_t both[2] = { a, b };
        if (i & 1) {                                   /* order of detections must not matter */
            both[0] = b; both[1] = a;
        }
        frame(FRAME_S, both, 2, NULL, NULL);
        const wfs_track_t *ta = tracker_find_track(&g_tr, id_a);
        const wfs_track_t *tb = tracker_find_track(&g_tr, id_b);
        CHECK(math3d_dist_v3(ta->pose.p, a.centre) < 0.02);   /* each id stays on its object */
        CHECK(math3d_dist_v3(tb->pose.p, b.centre) < 0.02);
    }
    wfs_detection_t both[2] = { a, b };
    run_still(2.0, both, 2, NULL, NULL);
    const wfs_track_t *ta = tracker_find_track(&g_tr, id_a);
    const wfs_track_t *tb = tracker_find_track(&g_tr, id_b);
    CHECK_NEAR(ta->pose.p[0], 0.40, 0.003);
    CHECK_NEAR(tb->pose.p[0], 0.20, 0.003);
    CHECK_EQ_INT(ta->state, ST_RESTING);
    CHECK_EQ_INT(tb->state, ST_RESTING);
    CHECK_EQ_INT(n_used(), 2);
}

static void test_capacity_and_bad_input(void) {
    sim_reset();
    wfs_detection_t many[WFS_MAX_OBJECTS + 3];
    for (int i = 0; i < WFS_MAX_OBJECTS + 3; i++) {
        many[i] = det_at(0.0 + 0.1 * (i % 8), 0.1 * (i / 8), 0.015, NULL);
    }
    run_still(FRAME_S * WFS_TRACK_CONFIRM_HITS, many, WFS_MAX_OBJECTS + 3, NULL, NULL);
    CHECK_EQ_INT(n_used(), WFS_MAX_OBJECTS);            /* extras ignored, nothing overflows */

    sim_reset();
    wfs_detection_t bad = det_at(NAN, 0.0, 0.0, NULL);
    frame(FRAME_S, &bad, 1, NULL, NULL);
    CHECK_EQ_INT(n_used(), 0);                          /* non-finite blob is ignored */
    frame(FRAME_S, NULL, 3, NULL, NULL);                /* a count with no array: treated as none */
    CHECK_EQ_INT(n_used(), 0);

    /* A lost track's slot is reused when the table is full. */
    sim_reset();
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        many[i] = det_at(0.0 + 0.1 * (i % 8), 0.1 * (i / 8), 0.015, NULL);
    }
    run_still(FRAME_S * WFS_TRACK_CONFIRM_HITS, many, WFS_MAX_OBJECTS, NULL, NULL);
    CHECK_EQ_INT(n_used(), WFS_MAX_OBJECTS);
    frame(WFS_TRACK_LOST_S + 1.0, many + 1, WFS_MAX_OBJECTS - 1, NULL, NULL);   /* #0 vanishes */
    CHECK_EQ_INT(tracker_find_track(&g_tr, FIRST_ID)->state, ST_LOST);
    wfs_detection_t newcomer = det_at(0.95, 0.95, 0.015, NULL);
    run_still(FRAME_S * WFS_TRACK_CONFIRM_HITS, &newcomer, 1, NULL, NULL);
    CHECK(tracker_find_track(&g_tr, FIRST_ID + WFS_MAX_OBJECTS) != NULL);
    CHECK_EQ_INT(g_tr.n_dropped, 0);
}

static void test_label_and_mass_override(void) {
    sim_reset();
    wfs_detection_t d = det_at(0.30, 0.10, 0.015, NULL);
    uint32_t id = spawn_confirmed(&d);
    CHECK_STR_EQ(tracker_find_track(&g_tr, id)->cls, "");
    wfs_detection_t named = det_at(0.30, 0.10, 0.015, "gear");
    frame(FRAME_S, &named, 1, NULL, NULL);
    CHECK_STR_EQ(tracker_find_track(&g_tr, id)->cls, "gear");
    wfs_detection_t weak = det_at(0.30, 0.10, 0.015, "bracket");
    weak.confidence = 0.2f;                              /* a worse guess must not replace it */
    frame(FRAME_S, &weak, 1, NULL, NULL);
    CHECK_STR_EQ(tracker_find_track(&g_tr, id)->cls, "gear");
    CHECK_EQ_INT(tracker_set_mass(&g_tr, id, 0.25, MASS_MEASURED), 0);
    CHECK_NEAR(tracker_find_track(&g_tr, id)->mass_kg, 0.25, 0.0);
    CHECK_EQ_INT(tracker_set_mass(&g_tr, 9999, 0.25, MASS_MEASURED), -1);
    CHECK_EQ_INT(tracker_set_held(&g_tr, 9999, 1), -1);
}

int main(void) {
    test_confirm_after_hits();
    test_ghost_uses_no_id();
    test_occluded_then_visible();
    test_blocked_view_keeps_object_longer();
    test_nudged_moving_then_resting();
    test_picked_held_placed();
    test_birth_near_gripper_only_when_held();
    test_unseen_past_lost_limit();
    test_detection_outside_gate_is_new_object();
    test_two_objects_crossing();
    test_capacity_and_bad_input();
    test_label_and_mass_override();
    return UT_DONE();
}
