// SOURCES: qnx/scene/scene_model.c qnx/scene/tracker.c qnx/scene/relations.c qnx/scene/mass.c qnx/eyes/sanitize.c
/* tests/unit/test_scene_model.c -- tracks, places and names become one scene snapshot, which then
 * goes through the sequence lock the way the scene process will publish it. */
#include <string.h>

#include "../../qnx/scene/scene_model.h"
#include "math3d.h"
#include "seqlock.h"
#include "ut.h"

#define FIRST_ID 100u
#define FRAME_S  0.05

static wfs_tracker_t g_tr;
static uint64_t      g_t_ns = 1000000000ULL;
static wfs_scene_t   g_scene, g_shared, g_read;

static const char CLASSES[] =
    "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on,notes\n"
    "gear,7800,0.45,0,0,1,1,steel\n"
    "vial,2500,0.20,1,0,1,0,glass\n"
    "tote,950,0.08,0,1,1,0,open box\n"
    "unknown,1000,0.50,1,0,1,0,conservative default\n";
static wfs_class_table_t g_classes;

static wfs_detection_t det(double x, double y, double z_bottom, double w, double d, double h,
                           const char *label) {
    wfs_detection_t o;
    memset(&o, 0, sizeof o);
    o.centre[0] = x; o.centre[1] = y; o.centre[2] = z_bottom + 0.5 * h;
    o.size[0] = w; o.size[1] = d; o.size[2] = h;
    o.shape = SHAPE_BOX;
    o.color_rgb[0] = 10; o.color_rgb[1] = 20; o.color_rgb[2] = 30;
    if (label != NULL) {
        strncpy(o.label, label, sizeof o.label - 1);
        o.confidence = 0.8f;
    }
    return o;
}

static void frames(int n, const wfs_detection_t *d, uint32_t nd, const wfs_pose_t *tool) {
    for (int i = 0; i < n; i++) {
        wfs_tracker_frame_t f;
        g_t_ns += (uint64_t)(FRAME_S * 1e9);
        f.t_ns = g_t_ns; f.dets = d; f.n_dets = nd; f.tool = tool;
        f.blocked = NULL; f.blocked_ctx = NULL;
        tracker_update_frame(&g_tr, &f);
    }
}

static wfs_place_t place(uint32_t id, const char *name, double x, double y, double top,
                         double w, double d) {
    wfs_place_t p;
    memset(&p, 0, sizeof p);
    p.id = id;
    snprintf(p.name, sizeof p.name, "%s", name);
    p.pose.p[0] = x; p.pose.p[1] = y; p.pose.p[2] = top;
    p.pose.q[0] = 1.0;
    p.extent[0] = w; p.extent[1] = d;
    return p;
}

static const wfs_object_t *obj_by_id(const wfs_scene_t *s, uint32_t id) {
    for (uint32_t i = 0; i < s->n_objects; i++) {
        if (s->objects[i].id == id) {
            return &s->objects[i];
        }
    }
    return NULL;
}

