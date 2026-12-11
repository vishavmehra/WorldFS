// SOURCES: qnx/scene/world.c qnx/scene/places.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/verify.c qnx/scene/names.c qnx/eyes/sanitize.c
/* tests/unit/test_scene_zones.c -- wfs-scene's side of mkdir and rmdir (FS-24, FS-27): the zone
 * the tree worked out is checked again (I-11), gets a permanent id, reaches the published scene,
 * and goes away again only when it is empty and was made by mkdir. */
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
#define SHELF     1u

static scene_world_t  g_w;
static wfs_cluster_block_t g_blk;
static uint64_t g_t;

/* shelf: x 0.15 .. 0.65, y 0.15 .. 0.45 (centre 0.40, 0.30); bench beside it; a tote is a container */
static const char PLACES[] =
    "place 1 0 shelf 0.40 0.30 0.20 0.50 0.30 20 0 0\n"
    "place 2 0 bench 0.40 -0.30 0.10 0.50 0.30 20 0 0\n"
    "place 3 0 tote 0.90 0.30 0.10 0.20 0.20 20 1 0\n"
    "place 4 1 fixed 0.25 0.30 0.20 0.10 0.10 20 0 1\n";   /* a configured zone on the shelf */

static void world_up(void) {
    static wfs_place_t pl[WFS_MAX_PLACES + 1];
    char why[128];
    scene_world_init(&g_w);
    int n = scene_places_parse(PLACES, sizeof PLACES - 1, pl, WFS_MAX_PLACES + 1);
    CHECK_EQ_INT(n, 4);
    CHECK_EQ_INT(scene_world_set_places(&g_w, pl, (uint32_t)n, why, sizeof why), 0);
    scene_world_start(&g_w);
    memset(&g_blk, 0, sizeof g_blk);
    g_blk.version = WFS_CLUSTER_VERSION;
    g_t = T0;
}

static void gear_on_shelf(void) {
    wfs_cluster_rec_t *r = &g_blk.rec[0];
    memset(r, 0, sizeof *r);
    r->shape = SHAPE_BOX;
    r->size[0] = r->size[1] = 0.04;
    r->size[2] = 0.03;
    r->pose.p[0] = 0.55;
    r->pose.p[1] = 0.30;
    r->pose.p[2] = 0.215;
    r->pose.q[0] = 1.0;
    snprintf(r->label, sizeof r->label, "gear");
    r->confidence = 0.9f;
    for (int k = 0; k < 70; k++) {
        g_t += FRAME_MS * MS;
        g_blk.t_frame_ns = g_t;
        g_blk.n = 1;
        (void)scene_world_frame(&g_w, &g_blk, NULL, g_t);
        CHECK(scene_world_build(&g_w) == 0);
    }
}

static wfs_msg_zone_create_req_t zreq(uint32_t parent, const char *name, double cx, double cy,
                                      double w, double d) {
    wfs_msg_zone_create_req_t r;
    memset(&r, 0, sizeof r);
    wfs_hdr_init(&r.hdr, WFS_MSG_ZONE_CREATE, 3);
    r.zone.parent_id = parent;
    snprintf(r.zone.name, sizeof r.zone.name, "%s", name);
    r.zone.pose.p[0] = cx;
    r.zone.pose.p[1] = cy;
    r.zone.pose.p[2] = 0.20;
    r.zone.pose.q[0] = 1.0;
    r.zone.extent[0] = w;
    r.zone.extent[1] = d;
    r.zone.uid = 1001;
    r.zone.gid = 100;
    r.zone.mode = 0777;
    return r;
}

static int mk(const wfs_msg_zone_create_req_t *r, uint32_t *id) {
    uint32_t id_unused;
    return scene_world_zone_create(&g_w, r, id != NULL ? id : &id_unused);
}

