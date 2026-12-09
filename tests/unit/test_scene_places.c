// SOURCES: qnx/scene/scene_model.c qnx/scene/tracker.c qnx/scene/relations.c qnx/scene/mass.c qnx/eyes/sanitize.c
/* tests/unit/test_scene_places.c -- SEC-84: the place list is read from a file, so a place name
 * is untrusted. The start-up check refuses a list with a name that is not an FS-6 name, a name
 * the tree keeps for itself (FS-5), a repeated name inside one parent, or too many places; and a
 * scene built from a refused list publishes no place at all. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/scene/scene_model.h"
#include "ut.h"

static wfs_tracker_t g_tr;
static wfs_scene_t   g_scene;
static char          g_err[160];

static const wfs_scene_params_t PRM = { 1, 7, 8, 0644 };

static wfs_place_t place(uint32_t id, uint32_t parent, const char *name) {
    wfs_place_t p;
    memset(&p, 0, sizeof p);
    p.id = id;
    p.parent_id = parent;
    snprintf(p.name, sizeof p.name, "%s", name);
    p.pose.q[0] = 1.0;
    p.extent[0] = p.extent[1] = 0.5;
    return p;
}

static int check(const wfs_place_t *p, uint32_t n) {
    memset(g_err, 'Z', sizeof g_err);
    return scene_model_check_places(p, n, g_err, sizeof g_err);
}

/* A list of three good places with `bad` as the third. */
static int check_with_third(const wfs_place_t *bad) {
    wfs_place_t p[3];
    p[0] = place(1, 0, "bench");
    p[1] = place(2, 0, "shelf");
    p[2] = *bad;
    return check(p, 3);
}

static void test_good_lists(void) {
    wfs_place_t p[5];
    CHECK_EQ_INT(scene_model_check_places(NULL, 0, g_err, sizeof g_err), 0);
    CHECK_EQ_INT(g_err[0], 0);
    p[0] = place(1, 0, "bench");
    p[1] = place(2, 0, "shelf");
    p[2] = place(3, 1, "tote");                  /* the same name under two parents is fine */
    p[3] = place(4, 2, "tote");
    p[4] = place(5, 0, "a0.b-c");
    CHECK_EQ_INT(check(p, 5), 0);
    CHECK_EQ_INT(g_err[0], 0);
    CHECK_EQ_INT(scene_model_check_places(p, 5, NULL, 0), 0);   /* no error buffer is fine */

    char longest[WFS_NAME_LEN];
    memset(longest, 'a', WFS_NAME_LEN - 1);      /* 47 characters: the longest FS-6 name */
    longest[WFS_NAME_LEN - 1] = '\0';
    p[0] = place(1, 0, longest);
    CHECK_EQ_INT(check(p, 1), 0);

    wfs_place_t full[WFS_MAX_PLACES];            /* exactly as many as the block holds */
    for (uint32_t i = 0; i < WFS_MAX_PLACES; i++) {
        char nm[16];
        snprintf(nm, sizeof nm, "p%u", (unsigned)i);
        full[i] = place(i + 1, 0, nm);
    }
    CHECK_EQ_INT(check(full, WFS_MAX_PLACES), 0);
}

static void test_reserved_names(void) {
    static const char *const reserved[] = { "by-class", "by-color", "lost+found", ".wfs" };
    for (size_t i = 0; i < sizeof reserved / sizeof reserved[0]; i++) {
        wfs_place_t bad = place(3, 0, reserved[i]);
        CHECK_EQ_INT(check_with_third(&bad), -1);
        CHECK(strstr(g_err, "place 2 (id 3)") != NULL);   /* which one */
        CHECK(strstr(g_err, "reserved") != NULL);
        CHECK(strstr(g_err, reserved[i]) != NULL);        /* a reserved name is safe to show */
        /* Reserved at any depth: the tree keeps these names in every directory it lists. */
        bad.parent_id = 1;
        CHECK_EQ_INT(check_with_third(&bad), -1);
    }
}

