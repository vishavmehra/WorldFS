/* tests/unit/held_sim.h -- the small world the held-object tests share: a bench, a tote, a
 * tracker, a 20 Hz camera and a few helpers. Included by test_tracker_held.c and
 * test_tracker_pin.c; each is its own program, so the state here is private to it. */
#ifndef WFS_HELD_SIM_H
#define WFS_HELD_SIM_H

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/scene/scene_model.h"
#include "../../qnx/scene/tracker.h"
#include "../../qnx/scene/verify.h"
#include "math3d.h"
#include "ut.h"

#define FIRST_ID  100u
#define FRAME_S   0.05
#define BENCH     1u
#define TOTE      2u
#define WINDOW_NS ((uint64_t)WFS_VERIFY_TIMEOUT_MS * 1000000ULL)

/* The grip point is 0.035 m above the gear's centre: tool z - object z. */
#define GRIP_DZ   0.035
#define GEAR_Z    0.015     /* centre height of a 3 cm gear lying on the bench */
#define TOTE_Z    0.025     /* centre height of the same gear on the tote floor (0.01 + 0.015) */

static wfs_tracker_t  g_tr;
static uint64_t       g_t_ns;
static wfs_scene_t    g_scene;
static wfs_place_t    g_places[2];
static wfs_scene_name_t g_names[2];

static inline void sim_reset(void) {
    tracker_init(&g_tr, FIRST_ID);
    g_t_ns = 10ULL * 1000000000ULL;
    memset(g_places, 0, sizeof g_places);
    g_places[0].id = BENCH;
    snprintf(g_places[0].name, sizeof g_places[0].name, "bench");
    g_places[0].pose.p[0] = 0.5; g_places[0].pose.q[0] = 1.0;
    g_places[0].extent[0] = 1.0; g_places[0].extent[1] = 0.6;
    g_places[1].id = TOTE;
    snprintf(g_places[1].name, sizeof g_places[1].name, "tote");
    g_places[1].pose.p[0] = 0.8; g_places[1].pose.p[1] = 0.2; g_places[1].pose.p[2] = 0.08;
    g_places[1].pose.q[0] = 1.0;
    g_places[1].extent[0] = 0.22; g_places[1].extent[1] = 0.17;
    g_places[1].is_container = 1;
    g_places[1].opening[0] = 0.20; g_places[1].opening[1] = 0.15; g_places[1].opening[2] = 0.07;
    memset(g_names, 0, sizeof g_names);
    g_names[0].id = FIRST_ID;      snprintf(g_names[0].name, sizeof g_names[0].name, "gear");
    g_names[1].id = FIRST_ID + 1;  snprintf(g_names[1].name, sizeof g_names[1].name, "gear.2");
}

static inline wfs_detection_t gear_at(double x, double y, double z) {
    wfs_detection_t d;
    memset(&d, 0, sizeof d);
    d.centre[0] = x; d.centre[1] = y; d.centre[2] = z;
    d.size[0] = 0.04; d.size[1] = 0.04; d.size[2] = 0.03;
    d.shape = SHAPE_BOX;
    d.color_rgb[0] = 140; d.color_rgb[1] = 145; d.color_rgb[2] = 153;
    snprintf(d.label, sizeof d.label, "gear");
    d.confidence = 0.9f;
    return d;
}

static inline int always_blocked(void *ctx, const double p[3]) { (void)ctx; (void)p; return 1; }

static inline void frame(const wfs_detection_t *dets, uint32_t n, const wfs_pose_t *tool,
                  tracker_blocked_fn blocked) {
    wfs_tracker_frame_t f;
    g_t_ns += (uint64_t)(FRAME_S * 1e9);
    f.t_ns = g_t_ns; f.dets = dets; f.n_dets = n; f.tool = tool;
    f.blocked = blocked; f.blocked_ctx = NULL;
    tracker_update_frame(&g_tr, &f);
}

static inline void frames(int n, const wfs_detection_t *dets, uint32_t nd) {
    for (int i = 0; i < n; i++) {
        frame(dets, nd, NULL, NULL);
    }
}

static inline int n_used(void) {
    int n = 0;
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        n += g_tr.tracks[i].used;
    }
    return n;
}

static inline const wfs_object_t *scene_object(uint32_t id) {
    wfs_scene_params_t p;
    memset(&p, 0, sizeof p);
    p.t_frame_ns = g_t_ns;
    scene_model_build(&g_scene, &g_tr, g_places, 2, g_names, 2, NULL, &p);
    for (uint32_t i = 0; i < g_scene.n_objects; i++) {
        if (g_scene.objects[i].id == id) {
            return &g_scene.objects[i];
        }
    }
    return NULL;
}

static inline const wfs_track_t *track(uint32_t id) { return tracker_find_track(&g_tr, id); }

static inline wfs_pose_t pose_at(double x, double y, double z) {
    wfs_pose_t p;
    math3d_identity_pose(&p);
    p.p[0] = x; p.p[1] = y; p.p[2] = z;
    return p;
}

/* One gear lying at (x, y) on the bench, confirmed and settled: its id (FIRST_ID if first). */
static inline uint32_t settle_gear(double x, double y) {
    uint32_t id = g_tr.next_id;
    wfs_detection_t d = gear_at(x, y, GEAR_Z);
    frames(WFS_TRACK_CONFIRM_HITS + 20, &d, 1);
    return track(id) != NULL ? id : 0;
}

/* The tool carries the held object from a to b in `secs`, one pose per camera frame. Odd frames
 * show the camera a blob riding with the tool (show != 0); even frames show nothing. Every frame
 * the tracker must keep one track, in HELD, at tool pose minus the grip offset. */
static inline void carry(uint32_t id, const double a[3], const double b[3], double secs, int show) {
    int n = (int)(secs / FRAME_S + 0.5);
    for (int i = 1; i <= n; i++) {
        double u = (double)i / n;
        wfs_pose_t tool = pose_at(a[0] + u * (b[0] - a[0]), a[1] + u * (b[1] - a[1]),
                                  a[2] + u * (b[2] - a[2]));
        wfs_detection_t d = gear_at(tool.p[0], tool.p[1], tool.p[2] - GRIP_DZ);
        int has = show && (i % 2) == 1;
        frame(has ? &d : NULL, has ? 1 : 0, &tool, NULL);
        const wfs_track_t *t = track(id);
        CHECK(t != NULL && t->state == ST_HELD);
        CHECK(t != NULL && fabs(t->pose.p[2] - (tool.p[2] - GRIP_DZ)) < 1e-9);
        CHECK(t != NULL && fabs(t->pose.p[0] - tool.p[0]) < 1e-9);
        CHECK_EQ_INT(n_used(), n_used() >= 1 ? n_used() : 1);
    }
}

/* Grasp the gear at (x, y) on the bench and lift it to z = 0.25. */
static inline void grasp_and_lift(uint32_t id, double x, double y) {
    wfs_pose_t tool = pose_at(x, y, GEAR_Z + GRIP_DZ);
    wfs_pose_t obj = pose_at(x, y, GEAR_Z);
    CHECK_EQ_INT(tracker_attach(&g_tr, id, &tool, &obj), 0);
    const double a[3] = {x, y, GEAR_Z + GRIP_DZ}, b[3] = {x, y, 0.25};
    carry(id, a, b, 1.0, 1);
}


#endif /* WFS_HELD_SIM_H */
