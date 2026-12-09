// SOURCES: qnx/scene/scene_model.c qnx/scene/tracker.c qnx/scene/relations.c qnx/scene/mass.c qnx/eyes/sanitize.c
/* tests/unit/test_tracker_nonfinite.c -- the scene block never carries a non-finite pose, size,
 * mass, variance or confidence, whatever the camera, the coprocessor or the arm driver hands the
 * tracker. Three holes were open: a huge but finite detection made an infinite mass, a NaN
 * tracker_set_mass reached the block, and a NaN tool pose (follow_tool, tracker_attach,
 * tracker_detach) made a NaN held pose. A NaN confidence was storable too.
 * Each hostile case below failed before the fix; the sane cases pin that nothing real is
 * refused. */
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/scene/mass.h"
#include "../../qnx/scene/scene_model.h"
#include "../../qnx/scene/tracker.h"
#include "ut.h"

#define FRAME_NS 100000000ULL
#define GOOD_X   0.30
#define GOOD_Z   0.03

static wfs_tracker_t g_tr;
static wfs_scene_t   g_scene;
static uint64_t      g_t_ns;

static wfs_pose_t pose_at(double x, double y, double z) {
    wfs_pose_t p;
    memset(&p, 0, sizeof p);
    p.p[0] = x; p.p[1] = y; p.p[2] = z;
    p.q[0] = 1.0;
    return p;
}

static wfs_detection_t box_at(double x, double size) {
    wfs_detection_t d;
    memset(&d, 0, sizeof d);
    d.shape = SHAPE_BOX;
    d.size[0] = d.size[1] = d.size[2] = size;
    d.centre[0] = x;
    d.centre[2] = GOOD_Z;
    snprintf(d.label, sizeof d.label, "gear");
    d.confidence = 0.9f;
    return d;
}

static void frames(int n, const wfs_detection_t *d, const wfs_pose_t *tool) {
    for (int i = 0; i < n; i++) {
        wfs_tracker_frame_t f;
        memset(&f, 0, sizeof f);
        g_t_ns += FRAME_NS;
        f.t_ns = g_t_ns;
        f.dets = d;
        f.n_dets = d != NULL ? 1 : 0;
        f.tool = tool;
        tracker_update_frame(&g_tr, &f);
    }
}

static void fresh(void) {
    tracker_init(&g_tr, 1);
    g_t_ns = 0;
}

/* Rebuilds the block. Returns how many published fields are not finite. */
static int build_nonfinite(void) {
    wfs_scene_params_t par;
    int bad = 0;
    memset(&par, 0, sizeof par);
    scene_model_build(&g_scene, &g_tr, NULL, 0, NULL, 0, NULL, &par);
    for (uint32_t i = 0; i < g_scene.n_objects; i++) {
        const wfs_object_t *o = &g_scene.objects[i];
        for (int k = 0; k < 3; k++) {
            bad += !isfinite(o->pose.p[k]) + !isfinite(o->size[k]);
        }
        for (int k = 0; k < 4; k++) {
            bad += !isfinite(o->pose.q[k]);
        }
        bad += !isfinite(o->mass_kg) + !isfinite(o->pos_var) + !isfinite(o->confidence);
    }
    return bad;
}

static const wfs_object_t *published(uint32_t id) {
    for (uint32_t i = 0; i < g_scene.n_objects; i++) {
        if (g_scene.objects[i].id == id) {
            return &g_scene.objects[i];
        }
    }
    return NULL;
}

/* One confirmed gear, id 1, at (GOOD_X, 0, GOOD_Z). */
static void one_gear(void) {
    wfs_detection_t d = box_at(GOOD_X, 0.05);
    fresh();
    frames(WFS_TRACK_CONFIRM_HITS + 1, &d, NULL);
}

