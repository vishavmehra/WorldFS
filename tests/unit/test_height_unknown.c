// SOURCES: qnx/scene/tracker.c qnx/scene/verify.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/eyes/sanitize.c
/* tests/unit/test_height_unknown.c -- an object whose height the camera did not give (a depth-less
 * camera: where it stands and how wide, not how tall). One flag, wfs_object_t.height_unknown,
 * from the detection through the tracker into the scene, with size[2] the bound WFS_OBJ_MAX_M and
 * the bottom exact. The world is held_sim.h's: a bench (top 0), a tote (rim 0.08, floor 0.01). */
#include <stddef.h>

#include "held_sim.h"

#define BOUND      WFS_OBJ_MAX_M             /* what size[2] becomes */
#define SETTLE     (WFS_TRACK_CONFIRM_HITS + 20)

/* A box 4 x 4 cm standing with its bottom at z_bottom, height not given: size[2] is garbage. */
static wfs_detection_t unk_at(double x, double y, double z_bottom) {
    wfs_detection_t d = gear_at(x, y, z_bottom);
    d.size[2] = NAN;                         /* "ignored": even NaN must not matter */
    d.height_unknown = 1;
    return d;
}

/* The same box with its height measured: bottom z_bottom, height h. */
static wfs_detection_t known_at(double x, double y, double z_bottom, double h) {
    wfs_detection_t d = gear_at(x, y, z_bottom + 0.5 * h);
    d.size[2] = h;
    return d;
}

static uint32_t settle(const wfs_detection_t *d, uint32_t n) {
    uint32_t id = g_tr.next_id;
    frames(SETTLE, d, n);
    return track(id) != NULL ? id : 0;
}

/* ---- the layout the flag lives in --------------------------------------------------------- */

static void test_layout_and_names(void) {
    /* The flag took the first of the three pad bytes after `container`; nothing else moved. */
    CHECK_EQ_INT(offsetof(wfs_object_t, height_unknown), 205);
    CHECK_EQ_INT(offsetof(wfs_object_t, height_unknown),
                 offsetof(wfs_object_t, container) + 1);
    CHECK_EQ_INT(offsetof(wfs_object_t, state), 208);
    CHECK_EQ_INT(sizeof(wfs_object_t), 256);
    CHECK_EQ_INT(sizeof(wfs_scene_t), 22312);
    CHECK_EQ_INT(WFS_SCENE_VERSION, 4);   /* 4: hand_present, t_hand_ns; 3: WFS_CLASS_LEN 36 */
    CHECK_STR_EQ(WFS_TIMING_SHM_NAME, "/wfs_timing");
    CHECK(strcmp(WFS_TIMING_SHM_NAME, WFS_SCENE_SHM_NAME) != 0);
    CHECK(BOUND > 0.0 && BOUND < 1.0);
}

/* ---- the detection becomes a track and an object ------------------------------------------ */

static void test_unknown_height_track_and_object(void) {
    sim_reset();
    wfs_detection_t d = unk_at(0.30, 0.0, 0.0);
    uint32_t id = settle(&d, 1);
    CHECK_EQ_INT(id, FIRST_ID);
    const wfs_track_t *t = track(id);
    CHECK(t != NULL);
    if (t != NULL) {
        CHECK_EQ_INT(t->height_unknown, 1);
        CHECK_NEAR(t->size[0], 0.04, 1e-12);
        CHECK_NEAR(t->size[1], 0.04, 1e-12);
        CHECK_NEAR(t->size[2], BOUND, 1e-12);                 /* not the NaN the caller left */
        CHECK_NEAR(t->pose.p[2], 0.5 * BOUND, 1e-9);          /* bottom 0 + half the bound */
        CHECK_EQ_INT(t->state, ST_RESTING);
    }
    const wfs_object_t *o = scene_object(id);
    CHECK(o != NULL);
    if (o != NULL) {
        CHECK_EQ_INT(o->height_unknown, 1);
        CHECK_NEAR(o->size[2], BOUND, 1e-12);
        CHECK_NEAR(o->pose.p[2] - 0.5 * o->size[2], 0.0, 1e-9);   /* the bottom is the given one */
        CHECK_EQ_INT(o->parent_id, BENCH);                    /* it stands on the bench */
        CHECK_EQ_INT(o->mass_src, MASS_PRIOR);
        wfs_class_row_t row;
        mass_lookup_class(NULL, o->cls, &row);
        CHECK_NEAR(o->mass_kg, 0.04 * 0.04 * BOUND * row.density_kg_m3 * row.fill_factor, 1e-9);
        /* a ceiling: more than the same box would weigh at 3 cm */
        CHECK(o->mass_kg > 0.04 * 0.04 * 0.03 * row.density_kg_m3 * row.fill_factor);
    }
}