static void test_names_that_are_not_names(void) {
    static const char *const bad[] = {
        "", "Bench", "ben ch", "a/b", "..", "../x", ".hidden", "-x", "x\x1b", "x\x1b[31m",
        "caf\xc3\xa9", "tab\there", "semi;colon", "under_score", "x\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        wfs_place_t p = place(3, 0, bad[i]);
        CHECK_EQ_INT(check_with_third(&p), -1);
        CHECK(strstr(g_err, "place 2 (id 3)") != NULL);
        CHECK(strstr(g_err, "FS-6") != NULL);
        /* The hostile text itself never appears in the message. */
        for (const char *c = g_err; *c != '\0'; c++) {
            CHECK((unsigned char)*c >= 0x20 && (unsigned char)*c < 0x7f);
        }
        CHECK(bad[i][0] == '\0' || strstr(g_err, bad[i]) == NULL);
    }
    wfs_place_t p = place(3, 0, "x");            /* 48 characters and no NUL: not a name */
    memset(p.name, 'a', WFS_NAME_LEN);
    CHECK_EQ_INT(check_with_third(&p), -1);
    CHECK(strstr(g_err, "FS-6") != NULL);
}

static void test_repeats_inside_one_parent(void) {
    wfs_place_t p[4];
    p[0] = place(1, 0, "bench");
    p[1] = place(2, 1, "tote");
    p[2] = place(3, 2, "tote");                  /* another parent: fine */
    p[3] = place(4, 1, "tote");                  /* parent 1 again: refused */
    CHECK_EQ_INT(check(p, 3), 0);
    CHECK_EQ_INT(check(p, 4), -1);
    CHECK(strstr(g_err, "place 3 (id 4)") != NULL);
    CHECK(strstr(g_err, "\"tote\"") != NULL);
    CHECK(strstr(g_err, "twice") != NULL);

    p[1] = place(2, 0, "bench");                 /* two top-level places of one name */
    CHECK_EQ_INT(check(p, 2), -1);
    CHECK(strstr(g_err, "place 1 (id 2)") != NULL);
}

static void test_other_refusals(void) {
    wfs_place_t p[WFS_MAX_PLACES + 1];
    for (uint32_t i = 0; i < WFS_MAX_PLACES + 1; i++) {
        char nm[16];
        snprintf(nm, sizeof nm, "p%u", (unsigned)i);
        p[i] = place(i + 1, 0, nm);
    }
    CHECK_EQ_INT(check(p, WFS_MAX_PLACES + 1), -1);       /* refused, not cut */
    CHECK(strstr(g_err, "at most") != NULL);
    CHECK_EQ_INT(check(NULL, 3), -1);                      /* announced and not given */
    CHECK(strstr(g_err, "none given") != NULL);

    wfs_place_t bad = place(3, 0, "by-class");
    char tiny[8];
    CHECK_EQ_INT(scene_model_check_places(&bad, 1, tiny, sizeof tiny), -1);
    CHECK_EQ_INT(tiny[sizeof tiny - 1], 0);                /* a short buffer is still a string */
    CHECK_EQ_INT(scene_model_check_places(&bad, 1, NULL, 0), -1);
    CHECK_EQ_INT(scene_model_check_places(&bad, 1, g_err, 0), -1);
}

/* One object on the floor of the scene, so a refused list shows what it does to what is there. */
static void make_one_object(void) {
    wfs_detection_t d;
    memset(&d, 0, sizeof d);
    d.centre[0] = 0.5; d.centre[2] = 0.015;
    d.size[0] = d.size[1] = 0.04; d.size[2] = 0.03;
    d.shape = SHAPE_BOX;
    tracker_init(&g_tr, 100);
    for (int k = 0; k < WFS_TRACK_CONFIRM_HITS; k++) {
        wfs_tracker_frame_t f;
        memset(&f, 0, sizeof f);
        f.t_ns = 1000000000ULL + 50000000ULL * (uint64_t)k;
        f.dets = &d;
        f.n_dets = 1;
        tracker_update_frame(&g_tr, &f);
    }
}

