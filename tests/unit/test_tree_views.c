// SOURCES: qnx/tree/views_logic.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/eyes/sanitize.c qnx/eyes/color.c
/* tests/unit/test_tree_views.c -- by-class and by-color as pure functions. Each group of checks
 * names the filesystem-spec id it covers. FS-5 FS-86 FS-87 FS-88 FS-89 and feature A8. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/color.h"
#include "../../qnx/tree/views_logic.h"
#include "ut.h"

enum { P_SHELF = 1, P_UPPER, P_BENCH, P_ORDERS, P_T1042 };
enum { O_GEAR = 20, O_GEAR2, O_BEARING, O_VIAL, O_BOX, O_SCREW, O_GHOST, O_GONE, O_NASTY };

static wfs_scene_t sc;

/* One swatch per D-72 word; test_swatches() pins each to color_name_rgb, so a wrong row shows. */
static const struct { const char *word; uint8_t rgb[3]; } SW[11] = {
    { "black", { 0, 0, 0 } },       { "white", { 255, 255, 255 } },   { "grey", { 128, 128, 128 } },
    { "red", { 255, 0, 0 } },       { "orange", { 255, 165, 0 } },    { "yellow", { 255, 255, 0 } },
    { "green", { 0, 255, 0 } },     { "blue", { 0, 0, 255 } },        { "purple", { 128, 0, 128 } },
    { "pink", { 255, 192, 203 } },  { "brown", { 139, 69, 19 } },
};

static const uint8_t *swatch(const char *word) {
    for (int i = 0; i < 11; i++) {
        if (strcmp(SW[i].word, word) == 0) {
            return SW[i].rgb;
        }
    }
    return SW[2].rgb;
}

static void add_place(uint32_t id, uint32_t parent, const char *name) {
    wfs_place_t *p = &sc.places[sc.n_places++];
    p->id = id;
    p->parent_id = parent;
    snprintf(p->name, sizeof p->name, "%s", name);
}

static int add_obj(uint32_t id, uint32_t parent, const char *name, const char *cls,
                   const char *color) {   /* color: a D-72 word, stored as its swatch */
    int i = (int)sc.n_objects++;
    wfs_object_t *o = &sc.objects[i];
    o->id = id;
    o->parent_id = parent;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", cls);
    memcpy(o->color_rgb, swatch(color), 3);
    o->state = ST_RESTING;
    return i;
}

static void build(void) {
    memset(&sc, 0, sizeof sc);
    sc.version = WFS_SCENE_VERSION;
    add_place(P_SHELF, 0, "shelf");
    add_place(P_UPPER, P_SHELF, "upper");
    add_place(P_BENCH, 0, "bench");
    add_place(P_ORDERS, 0, "orders");
    add_place(P_T1042, P_ORDERS, "1042");
    add_obj(O_GEAR, P_UPPER, "gear", "gear", "grey");
    add_obj(O_GEAR2, P_T1042, "gear.2", "gear", "grey");
    add_obj(O_BEARING, P_UPPER, "bearing", "bearing", "red");
    add_obj(O_VIAL, P_BENCH, "vial", "vial", "blue");
    add_obj(O_BOX, P_BENCH, "box", "box", "brown");
    add_obj(O_SCREW, O_BOX, "screw", "screw", "grey");           /* nested in a container */
    add_obj(O_GHOST, 999, "ghost", "gear", "white");             /* no known place */
    int gone = add_obj(O_GONE, P_UPPER, "gone", "gear", "grey");
    sc.objects[gone].state = ST_LOST;                            /* dropped by the tree */
}

static int idx_of(uint32_t id) {
    for (int i = 0; i < (int)sc.n_objects; i++) {
        if (sc.objects[i].id == id) {
            return i;
        }
    }
    return -1;
}

