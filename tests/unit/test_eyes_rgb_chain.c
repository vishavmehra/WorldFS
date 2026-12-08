// SOURCES: qnx/eyes/frame_rgb.c qnx/eyes/plane_ray.c qnx/eyes/framerec.c qnx/eyes/sanitize.c
// SOURCES: qnx/eyes/coproc_common.c qnx/eyes/coproc_detect.c qnx/scene/tracker.c
// SOURCES: qnx/scene/relations.c qnx/scene/mass.c qnx/scene/names.c qnx/scene/scene_model.c
// SOURCES: qnx/common/math3d.c
/* tests/unit/test_eyes_rgb_chain.c -- the real-camera path, end to end on the host.
 *
 * A desk scene with known objects is seen by a synthetic camera that gives a JPEG and no depth
 * (D-104). The truth is projected to whole-pixel boxes; the boxes are written as the DET reply
 * text the coprocessor would send (DETS head, then DET lines) and read back with the real C
 * parsers; frame_rgb_detect puts the boxes on the desk; the tracker runs 10 frames; names are
 * made with sanitize_make_name and kept in the name table; scene_model_build assembles the scene.
 *
 * What is asserted, per object: confirmed after exactly WFS_TRACK_CONFIRM_HITS frames, named by
 * its class (gear, gear.2, vial, widget), positioned where frame_rgb's own limits put it. Three
 * objects must not get through: one whose box touches the bottom of the image, one below the
 * confidence floor and one beyond the desk, each dropped and counted every frame. A label
 * that sanitises to nothing ("../..") is named "unknown". Run twice: with exact boxes, and with
 * up to one pixel of noise on every edge. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rgb_rec.h"
#include "ut.h"
#include "../../qnx/eyes/coproc_proto.h"
#include "../../qnx/eyes/sanitize.h"
#include "../../qnx/scene/mass.h"
#include "../../qnx/scene/names.h"
#include "../../qnx/scene/scene_model.h"
#include "../../qnx/scene/tracker.h"

#define Z0          0.0
#define FIRST_ID    100u
#define FRAMES      10
#define FRAME_NS    50000000ull
#define T0_NS       1000000000ull
#define N_SCENE     8
#define N_KEPT      5
#define REQ_ID_BASE 4000u

typedef struct {
    const char *label;
    double conf, cx, cy;      /* the class the model says, how sure, the footprint centre */
    obj_t shape;
    int clip;                 /* the detector cuts the box at the image edge */
} chain_obj_t;

/* The first N_KEPT are real objects on the desk; then one cut by the bottom of the image (it is
 * near the camera and below the frame), one the model is unsure of, and one beyond the desk's
 * far edge. */
static const chain_obj_t SCENE[N_SCENE] = {
    {"gear",   0.92,  0.35, -0.10, {0.040, 0.040, 0.030}, 0},
    {"gear",   0.88,  0.45,  0.08, {0.040, 0.040, 0.030}, 0},
    {"vial",   0.81,  0.55, -0.12, {0.020, 0.020, 0.060}, 0},
    {"widget", 0.74,  0.50,  0.15, {0.050, 0.030, 0.040}, 0},
    {"../..",  0.66,  0.30,  0.10, {0.030, 0.030, 0.030}, 0},
    {"gear",   0.90, -0.08,  0.00, {0.040, 0.040, 0.050}, 1},
    {"vial",   0.30,  0.60,  0.00, {0.020, 0.020, 0.060}, 0},
    {"gear",   0.85,  0.80,  0.00, {0.040, 0.040, 0.030}, 0},
};

static const char CLASSES[] =
    "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on,notes\n"
    "gear,7800,0.45,0,0,1,1,steel\n"
    "vial,2500,0.20,1,0,1,0,glass\n"
    "tote,950,0.08,0,1,1,0,open box\n"
    "unknown,1000,0.50,1,0,1,0,conservative default\n";

static const wfs_desk_rect_t DESK = {0.20, -0.30, 0.70, 0.30};

/* ---- A small deterministic noise source ----------------------------------------------------- */

static uint32_t g_rng = 0x1234ABCDu;
static int noise1(void) {                  /* -1, 0 or +1 */
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return (int)(g_rng % 3u) - 1;
}

