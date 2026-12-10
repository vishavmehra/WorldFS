// SOURCES: qnx/plan/obstacles.c
/* The boxes wfs-plan builds from a scene: objects but the moved one, slabs, a tote's floor and
 * four walls, keep-out volumes, the support indices, and a full list refused whole. */
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/obstacles.h"

static wfs_place_t place(uint32_t id, double x, double y, double z, double w, double d) {
    wfs_place_t p;
    memset(&p, 0, sizeof p);
    p.id = id;
    p.pose.p[0] = x; p.pose.p[1] = y; p.pose.p[2] = z;
    p.pose.q[0] = 1.0;
    p.extent[0] = w; p.extent[1] = d;
    return p;
}

static wfs_object_t object(uint32_t id, uint32_t parent, double x, double y, double z) {
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    o.id = id;
    o.parent_id = parent;
    o.shape = SHAPE_BOX;
    o.size[0] = 0.04; o.size[1] = 0.06; o.size[2] = 0.02;
    o.pose.p[0] = x; o.pose.p[1] = y; o.pose.p[2] = z;
    o.pose.q[0] = 1.0;
    o.state = ST_RESTING;
    return o;
}

static wfs_scene_t scene;

int main(void) {
    wfs_obb_t box[16];
    int pick, put;

    /* bench (1), tote (2: 0.30 x 0.20 outside, 0.26 x 0.16 opening, 0.10 deep), zone (3) */
    memset(&scene, 0, sizeof scene);
    scene.places[0] = place(1, 0.0, 0.0, 0.70, 1.0, 0.6);
    scene.places[1] = place(2, 0.4, 0.0, 0.80, 0.30, 0.20);
    scene.places[1].is_container = 1;
    scene.places[1].opening[0] = 0.26; scene.places[1].opening[1] = 0.16;
    scene.places[1].opening[2] = 0.10;
    scene.places[2] = place(3, -0.4, 0.0, 0.70, 0.2, 0.2);
    scene.places[2].is_zone = 1;
    scene.n_places = 3;
    scene.objects[0] = object(10, 1, 0.1, 0.0, 0.71);
    scene.objects[1] = object(11, 1, -0.1, 0.0, 0.71);
    scene.objects[2] = object(12, 2, 0.4, 0.0, 0.73);
    scene.objects[2].state = ST_LOST;
    scene.n_objects = 3;

    /* moving 10 into the tote: object 11 (1 box), bench slab (1), tote floor + 4 walls (5);
     * the zone and the lost object add nothing */
    int n = plan_obstacles_build(&scene, 10, 2, 0, box, 16, &pick, &put);
    CHECK_EQ_INT(n, 7);
    CHECK_EQ_INT(pick, 1);                  /* the bench slab follows object 11 */
    CHECK_EQ_INT(put, 2);                   /* the tote floor is the first of its five boxes */
    CHECK_NEAR(box[1].pose.p[2], 0.70 - 0.5 * WFS_PLAN_SLAB_THICK_M, 1e-12);
    CHECK_NEAR(box[1].half[0], 0.5, 1e-12);
    CHECK_NEAR(box[2].pose.p[2], 0.80 - 0.10 - 0.5 * WFS_PLAN_SLAB_THICK_M, 1e-12);
    /* a wall: 0.02 thick (half 0.01) on the x sides, centred 0.13 + 0.01 from the tote centre */
    CHECK_NEAR(box[3].half[0], 0.01, 1e-12);
    CHECK_NEAR(box[3].pose.p[0], 0.4 - 0.14, 1e-12);
    CHECK_NEAR(box[3].pose.p[2], 0.80 - 0.05, 1e-12);
    CHECK_NEAR(box[3].half[2], 0.05, 1e-12);
    /* the object box: half of w, d, h */
    CHECK_NEAR(box[0].half[1], 0.03, 1e-12);
    CHECK_NEAR(box[0].pose.p[0], -0.1, 1e-12);

    /* keep-out bit 0 puts a box 0.4 tall over the bench */
    n = plan_obstacles_build(&scene, 10, 2, 1u, box, 16, &pick, &put);
    CHECK_EQ_INT(n, 8);
    CHECK_NEAR(box[7].pose.p[2], 0.70 + 0.5 * WFS_PLAN_KEEPOUT_H_M, 1e-12);
    CHECK_NEAR(box[7].half[2], 0.5 * WFS_PLAN_KEEPOUT_H_M, 1e-12);

    /* a list that does not fit is refused, never cut */
    CHECK_EQ_INT(plan_obstacles_build(&scene, 10, 2, 0, box, 6, &pick, &put), PLAN_OBS_FULL);
    CHECK_EQ_INT(pick, -1);
    CHECK_EQ_INT(put, -1);
    CHECK_EQ_INT(plan_obstacles_build(&scene, 10, 2, 0, box, 0, &pick, &put), PLAN_OBS_ARGS);
    CHECK_EQ_INT(plan_obstacles_build(NULL, 10, 2, 0, box, 8, NULL, NULL), PLAN_OBS_ARGS);

    /* an object standing on another: that object's box is the support */
    scene.objects[0].parent_id = 11;
    CHECK_EQ_INT(plan_obstacles_build(&scene, 10, 1, 0, box, 16, &pick, &put), 7);
    CHECK_EQ_INT(pick, 0);
    CHECK_EQ_INT(put, 1);
    return UT_DONE();
}