static void test_sane_is_tracked(void) {
    one_gear();
    CHECK_EQ_INT(build_nonfinite(), 0);
    CHECK_EQ_INT(g_scene.n_objects, 1);
    const wfs_object_t *o = published(1);
    CHECK(o != NULL);
    if (o != NULL) {
        CHECK(o->mass_kg > 0.0);
        CHECK_NEAR(o->pose.p[0], GOOD_X, 0.005);
    }
    wfs_detection_t big = box_at(0.6, WFS_OBJ_MAX_M);   /* the largest real object is fine */
    fresh();
    frames(WFS_TRACK_CONFIRM_HITS + 1, &big, NULL);
    CHECK_EQ_INT(build_nonfinite(), 0);
    CHECK_EQ_INT(g_scene.n_objects, 1);
}

/* A detection whose numbers could overflow a product is not an object. It spawns nothing. */
static void test_hostile_detection_spawns_nothing(void) {
    wfs_detection_t d;
    for (int c = 0; c < 8; c++) {
        d = box_at(GOOD_X, 0.05);
        switch (c) {
        case 0: d.size[0] = d.size[1] = d.size[2] = 1e120; break;           /* mass overflows */
        case 1: d.size[0] = 1.5; break;                                      /* 6x the bound */
        case 2: d.size[1] = -0.05; break;                                    /* negative size */
        case 3: d.centre[2] = DBL_MAX; break;
        case 4: d.centre[0] = 1e300; break;
        case 5: d.centre[1] = -50.0; break;                                  /* not in the room */
        case 6: d.shape = SHAPE_SPHERE; d.height_unknown = 1;
                d.size[0] = 1e308; d.centre[2] = 1e308; break;   /* z is inf in det_effective */
        default: d.centre[0] = NAN; break;
        }
        fresh();
        frames(WFS_TRACK_CONFIRM_HITS + 2, &d, NULL);
        CHECK_EQ_INT(build_nonfinite(), 0);
        CHECK_EQ_INT(g_scene.n_objects, 0);
    }
}

static void test_nonfinite_confidence_is_refused(void) {
    wfs_detection_t d = box_at(GOOD_X, 0.05);
    fresh();
    d.confidence = NAN;
    frames(WFS_TRACK_CONFIRM_HITS + 2, &d, NULL);
    CHECK_EQ_INT(build_nonfinite(), 0);
    CHECK_EQ_INT(g_scene.n_objects, 0);

    one_gear();                                    /* a confirmed track is not poisoned either */
    CHECK_EQ_INT(build_nonfinite(), 0);
    const wfs_object_t *o0 = published(1);
    float before = o0 != NULL ? o0->confidence : -1.0f;
    d.confidence = INFINITY;
    frames(3, &d, NULL);
    d.confidence = NAN;
    frames(3, &d, NULL);
    CHECK_EQ_INT(build_nonfinite(), 0);
    const wfs_object_t *o1 = published(1);
    CHECK(o1 != NULL && before >= 0.0f && o1->confidence == before);
}

static void test_set_mass_refuses_nonfinite_and_negative(void) {
    const double bad[] = { NAN, INFINITY, -INFINITY, -0.5, -DBL_MIN };
    one_gear();
    CHECK_EQ_INT(build_nonfinite(), 0);
    double prior = published(1)->mass_kg;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ_INT(tracker_set_mass(&g_tr, 1, bad[i], MASS_MEASURED), -1);
        CHECK_EQ_INT(build_nonfinite(), 0);
        CHECK_NEAR(published(1)->mass_kg, prior, 1e-12);   /* nothing was stored */
    }
    CHECK_EQ_INT(tracker_set_mass(&g_tr, 1, 0.3, MASS_MEASURED), 0);
    CHECK_EQ_INT(build_nonfinite(), 0);
    CHECK_NEAR(published(1)->mass_kg, 0.3, 1e-12);
    CHECK_EQ_INT(tracker_set_mass(&g_tr, 1, NAN, MASS_VLM), -1);   /* the last good mass stays */
    CHECK_EQ_INT(build_nonfinite(), 0);
    CHECK_NEAR(published(1)->mass_kg, 0.3, 1e-12);
}