/* FS-86 / A8: by-class has one entry per class present, sorted. */
static void test_class_groups(void) {
    const char *g[WFS_MAX_OBJECTS];
    int n;

    build();
    n = views_groups(&sc, RES_VIEW_CLASS, g, WFS_MAX_OBJECTS);
    CHECK_EQ_INT(n, 5);                                 /* FS-86: gear once, despite 3 gears */
    CHECK_STR_EQ(g[0], "bearing");
    CHECK_STR_EQ(g[1], "box");
    CHECK_STR_EQ(g[2], "gear");
    CHECK_STR_EQ(g[3], "screw");
    CHECK_STR_EQ(g[4], "vial");                         /* FS-86: sorted */
    /* the lost 'gone' object adds no class of its own: make it the only one of its class */
    snprintf(sc.objects[idx_of(O_GONE)].cls, WFS_CLASS_LEN, "phantom");
    n = views_groups(&sc, RES_VIEW_CLASS, g, WFS_MAX_OBJECTS);
    CHECK_EQ_INT(n, 5);                                 /* FS-86: a lost object is in no view */
}

/* FS-86 / A8: by-class/<class>/ lists that class's objects, each linked to its real path. */
static void test_class_entries(void) {
    int idx[WFS_MAX_OBJECTS];
    char path[128];
    int n;

    build();
    n = views_entries(&sc, RES_VIEW_CLASS, "gear", idx, WFS_MAX_OBJECTS);
    CHECK_EQ_INT(n, 3);                                 /* gear, gear.2, ghost; not 'gone' */
    CHECK_STR_EQ(sc.objects[idx[0]].name, "gear");      /* sorted by name */
    CHECK_STR_EQ(sc.objects[idx[1]].name, "gear.2");
    CHECK_STR_EQ(sc.objects[idx[2]].name, "ghost");
    /* FS-86: the link points to the object's current path */
    CHECK_EQ_INT(views_target(&sc, idx[0], path, sizeof path),
                 (int)strlen("/world/shelf/upper/gear"));
    CHECK_STR_EQ(path, "/world/shelf/upper/gear");
    views_target(&sc, idx[1], path, sizeof path);
    CHECK_STR_EQ(path, "/world/orders/1042/gear.2");
    views_target(&sc, idx[2], path, sizeof path);
    CHECK_STR_EQ(path, "/world/lost+found/ghost");      /* FS-5: lost+found holds the unsupported */
    views_target(&sc, idx_of(O_SCREW), path, sizeof path);
    CHECK_STR_EQ(path, "/world/bench/box/screw");       /* inside a container */
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "nothing", idx, WFS_MAX_OBJECTS), 0);
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "GEAR", idx, WFS_MAX_OBJECTS), 0);
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "gea", idx, WFS_MAX_OBJECTS), 0);
}

/* FS-87 / A8: by-color works the same way, with the colour word of each stored colour (D-72). */
static void test_color_view(void) {
    const char *g[WFS_MAX_OBJECTS];
    int idx[WFS_MAX_OBJECTS];
    int n;

    build();
    n = views_groups(&sc, RES_VIEW_COLOR, g, WFS_MAX_OBJECTS);
    CHECK_EQ_INT(n, 5);                                 /* blue brown grey red white */
    CHECK_STR_EQ(g[0], "blue");
    CHECK_STR_EQ(g[1], "brown");
    CHECK_STR_EQ(g[2], "grey");
    CHECK_STR_EQ(g[3], "red");
    CHECK_STR_EQ(g[4], "white");                        /* FS-87: sorted */
    n = views_entries(&sc, RES_VIEW_COLOR, "grey", idx, WFS_MAX_OBJECTS);
    CHECK_EQ_INT(n, 3);                                 /* gear, gear.2, screw; 'gone' is lost */
    CHECK_STR_EQ(sc.objects[idx[0]].name, "gear");
    CHECK_STR_EQ(sc.objects[idx[1]].name, "gear.2");
    CHECK_STR_EQ(sc.objects[idx[2]].name, "screw");
    /* an object lists under its class view and its colour view independently */
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_COLOR, "gear", idx, WFS_MAX_OBJECTS), 0);
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "grey", idx, WFS_MAX_OBJECTS), 0);
}

/* D-72: the swatches are what color_name_rgb says they are (a wrong row would hide below). */
static void test_swatches(void) {
    for (int i = 0; i < 11; i++) {
        CHECK_STR_EQ(color_name_rgb(SW[i].rgb), SW[i].word);
    }
}

