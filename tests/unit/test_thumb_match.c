// SOURCES:
/* tests/unit/test_thumb_match.c -- the id source of the thumbnail block: a detection gets an
 * object id only when exactly one published object is within WFS_TRACK_GATE_M of it (Opus
 * ruling, lane L24). The key case is the ambiguous one: two objects in the gate write nothing. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/thumb_shm.h"
#include "ut.h"

#define BOX 0.06    /* a 6 cm cube: its bottom is 3 cm below its centre */

static wfs_scene_t g_scene;        /* 22 KB: static */
static wfs_thumb_block_t g_block;  /* 525,832 bytes: static, never a stack */

static void scene_reset(void) {
    memset(&g_scene, 0, sizeof g_scene);
}

/* Adds a resting box of side BOX standing on z = 0 (centre at BOX / 2), id = n + 1. */
static wfs_object_t *add_box(double x, double y) {
    wfs_object_t *o = &g_scene.objects[g_scene.n_objects];
    o->id = g_scene.n_objects + 1;
    o->shape = SHAPE_BOX;
    o->size[0] = o->size[1] = o->size[2] = BOX;
    o->pose.p[0] = x;
    o->pose.p[1] = y;
    o->pose.p[2] = BOX / 2;
    o->state = ST_RESTING;
    g_scene.n_objects++;
    return o;
}

/* A detection of a BOX-sized cube standing on z = 0 at (x, y). */
static wfs_detection_t det_box(double x, double y) {
    wfs_detection_t d;
    memset(&d, 0, sizeof d);
    d.centre[0] = x;
    d.centre[1] = y;
    d.centre[2] = BOX / 2;
    d.size[0] = d.size[1] = d.size[2] = BOX;
    d.shape = SHAPE_BOX;
    return d;
}

static int used_slots(void) {
    int n = 0;
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        n += g_block.slot[i].object_id != 0;
    }
    return n;
}

static const uint8_t k_pic[16] = { 0xFF, 0xD8, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0xFF, 0xD9 };

static void test_one_in_gate(void) {
    scene_reset();
    add_box(0.30, 0.10);
    add_box(0.50, 0.10);    /* 20 cm away: outside the gate of the first */
    wfs_detection_t d = det_box(0.31, 0.11);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    d = det_box(0.50, 0.09);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 2);
}

static void test_none_in_gate(void) {
    scene_reset();
    add_box(0.30, 0.10);
    wfs_detection_t d = det_box(0.60, 0.10);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
    scene_reset();                  /* an empty scene */
    d = det_box(0.30, 0.10);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
}

/* The ruling's own case: two objects in the gate. The id is 0 and nothing is written, and the
 * picture the object already had stays as it was. */
static void test_ambiguous_writes_nothing(void) {
    scene_reset();
    add_box(0.30, 0.10);
    add_box(0.34, 0.10);            /* 4 cm from the first: both are in the gate of a detection
                                     * between them */
    thumb_shm_init(&g_block);
    wfs_detection_t d = det_box(0.32, 0.10);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
    CHECK_EQ_INT(thumb_shm_put_detection(&g_block, &g_scene, &d, k_pic, sizeof k_pic, 5),
                 THUMB_SHM_ID);
    CHECK_EQ_INT(used_slots(), 0);
    uint8_t out[32];
    CHECK_EQ_INT(thumb_shm_get(&g_block, 1, out, sizeof out, NULL, NULL), THUMB_SHM_NONE);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 2, out, sizeof out, NULL, NULL), THUMB_SHM_NONE);

    /* Object 1 already has a picture: an ambiguous detection leaves it, bytes and generation. */
    const uint8_t old_pic[4] = { 0xFF, 0xD8, 0xFF, 0xD9 };
    CHECK(thumb_shm_put(&g_block, 1, old_pic, sizeof old_pic, 3) >= 0);
    uint32_t gen0 = 0, gen1 = 0;
    size_t len = 0;
    CHECK_EQ_INT(thumb_shm_get(&g_block, 1, out, sizeof out, &len, &gen0), THUMB_SHM_OK);
    CHECK_EQ_INT(thumb_shm_put_detection(&g_block, &g_scene, &d, k_pic, sizeof k_pic, 9),
                 THUMB_SHM_ID);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 1, out, sizeof out, &len, &gen1), THUMB_SHM_OK);
    CHECK_EQ_INT(len, sizeof old_pic);
    CHECK(memcmp(out, old_pic, sizeof old_pic) == 0);
    CHECK_EQ_INT(gen1, gen0);

    /* A detection at object 1 only, far enough from 2 (outside the gate): it is written. */
    d = det_box(0.25, 0.10);        /* 5 cm from 1, 9 cm from 2 */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    int slot = thumb_shm_put_detection(&g_block, &g_scene, &d, k_pic, sizeof k_pic, 11);
    CHECK(slot >= 0);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 1, out, sizeof out, &len, &gen1), THUMB_SHM_OK);
    CHECK_EQ_INT(len, sizeof k_pic);
    CHECK(memcmp(out, k_pic, sizeof k_pic) == 0);
    CHECK_EQ_INT(gen1, gen0 + 1);
}