static void test_mass_prior_never_overflows(void) {
    const double huge[3] = { 1e120, 1e120, 1e120 };
    const double dense[3] = { 1e102, 1e102, 1e102 };   /* 1e306 m^3 is finite; x 3e4 is not */
    wfs_class_row_t row;
    memset(&row, 0, sizeof row);
    row.density_kg_m3 = WFS_MASS_DENSITY_MAX_KG_M3;
    row.fill_factor = 1.0;
    CHECK(isfinite(mass_volume_m3(SHAPE_BOX, huge)));
    CHECK(isfinite(mass_volume_m3(SHAPE_CYLINDER, huge)));
    CHECK(isfinite(mass_volume_m3(SHAPE_SPHERE, huge)));
    CHECK(isfinite(mass_prior_kg(&row, SHAPE_BOX, dense)));
    CHECK(mass_prior_kg(&row, SHAPE_BOX, dense) >= 0.0);
    const double sane[3] = { 0.1, 0.1, 0.1 };            /* the guard changes nothing real */
    CHECK_NEAR(mass_volume_m3(SHAPE_BOX, sane), 0.001, 1e-15);
    CHECK_NEAR(mass_prior_kg(&row, SHAPE_BOX, sane), 0.001 * WFS_MASS_DENSITY_MAX_KG_M3, 1e-9);
}

/* A held object follows the tool; a tool pose that is not a pose leaves it where it was. */
static void bad_tool_poses(wfs_pose_t out[6]) {
    for (int i = 0; i < 6; i++) {
        out[i] = pose_at(0.4, 0.0, 0.2);
    }
    out[0].p[0] = NAN;
    out[1].p[2] = INFINITY;
    out[2].q[1] = NAN;
    memset(out[3].q, 0, sizeof out[3].q);                 /* finite, but not a rotation */
    out[4].p[1] = 1e300;
    out[5].q[0] = 1e200;                                  /* finite; its square is not */
}

static void test_held_follows_good_tool_and_keeps_pose_on_bad(void) {
    wfs_pose_t bad[6];
    wfs_pose_t grasp = pose_at(GOOD_X, 0.0, 0.2), tool = pose_at(0.4, 0.0, 0.2);
    wfs_pose_t obj = pose_at(GOOD_X, 0.0, GOOD_Z);
    one_gear();
    CHECK_EQ_INT(tracker_attach(&g_tr, 1, &grasp, &obj), 0);
    frames(2, NULL, &tool);
    CHECK_NEAR(tracker_find_track(&g_tr, 1)->pose.p[0], 0.4, 1e-9);   /* it follows */
    bad_tool_poses(bad);
    for (int i = 0; i < 6; i++) {
        frames(2, NULL, &bad[i]);
        CHECK_EQ_INT(build_nonfinite(), 0);
        CHECK_NEAR(published(1)->pose.p[0], 0.4, 1e-9);               /* last good pose */
        CHECK_NEAR(published(1)->pose.p[2], GOOD_Z, 1e-9);
        CHECK_EQ_INT(tracker_find_track(&g_tr, 1)->state, ST_HELD);
    }
    wfs_pose_t next = pose_at(0.5, 0.1, 0.2);
    frames(2, NULL, &next);                                            /* and it follows again */
    CHECK_EQ_INT(build_nonfinite(), 0);
    CHECK_NEAR(published(1)->pose.p[0], 0.5, 1e-9);
    CHECK_NEAR(tracker_find_track(&g_tr, 1)->pose.p[1], 0.1, 1e-9);
}

/* set_held with no good tool pose yet must not capture an offset from a bad one. */
static void test_first_held_frames_with_bad_tool(void) {
    wfs_pose_t bad = pose_at(NAN, 0.0, 0.2), good = pose_at(0.3, 0.0, 0.2);
    one_gear();
    CHECK_EQ_INT(tracker_set_held(&g_tr, 1, 1), 0);
    frames(3, NULL, &bad);
    CHECK_EQ_INT(build_nonfinite(), 0);
    CHECK_NEAR(published(1)->pose.p[0], GOOD_X, 0.005);
    frames(1, NULL, &good);                           /* the offset is taken from this one */
    good.p[0] = 0.4;
    frames(2, NULL, &good);
    CHECK_EQ_INT(build_nonfinite(), 0);
    CHECK_NEAR(published(1)->pose.p[0], GOOD_X + 0.1, 0.006);
}