/* One source of truth: for a sweep of stored colours, the view, the resolver and color_name_rgb
 * give the same word, and that word is one of the eleven (so it is always a safe directory). */
static void test_one_source_of_truth(void) {
    const char *g[WFS_MAX_OBJECTS];
    int idx[WFS_MAX_OBJECTS];
    char path[96];
    wfs_resolved_t r;
    int seen[11] = { 0 };

    for (int rr = 0; rr < 256; rr += 51) {
        for (int gg = 0; gg < 256; gg += 51) {
            for (int bb = 0; bb < 256; bb += 51) {
                const uint8_t rgb[3] = { (uint8_t)rr, (uint8_t)gg, (uint8_t)bb };
                const char *want = color_name_rgb(rgb);
                int known = 0;

                build();
                memcpy(sc.objects[idx_of(O_GEAR)].color_rgb, rgb, 3);
                for (int i = 0; i < 11; i++) {
                    if (strcmp(SW[i].word, want) == 0) {
                        known = 1;
                        seen[i] = 1;
                    }
                }
                CHECK(known);                                   /* D-72: only the eleven words */
                int n = views_groups(&sc, RES_VIEW_COLOR, g, WFS_MAX_OBJECTS);
                int found = 0;
                for (int k = 0; k < n; k++) {
                    found += strcmp(g[k], want) == 0;
                }
                CHECK_EQ_INT(found, 1);                         /* the group is the word, once */
                n = views_entries(&sc, RES_VIEW_COLOR, want, idx, WFS_MAX_OBJECTS);
                found = 0;
                for (int e = 0; e < n; e++) {
                    found += sc.objects[idx[e]].id == O_GEAR;
                }
                CHECK_EQ_INT(found, 1);                         /* and the gear is in it */
                snprintf(path, sizeof path, "/world/by-color/%s/gear", want);
                CHECK_EQ_INT(resolve_path(&sc, path, NULL, &r), 0);   /* resolve.c agrees */
                CHECK_EQ_INT(r.kind, RES_VIEW_ENTRY);
                CHECK_EQ_INT(r.id, O_GEAR);
            }
        }
    }
    for (int i = 0; i < 11; i++) {                              /* the sweep reaches most words */
        if (strcmp(SW[i].word, "brown") != 0 && strcmp(SW[i].word, "pink") != 0) {
            CHECK(seen[i]);
        }
    }
}

/* FS-5: the view directories always exist, even in an empty world. */
static void test_empty_world(void) {
    const char *g[4];
    int idx[4];
    wfs_resolved_t r;

    memset(&sc, 0, sizeof sc);
    CHECK_EQ_INT(views_groups(&sc, RES_VIEW_CLASS, g, 4), 0);
    CHECK_EQ_INT(views_groups(&sc, RES_VIEW_COLOR, g, 4), 0);
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "gear", idx, 4), 0);
    CHECK_EQ_INT(resolve_path(&sc, "/world/by-class", NULL, &r), 0);   /* FS-5 */
    CHECK_EQ_INT(r.kind, RES_VIEW_ROOT);
    CHECK_EQ_INT(resolve_path(&sc, "/world/by-color", NULL, &r), 0);
    CHECK_EQ_INT(r.kind, RES_VIEW_ROOT);
}

/* FS-88: a view is computed on every call; a changed scene shows at once. */
static void test_computed_each_read(void) {
    const char *g[WFS_MAX_OBJECTS];
    int idx[WFS_MAX_OBJECTS];
    char path[128];
    int i;

    build();
    CHECK_EQ_INT(views_groups(&sc, RES_VIEW_CLASS, g, WFS_MAX_OBJECTS), 5);
    snprintf(sc.objects[idx_of(O_VIAL)].cls, WFS_CLASS_LEN, "flask");
    CHECK_EQ_INT(views_groups(&sc, RES_VIEW_CLASS, g, WFS_MAX_OBJECTS), 5);
    CHECK_STR_EQ(g[2], "flask");                        /* the class changed, the view followed */
    CHECK_STR_EQ(g[4], "screw");
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "vial", idx, WFS_MAX_OBJECTS), 0);
    i = idx_of(O_GEAR);                                 /* a move: the link target follows */
    views_target(&sc, i, path, sizeof path);
    CHECK_STR_EQ(path, "/world/shelf/upper/gear");
    sc.objects[i].parent_id = P_T1042;
    views_target(&sc, i, path, sizeof path);
    CHECK_STR_EQ(path, "/world/orders/1042/gear");
    sc.objects[i].state = ST_LOST;                      /* lost: out of the view */
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "gear", idx, WFS_MAX_OBJECTS), 2);
    CHECK_EQ_INT(views_target(&sc, i, path, sizeof path), -1);
}

