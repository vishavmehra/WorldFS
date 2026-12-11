// SOURCES: qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/eyes/sanitize.c
/* tests/unit/test_tracker_class.c -- SEC-78: the class text of a detection is untrusted, and a
 * site rule "deny move class=solvent ..." compares it whole. "Solvent", "SOLVENT", "solvent "
 * and "solvent" + ESC must all come out as "solvent" in the track and in the published object,
 * and a class that fits WFS_LABEL_MAX must not be cut. */
#include <stddef.h>
#include <string.h>

#include "../../qnx/scene/scene_model.h"
#include "ut.h"

#define FIRST_ID 100u
#define FRAME_NS 50000000ULL

static wfs_tracker_t g_tr;
static uint64_t      g_t_ns = 1000000000ULL;
static wfs_scene_t   g_scene;
static int           g_n;          /* detections placed so far: each gets its own spot */

/* One detection at its own spot, 0.3 m apart (the gate is 0.08 m), with a label of len bytes
 * copied exactly: the bytes after len stay zero unless the caller fills the whole array. */
static wfs_detection_t det_at(int slot, const char *label, size_t len, float conf) {
    wfs_detection_t d;
    memset(&d, 0, sizeof d);
    d.centre[0] = 0.3 * (double)(slot % 5);
    d.centre[1] = 0.3 * (double)(slot / 5);
    d.centre[2] = 0.015;
    d.size[0] = d.size[1] = 0.04;
    d.size[2] = 0.03;
    d.shape = SHAPE_BOX;
    d.confidence = conf;
    if (len > sizeof d.label) {
        len = sizeof d.label;
    }
    memcpy(d.label, label, len);
    return d;
}

static void frames(int n, const wfs_detection_t *d, uint32_t nd) {
    for (int i = 0; i < n; i++) {
        wfs_tracker_frame_t f;
        g_t_ns += FRAME_NS;
        memset(&f, 0, sizeof f);
        f.t_ns = g_t_ns;
        f.dets = d;
        f.n_dets = nd;
        tracker_update_frame(&g_tr, &f);
    }
}

/* Confirms one object that carries `label` and returns its track (NULL if none). */
static const wfs_track_t *confirm_one(const char *label, size_t len) {
    wfs_detection_t d = det_at(g_n++, label, len, 0.8f);
    uint32_t id = g_tr.next_id;
    frames(WFS_TRACK_CONFIRM_HITS, &d, 1);
    return tracker_find_track(&g_tr, id);
}

static void test_layout(void) {
    /* A class is a sanitised label: the longest one plus its NUL fits without a cut. */
    CHECK(WFS_CLASS_LEN > WFS_LABEL_MAX);
    CHECK_EQ_INT(WFS_CLASS_LEN, 36);
    /* cls grew by 4 and the pad after shape went: nothing after shape moved, the size stays. */
    CHECK_EQ_INT(offsetof(wfs_object_t, cls), 56);
    CHECK_EQ_INT(offsetof(wfs_object_t, shape), 92);
    CHECK_EQ_INT(offsetof(wfs_object_t, size), 96);
    CHECK_EQ_INT(sizeof(wfs_object_t), 256);
    CHECK_EQ_INT(WFS_SCENE_VERSION, 4);
}

/* The spellings L18 measured against the rules evaluator, plus a few more. */
static void test_spellings_become_the_class(void) {
    static const char *const same[] = {
        "solvent", "Solvent", "SOLVENT", "solvent ", " solvent", "solvent\x1b", "solvent\n",
        "solvent\r\n", "\tSolvent\t", "solvent.", "-solvent-", "sOlVeNt", "solvent\x7f",
    };
    for (size_t i = 0; i < sizeof same / sizeof same[0]; i++) {
        const wfs_track_t *t = confirm_one(same[i], strlen(same[i]));
        CHECK(t != NULL);
        if (t != NULL) {
            CHECK_STR_EQ(t->cls, "solvent");
            CHECK_NEAR(t->confidence, 0.8, 1e-6);
        }
    }
    /* The same through the published object, byte for byte: nothing after the NUL. */
    wfs_scene_params_t prm = { 1, 0, 0, 0644 };
    scene_model_build(&g_scene, &g_tr, NULL, 0, NULL, 0, NULL, &prm);
    CHECK_EQ_INT(g_scene.n_objects, sizeof same / sizeof same[0]);
    for (uint32_t i = 0; i < g_scene.n_objects; i++) {
        const wfs_object_t *o = &g_scene.objects[i];
        CHECK_STR_EQ(o->cls, "solvent");
        for (size_t k = strlen("solvent") + 1; k < sizeof o->cls; k++) {
            CHECK_EQ_INT(o->cls[k], 0);
        }
    }
}

