// SOURCES: qnx/scene/scene_model.c qnx/scene/tracker.c qnx/scene/relations.c qnx/scene/mass.c qnx/eyes/sanitize.c
/* tests/unit/test_scene_names.c -- SEC-82: the name of an object the name table has not named yet.
 * FS-11 says unknown.N. The old "obj<id>" was not that, could equal a table name (so the object
 * behind it was unreachable by path), and copied the 48 bytes of the table's name field, the
 * ones after the NUL included, into shared memory. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/sanitize.h"
#include "../../qnx/scene/scene_model.h"
#include "ut.h"

#define FIRST_ID 100u
#define N_OBJ    6
#define FRAME_NS 50000000ULL

static wfs_tracker_t g_tr;
static wfs_scene_t   g_scene, g_scene2;

/* N_OBJ unlabelled blobs, 0.3 m apart (the gate is 0.08 m), confirmed in one go: ids 100..105
 * in the order of the detections. */
static void make_objects(void) {
    wfs_detection_t d[N_OBJ];
    memset(d, 0, sizeof d);
    for (int i = 0; i < N_OBJ; i++) {
        d[i].centre[0] = 0.3 * (double)i;
        d[i].centre[2] = 0.015;
        d[i].size[0] = d[i].size[1] = 0.04;
        d[i].size[2] = 0.03;
        d[i].shape = SHAPE_BOX;
    }
    tracker_init(&g_tr, FIRST_ID);
    for (int k = 0; k < WFS_TRACK_CONFIRM_HITS; k++) {
        wfs_tracker_frame_t f;
        memset(&f, 0, sizeof f);
        f.t_ns = 1000000000ULL + FRAME_NS * (uint64_t)k;
        f.dets = d;
        f.n_dets = N_OBJ;
        tracker_update_frame(&g_tr, &f);
    }
}

static wfs_scene_name_t entry(uint32_t id, const char *name) {
    wfs_scene_name_t e;
    memset(&e, 0, sizeof e);
    e.id = id;
    snprintf(e.name, sizeof e.name, "%s", name);
    e.uid = 1001; e.gid = 100; e.mode = 0664;
    return e;
}

static const wfs_object_t *obj(const wfs_scene_t *s, uint32_t id) {
    for (uint32_t i = 0; i < s->n_objects; i++) {
        if (s->objects[i].id == id) {
            return &s->objects[i];
        }
    }
    return NULL;
}

static const char *name_of(const wfs_scene_t *s, uint32_t id) {
    const wfs_object_t *o = obj(s, id);
    return o != NULL ? o->name : "<no such object>";
}

/* Every name in the block is a valid name and no two are the same. */
static void check_names_distinct_and_valid(const wfs_scene_t *s) {
    for (uint32_t i = 0; i < s->n_objects; i++) {
        CHECK(sanitize_name_ok(s->objects[i].name, WFS_NAME_LEN - 1));
        for (uint32_t j = i + 1; j < s->n_objects; j++) {
            CHECK(strcmp(s->objects[i].name, s->objects[j].name) != 0);
        }
    }
}

static void check_tail_zero(const char *field, size_t cap) {
    for (size_t k = strlen(field) + 1; k < cap; k++) {
        CHECK_EQ_INT(field[k], 0);
    }
}

static const wfs_scene_params_t PRM = { 1, 7, 8, 0644 };

static void test_unnamed_is_unknown_n(void) {
    scene_model_build(&g_scene, &g_tr, NULL, 0, NULL, 0, NULL, &PRM);
    CHECK_EQ_INT(g_scene.n_objects, N_OBJ);
    for (uint32_t i = 0; i < N_OBJ; i++) {
        char want[WFS_NAME_LEN];
        snprintf(want, sizeof want, "unknown.%u", (unsigned)(FIRST_ID + i));
        CHECK_STR_EQ(g_scene.objects[i].name, want);
        CHECK_EQ_INT(g_scene.objects[i].uid, 7);          /* defaults: no entry */
        check_tail_zero(g_scene.objects[i].name, WFS_NAME_LEN);
    }
    check_names_distinct_and_valid(&g_scene);
}

/* The collision L18 found, in the new scheme: a table name that equals what the placeholder of
 * another object would be. Then the placeholders count up, and each counts as taken for the
 * ones after it. */