/* FS-89, D-96: below a view directory every change fails with EROFS; link() keeps EMLINK
 * (FS-65, FS-93). The rows FS-25, FS-29, FS-37 and FS-62 once said EPERM here; D-96 replaced them. */
static void test_read_only_errnos(void) {
    CHECK_EQ_INT(views_op_errno(VOP_CREATE), EROFS);        /* FS-89, D-96 */
    CHECK_EQ_INT(views_op_errno(VOP_SYMLINK), EROFS);       /* FS-89, D-96 */
    CHECK_EQ_INT(views_op_errno(VOP_MKDIR), EROFS);         /* D-96 (FS-25 amended) */
    CHECK_EQ_INT(views_op_errno(VOP_RMDIR), EROFS);         /* D-96 (FS-29 amended) */
    CHECK_EQ_INT(views_op_errno(VOP_RENAME_FROM), EROFS);   /* FS-89, D-96 */
    CHECK_EQ_INT(views_op_errno(VOP_RENAME_INTO), EROFS);   /* D-96 (FS-54 amended) */
    CHECK_EQ_INT(views_op_errno(VOP_UNLINK), EROFS);        /* D-96 (FS-62 amended) */
    CHECK_EQ_INT(views_op_errno(VOP_CHMOD), EROFS);         /* D-96 (FS-37 amended) */
    CHECK_EQ_INT(views_op_errno(VOP_CHOWN), EROFS);         /* D-96 */
    CHECK_EQ_INT(views_op_errno(VOP_LINK), EMLINK);         /* FS-65, FS-93: the exception */
    for (int op = 0; op < VOP_COUNT; op++) {
        CHECK(views_op_errno((views_op_e)op) > 0);          /* a view never says yes */
    }
    CHECK_EQ_INT(views_op_errno((views_op_e)-1), EINVAL);
    CHECK_EQ_INT(views_op_errno(VOP_COUNT), EINVAL);
}

/* The view and the resolver (resolve.c) must tell the same story about the same scene. */
static void test_agrees_with_resolver(void) {
    const char *g[WFS_MAX_OBJECTS];
    int idx[WFS_MAX_OBJECTS];
    char path[160], target[128];
    wfs_resolved_t r;
    int ng, checked = 0;

    build();
    for (int view = RES_VIEW_CLASS; view <= RES_VIEW_COLOR; view++) {
        const char *vname = view == RES_VIEW_CLASS ? "by-class" : "by-color";
        ng = views_groups(&sc, view, g, WFS_MAX_OBJECTS);
        for (int k = 0; k < ng; k++) {
            int ne = views_entries(&sc, view, g[k], idx, WFS_MAX_OBJECTS);
            snprintf(path, sizeof path, "/world/%s/%s", vname, g[k]);
            CHECK_EQ_INT(resolve_path(&sc, path, NULL, &r), 0);
            CHECK_EQ_INT(r.kind, RES_VIEW_GROUP);
            for (int e = 0; e < ne; e++) {
                snprintf(path, sizeof path, "/world/%s/%s/%s", vname, g[k],
                         sc.objects[idx[e]].name);
                CHECK_EQ_INT(resolve_path(&sc, path, NULL, &r), 0);
                CHECK_EQ_INT(r.kind, RES_VIEW_ENTRY);
                CHECK_EQ_INT(r.id, sc.objects[idx[e]].id);
                /* following the link lands on the same object */
                CHECK(views_target(&sc, idx[e], target, sizeof target) > 0);
                CHECK_EQ_INT(resolve_path(&sc, target, NULL, &r), 0);
                CHECK_EQ_INT(r.kind, RES_OBJECT);
                CHECK_EQ_INT(r.id, sc.objects[idx[e]].id);
                checked++;
            }
        }
    }
    CHECK(checked >= 12);
    CHECK_EQ_INT(resolve_path(&sc, "/world/by-class/gear/gone", NULL, &r), ENOENT);
}

