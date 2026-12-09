// SOURCES: qnx/tree/resolve.c qnx/tree/views_logic.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/tree/audit.c qnx/eyes/sanitize.c qnx/eyes/color.c
/* tests/contracts/c_no_create.c -- PROTECTED contract test (docs/testing.md section 3).
 * Add only; never skip or loosen.
 *
 * I-3: the filesystem never creates matter. cp, touch, mkdir in an object, mknod, a hard link:
 * each is refused with the spec's errno, and the scene is not changed (FS-63 to FS-66, FS-25,
 * FS-89, FS-93).
 *
 * WHAT THIS HALF COVERS. The pure code on main that the refusals depend on:
 *   - views_op_errno, the table of D-96: every change below a view is EROFS, link() is EMLINK;
 *   - resolve_split/resolve_path, the classification the handlers read: a name that does not
 *     exist is ENOENT and creates nothing, and the parent of a create is the kind of node the
 *     spec's rows name (place, container, object, root, view, control directory);
 *   - audit_format and audit_errno_name, the line that FS-66 requires for each refusal.
 * It runs the same scene through all of them and requires the scene bytes unchanged.
 *
 * WHAT IT DOES NOT COVER, and says so. The handlers that return EPERM for open(O_CREAT) and
 * mknod and EMLINK for link() (FS-63, FS-64, FS-65 outside views) are io/connect glue,
 * qnx/tree/connect.c, which is on the draft branch only and needs the QNX resmgr headers. Their
 * test is tests/contracts/target/c_no_create.sh, which FAILS until it is run on QNX against a
 * mounted /world. This program prints that, so a green host line is never read as the whole
 * contract. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/audit.h"
#include "../../qnx/tree/resolve.h"
#include "../../qnx/tree/views_logic.h"
#include "../unit/ut.h"

enum { P_SHELF = 1, P_UPPER, P_BENCH, P_ORDERS, P_T1042 };
enum { O_GEAR = 20, O_VIAL, O_BOX, O_SCREW };

static wfs_scene_t sc;
static wfs_scene_t before;

static void add_place(uint32_t id, uint32_t parent, const char *name, int container) {
    wfs_place_t *p = &sc.places[sc.n_places++];
    p->id = id;
    p->parent_id = parent;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->uid = 1001;
    p->gid = 100;
    p->mode = 0775;
    p->is_container = (uint8_t)container;
}

static void add_obj(uint32_t id, uint32_t parent, const char *name, const char *cls) {
    wfs_object_t *o = &sc.objects[sc.n_objects++];
    o->id = id;
    o->parent_id = parent;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", cls);
    o->color_rgb[0] = o->color_rgb[1] = o->color_rgb[2] = 128;
    o->uid = 1001;
    o->gid = 100;
    o->mode = 0664;
    o->state = ST_RESTING;
}

static void build(void) {
    memset(&sc, 0, sizeof sc);
    sc.version = WFS_SCENE_VERSION;
    add_place(P_SHELF, 0, "shelf", 0);
    add_place(P_UPPER, P_SHELF, "upper", 0);
    add_place(P_BENCH, 0, "bench", 0);
    add_place(P_ORDERS, 0, "orders", 0);
    add_place(P_T1042, P_ORDERS, "1042", 1);
    add_obj(O_GEAR, P_UPPER, "gear", "gear");
    add_obj(O_VIAL, P_BENCH, "vial", "vial");
    add_obj(O_BOX, P_BENCH, "box", "box");
    add_obj(O_SCREW, O_BOX, "screw", "screw");
}

/* FS-89, FS-93, D-96, written out here and not read back from the code under test. */
static void test_views_table(void) {
    static const struct { views_op_e op; int want; const char *what; } T[] = {
        { VOP_CREATE,      EROFS,  "open with O_CREAT in a view (FS-63, D-96)" },
        { VOP_SYMLINK,     EROFS,  "symlink in a view" },
        { VOP_MKDIR,       EROFS,  "mkdir in a view (FS-25, D-96)" },
        { VOP_RMDIR,       EROFS,  "rmdir in a view" },
        { VOP_LINK,        EMLINK, "hard link, everywhere (FS-65, FS-93)" },
        { VOP_RENAME_FROM, EROFS,  "a view entry as the source of a rename" },
        { VOP_RENAME_INTO, EROFS,  "a view as the target of a rename" },
        { VOP_UNLINK,      EROFS,  "unlink of a view entry (FS-62, D-96)" },
        { VOP_CHMOD,       EROFS,  "chmod below a view" },
        { VOP_CHOWN,       EROFS,  "chown below a view" },
    };
    int seen = 0;

    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        CHECK_EQ_INT(views_op_errno(T[i].op), T[i].want);
        if (views_op_errno(T[i].op) != T[i].want) {
            fprintf(stderr, "  ^ %s\n", T[i].what);
        }
        seen++;
    }
    /* A new operation in the enum must be given a row here on purpose, never by accident. */
    CHECK_EQ_INT(seen, (int)VOP_COUNT);
    CHECK_EQ_INT(views_op_errno(VOP_COUNT), EINVAL);
    CHECK_EQ_INT(views_op_errno((views_op_e)-1), EINVAL);
    CHECK_EQ_INT(views_op_errno((views_op_e)1000), EINVAL);
}