static void test_attach_refuses_nonfinite_poses(void) {
    wfs_pose_t tool = pose_at(GOOD_X, 0.0, 0.2), obj = pose_at(GOOD_X, 0.0, GOOD_Z);
    wfs_pose_t bad_tool = tool, bad_obj = obj, zero_q = tool;
    bad_tool.p[1] = NAN;
    bad_obj.p[2] = INFINITY;
    memset(zero_q.q, 0, sizeof zero_q.q);
    one_gear();
    CHECK_EQ_INT(tracker_attach(&g_tr, 1, &bad_tool, &obj), -1);
    CHECK_EQ_INT(tracker_attach(&g_tr, 1, &tool, &bad_obj), -1);
    CHECK_EQ_INT(tracker_attach(&g_tr, 1, &zero_q, &obj), -1);
    CHECK_EQ_INT(tracker_find_track(&g_tr, 1)->held, 0);              /* nothing changed */
    CHECK_EQ_INT(build_nonfinite(), 0);
    CHECK_NEAR(published(1)->pose.p[0], GOOD_X, 0.005);
    CHECK_EQ_INT(tracker_attach(&g_tr, 1, &tool, &obj), 0);           /* a good one still works */
    CHECK_EQ_INT(tracker_find_track(&g_tr, 1)->held, 1);
}

/* The arm did let go, so the track is released; a bad release pose only means "keep the last". */
static void test_detach_with_nonfinite_pose_keeps_last_pose(void) {
    wfs_pose_t tool = pose_at(GOOD_X, 0.0, 0.2), obj = pose_at(GOOD_X, 0.0, GOOD_Z);
    wfs_pose_t moved = pose_at(0.4, 0.0, 0.2), bad = pose_at(0.7, NAN, GOOD_Z);
    one_gear();
    CHECK_EQ_INT(tracker_attach(&g_tr, 1, &tool, &obj), 0);
    frames(2, NULL, &moved);
    CHECK_EQ_INT(tracker_detach(&g_tr, 1, &bad, g_t_ns), 0);
    CHECK_EQ_INT(tracker_find_track(&g_tr, 1)->held, 0);
    CHECK_EQ_INT(build_nonfinite(), 0);
    CHECK_NEAR(published(1)->pose.p[0], 0.4, 1e-9);
    CHECK_NEAR(published(1)->pose.p[1], 0.0, 1e-9);

    bad = pose_at(0.7, 0.0, GOOD_Z);
    memset(bad.q, 0, sizeof bad.q);                                   /* not a rotation */
    one_gear();
    CHECK_EQ_INT(tracker_attach(&g_tr, 1, &tool, &obj), 0);
    CHECK_EQ_INT(tracker_detach(&g_tr, 1, &bad, g_t_ns), 0);
    CHECK_EQ_INT(build_nonfinite(), 0);
    CHECK_NEAR(published(1)->pose.q[0], 1.0, 1e-9);

    wfs_pose_t good = pose_at(0.6, 0.1, GOOD_Z);                      /* a good one is taken */
    one_gear();
    CHECK_EQ_INT(tracker_attach(&g_tr, 1, &tool, &obj), 0);
    CHECK_EQ_INT(tracker_detach(&g_tr, 1, &good, g_t_ns), 0);
    CHECK_NEAR(tracker_find_track(&g_tr, 1)->pose.p[0], 0.6, 1e-9);
}

int main(void) {
    test_sane_is_tracked();
    test_hostile_detection_spawns_nothing();
    test_nonfinite_confidence_is_refused();
    test_set_mass_refuses_nonfinite_and_negative();
    test_mass_prior_never_overflows();
    test_held_follows_good_tool_and_keeps_pose_on_bad();
    test_first_held_frames_with_bad_tool();
    test_attach_refuses_nonfinite_poses();
    test_detach_with_nonfinite_pose_keeps_last_pose();
    return UT_DONE();
}