static void test_placeholder_never_repeats_a_name(void) {
    wfs_scene_name_t names[2];
    names[0] = entry(FIRST_ID, "unknown.102");      /* 100 is named what 102 would be called */
    names[1] = entry(FIRST_ID + 5, "gear");
    scene_model_build(&g_scene, &g_tr, NULL, 0, names, 2, NULL, &PRM);
    CHECK_EQ_INT(g_scene.n_objects, N_OBJ);
    CHECK_STR_EQ(name_of(&g_scene, 100), "unknown.102");   /* the table wins */
    CHECK_STR_EQ(name_of(&g_scene, 101), "unknown.101");
    CHECK_STR_EQ(name_of(&g_scene, 102), "unknown.103");   /* 102 is taken: next free */
    CHECK_STR_EQ(name_of(&g_scene, 103), "unknown.104");   /* 103 is taken by 102's: next */
    CHECK_STR_EQ(name_of(&g_scene, 104), "unknown.105");
    CHECK_STR_EQ(name_of(&g_scene, 105), "gear");
    check_names_distinct_and_valid(&g_scene);

    /* A name for an identity that is not in the scene (lost, will come back) is taken too. */
    names[0] = entry(FIRST_ID + 50, "unknown.101");
    names[1] = entry(FIRST_ID + 51, "unknown.102");
    scene_model_build(&g_scene, &g_tr, NULL, 0, names, 2, NULL, &PRM);
    CHECK_STR_EQ(name_of(&g_scene, 100), "unknown.100");
    CHECK_STR_EQ(name_of(&g_scene, 101), "unknown.103");
    CHECK_STR_EQ(name_of(&g_scene, 102), "unknown.104");
    CHECK_STR_EQ(name_of(&g_scene, 103), "unknown.105");
    check_names_distinct_and_valid(&g_scene);

    /* The old placeholder is just another name now: "obj101" in the table is no collision. */
    names[0] = entry(FIRST_ID, "obj101");
    scene_model_build(&g_scene, &g_tr, NULL, 0, names, 1, NULL, &PRM);
    CHECK_STR_EQ(name_of(&g_scene, 100), "obj101");
    CHECK_STR_EQ(name_of(&g_scene, 101), "unknown.101");
    check_names_distinct_and_valid(&g_scene);
}

/* The same input gives the same names, and naming one object does not rename the others. */
static void test_placeholders_hold_still(void) {
    scene_model_build(&g_scene, &g_tr, NULL, 0, NULL, 0, NULL, &PRM);
    scene_model_build(&g_scene2, &g_tr, NULL, 0, NULL, 0, NULL, &PRM);
    CHECK_EQ_INT(memcmp(g_scene.objects, g_scene2.objects, sizeof g_scene.objects), 0);

    wfs_scene_name_t e = entry(FIRST_ID + 1, "gear");
    scene_model_build(&g_scene2, &g_tr, NULL, 0, &e, 1, NULL, &PRM);
    CHECK_STR_EQ(name_of(&g_scene2, 101), "gear");
    for (uint32_t id = FIRST_ID; id < FIRST_ID + N_OBJ; id++) {
        if (id != FIRST_ID + 1) {
            CHECK_STR_EQ(name_of(&g_scene2, id), name_of(&g_scene, id));
        }
    }
}

/* Nothing past the NUL of a table name reaches the block, and an entry with no usable name is a
 * placeholder that still takes the entry's owner and mode. */
static void test_name_bytes_are_zero_filled(void) {
    wfs_scene_name_t names[3];
    memset(names, 0, sizeof names);
    names[0] = entry(FIRST_ID, "gear");
    memset(names[0].name + 5, 'X', WFS_NAME_LEN - 5);      /* stale bytes after the NUL */
    names[1] = entry(FIRST_ID + 1, "");
    names[1].uid = 1234; names[1].mode = 0600;
    names[2].id = FIRST_ID + 2;
    memset(names[2].name, 'a', WFS_NAME_LEN);              /* no NUL at all: bounded, cut at 47 */

    memset(&g_scene, 0xCD, sizeof g_scene);
    scene_model_build(&g_scene, &g_tr, NULL, 0, names, 3, NULL, &PRM);
    const wfs_object_t *a = obj(&g_scene, 100);
    const wfs_object_t *b = obj(&g_scene, 101);
    const wfs_object_t *c = obj(&g_scene, 102);
    CHECK(a != NULL && b != NULL && c != NULL);
    if (a == NULL || b == NULL || c == NULL) {
        return;
    }
    CHECK_STR_EQ(a->name, "gear");
    check_tail_zero(a->name, WFS_NAME_LEN);

    CHECK_STR_EQ(b->name, "unknown.101");
    CHECK_EQ_INT(b->uid, 1234);
    CHECK_EQ_INT(b->mode, 0600);
    check_tail_zero(b->name, WFS_NAME_LEN);

    CHECK_EQ_INT(strlen(c->name), WFS_NAME_LEN - 1);
    CHECK_EQ_INT(c->name[WFS_NAME_LEN - 1], 0);
}

int main(void) {
    make_objects();
    test_unnamed_is_unknown_n();
    test_placeholder_never_repeats_a_name();
    test_placeholders_hold_still();
    test_name_bytes_are_zero_filled();
    return UT_DONE();
}