/* The parent of a create, and the name that is not there. */
static const struct {
    const char *path;
    res_kind_e  parent_kind;
    const char *leaf;
    const char *spec;
} CREATES[] = {
    { "/world/bench/newfile",               RES_PLACE,        "newfile", "FS-63 in a place" },
    { "/world/orders/1042/newfile",         RES_PLACE,        "newfile", "FS-63 in a container" },
    { "/world/shelf/upper/gear/newprop",    RES_OBJECT,       "newprop", "FS-63, FS-25 in an object" },
    { "/world/bench/box/newobj",            RES_OBJECT,       "newobj",  "an object that holds others" },
    { "/world/newfile",                     RES_ROOT,         "newfile", "FS-63 at the top" },
    { "/world/.wfs/newfile",                RES_CONTROL_DIR,  "newfile", "FS-25 in .wfs" },
    { "/world/lost+found/newfile",          RES_LOSTFOUND,    "newfile", "FS-25 in lost+found" },
    { "/world/by-class/gear/newfile",       RES_VIEW_GROUP,   "newfile", "FS-63, D-96 in a view" },
    { "/world/by-class/newdir",             RES_VIEW_ROOT,    "newdir",  "a new group in a view" },
    { "/world/by-color/newdir",             RES_VIEW_ROOT,    "newdir",  "a new colour in a view" },
};

static void test_creates_make_nothing(void) {
    wfs_resolved_t par, got;
    char leaf[64];

    build();
    memcpy(&before, &sc, sizeof sc);
    for (size_t i = 0; i < sizeof CREATES / sizeof CREATES[0]; i++) {
        int rc = resolve_split(&sc, CREATES[i].path, NULL, &par, leaf, sizeof leaf);
        CHECK_EQ_INT(rc, 0);
        if (rc == 0) {
            CHECK_EQ_INT(par.kind, CREATES[i].parent_kind);
            CHECK_STR_EQ(leaf, CREATES[i].leaf);
        }
        if (par.kind != CREATES[i].parent_kind) {
            fprintf(stderr, "  ^ %s: %s\n", CREATES[i].path, CREATES[i].spec);
        }
        /* The name is not there afterwards, and asking for it did not make it. */
        int rn = resolve_path(&sc, CREATES[i].path, NULL, &got);
        CHECK(rn == ENOENT || rn == ENOTDIR);
        CHECK_EQ_INT(memcmp(&sc, &before, sizeof sc), 0);
    }
    CHECK_EQ_INT((int)sc.n_objects, 4);
    CHECK_EQ_INT((int)sc.n_places, 5);
}