static int rm(uint32_t id) {
    wfs_msg_zone_remove_req_t r;
    memset(&r, 0, sizeof r);
    wfs_hdr_init(&r.hdr, WFS_MSG_ZONE_REMOVE, 4);
    r.zone_id = id;
    r.uid = 1001;
    return scene_world_zone_remove(&g_w, &r);
}

static const wfs_place_t *find_place(const char *name, uint32_t parent) {
    for (uint32_t i = 0; i < g_w.image.n_places; i++) {
        if (g_w.image.places[i].parent_id == parent && strcmp(g_w.image.places[i].name, name) == 0) {
            return &g_w.image.places[i];
        }
    }
    return NULL;
}

static void test_create_and_publish(void) {
    world_up();
    gear_on_shelf();
    CHECK(scene_world_build(&g_w) == 0);
    uint32_t n0 = g_w.image.n_places, id = 0;
    uint32_t obj_id = g_w.image.objects[0].id;
    wfs_msg_zone_create_req_t r = zreq(SHELF, "staging", 0.35, 0.30, 0.10, 0.20);
    CHECK_EQ_INT(mk(&r, &id), 0);
    CHECK(id != 0 && id != obj_id);
    CHECK(id > obj_id);                                    /* one id space with the objects */
    CHECK(scene_world_build(&g_w) == 0);
    CHECK_EQ_INT(g_w.image.n_places, n0 + 1);
    const wfs_place_t *z = find_place("staging", SHELF);
    CHECK(z != NULL);
    if (z == NULL) return;
    CHECK_EQ_INT(z->id, id);
    CHECK_EQ_INT(z->is_zone, 1);
    CHECK_EQ_INT(z->is_container, 0);
    CHECK_EQ_INT(z->mode, 0775);                           /* 0777 masked by FS-24's 0775 */
    CHECK_EQ_INT(z->uid, 1001);
    CHECK_NEAR(z->extent[0], 0.10, 1e-12);
    /* a second one gets another id; the gear object keeps its id */
    uint32_t id2 = 0;
    r = zreq(SHELF, "second", 0.45, 0.30, 0.08, 0.20);
    CHECK_EQ_INT(mk(&r, &id2), 0);
    CHECK(id2 != id);
    CHECK(scene_world_build(&g_w) == 0);
    CHECK_EQ_INT(g_w.image.objects[0].id, obj_id);
}