/* A measured height is untouched, and the flag is 0 or 1 whatever non-zero the caller wrote. */
static void test_known_height_is_unchanged(void) {
    sim_reset();
    wfs_detection_t d = known_at(0.30, 0.0, 0.0, 0.05);
    uint32_t id = settle(&d, 1);
    const wfs_object_t *o = scene_object(id);
    CHECK(o != NULL);
    if (o != NULL) {
        CHECK_EQ_INT(o->height_unknown, 0);
        CHECK_NEAR(o->size[2], 0.05, 1e-12);
        CHECK_NEAR(o->pose.p[2], 0.025, 1e-9);
    }
    sim_reset();
    d = unk_at(0.30, 0.0, 0.0);
    d.height_unknown = 7;
    id = settle(&d, 1);
    o = scene_object(id);
    CHECK(o != NULL && o->height_unknown == 1);
    CHECK(track(id) != NULL && track(id)->height_unknown == 1);   /* 0 or 1 in the track too */
}

/* The very first sighting already carries the flag (a tracker that confirms at once, or a
 * reader of tentative tracks, must not see a measured height). */
static void test_a_tentative_track_has_the_flag(void) {
    sim_reset();
    wfs_detection_t d = unk_at(0.30, 0.0, 0.0);
    frames(1, &d, 1);
    const wfs_track_t *t = &g_tr.tracks[0];
    CHECK_EQ_INT(t->used, 1);
    CHECK_EQ_INT(t->tentative, 1);
    CHECK_EQ_INT(t->height_unknown, 1);
    CHECK_NEAR(t->size[2], BOUND, 1e-12);
    CHECK_NEAR(t->pose.p[2], 0.5 * BOUND, 1e-9);
}

/* A NaN anywhere but the ignored height is still a bad blob: dropped, nothing born. */
static void test_hostile_detections_are_still_dropped(void) {
    sim_reset();
    wfs_detection_t d[5];
    for (int i = 0; i < 5; i++) {
        d[i] = unk_at(0.30 + 0.1 * i, 0.0, 0.0);
    }
    d[0].size[0] = NAN;
    d[1].centre[2] = INFINITY;
    d[2].centre[0] = NAN;
    d[3].size[1] = -INFINITY;
    d[4].height_unknown = 0;                 /* a measured height must be a number */
    frames(SETTLE, d, 5);
    CHECK_EQ_INT(n_used(), 0);
    d[3] = unk_at(0.60, 0.0, 0.0);
    frames(SETTLE, &d[3], 1);
    CHECK_EQ_INT(n_used(), 1);
}

/* A sphere is as tall as wide: the flag only moves centre[2] from "bottom" to "bottom + r". */
static void test_sphere_is_never_unknown(void) {
    sim_reset();
    wfs_detection_t d = unk_at(0.30, 0.0, 0.0);
    d.shape = SHAPE_SPHERE;
    d.size[0] = d.size[1] = 0.02;
    uint32_t id = settle(&d, 1);
    const wfs_object_t *o = scene_object(id);
    CHECK(o != NULL);
    if (o != NULL) {
        CHECK_EQ_INT(o->height_unknown, 0);
        CHECK_NEAR(o->size[2], 0.02, 1e-12);
        CHECK_NEAR(o->pose.p[2], 0.02, 1e-9);              /* bottom 0 + radius */
        CHECK_EQ_INT(o->parent_id, BENCH);
    }
}

/* ---- the same object through a change of camera ------------------------------------------- */