/* Text that is not a name at all leaves no class and no confidence, never a hostile string. */
static void test_unusable_text_is_no_class(void) {
    static const char *const bad[] = {
        "", " ", "///", "../", "..", "\x1b\x1b", "\xff\xfe", "-", ".",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        const wfs_track_t *t = confirm_one(bad[i], strlen(bad[i]));
        CHECK(t != NULL);
        if (t != NULL) {
            CHECK_STR_EQ(t->cls, "");
            CHECK_NEAR(t->confidence, 0.0, 0.0);
        }
    }
    /* "../x" and "a/b" keep their letters and lose the slashes: no path can come out. */
    const wfs_track_t *t = confirm_one("../x", 4);
    CHECK(t != NULL && strcmp(t->cls, "x") == 0);
    t = confirm_one("a/b", 3);
    CHECK(t != NULL && strcmp(t->cls, "a-b") == 0);
}

/* The longest label sanitize_label gives (WFS_LABEL_MAX = 32) is kept whole: the class used to
 * hold 31 characters and silently cut it. A longer text is cut at 32, never at 31. */
static void test_longest_class_is_not_cut(void) {
    char text[WFS_CLASS_LEN];
    memset(text, 0, sizeof text);
    memcpy(text, "abcdefghijklmnopqrstuvwxyz012345", WFS_LABEL_MAX);   /* 32 characters */
    const wfs_track_t *t = confirm_one(text, strlen(text));
    CHECK(t != NULL);
    if (t != NULL) {
        CHECK_EQ_INT(strlen(t->cls), WFS_LABEL_MAX);
        CHECK_STR_EQ(t->cls, "abcdefghijklmnopqrstuvwxyz012345");
    }
    /* The whole array filled, no NUL anywhere: bounded by the array, cut at WFS_LABEL_MAX. */
    char full[WFS_CLASS_LEN];
    memset(full, 'Q', sizeof full);
    t = confirm_one(full, sizeof full);
    CHECK(t != NULL);
    if (t != NULL) {
        CHECK_EQ_INT(strlen(t->cls), WFS_LABEL_MAX);
        CHECK_EQ_INT(t->cls[0], 'q');
        CHECK_EQ_INT(t->cls[WFS_LABEL_MAX - 1], 'q');
        CHECK_EQ_INT(t->cls[WFS_LABEL_MAX], 0);
    }
}

/* A later, better label replaces the class and is sanitised too; an unusable one never wipes it. */
static void test_later_labels(void) {
    wfs_detection_t d = det_at(g_n++, "Gear", 4, 0.5f);
    uint32_t id = g_tr.next_id;
    frames(WFS_TRACK_CONFIRM_HITS, &d, 1);
    const wfs_track_t *t = tracker_find_track(&g_tr, id);
    CHECK(t != NULL && strcmp(t->cls, "gear") == 0);

    d = det_at(g_n - 1, "BRACKET ", 8, 0.9f);
    frames(2, &d, 1);
    t = tracker_find_track(&g_tr, id);
    CHECK(t != NULL && strcmp(t->cls, "bracket") == 0);
    if (t != NULL) {
        CHECK_NEAR(t->confidence, 0.9, 1e-6);
    }

    d = det_at(g_n - 1, "../", 3, 0.99f);              /* nothing usable: keeps what it has */
    frames(2, &d, 1);
    t = tracker_find_track(&g_tr, id);
    CHECK(t != NULL && strcmp(t->cls, "bracket") == 0);
    if (t != NULL) {
        CHECK_NEAR(t->confidence, 0.9, 1e-6);
    }

    d = det_at(g_n - 1, "Vial\x1b", 5, 0.3f);          /* lower confidence: keeps what it has */
    frames(2, &d, 1);
    t = tracker_find_track(&g_tr, id);
    CHECK(t != NULL && strcmp(t->cls, "bracket") == 0);
}

int main(void) {
    tracker_init(&g_tr, FIRST_ID);
    test_layout();
    test_spellings_become_the_class();
    test_unusable_text_is_no_class();
    test_longest_class_is_not_cut();
    test_later_labels();
    return UT_DONE();
}