/* Bounds, bad arguments, hostile scene content. */
static void test_bounds_and_hostile(void) {
    const char *g[WFS_MAX_OBJECTS];
    int idx[WFS_MAX_OBJECTS];
    char path[128];
    int i;

    build();
    CHECK_EQ_INT(views_groups(&sc, RES_VIEW_CLASS, g, 2), 2);        /* room for two */
    CHECK_STR_EQ(g[0], "bearing");
    CHECK_STR_EQ(g[1], "box");
    CHECK_EQ_INT(views_groups(&sc, RES_VIEW_CLASS, g, 0), 0);
    CHECK_EQ_INT(views_groups(&sc, RES_VIEW_CLASS, g, -1), -1);
    CHECK_EQ_INT(views_groups(NULL, RES_VIEW_CLASS, g, 4), -1);
    CHECK_EQ_INT(views_groups(&sc, RES_VIEW_CLASS, NULL, 4), -1);
    CHECK_EQ_INT(views_groups(&sc, 0, g, 4), -1);                    /* not a view */
    CHECK_EQ_INT(views_groups(&sc, 3, g, 4), -1);
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "gear", idx, 2), 2);
    CHECK_STR_EQ(sc.objects[idx[0]].name, "gear");         /* a short list: the FIRST sorted */
    CHECK_STR_EQ(sc.objects[idx[1]].name, "gear.2");
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "gear", idx, 1), 1);
    CHECK_STR_EQ(sc.objects[idx[0]].name, "gear");
    CHECK_EQ_INT(views_groups(&sc, RES_VIEW_CLASS, g, 1), 1);
    CHECK_STR_EQ(g[0], "bearing");
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, NULL, idx, 2), -1);
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "gear", NULL, 2), -1);
    CHECK_EQ_INT(views_entries(NULL, RES_VIEW_CLASS, "gear", idx, 2), -1);

    sc.n_objects = 1000;                               /* a corrupt count must stay in bounds */
    sc.n_places = 1000;
    CHECK(views_groups(&sc, RES_VIEW_CLASS, g, WFS_MAX_OBJECTS) >= 0);
    CHECK(views_entries(&sc, RES_VIEW_CLASS, "gear", idx, WFS_MAX_OBJECTS) >= 0);
    CHECK(views_target(&sc, 0, path, sizeof path) > 0);
    CHECK_EQ_INT(views_target(&sc, WFS_MAX_OBJECTS, path, sizeof path), -1);

    build();                                           /* hostile names are never listed */
    i = add_obj(40, P_UPPER, "..", "gear", "grey");
    add_obj(41, P_UPPER, "a/b", "gear", "grey");
    add_obj(42, P_UPPER, "", "gear", "grey");
    add_obj(43, P_UPPER, "Gear", "gear", "grey");
    add_obj(44, P_UPPER, "x\ny", "gear", "grey");
    add_obj(45, P_UPPER, "ok", "Bad/Class", "grey");
    add_obj(46, P_UPPER, "ok2", "", "grey");
    memset(sc.objects[i].name, 'z', WFS_NAME_LEN);     /* no NUL at all */
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "gear", idx, WFS_MAX_OBJECTS), 3);
    CHECK_EQ_INT(views_groups(&sc, RES_VIEW_CLASS, g, WFS_MAX_OBJECTS), 5);
    CHECK_EQ_INT(views_target(&sc, i, path, sizeof path), -1);
    CHECK_STR_EQ(path, "");
    CHECK_EQ_INT(views_target(&sc, idx_of(43), path, sizeof path), -1);   /* "Gear": not a name */
    CHECK_EQ_INT(views_target(&sc, idx_of(41), path, sizeof path), -1);   /* "a/b": never linked */

    build();                                           /* a place whose name would climb out */
    snprintf(sc.places[1].name, WFS_NAME_LEN, "..");
    CHECK_EQ_INT(views_target(&sc, idx_of(O_GEAR), path, sizeof path), -1);
}