static void test_switching_between_known_and_unknown_keeps_the_track(void) {
    sim_reset();
    wfs_detection_t k = known_at(0.30, 0.0, 0.0, 0.05);
    wfs_detection_t u = unk_at(0.30, 0.0, 0.0);
    uint32_t id = settle(&k, 1);
    CHECK_EQ_INT(id, FIRST_ID);
    uint64_t moved = track(id)->t_moved_ns;

    frames(1, &u, 1);                            /* the depth camera is replaced by the webcam */
    CHECK(track(id) != NULL && track(id)->state == ST_RESTING);   /* the jump is not motion */
    CHECK(track(id) != NULL && track(id)->t_moved_ns == moved);
    frames(SETTLE, &u, 1);
    CHECK_EQ_INT(n_used(), 1);                   /* same object: no second track, no new id */
    CHECK_EQ_INT(g_tr.next_id, FIRST_ID + 1);
    const wfs_track_t *t = track(id);
    CHECK(t != NULL && t->height_unknown == 1);
    CHECK(t != NULL && t->state == ST_RESTING);  /* the jump of the centre is not motion */
    CHECK(t != NULL && fabs(t->size[2] - BOUND) < 1e-12);
    CHECK(t != NULL && fabs(t->pose.p[2] - 0.5 * BOUND) < 1e-9);

    frames(SETTLE, &k, 1);                       /* and back */
    CHECK_EQ_INT(n_used(), 1);
    CHECK_EQ_INT(g_tr.next_id, FIRST_ID + 1);
    t = track(id);
    CHECK(t != NULL && t->height_unknown == 0);
    CHECK(t != NULL && t->state == ST_RESTING);
    CHECK(t != NULL && fabs(t->size[2] - 0.05) < 1e-12);
    CHECK(t != NULL && fabs(t->pose.p[2] - 0.025) < 1e-9);
}

/* Two neighbours, one tall and measured, one webcam-seen: matched by where they stand, not by a
 * height one of them does not have. */
static void test_mixed_neighbours_keep_their_own_tracks(void) {
    sim_reset();
    wfs_detection_t d[2] = { known_at(0.30, 0.00, 0.0, 0.05), unk_at(0.30, 0.10, 0.0) };
    frames(SETTLE, d, 2);
    CHECK_EQ_INT(n_used(), 2);
    const wfs_track_t *a = track(FIRST_ID), *b = track(FIRST_ID + 1);
    CHECK(a != NULL && b != NULL);
    if (a != NULL && b != NULL) {
        CHECK_EQ_INT(a->height_unknown, 0);
        CHECK_EQ_INT(b->height_unknown, 1);
        CHECK_NEAR(a->pose.p[1], 0.00, 1e-3);
        CHECK_NEAR(b->pose.p[1], 0.10, 1e-3);
    }
}

/* A measured track and an unknown-height one, 3 cm apart, and a webcam blob on the measured one's
 * footprint: it is the measured one's blob (same bottom, same place), not the near neighbour's,
 * whatever the heights say. */
static void test_a_mixed_match_goes_by_footprint(void) {
    sim_reset();
    wfs_detection_t d[2] = { known_at(0.30, 0.00, 0.0, 0.05), unk_at(0.30, 0.03, 0.0) };
    frames(SETTLE, d, 2);
    CHECK_EQ_INT(n_used(), 2);
    wfs_detection_t u = unk_at(0.30, 0.00, 0.0);
    frames(1, &u, 1);
    const wfs_track_t *a = track(FIRST_ID), *b = track(FIRST_ID + 1);
    CHECK(a != NULL && b != NULL);
    if (a != NULL && b != NULL) {
        CHECK_EQ_INT(a->t_seen_ns, g_t_ns);      /* A was matched this frame ... */
        CHECK(b->t_seen_ns < g_t_ns);            /* ... and B was not */
    }
}

/* The comparison by bottoms takes a sphere's whole height (2 r) into account: a 20 cm ball sitting
 * where an unknown-height box stood is that object, although the centres are 10 cm apart. */
static void test_a_sphere_in_a_mixed_match_is_compared_by_its_bottom(void) {
    sim_reset();
    wfs_detection_t u = unk_at(0.30, 0.0, 0.0);
    uint32_t id = settle(&u, 1);
    wfs_detection_t ball = unk_at(0.30, 0.0, 0.0);      /* flagged, but a sphere: not unknown */
    ball.shape = SHAPE_SPHERE;
    ball.size[0] = ball.size[1] = 0.20;
    frames(1, &ball, 1);
    CHECK_EQ_INT(n_used(), 1);
    CHECK(track(id) != NULL && track(id)->shape == SHAPE_SPHERE);
}

