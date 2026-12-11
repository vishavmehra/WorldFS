// SOURCES: qnx/scene/world.c qnx/scene/places.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/verify.c qnx/scene/names.c qnx/eyes/sanitize.c
/* tests/unit/test_scene_propset.c -- wfs-scene's side of C7 (correcting the model): a person's
 * class, mass and fragile flag for an object (scene_world_propset). The tree has checked who may
 * write; here the values are checked again (I-11), reach the published scene, and survive the
 * camera's own labels. */
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/sanitize.h"
#include "../../qnx/scene/scene.h"
#include "ut.h"

#define MS        1000000ULL
#define FRAME_MS  50ULL
#define T0        (1000ULL * MS)

static scene_world_t  g_w;
static wfs_cluster_block_t g_blk;
static uint64_t g_t;

static const char PLACES[] =
    "place 1 0 shelf 0.40 0.30 0.20 0.50 0.30 20 0 0\n"
    "place 2 0 bench 0.40 -0.30 0.10 0.50 0.30 20 0 0\n";

static void world_up(void) {
    static wfs_place_t pl[WFS_MAX_PLACES + 1];
    char why[128];
    scene_world_init(&g_w);
    int n = scene_places_parse(PLACES, sizeof PLACES - 1, pl, WFS_MAX_PLACES + 1);
    CHECK_EQ_INT(n, 2);
    CHECK_EQ_INT(scene_world_set_places(&g_w, pl, (uint32_t)n, why, sizeof why), 0);
    scene_world_start(&g_w);
    memset(&g_blk, 0, sizeof g_blk);
    g_blk.version = WFS_CLUSTER_VERSION;
    g_t = T0;
}

static void rec(uint32_t i, double x, double y, double z, const char *label, float conf) {
    wfs_cluster_rec_t *r = &g_blk.rec[i];
    memset(r, 0, sizeof *r);
    r->shape = SHAPE_BOX;
    r->size[0] = r->size[1] = 0.04;
    r->size[2] = 0.03;
    r->pose.p[0] = x;
    r->pose.p[1] = y;
    r->pose.p[2] = z;
    r->pose.q[0] = 1.0;
    snprintf(r->label, sizeof r->label, "%s", label);
    r->confidence = conf;
}

static void frames(uint32_t n, uint32_t count) {
    for (uint32_t k = 0; k < count; k++) {
        g_t += FRAME_MS * MS;
        g_blk.t_frame_ns = g_t;
        g_blk.n = n;
        (void)scene_world_frame(&g_w, &g_blk, NULL, g_t);
        CHECK(scene_world_build(&g_w) == 0);
    }
}

static const wfs_object_t *obj(void) {
    return g_w.image.n_objects >= 1 ? &g_w.image.objects[0] : NULL;
}

static wfs_msg_propset_req_t req(uint32_t id, uint32_t which) {
    wfs_msg_propset_req_t r;
    memset(&r, 0, sizeof r);
    wfs_hdr_init(&r.hdr, WFS_MSG_PROPSET_REQ, 7);
    r.object_id = id;
    r.which = which;
    return r;
}

static int set_class(uint32_t id, const char *cls) {
    wfs_msg_propset_req_t r = req(id, WFS_PROPSET_CLASS);
    snprintf(r.cls, sizeof r.cls, "%s", cls);
    return scene_world_propset(&g_w, &r);
}

static int set_mass(uint32_t id, double kg, uint32_t flags) {
    wfs_msg_propset_req_t r = req(id, WFS_PROPSET_MASS);
    r.mass_kg = kg;
    r.flags = flags;
    return scene_world_propset(&g_w, &r);
}

static int set_fragile(uint32_t id, uint32_t v) {
    wfs_msg_propset_req_t r = req(id, WFS_PROPSET_FRAGILE);
    r.fragile = v;
    return scene_world_propset(&g_w, &r);
}