static void test_create_refused(void) {
    world_up();
    gear_on_shelf();
    uint32_t id = 99;
    wfs_msg_zone_create_req_t r = zreq(SHELF, "staging", 0.35, 0.30, 0.10, 0.20);
    CHECK_EQ_INT(mk(&r, &id), 0);
    uint32_t n = g_w.n_places;

    r = zreq(SHELF, "staging", 0.45, 0.30, 0.08, 0.20);     /* name taken in the parent */
    CHECK_EQ_INT(mk(&r, &id), EEXIST);
    CHECK_EQ_INT(id, 0);
    r = zreq(SHELF, "fixed", 0.45, 0.30, 0.08, 0.20);       /* a configured place's name */
    CHECK_EQ_INT(mk(&r, NULL), EEXIST);
    CHECK(g_w.image.n_objects == 1);
    r = zreq(SHELF, g_w.image.objects[0].name, 0.45, 0.20, 0.08, 0.08);   /* an object's name */
    CHECK_EQ_INT(mk(&r, NULL), EEXIST);
    r = zreq(SHELF, "overlap", 0.38, 0.30, 0.10, 0.20);     /* on top of the zone made above */
    CHECK_EQ_INT(mk(&r, NULL), ENOSPC);
    r = zreq(SHELF, "outside", 0.70, 0.30, 0.10, 0.20);     /* sticks out past the shelf */
    CHECK_EQ_INT(mk(&r, NULL), EINVAL);
    r = zreq(99, "nowhere", 0.35, 0.30, 0.10, 0.20);        /* no such parent */
    CHECK_EQ_INT(mk(&r, NULL), ENOENT);
    r = zreq(3, "intote", 0.90, 0.30, 0.05, 0.05);          /* a container is no surface */
    CHECK_EQ_INT(mk(&r, NULL), EPERM);
    r = zreq(SHELF, "Bad Name", 0.45, 0.20, 0.08, 0.08);    /* not an FS-6 name */
    CHECK_EQ_INT(mk(&r, NULL), EINVAL);
    r = zreq(SHELF, "by-class", 0.45, 0.20, 0.08, 0.08);    /* reserved */
    CHECK_EQ_INT(mk(&r, NULL), EINVAL);
    r = zreq(SHELF, ".wfs", 0.45, 0.20, 0.08, 0.08);
    CHECK_EQ_INT(mk(&r, NULL), EINVAL);
    r = zreq(SHELF, "nan", NAN, 0.30, 0.08, 0.08);
    CHECK_EQ_INT(mk(&r, NULL), EINVAL);
    r = zreq(SHELF, "tiny", 0.45, 0.20, 0.001, 0.08);       /* below what the camera can see */
    CHECK_EQ_INT(mk(&r, NULL), EINVAL);
    r = zreq(SHELF, "noterm", 0.45, 0.20, 0.08, 0.08);      /* a name with no NUL: never read past */
    memset(r.zone.name, 'a', sizeof r.zone.name);
    CHECK_EQ_INT(mk(&r, NULL), EINVAL);
    CHECK_EQ_INT(g_w.n_places, n);                          /* none of them left a trace */
    CHECK(scene_world_build(&g_w) == 0);
    CHECK_EQ_INT(g_w.image.n_places, n);

    /* the table has room for WFS_MAX_PLACES and no more */
    g_w.n_places = WFS_MAX_PLACES;
    r = zreq(SHELF, "full", 0.45, 0.20, 0.08, 0.08);
    CHECK_EQ_INT(mk(&r, NULL), ENOSPC);
}

static void test_remove(void) {
    world_up();
    gear_on_shelf();
    uint32_t id = 0, inner = 0;
    wfs_msg_zone_create_req_t r = zreq(SHELF, "staging", 0.35, 0.30, 0.10, 0.20);
    CHECK_EQ_INT(mk(&r, &id), 0);
    CHECK_EQ_INT(rm(id + 50), ENOENT);
    CHECK_EQ_INT(rm(0), ENOENT);
    CHECK_EQ_INT(rm(1), EPERM);                             /* a configured place */
    CHECK_EQ_INT(rm(4), EPERM);                             /* a configured zone */

    r = zreq(id, "inner", 0.35, 0.30, 0.05, 0.05);          /* a zone in the zone: it is not empty */
    CHECK_EQ_INT(mk(&r, &inner), 0);
    CHECK_EQ_INT(rm(id), ENOTEMPTY);
    CHECK_EQ_INT(rm(inner), 0);
    CHECK_EQ_INT(rm(id), 0);
    CHECK(scene_world_build(&g_w) == 0);
    CHECK(find_place("staging", SHELF) == NULL);
    CHECK(find_place("inner", id) == NULL);
    CHECK_EQ_INT(g_w.image.n_places, 4);
    CHECK_EQ_INT(rm(id), ENOENT);                           /* gone */

    /* an object that stands in the zone keeps it */
    r = zreq(SHELF, "gearbay", 0.55, 0.30, 0.10, 0.12);
    CHECK_EQ_INT(mk(&r, &id), 0);
    CHECK(scene_world_build(&g_w) == 0);
    CHECK_EQ_INT(g_w.image.objects[0].parent_id, id);
    CHECK_EQ_INT(rm(id), ENOTEMPTY);
    /* a configured place is never removable, whatever is in it */
    CHECK_EQ_INT(g_w.n_config_places, 4);
}

int main(void) {
    test_create_and_publish();
    test_create_refused();
    test_remove();
    return UT_DONE();
}