static void test_build_fails_closed(void) {
    make_one_object();
    wfs_place_t p[2];
    p[0] = place(1, 0, "bench");
    p[0].pose.p[0] = 0.5;
    p[0].extent[0] = p[0].extent[1] = 1.0;
    p[1] = place(2, 0, "shelf");

    memset(&g_scene, 0xCD, sizeof g_scene);
    CHECK_EQ_INT(scene_model_build(&g_scene, &g_tr, p, 2, NULL, 0, NULL, &PRM), 0);
    CHECK_EQ_INT(g_scene.n_places, 2);
    CHECK_STR_EQ(g_scene.places[0].name, "bench");
    CHECK_EQ_INT(g_scene.n_objects, 1);
    CHECK_EQ_INT(g_scene.objects[0].parent_id, 1);          /* on the bench */

    /* Each kind of fault: nothing published, the objects still are, none has a place. */
    wfs_place_t bad[3];
    bad[0] = place(1, 0, "bench");
    bad[1] = place(2, 0, "by-class");
    bad[2] = place(3, 0, "tote");
    memset(&g_scene, 0xCD, sizeof g_scene);
    CHECK_EQ_INT(scene_model_build(&g_scene, &g_tr, bad, 3, NULL, 0, NULL, &PRM), -1);
    CHECK_EQ_INT(g_scene.version, WFS_SCENE_VERSION);
    CHECK_EQ_INT(g_scene.n_places, 0);
    for (uint32_t i = 0; i < WFS_MAX_PLACES; i++) {
        CHECK_EQ_INT(g_scene.places[i].id, 0);
        CHECK_EQ_INT(g_scene.places[i].name[0], 0);
    }
    CHECK_EQ_INT(g_scene.n_objects, 1);
    CHECK_EQ_INT(g_scene.objects[0].parent_id, 0);          /* lost+found */

    bad[1] = place(2, 0, "bench");                          /* repeated */
    CHECK_EQ_INT(scene_model_build(&g_scene, &g_tr, bad, 3, NULL, 0, NULL, &PRM), -1);
    CHECK_EQ_INT(g_scene.n_places, 0);
    bad[1] = place(2, 0, "../etc");                         /* not a name */
    CHECK_EQ_INT(scene_model_build(&g_scene, &g_tr, bad, 3, NULL, 0, NULL, &PRM), -1);
    CHECK_EQ_INT(g_scene.n_places, 0);
    CHECK_EQ_INT(scene_model_build(&g_scene, &g_tr, NULL, 3, NULL, 0, NULL, &PRM), -1);
    CHECK_EQ_INT(g_scene.n_places, 0);

    wfs_place_t many[WFS_MAX_PLACES + 1];                   /* too many: none, not the first 32 */
    for (uint32_t i = 0; i < WFS_MAX_PLACES + 1; i++) {
        char nm[16];
        snprintf(nm, sizeof nm, "p%u", (unsigned)i);
        many[i] = place(i + 1, 0, nm);
    }
    CHECK_EQ_INT(scene_model_build(&g_scene, &g_tr, many, WFS_MAX_PLACES + 1, NULL, 0, NULL, &PRM),
                 -1);
    CHECK_EQ_INT(g_scene.n_places, 0);

    /* No places at all is a valid list, not a refusal. */
    CHECK_EQ_INT(scene_model_build(&g_scene, &g_tr, NULL, 0, NULL, 0, NULL, &PRM), 0);
}

/* A good list is published whole, and nothing after a name's NUL comes along. */
static void test_published_names_are_zero_filled(void) {
    wfs_place_t p[1];
    p[0] = place(1, 0, "bench");
    memset(p[0].name + 6, 'X', WFS_NAME_LEN - 6);           /* stale bytes after the NUL */
    memset(&g_scene, 0xCD, sizeof g_scene);
    CHECK_EQ_INT(scene_model_build(&g_scene, &g_tr, p, 1, NULL, 0, NULL, &PRM), 0);
    CHECK_STR_EQ(g_scene.places[0].name, "bench");
    for (size_t k = 6; k < WFS_NAME_LEN; k++) {
        CHECK_EQ_INT(g_scene.places[0].name[k], 0);
    }
    CHECK_EQ_INT(g_scene.places[0].id, 1);
}

int main(void) {
    test_good_lists();
    test_reserved_names();
    test_names_that_are_not_names();
    test_repeats_inside_one_parent();
    test_other_refusals();
    test_build_fails_closed();
    test_published_names_are_zero_filled();
    return UT_DONE();
}