/* Names are unique in a real scene (FS-7); if two ever matched, the id keeps the order fixed. */
static void test_equal_names_ordered_by_id(void) {
    int idx[WFS_MAX_OBJECTS];

    build();
    add_obj(51, P_BENCH, "twin", "twin", "grey");
    add_obj(50, P_BENCH, "twin", "twin", "grey");
    CHECK_EQ_INT(views_entries(&sc, RES_VIEW_CLASS, "twin", idx, WFS_MAX_OBJECTS), 2);
    CHECK_EQ_INT(sc.objects[idx[0]].id, 50);
    CHECK_EQ_INT(sc.objects[idx[1]].id, 51);
}

static void test_target_chain_and_buffer(void) {
    char path[128], tiny[8];
    const char *want = "/world/shelf/upper/gear";
    int i;

    build();
    i = idx_of(O_GEAR);
    CHECK_EQ_INT(views_target(&sc, i, path, strlen(want) + 1), (int)strlen(want));   /* exact fit */
    CHECK_STR_EQ(path, want);
    CHECK_EQ_INT(views_target(&sc, i, path, strlen(want)), -1);                      /* one short */
    CHECK_STR_EQ(path, "");
    CHECK_EQ_INT(views_target(&sc, i, tiny, sizeof tiny), -1);
    CHECK_EQ_INT(views_target(&sc, i, tiny, 1), -1);
    CHECK_EQ_INT(views_target(&sc, i, NULL, 10), -1);
    CHECK_EQ_INT(views_target(&sc, i, path, 0), -1);
    CHECK_EQ_INT(views_target(NULL, i, path, sizeof path), -1);
    CHECK_EQ_INT(views_target(&sc, -1, path, sizeof path), -1);

    build();                                           /* two containers that hold each other */
    sc.objects[idx_of(O_BOX)].parent_id = O_SCREW;
    CHECK_EQ_INT(views_target(&sc, idx_of(O_SCREW), path, sizeof path), -1);
    CHECK_STR_EQ(path, "");

    build();                                           /* a container the tree has lost */
    sc.objects[idx_of(O_BOX)].state = ST_LOST;
    CHECK_EQ_INT(views_target(&sc, idx_of(O_SCREW), path, sizeof path), -1);

    build();                                           /* a container with no place: lost+found */
    sc.objects[idx_of(O_BOX)].parent_id = 0;
    CHECK_EQ_INT(views_target(&sc, idx_of(O_SCREW), path, sizeof path) > 0, 1);
    CHECK_STR_EQ(path, "/world/lost+found/box/screw");
    CHECK_EQ_INT(views_target(&sc, idx_of(O_BOX), path, sizeof path) > 0, 1);
    CHECK_STR_EQ(path, "/world/lost+found/box");

    build();                                           /* a place whose holder is unknown */
    sc.places[1].parent_id = 777;
    CHECK_EQ_INT(views_target(&sc, idx_of(O_GEAR), path, sizeof path), -1);

    build();                                           /* deeper than the chain allows */
    for (uint32_t k = 0; k < 20; k++) {
        char nm[8];
        snprintf(nm, sizeof nm, "c%u", (unsigned)k);
        add_obj(100 + k, k == 0 ? P_BENCH : 99 + k, nm, "box", "grey");
    }
    CHECK_EQ_INT(views_target(&sc, idx_of(119), path, sizeof path), -1);
    CHECK(views_target(&sc, idx_of(105), path, sizeof path) > 0);          /* shallow is fine */
}

int main(void) {
    test_class_groups();
    test_class_entries();
    test_color_view();
    test_swatches();
    test_one_source_of_truth();
    test_empty_world();
    test_computed_each_read();
    test_read_only_errnos();
    test_agrees_with_resolver();
    test_bounds_and_hostile();
    test_equal_names_ordered_by_id();
    test_target_chain_and_buffer();
    return UT_DONE();
}