/* ---- relations: only the bottom of an unknown-height object is known ---------------------- */

static void test_nothing_stands_on_a_guessed_top(void) {
    sim_reset();
    /* A: unknown height, bottom 0. B: measured, resting at the guessed top (0.25) of A. B must not
     * be claimed as "on A": A's top is not known. (Nothing else supports B, so parent 0.) */
    wfs_detection_t d[2] = { unk_at(0.30, 0.0, 0.0), known_at(0.30, 0.0, BOUND, 0.03) };
    frames(SETTLE, d, 2);
    const wfs_object_t *b = scene_object(FIRST_ID + 1);
    CHECK(b != NULL);
    if (b != NULL) {
        CHECK_EQ_INT(b->height_unknown, 0);
        CHECK_EQ_INT(b->parent_id, 0);
    }

    /* The control: the same B on a measured A is on it. */
    sim_reset();
    wfs_detection_t e[2] = { known_at(0.30, 0.0, 0.0, 0.05), known_at(0.30, 0.0, 0.05, 0.03) };
    frames(SETTLE, e, 2);
    b = scene_object(FIRST_ID + 1);
    CHECK(b != NULL && b->parent_id == FIRST_ID);
}

static void test_unknown_height_object_stands_on_a_measured_one(void) {
    sim_reset();
    wfs_detection_t d[2] = { known_at(0.30, 0.0, 0.0, 0.05), unk_at(0.30, 0.0, 0.05) };
    frames(SETTLE, d, 2);
    const wfs_object_t *u = scene_object(FIRST_ID + 1);
    CHECK(u != NULL && u->height_unknown == 1 && u->parent_id == FIRST_ID);   /* by its bottom */
}

static void test_in_the_tote_by_the_bottom(void) {
    sim_reset();
    /* Bottom on the tote floor (0.01): "in" although its guessed centre (0.135) is above the rim.
     * Bottom 3 mm under the floor: still in (the "on" tolerance); 12 mm under: not in, it stands
     * on the bench. Bottom above the rim (0.09 over 0.08): not in. A measured gear: in. */
    wfs_detection_t d[5] = { unk_at(0.77, 0.15, 0.01), unk_at(0.83, 0.15, 0.09),
                             known_at(0.77, 0.25, 0.01, 0.03), unk_at(0.83, 0.25, 0.007),
                             unk_at(0.71, 0.20, -0.002) };
    frames(SETTLE, d, 5);
    const wfs_object_t *o = scene_object(FIRST_ID);
    CHECK(o != NULL && o->parent_id == TOTE);
    o = scene_object(FIRST_ID + 1);
    CHECK(o != NULL && o->parent_id != TOTE);
    o = scene_object(FIRST_ID + 2);
    CHECK(o != NULL && o->parent_id == TOTE);
    o = scene_object(FIRST_ID + 3);
    CHECK(o != NULL && o->parent_id == TOTE);
    o = scene_object(FIRST_ID + 4);
    CHECK(o != NULL && o->parent_id == BENCH);
}

/* A container whose depth is a guess holds nothing: a gear whose centre falls in the guessed
 * volume is not "in" it. The control, the same container with a measured height, holds it. */