static void test_class(void) {
    world_up();
    rec(0, 0.40, 0.30, 0.215, "gear", 0.9f);
    frames(1, 70);
    const wfs_object_t *o = obj();
    CHECK(o != NULL);
    if (o == NULL) return;
    uint32_t id = o->id;
    char name[WFS_NAME_LEN];
    snprintf(name, sizeof name, "%s", o->name);
    CHECK_STR_EQ(o->cls, "gear");

    CHECK_EQ_INT(set_class(id, "mug"), 0);
    CHECK(scene_world_build(&g_w) == 0);
    o = obj();
    CHECK_STR_EQ(o->cls, "mug");
    CHECK_NEAR(o->confidence, 1.0, 1e-6);
    CHECK_STR_EQ(o->name, name);                      /* the name is the person's to change */
    const wfs_name_entry_t *e = names_find(&g_w.names, id);
    CHECK(e != NULL && strcmp(e->cls, "mug") == 0);   /* the table follows, and is saved */

    /* the camera keeps seeing a gear, as sure as ever: the correction stands */
    rec(0, 0.40, 0.30, 0.215, "gear", 0.99f);
    frames(1, 40);
    CHECK_STR_EQ(obj()->cls, "mug");

    /* hostile or odd requests */
    CHECK_EQ_INT(set_class(id, "Mug"), EINVAL);       /* not a sanitised word */
    CHECK_EQ_INT(set_class(id, "../x"), EINVAL);
    CHECK_EQ_INT(set_class(id, ""), EINVAL);
    CHECK_EQ_INT(set_class(id, "a.b"), EINVAL);
    CHECK_EQ_INT(set_class(id + 99, "mug"), ENOENT);
    wfs_msg_propset_req_t r = req(id, WFS_PROPSET_CLASS);
    memset(r.cls, 'a', sizeof r.cls);                 /* no NUL: never read past it */
    CHECK_EQ_INT(scene_world_propset(&g_w, &r), EINVAL);
    CHECK_STR_EQ(obj()->cls, "mug");
    r = req(id, 99);
    CHECK_EQ_INT(scene_world_propset(&g_w, &r), EINVAL);
}

static void test_mass(void) {
    world_up();
    rec(0, 0.40, 0.30, 0.215, "gear", 0.9f);
    frames(1, 70);
    const wfs_object_t *o = obj();
    CHECK(o != NULL);
    if (o == NULL) return;
    uint32_t id = o->id;
    CHECK_EQ_INT(o->mass_src, MASS_PRIOR);

    CHECK_EQ_INT(set_mass(id, 0.31, 0), 0);
    CHECK(scene_world_build(&g_w) == 0);
    CHECK_NEAR(obj()->mass_kg, 0.31, 1e-12);
    CHECK_EQ_INT(obj()->mass_src, MASS_VLM);          /* "estimated" */
    CHECK_EQ_INT(set_mass(id, 0.25, WFS_PROPSET_F_MEASURED), 0);
    CHECK(scene_world_build(&g_w) == 0);
    CHECK_NEAR(obj()->mass_kg, 0.25, 1e-12);
    CHECK_EQ_INT(obj()->mass_src, MASS_MEASURED);
    frames(1, 20);                                    /* more frames do not undo it */
    CHECK_NEAR(obj()->mass_kg, 0.25, 1e-12);

    CHECK_EQ_INT(set_mass(id, 0.0, 0), EINVAL);
    CHECK_EQ_INT(set_mass(id, -1.0, 0), EINVAL);
    CHECK_EQ_INT(set_mass(id, NAN, 0), EINVAL);
    CHECK_EQ_INT(set_mass(id, INFINITY, 0), EINVAL);
    CHECK_EQ_INT(set_mass(id, WFS_SCENE_MASS_MAX_KG * 2, 0), EINVAL);
    CHECK_EQ_INT(set_mass(id + 99, 1.0, 0), ENOENT);
    CHECK(scene_world_build(&g_w) == 0);
    CHECK_NEAR(obj()->mass_kg, 0.25, 1e-12);         /* the refusals changed nothing */
}

static void test_fragile(void) {
    world_up();
    rec(0, 0.40, 0.30, 0.215, "gear", 0.9f);
    frames(1, 70);
    const wfs_object_t *o = obj();
    CHECK(o != NULL);
    if (o == NULL) return;
    uint32_t id = o->id;
    /* no class table in this world: the built-in row decides until a person says */
    uint32_t row = o->fragile;
    CHECK_EQ_INT(set_fragile(id, !row), 0);
    CHECK(scene_world_build(&g_w) == 0);
    CHECK_EQ_INT(obj()->fragile, !row);
    frames(1, 20);
    CHECK_EQ_INT(obj()->fragile, !row);
    CHECK_EQ_INT(set_fragile(id, row), 0);
    CHECK(scene_world_build(&g_w) == 0);
    CHECK_EQ_INT(obj()->fragile, row);
    CHECK_EQ_INT(set_fragile(id, 2), EINVAL);
    CHECK_EQ_INT(set_fragile(id + 99, 1), ENOENT);
}

int main(void) {
    test_class();
    test_mass();
    test_fragile();
    return UT_DONE();
}