/* ---- One frame of the pipeline -------------------------------------------------------------- */

typedef struct {
    wfs_tracker_t tr;
    frame_rgb_stats_t last;
    uint32_t n_det_lines;       /* DET lines parsed, all frames */
    uint32_t n_bad;             /* parse failures, all frames */
} chain_t;

static wfs_class_table_t g_classes;
static wfs_scene_t g_scene;

/* The DET text the coprocessor sends for these boxes: a head line and one line per box. */
static size_t det_reply(const wfs_coproc_det_t *b, const double *conf, int k, uint32_t id,
                        char lines[][160], size_t lens[]) {
    lens[0] = (size_t)snprintf(lines[0], 160, "DETS %u %d\n", id, k);
    for (int i = 0; i < k; i++) {
        lens[i + 1] = (size_t)snprintf(lines[i + 1], 160, "DET %u %d %s %.2f %d %d %d %d\n", id, i,
                                       b[i].label, conf[i], b[i].x0, b[i].y0, b[i].x1, b[i].y1);
    }
    return (size_t)k + 1;
}

static void run_frame(chain_t *c, const cam_t *cam, int f, int noise,
                      const wfs_coproc_det_t *truth) {
    framerec_t rec;
    CHECK_EQ_INT(make_rec_at(cam, 0, (uint32_t)f, T0_NS + (uint64_t)f * FRAME_NS, &rec),
                 FRAMEREC_OK);
    CHECK_EQ_INT(frame_has_depth(&rec), 0);             /* so this is the path to take */

    wfs_coproc_det_t sent[N_SCENE];
    double conf[N_SCENE];
    for (int i = 0; i < N_SCENE; i++) {
        sent[i] = truth[i];
        conf[i] = SCENE[i].conf;
        if (noise) {                                    /* a cut edge stays cut */
            sent[i].x0 = sent[i].x0 > 0 ? sent[i].x0 + noise1() : 0;
            sent[i].x1 = sent[i].x1 < 640 ? sent[i].x1 + noise1() : 640;
            sent[i].y0 += sent[i].y0 > 0 ? noise1() : 0;
            sent[i].y1 += sent[i].y1 < 480 ? noise1() : 0;
        }
    }
    char lines[N_SCENE + 1][160];
    size_t lens[N_SCENE + 1];
    const uint32_t id = REQ_ID_BASE + (uint32_t)f;
    det_reply(sent, conf, N_SCENE, id, lines, lens);

    wfs_coproc_dets_t head;
    CHECK_EQ_INT(coproc_parse_dets_head(lines[0], lens[0], id, &head), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(head.k, N_SCENE);
    wfs_coproc_det_t boxes[WFS_COPROC_DET_MAX];
    int n = 0;
    for (int i = 0; i < head.k && i < WFS_COPROC_DET_MAX; i++) {
        wfs_coproc_det_t d;
        const int kind = coproc_parse_det_line(lines[i + 1], lens[i + 1], id, (uint32_t)i,
                                               rec.hdr.width, rec.hdr.height, &d);
        CHECK_EQ_INT(kind, WFS_COPROC_KIND_OK);
        c->n_det_lines++;
        if (kind != WFS_COPROC_KIND_OK) {
            c->n_bad++;
            continue;
        }
        boxes[n++] = d;
    }

    wfs_detection_t dets[WFS_COPROC_DET_MAX];
    const int nd = frame_rgb_detect(&rec, Z0, &DESK, boxes, n, dets, WFS_COPROC_DET_MAX, &c->last);
    CHECK_EQ_INT(nd, N_KEPT);
    CHECK_EQ_INT(c->last.n_boxes, N_SCENE);
    CHECK_EQ_INT(c->last.n_drop_clip_bottom, 1);        /* the cut one, every frame */
    CHECK_EQ_INT(c->last.n_drop_low_conf, 1);           /* the unsure one */
    CHECK_EQ_INT(c->last.n_drop_outside, 1);            /* the one off the desk */
    CHECK(sum_ok(&c->last));

    wfs_tracker_frame_t tf;
    memset(&tf, 0, sizeof tf);
    tf.t_ns = rec.hdr.t_ns;
    tf.dets = dets;
    tf.n_dets = (uint32_t)(nd > 0 ? nd : 0);
    tracker_update_frame(&c->tr, &tf);
}

/* ---- Names, then the scene ------------------------------------------------------------------ */

/* Names every confirmed object by class (sanitised, numbered), the way the glue will, and builds
 * the scene with them. The name table keeps them too. */
static void name_and_build(const chain_t *c, wfs_name_table_t *table, uint64_t t_ns) {
    static const wfs_place_t desk = {.id = 1, .name = "desk", .extent = {0.8, 0.8}};
    wfs_place_t places[1];
    memcpy(places, &desk, sizeof desk);
    places[0].pose.q[0] = 1.0;
    places[0].pose.p[0] = 0.45;
    const wfs_scene_params_t params = {t_ns, 1000, 100, 0664};

    scene_model_build(&g_scene, &c->tr, places, 1, NULL, 0, &g_classes, &params);   /* "obj<id>" */
    wfs_scene_name_t names[WFS_MAX_OBJECTS];
    const char *given[WFS_MAX_OBJECTS];
    names_init(table);
    for (uint32_t i = 0; i < g_scene.n_objects; i++) {
        const wfs_object_t *o = &g_scene.objects[i];
        wfs_name_entry_t e;
        memset(&e, 0, sizeof e);
        e.id = o->id;
        CHECK_EQ_INT(sanitize_make_name(o->cls, strlen(o->cls), o->cls, given, i, e.name), 0);
        snprintf(e.cls, sizeof e.cls, "%s", o->cls[0] != '\0' ? o->cls : "unknown");
        e.uid = params.default_uid;
        e.gid = params.default_gid;
        e.mode = params.default_mode;
        CHECK_EQ_INT(names_set(table, &e), NAMES_OK);
        memset(&names[i], 0, sizeof names[i]);
        names[i].id = e.id;
        memcpy(names[i].name, e.name, sizeof e.name);
        names[i].uid = e.uid;
        names[i].gid = e.gid;
        names[i].mode = e.mode;
        given[i] = names[i].name;
    }
    scene_model_build(&g_scene, &c->tr, places, 1, names, g_scene.n_objects, &g_classes, &params);
}

static const wfs_object_t *by_id(uint32_t id) {
    for (uint32_t i = 0; i < g_scene.n_objects; i++) {
        if (g_scene.objects[i].id == id) {
            return &g_scene.objects[i];
        }
    }
    return NULL;
}

/* ---- The two runs --------------------------------------------------------------------------- */

static double g_clean[N_KEPT][3];      /* where frame_rgb puts each object from its exact box */
static double g_clean_off[N_KEPT];     /* ... and how far that is from the true footprint */
static double g_bound1[N_KEPT];        /* the most one pixel of noise on each edge can move it */

/* The position bound of one pixel of noise on each edge, by the independent intersection: the
 * bottom-centre pixel moves by up to one pixel each way. */
static double noise_bound(const cam_t *cam, const wfs_coproc_det_t *b, const double clean[3]) {
    double worst = 0.0;
    for (int k = 0; k < 4; k++) {
        double h[3];
        CHECK(desk_hit(cam, 0.5 * (b->x0 + b->x1) - 0.5 + ((k & 1) ? 1.0 : -1.0),
                       b->y1 - 0.5 + ((k & 2) ? 1.0 : -1.0), Z0, h));
        worst = fmax(worst, hypot(h[0] - clean[0], h[1] - clean[1]));
    }
    return worst;
}

static void run(const char *what, int noise) {
    named_cam_t nc[5];
    cams(nc);
    const cam_t *cam = &nc[0].cam;                     /* 39 degrees down */
    wfs_coproc_det_t truth[N_SCENE];
    for (int i = 0; i < N_SCENE; i++) {
        CHECK(box_of_object(cam, SCENE[i].cx, SCENE[i].cy, &SCENE[i].shape, SCENE[i].clip,
                            &truth[i]));
        snprintf(truth[i].label, sizeof truth[i].label, "%s", SCENE[i].label);
    }
    CHECK_EQ_INT(truth[5].y1, 480);                    /* it does touch the bottom */

    if (!noise) {                                      /* exact answers, from the exact boxes */
        framerec_t rec;
        CHECK_EQ_INT(make_rec(cam, 0, &rec), FRAMEREC_OK);
        for (int i = 0; i < N_KEPT; i++) {
            wfs_detection_t d;
            wfs_coproc_det_t b = truth[i];
            b.conf = SCENE[i].conf;
            CHECK_EQ_INT(frame_rgb_detect(&rec, Z0, &DESK, &b, 1, &d, 1, NULL), 1);
            memcpy(g_clean[i], d.centre, sizeof g_clean[i]);
            const double hw = 0.5 * SCENE[i].shape.w, hd = 0.5 * SCENE[i].shape.d;
            g_clean_off[i] = dist_to_rect(d.centre, SCENE[i].cx - hd, SCENE[i].cy - hw,
                                          SCENE[i].cx + hd, SCENE[i].cy + hw);
            g_bound1[i] = noise_bound(cam, &truth[i], d.centre);
        }
    }

    static chain_t c;
    memset(&c, 0, sizeof c);
    tracker_init(&c.tr, FIRST_ID);
    static wfs_name_table_t g_table;
    wfs_name_table_t *table = &g_table;
    g_rng = 0x1234ABCDu;
    for (int f = 0; f < FRAMES; f++) {
        run_frame(&c, cam, f, noise, truth);
        name_and_build(&c, table, T0_NS + (uint64_t)f * FRAME_NS);
        /* Not an object until it has been seen WFS_TRACK_CONFIRM_HITS times in a row. */
        CHECK_EQ_INT(g_scene.n_objects, f + 1 >= WFS_TRACK_CONFIRM_HITS ? N_KEPT : 0);
    }
    CHECK_EQ_INT(c.n_bad, 0);
    CHECK_EQ_INT(c.n_det_lines, N_SCENE * FRAMES);
    CHECK_EQ_INT(c.tr.n_dropped, 0);

    static const char *const want_name[N_KEPT] = {"gear", "gear.2", "vial", "widget", "unknown"};
    /* The class the tracker holds: the label through sanitize_label, "" for "../..". */
    static const char *const want_cls[N_KEPT] = {"gear", "gear", "vial", "widget", ""};
    static const int want_fragile[N_KEPT] = {0, 0, 1, 1, 1};   /* widget and "": the unknown row */
    double worst_pos = 0.0, worst_off = 0.0, worst_bound = 0.0;
    for (int i = 0; i < N_KEPT; i++) {
        const wfs_object_t *o = by_id(FIRST_ID + (uint32_t)i);
        CHECK(o != NULL);
        if (o == NULL) {
            continue;
        }
        CHECK_STR_EQ(o->name, want_name[i]);
        CHECK(sanitize_name_ok(o->name, WFS_NAME_LEN - 1));
        CHECK_STR_EQ(o->cls, want_cls[i]);
        CHECK_EQ_INT(o->fragile, want_fragile[i]);
        CHECK_EQ_INT(o->shape, SHAPE_BOX);
        CHECK_NEAR(o->confidence, want_cls[i][0] != '\0' ? SCENE[i].conf : 0.0, 1e-6);
        CHECK_EQ_INT(o->t_first_ns, T0_NS);
        CHECK_EQ_INT(o->t_seen_ns, T0_NS + (FRAMES - 1) * FRAME_NS);
        CHECK(o->uid == 1000 && o->gid == 100 && o->mode == 0664);
        /* The height was not seen: the scene says so, holds the bound WFS_OBJ_MAX_M for it and
         * keeps the bottom exact (the centre is half the bound above it). */
        CHECK_EQ_INT(o->height_unknown, 1);
        CHECK_NEAR(o->size[2], WFS_OBJ_MAX_M, 0.0);
        CHECK_NEAR(o->pose.p[2] - 0.5 * o->size[2], Z0, 1e-9);
        CHECK(o->size[0] > 0.0 && o->size[1] == o->size[0]);
        CHECK(o->mass_kg > 0.0);                    /* a ceiling from the bound, not an estimate */
        /* Where: the tracker must hold what frame_rgb said, to within the noise, and that is
         * within frame_rgb's own distance of the true footprint. */
        const double dev = hypot(o->pose.p[0] - g_clean[i][0], o->pose.p[1] - g_clean[i][1]);
        const double hw = 0.5 * SCENE[i].shape.w, hd = 0.5 * SCENE[i].shape.d;
        const double off = dist_to_rect(o->pose.p, SCENE[i].cx - hd, SCENE[i].cy - hw,
                                        SCENE[i].cx + hd, SCENE[i].cy + hw);
        CHECK(dev <= (noise ? g_bound1[i] + 1e-9 : 1e-6));
        CHECK(off <= g_clean_off[i] + (noise ? g_bound1[i] : 0.0) + 1e-6);
        /* frame_rgb's measured limit for this camera: 3.2 mm off the footprint, whatever the
         * object (test_frame_rgb.c, 39 deg down), plus the noise. */
        CHECK(off <= 0.0033 + (noise ? g_bound1[i] : 0.0));
        worst_pos = fmax(worst_pos, dev);
        worst_off = fmax(worst_off, off);
        worst_bound = fmax(worst_bound, g_bound1[i]);
        CHECK(o->parent_id == 1);                   /* it stands on the desk */
    }
    CHECK(by_id(FIRST_ID + N_KEPT) == NULL);        /* neither the cut box nor the unsure one */

    /* The name table holds the same names and survives its own text form. */
    static char text[WFS_NAMES_FILE_MAX];
    static wfs_name_table_t back;
    const int len = names_format(table, text, sizeof text);
    CHECK(len > 0);
    CHECK_EQ_INT(names_parse(&back, text, (size_t)len, NULL), N_KEPT);
    for (int i = 0; i < N_KEPT; i++) {
        const wfs_name_entry_t *e = names_find(&back, FIRST_ID + (uint32_t)i);
        CHECK(e != NULL && strcmp(e->name, want_name[i]) == 0);
    }
    if (!noise) {
        printf("  mass ceilings of the five (kg): %.3f %.3f %.3f %.3f %.3f\n",
               by_id(FIRST_ID)->mass_kg, by_id(FIRST_ID + 1)->mass_kg,
               by_id(FIRST_ID + 2)->mass_kg, by_id(FIRST_ID + 3)->mass_kg,
               by_id(FIRST_ID + 4)->mass_kg);
    }
    printf("  %-12s: %d objects named, tracker %.2f mm from frame_rgb's own answer (bound %.2f mm),"
           " %.2f mm from the true footprint; box touching the bottom: %u dropped per frame\n",
           what, (int)g_scene.n_objects, worst_pos * 1e3, noise ? 1e3 * worst_bound : 0.0,
           worst_off * 1e3, c.last.n_drop_clip_bottom);
}

static void test_bad_det_lines(void) {
    wfs_coproc_det_t d;
    const char *bad[] = {
        "DET 4000 0 gear 1.50 100 100 200 200\n",     /* conf above 1 is refused, not clamped */
        "DET 4000 0 gear 0.90 100 100 100 200\n",     /* an empty box */
        "DET 4000 0 gear 0.90 100 100 200 481\n",     /* outside the frame */
        "DET 4001 0 gear 0.90 100 100 200 200\n",     /* another request's reply */
        "DET 4000 1 gear 0.90 100 100 200 200\n",     /* the wrong index */
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ_INT(coproc_parse_det_line(bad[i], strlen(bad[i]), 4000, 0, 640, 480, &d),
                     WFS_COPROC_KIND_BAD);
        CHECK_EQ_INT(d.kind, WFS_COPROC_KIND_BAD);
        CHECK_EQ_INT(d.x1, 0);                       /* a bad line leaves nothing behind */
    }
    const char *none = "NONE 4000\n";
    wfs_coproc_dets_t head;
    CHECK_EQ_INT(coproc_parse_dets_head(none, strlen(none), 4000, &head), WFS_COPROC_KIND_NONE);
}

int main(void) {
    CHECK_EQ_INT(mass_parse_table(&g_classes, CLASSES, sizeof CLASSES - 1), 4);
    run("exact boxes", 0);
    run("1 px noise", 1);
    test_bad_det_lines();
    return UT_DONE();
}