static void test_a_guessed_container_holds_nothing(void) {
    static const char CLASSES[] =
        "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on\n"
        "gear,7800,0.45,0,0,1,1\n"
        "tote,950,0.08,0,1,1,0\n"
        "unknown,1000,0.50,1,0,1,0\n";
    static wfs_class_table_t classes;
    static wfs_scene_t scene;
    wfs_scene_params_t p;
    CHECK_EQ_INT(mass_parse_table(&classes, CLASSES, sizeof CLASSES - 1), 3);
    memset(&p, 0, sizeof p);

    for (int measured = 0; measured < 2; measured++) {
        sim_reset();
        /* a tote object (labelled) at (0.30, 0.0) and a gear raised 5 cm, inside its footprint */
        wfs_detection_t d[2];
        d[0] = measured ? known_at(0.30, 0.0, 0.0, 0.10) : unk_at(0.30, 0.0, 0.0);
        d[0].size[0] = d[0].size[1] = 0.20;
        snprintf(d[0].label, sizeof d[0].label, "tote");
        d[1] = known_at(0.30, 0.0, 0.05, 0.03);
        frames(SETTLE, d, 2);
        p.t_frame_ns = g_t_ns;
        scene_model_build(&scene, &g_tr, g_places, 2, g_names, 2, &classes, &p);
        CHECK_EQ_INT(scene.n_objects, 2);
        CHECK_EQ_INT(scene.objects[0].container, 1);
        CHECK_EQ_INT(scene.objects[0].height_unknown, measured ? 0 : 1);
        CHECK_EQ_INT(scene.objects[1].parent_id, measured ? FIRST_ID : 0);
    }
}

/* ---- a whole move of an object whose height nobody knows ---------------------------------- */

static void test_move_verifies_with_unknown_height(void) {
    sim_reset();
    wfs_detection_t d = unk_at(0.55, -0.20, 0.0);
    uint32_t id = settle(&d, 1);
    CHECK_EQ_INT(id, FIRST_ID);

    /* The arm takes it by the centre the system believes in (0.125) and carries it hidden. */
    wfs_pose_t tool = pose_at(0.55, -0.20, 0.5 * BOUND + GRIP_DZ);
    wfs_pose_t obj = pose_at(0.55, -0.20, 0.5 * BOUND);
    CHECK_EQ_INT(tracker_attach(&g_tr, id, &tool, &obj), 0);
    for (int i = 0; i < 40; i++) {
        tool = pose_at(0.55 + 0.25 * i / 40.0, -0.20 + 0.40 * i / 40.0, 0.35);
        frame(NULL, 0, &tool, NULL);
    }
    CHECK(track(id) != NULL && track(id)->state == ST_HELD && track(id)->height_unknown == 1);

    /* Put down on the tote floor: the planner's pose is floor + half the bound. */
    wfs_pose_t where = pose_at(0.80, 0.20, 0.01 + 0.5 * BOUND);
    uint64_t t_rel = g_t_ns;
    CHECK_EQ_INT(tracker_detach(&g_tr, id, &where, t_rel), 0);
    wfs_verify_t v;
    wfs_verify_result_t r;
    scene_verify_start(&v, id, TOTE, &where, t_rel);

    wfs_detection_t seen = unk_at(0.801, 0.199, 0.01);
    int verified_at = -1;
    for (int i = 1; i <= 30 && verified_at < 0; i++) {
        int visible = i > 4;
        frame(visible ? &seen : NULL, visible ? 1 : 0, NULL, NULL);
        wfs_scene_params_t p;
        memset(&p, 0, sizeof p);
        p.t_frame_ns = g_t_ns;
        scene_model_build(&g_scene, &g_tr, g_places, 2, g_names, 2, NULL, &p);
        int s = scene_verify_move(&v, &g_scene, g_t_ns, &r);
        CHECK(s != WFS_VERIFY_FAILED);
        if (s == WFS_VERIFY_VERIFIED) {
            verified_at = i;
        }
    }
    CHECK(verified_at > 4);
    CHECK_EQ_INT(n_used(), 1);
    const wfs_object_t *o = scene_object(id);
    CHECK(o != NULL && o->parent_id == TOTE && o->height_unknown == 1);
}

int main(void) {
    test_layout_and_names();
    test_unknown_height_track_and_object();
    test_known_height_is_unchanged();
    test_a_tentative_track_has_the_flag();
    test_hostile_detections_are_still_dropped();
    test_sphere_is_never_unknown();
    test_switching_between_known_and_unknown_keeps_the_track();
    test_mixed_neighbours_keep_their_own_tracks();
    test_a_mixed_match_goes_by_footprint();
    test_a_sphere_in_a_mixed_match_is_compared_by_its_bottom();
    test_nothing_stands_on_a_guessed_top();
    test_unknown_height_object_stands_on_a_measured_one();
    test_in_the_tote_by_the_bottom();
    test_a_guessed_container_holds_nothing();
    test_move_verifies_with_unknown_height();
    return UT_DONE();
}