/* The gate edge: a detection exactly WFS_TRACK_GATE_M away matches (the tracker refuses only
 * beyond it), a hair more does not. The object is at the origin so the sums are exact. */
static void test_gate_edge(void) {
    scene_reset();
    add_box(0.0, 0.0);
    wfs_detection_t d = det_box(WFS_TRACK_GATE_M, 0.0);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    d = det_box(WFS_TRACK_GATE_M + 1e-6, 0.0);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
    d = det_box(-WFS_TRACK_GATE_M, 0.0);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    d = det_box(0.0, WFS_TRACK_GATE_M + 1e-6);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
    d = det_box(0.0, 0.0);          /* the height counts too: lifted by more than the gate */
    d.centre[2] += WFS_TRACK_GATE_M + 1e-6;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
    d.centre[2] -= 1e-5;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    /* the distance is the straight line, not each axis on its own */
    d = det_box(0.06, 0.06);        /* 8.49 cm: each axis is inside the gate, the line is not */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
    d = det_box(0.05, 0.05);        /* 7.07 cm */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
}

/* ST_LOST and id 0 are not published: the tree does not serve them, so they cannot be the
 * object, and they cannot make a match ambiguous either. */
static void test_not_published(void) {
    scene_reset();
    add_box(0.30, 0.10)->state = ST_LOST;
    add_box(0.32, 0.10);
    wfs_detection_t d = det_box(0.31, 0.10);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 2);   /* the lost one does not count */
    g_scene.objects[1].state = ST_LOST;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);   /* both lost: none */
    g_scene.objects[1].state = ST_OCCLUDED;                /* occluded is still published */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 2);
    g_scene.objects[1].state = ST_HELD;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 2);
    g_scene.objects[1].state = ST_MOVING;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 2);
    g_scene.objects[1].id = 0;                             /* an unused slot */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
    g_scene.objects[0].state = ST_RESTING;                 /* a live one beside the unused slot */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
}

/* A camera without depth (height_unknown) puts the bottom in centre[2]; the published object
 * has its centre half WFS_OBJ_MAX_M above the bottom. They must meet, in every pairing. */
static void test_height_unknown(void) {
    scene_reset();
    wfs_object_t *o = add_box(0.30, 0.10);      /* with depth: bottom at z = 0 */
    wfs_detection_t d = det_box(0.30, 0.10);
    d.height_unknown = 1;                       /* camera without depth: centre[2] is the bottom */
    d.centre[2] = 0.0;
    d.size[2] = NAN;                            /* "may be anything, even NaN" (tracker.h) */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    d.centre[2] = 0.10;                         /* the bottom 10 cm up: not the same place */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);

    /* the object is the guess (height_unknown): size[2] = WFS_OBJ_MAX_M, centre half of it up */
    o->height_unknown = 1;
    o->size[2] = WFS_OBJ_MAX_M;
    o->pose.p[2] = WFS_OBJ_MAX_M / 2;
    d = det_box(0.30, 0.10);                    /* a detection with depth, standing on z = 0 */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    d.height_unknown = 1;                       /* both guesses: bottom against bottom */
    d.centre[2] = 0.0;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    d.centre[2] = 0.2;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
}