int main(void) {
    CHECK_EQ_INT(mass_parse_table(&g_classes, CLASSES, sizeof CLASSES - 1), 4);
    tracker_init(&g_tr, FIRST_ID);

    wfs_place_t places[2];
    places[0] = place(1, "bench", 0.5, 0.0, 0.0, 1.0, 0.6);
    places[1] = place(2, "tote", 0.8, 0.2, 0.08, 0.22, 0.17);
    places[1].is_container = 1;
    places[1].opening[0] = 0.20; places[1].opening[1] = 0.15; places[1].opening[2] = 0.07;

    /* ids FIRST_ID.. in the order the blobs appear in the first frame:
     * 100 gear on the bench, 101 unlabelled blob on the bench, 102 vial in the tote,
     * 103 gear that will be held. */
    wfs_detection_t d[4];
    d[0] = det(0.30, 0.00, 0.0, 0.04, 0.04, 0.03, "gear");
    d[1] = det(0.50, 0.10, 0.0, 0.05, 0.05, 0.04, NULL);
    d[2] = det(0.80, 0.20, 0.012, 0.02, 0.02, 0.06, "vial");
    d[3] = det(0.60, -0.20, 0.0, 0.04, 0.04, 0.03, "gear");
    frames(WFS_TRACK_CONFIRM_HITS, d, 4, NULL);

    wfs_pose_t tool;                       /* grasp the gear 103, lift it 10 cm */
    math3d_identity_pose(&tool);
    math3d_set_v3(tool.p, 0.60, -0.20, 0.115);
    frames(1, d, 4, &tool);
    CHECK_EQ_INT(tracker_set_held(&g_tr, FIRST_ID + 3, 1), 0);
    frames(1, d, 3, &tool);
    tool.p[2] = 0.215;
    frames(1, d, 3, &tool);

    CHECK_EQ_INT(tracker_set_mass(&g_tr, FIRST_ID + 1, 0.30, MASS_MEASURED), 0);

    /* A ghost seen once stays tentative and must not appear. */
    wfs_detection_t ghost = det(0.90, -0.30, 0.0, 0.03, 0.03, 0.03, NULL);
    frames(1, &ghost, 1, &tool);
    frames(1, d, 3, &tool);

    wfs_scene_name_t names[2];
    memset(names, 0, sizeof names);
    names[0].id = FIRST_ID;     snprintf(names[0].name, WFS_NAME_LEN, "gear");
    names[0].uid = 1001; names[0].gid = 100; names[0].mode = 0664;
    names[1].id = FIRST_ID + 2; snprintf(names[1].name, WFS_NAME_LEN, "vial");
    names[1].uid = 1002; names[1].gid = 102; names[1].mode = 0660;

    wfs_scene_params_t prm = { 123456789ULL, 7, 8, 0644 };
    memset(&g_scene, 0xAB, sizeof g_scene);   /* must be fully overwritten */
    scene_model_build(&g_scene, &g_tr, places, 2, names, 2, &g_classes, &prm);

    CHECK_EQ_INT(g_scene.version, WFS_SCENE_VERSION);
    CHECK_EQ_INT(g_scene.seq, 0);
    CHECK_EQ_INT(g_scene.t_frame_ns, 123456789LL);
    CHECK_EQ_INT(g_scene.n_places, 2);
    CHECK_STR_EQ(g_scene.places[1].name, "tote");
    CHECK_EQ_INT(g_scene.n_objects, 4);            /* the ghost is not an object */
    for (uint32_t i = 0; i < g_scene.n_objects; i++) {
        CHECK_EQ_INT(g_scene.objects[i].id, FIRST_ID + i);   /* ascending by id */
    }

    const wfs_object_t *gear = obj_by_id(&g_scene, FIRST_ID);
    CHECK(gear != NULL);
    if (gear != NULL) {
        CHECK_STR_EQ(gear->name, "gear");
        CHECK_STR_EQ(gear->cls, "gear");
        CHECK_EQ_INT(gear->uid, 1001);
        CHECK_EQ_INT(gear->mode, 0664);
        CHECK_EQ_INT(gear->state, ST_RESTING);
        CHECK_EQ_INT(gear->parent_id, 1);          /* on the bench */
        CHECK_EQ_INT(gear->mass_src, MASS_PRIOR);
        CHECK_NEAR(gear->mass_kg, 0.04 * 0.04 * 0.03 * 7800.0 * 0.45, 1e-9);
        CHECK_EQ_INT(gear->fragile, 0);
        CHECK_NEAR(gear->confidence, 0.8, 1e-6);
        CHECK_NEAR(gear->pose.p[2], 0.015, 1e-9);
        CHECK(gear->pos_var > 0.0 && gear->pos_var < WFS_POSVAR_MAX_M2);
        CHECK_EQ_INT(gear->color_rgb[2], 30);
        CHECK(gear->t_first_ns > 0 && gear->t_seen_ns >= gear->t_first_ns);
        CHECK_EQ_INT(gear->locked_by_pid, 0);
    }
    const wfs_object_t *blob = obj_by_id(&g_scene, FIRST_ID + 1);
    CHECK(blob != NULL);
    if (blob != NULL) {
        CHECK_STR_EQ(blob->name, "unknown.101");   /* FS-11: not in the table yet, N is the id */
        CHECK_STR_EQ(blob->cls, "");
        CHECK_EQ_INT(blob->uid, 7);
        CHECK_EQ_INT(blob->gid, 8);
        CHECK_EQ_INT(blob->mode, 0644);
        CHECK_EQ_INT(blob->mass_src, MASS_MEASURED);   /* tracker_set_mass wins over the prior */
        CHECK_NEAR(blob->mass_kg, 0.30, 0.0);
        CHECK_EQ_INT(blob->fragile, 1);            /* unknown class: conservative */
        CHECK_EQ_INT(blob->parent_id, 1);
    }
    const wfs_object_t *vial = obj_by_id(&g_scene, FIRST_ID + 2);
    CHECK(vial != NULL);
    if (vial != NULL) {
        CHECK_EQ_INT(vial->fragile, 1);
        CHECK_EQ_INT(vial->parent_id, 2);          /* in the tote */
        CHECK_NEAR(vial->mass_kg, 0.02 * 0.02 * 0.06 * 2500.0 * 0.20, 1e-9);
    }
    const wfs_object_t *held = obj_by_id(&g_scene, FIRST_ID + 3);
    CHECK(held != NULL);
    if (held != NULL) {
        CHECK_EQ_INT(held->state, ST_HELD);
        CHECK_EQ_INT(held->parent_id, 0);
        CHECK_NEAR(held->pose.p[2], 0.115, 1e-9);   /* lifted with the tool */
    }

    /* Lost objects leave the scene. No table: built-in unknown row; no names: the defaults. */
    frames(1, d, 0, NULL);                         /* nothing seen for one frame: all OCCLUDED */
    g_t_ns += (uint64_t)((WFS_TRACK_LOST_S + 1.0) * 1e9);
    wfs_tracker_frame_t f = { g_t_ns, d, 2, NULL, NULL, NULL };
    tracker_update_frame(&g_tr, &f);               /* gear 100 and blob 101 seen, others unseen */
    scene_model_build(&g_scene, &g_tr, NULL, 0, NULL, 0, NULL, &prm);
    CHECK_EQ_INT(g_scene.n_places, 0);
    CHECK_EQ_INT(g_scene.n_objects, 3);            /* vial 102 is LOST; held 103 stays, as HELD */
    CHECK(obj_by_id(&g_scene, FIRST_ID + 2) == NULL);
    CHECK(obj_by_id(&g_scene, FIRST_ID + 3) != NULL);
    CHECK_NEAR(obj_by_id(&g_scene, FIRST_ID)->mass_kg, 0.04 * 0.04 * 0.03 * 1000.0 * 0.50, 1e-9);

    /* Publish and read back through the sequence lock. */
    scene_model_build(&g_scene, &g_tr, places, 2, names, 2, &g_classes, &prm);
    wfs_seqlock_write_scene(&g_shared, &g_scene);
    CHECK_EQ_INT(wfs_seqlock_read_scene(&g_shared, &g_read), 0);
    CHECK_EQ_INT(g_read.n_objects, g_scene.n_objects);
    CHECK_EQ_INT(memcmp(g_read.objects, g_scene.objects, sizeof g_scene.objects), 0);
    CHECK_EQ_INT(memcmp(g_read.places, g_scene.places, sizeof g_scene.places), 0);
    CHECK_EQ_INT(g_read.seq, 2);
    return UT_DONE();
}