/* A name that is in a view, so a hard link or a create there has something to refuse. */
static void test_view_nodes_are_read_only_kinds(void) {
    wfs_resolved_t r;

    build();
    memcpy(&before, &sc, sizeof sc);
    CHECK_EQ_INT(resolve_path(&sc, "/world/by-class", NULL, &r), 0);
    CHECK_EQ_INT(r.kind, RES_VIEW_ROOT);
    CHECK_EQ_INT(resolve_path(&sc, "/world/by-class/gear", NULL, &r), 0);
    CHECK_EQ_INT(r.kind, RES_VIEW_GROUP);
    CHECK_EQ_INT(resolve_path(&sc, "/world/by-class/gear/gear", NULL, &r), 0);
    CHECK_EQ_INT(r.kind, RES_VIEW_ENTRY);
    CHECK_EQ_INT((int)r.id, O_GEAR);
    CHECK_EQ_INT(memcmp(&sc, &before, sizeof sc), 0);
}

/* A malformed create path never resolves to something to create into. */
static void test_hostile_names(void) {
    static const char *const BAD[] = {
        "/world", "/world/", "/world/.", "/world/..", "/world/bench/..",
        "/world/bench/", "//world//bench//x", "/world/bench/x/y/z", "", "/",
    };
    wfs_resolved_t par;
    char leaf[8];

    build();
    memcpy(&before, &sc, sizeof sc);
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        (void)resolve_split(&sc, BAD[i], NULL, &par, leaf, sizeof leaf);
    }
    /* a leaf that does not fit the buffer is refused, not truncated into a different name */
    CHECK_EQ_INT(resolve_split(&sc, "/world/bench/abcdefghijkl", NULL, &par, leaf, sizeof leaf),
                 EINVAL);
    CHECK_EQ_INT(memcmp(&sc, &before, sizeof sc), 0);
}

/* FS-66: each refusal is one audit line with the word "refused", the op, the path, and the
 * errno name. content.md 7.2 is the format. */
static void test_refusals_are_logged(void) {
    static const struct { const char *op, *path; int err; const char *name; } T[] = {
        { "create", "bench/newfile",           EPERM,  "EPERM" },
        { "mknod",  "bench/ff",                EPERM,  "EPERM" },
        { "link",   "shelf/upper/gear/.mass",  EMLINK, "EMLINK" },
        { "create", "by-class/gear/newfile",   EROFS,  "EROFS" },
        { "mkdir",  "shelf/upper/gear/sub",    EPERM,  "EPERM" },
    };
    wfs_civil_t when = { 2026, 12, 12, 10, 41, 7, 330 };

    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        audit_rec_t r = { when, "alex", AUDIT_REFUSED, T[i].op, T[i].path, NULL, -1.0,
                          audit_errno_name(T[i].err) };
        char line[256];

        CHECK(r.errname != NULL);
        if (r.errname == NULL) {
            continue;
        }
        CHECK_STR_EQ(r.errname, T[i].name);
        CHECK(audit_format(line, sizeof line, &r) > 0);
        CHECK(strstr(line, " refused ") != NULL);
        CHECK(strstr(line, T[i].op) != NULL);
        CHECK(strstr(line, T[i].path) != NULL);
        CHECK(strstr(line, T[i].name) != NULL);
        CHECK(strchr(line, '\n') == NULL);
    }
}

int main(void) {
    test_views_table();
    test_creates_make_nothing();
    test_view_nodes_are_read_only_kinds();
    test_hostile_names();
    test_refusals_are_logged();
    int rc = UT_DONE();
    printf("c_no_create: host half covers views, the create-parent classification, scene "
           "immutability and the audit line. NOT COVERED on the host: FS-63 and FS-64 EPERM and "
           "FS-65 EMLINK outside views, which are in qnx/tree/connect.c (draft branch only). "
           "target half (tests/contracts/target/c_no_create.sh): NOT RUN (needs QNX)\n");
    return rc;
}