static void test_sphere(void) {
    scene_reset();
    wfs_object_t *o = add_box(0.30, 0.10);
    o->shape = SHAPE_SPHERE;                    /* radius 4 cm: size = r, r, r */
    o->size[0] = o->size[1] = o->size[2] = 0.04;
    o->pose.p[2] = 0.04;                        /* resting on z = 0 */
    wfs_detection_t d;
    memset(&d, 0, sizeof d);
    d.shape = SHAPE_SPHERE;
    d.size[0] = d.size[1] = d.size[2] = 0.04;
    d.centre[0] = 0.30;
    d.centre[1] = 0.10;
    d.centre[2] = 0.04;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    d.height_unknown = 1;                       /* a sphere's flag only moves the reading of z */
    d.centre[2] = 0.0;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    d.centre[2] = 0.04;                         /* read as a bottom, 4 cm up: still in the gate */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    d.centre[2] = 0.09;                         /* 9 cm up: out */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);

    /* a large sphere, where half the radius or the whole one decides the standing point */
    o->size[0] = o->size[1] = o->size[2] = 0.20;
    o->pose.p[2] = 0.20;
    memset(&d, 0, sizeof d);
    d.shape = SHAPE_SPHERE;
    d.size[0] = d.size[1] = d.size[2] = 0.20;
    d.centre[0] = 0.30;
    d.centre[1] = 0.10;
    d.centre[2] = 0.20;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);
    d.centre[2] = 0.30;                         /* 10 cm higher: out */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
}

static void test_bad_input(void) {
    scene_reset();
    add_box(0.30, 0.10);
    wfs_detection_t d = det_box(0.30, 0.10);
    CHECK_EQ_INT(thumb_find_object_id(NULL, &d), 0);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, NULL), 0);
    d.centre[0] = NAN;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
    d = det_box(0.30, 0.10);
    d.centre[2] = INFINITY;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
    d = det_box(0.30, 0.10);
    g_scene.objects[0].pose.p[1] = NAN;         /* a bad object matches nothing, harms no other */
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 0);
    g_scene.objects[0].pose.p[1] = 0.10;
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 1);

    /* n_objects beyond the array is clamped: the last real slot is found, nothing past it is read */
    scene_reset();
    g_scene.n_objects = 0xFFFFFFFFu;
    wfs_object_t *last = &g_scene.objects[WFS_MAX_OBJECTS - 1];
    last->id = 77;
    last->shape = SHAPE_BOX;
    last->size[0] = last->size[1] = last->size[2] = BOX;
    last->pose.p[0] = 0.30;
    last->pose.p[1] = 0.10;
    last->pose.p[2] = BOX / 2;
    d = det_box(0.30, 0.10);
    CHECK_EQ_INT(thumb_find_object_id(&g_scene, &d), 77);
    thumb_shm_init(&g_block);
    CHECK_EQ_INT(thumb_shm_put_detection(&g_block, &g_scene, &d, NULL, 4, 1), THUMB_SHM_ARG);
    CHECK_EQ_INT(thumb_shm_put_detection(&g_block, &g_scene, &d, k_pic, 0, 1), THUMB_SHM_ARG);
    CHECK_EQ_INT(used_slots(), 0);
}

/* A scene in motion: the object moves 5 cm per frame (more than the gate over two frames). The
 * detection of frame k is matched against the scene of frame k - 1, the one-frame lag the ruling
 * accepts: the id is found while the step stays inside the gate, and is not when the object
 * jumped (no write, the old picture stays; the next frame, with the scene caught up, writes). */
static void test_one_frame_lag(void) {
    scene_reset();
    add_box(0.30, 0.10);
    thumb_shm_init(&g_block);
    wfs_detection_t d = det_box(0.35, 0.10);            /* moved 5 cm: inside the gate */
    CHECK(thumb_shm_put_detection(&g_block, &g_scene, &d, k_pic, sizeof k_pic, 1) >= 0);
    d = det_box(0.50, 0.10);                            /* jumped 20 cm: outside */
    CHECK_EQ_INT(thumb_shm_put_detection(&g_block, &g_scene, &d, k_pic, sizeof k_pic, 2),
                 THUMB_SHM_ID);
    g_scene.objects[0].pose.p[0] = 0.50;                /* the scene catches up */
    CHECK(thumb_shm_put_detection(&g_block, &g_scene, &d, k_pic, sizeof k_pic, 3) >= 0);
    uint8_t out[32];
    uint32_t gen = 0;
    CHECK_EQ_INT(thumb_shm_get(&g_block, 1, out, sizeof out, NULL, &gen), THUMB_SHM_OK);
    CHECK_EQ_INT(gen, 2);                               /* two writes in all, the jump made none */
}

int main(void) {
    thumb_shm_init(&g_block);
    test_one_in_gate();
    test_none_in_gate();
    test_ambiguous_writes_nothing();
    test_gate_edge();
    test_not_published();
    test_height_unknown();
    test_sphere();
    test_bad_input();
    test_one_frame_lag();
    return UT_DONE();
}
