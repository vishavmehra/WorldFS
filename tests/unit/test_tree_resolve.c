// SOURCES: qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/eyes/color.c
/* tests/unit/test_tree_resolve.c -- every path form in filesystem-spec 1.3, 5.2, 6, 7, 8.1 and
 * the worked examples in 15, resolved over one fixed scene. */
#include <errno.h>
#include <string.h>

#include "../../qnx/tree/resolve.h"
#include "ut.h"

enum { P_SHELF = 1, P_UPPER, P_LOWER, P_BENCH, P_ORDERS, P_T1042, P_T1043, P_BIN, P_INBOX,
       P_LOCKED };
enum { O_GEAR = 20, O_BRACKET, O_MOTOR, O_COG, O_TOTE, O_APPLE, O_WANDERER, O_LOOSE, O_GHOST,
       O_SOLVENT };

static wfs_scene_t sc;
static const uint8_t GREY[3] = { 128, 128, 128 };
static const uint8_t RED[3] = { 200, 30, 30 };

static void add_place(uint32_t id, uint32_t parent, const char *name, uint32_t mode,
                      uint32_t gid, int container) {
    wfs_place_t *p = &sc.places[sc.n_places++];
    p->id = id;
    p->parent_id = parent;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->uid = 1001;
    p->gid = gid;
    p->mode = mode;
    p->is_container = (uint8_t)container;
}

static void add_obj(uint32_t id, uint32_t parent, const char *name, const char *cls,
                    const uint8_t *rgb, uint32_t mode) {
    wfs_object_t *o = &sc.objects[sc.n_objects++];
    o->id = id;
    o->parent_id = parent;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", cls);
    memcpy(o->color_rgb, rgb, 3);
    o->uid = 1001;
    o->gid = 100;
    o->mode = mode;
    o->state = ST_RESTING;
}

static void build(void) {
    memset(&sc, 0, sizeof sc);
    sc.version = WFS_SCENE_VERSION;
    add_place(P_SHELF, 0, "shelf", 0775, 100, 0);
    add_place(P_UPPER, P_SHELF, "upper", 0775, 100, 0);
    add_place(P_LOWER, P_SHELF, "lower", 0775, 100, 0);
    add_place(P_BENCH, 0, "bench", 0775, 100, 0);
    add_place(P_ORDERS, 0, "orders", 0775, 100, 0);
    add_place(P_T1042, P_ORDERS, "1042", 0775, 100, 1);
    add_place(P_T1043, P_ORDERS, "1043", 0775, 100, 1);
    add_place(P_BIN, 0, "bin", 0775, 100, 0);
    add_place(P_INBOX, 0, "inbox", 0775, 100, 0);
    add_place(P_LOCKED, 0, "locked", 0700, 101, 0);
    add_obj(O_GEAR, P_UPPER, "gear", "gear", GREY, 0664);
    add_obj(O_BRACKET, P_UPPER, "bracket", "bracket", GREY, 0664);
    add_obj(O_MOTOR, P_LOWER, "motor", "motor", GREY, 0664);
    add_obj(O_COG, P_SHELF, "cog", "gear", GREY, 0664);
    add_obj(O_TOTE, P_BENCH, "tote", "tote", GREY, 0775);
    add_obj(O_APPLE, O_TOTE, "apple", "apple", RED, 0664);
    add_obj(O_WANDERER, 999, "wanderer", "bolt", GREY, 0664);   /* parent unknown */
    add_obj(O_LOOSE, 0, "loose", "bolt", GREY, 0664);           /* parent 0: no place */
    add_obj(O_GHOST, P_UPPER, "ghost", "gear", GREY, 0664);
    sc.objects[sc.n_objects - 1].state = ST_LOST;
    add_obj(O_SOLVENT, P_LOCKED, "solvent", "bottle", GREY, 0770);
}

static wfs_resolved_t r;

static int res(const char *path) {
    memset(&r, 0xEE, sizeof r);
    return resolve_path(&sc, path, NULL, &r);
}

static void ok_place(const char *path, uint32_t id, uint32_t parent) {
    if (res(path) != 0) {
        fprintf(stderr, "failing path: %s\n", path);
    }
    CHECK_EQ_INT(res(path), 0);
    CHECK_EQ_INT(r.kind, RES_PLACE);
    CHECK_EQ_INT(r.id, id);
    CHECK_EQ_INT(r.parent_id, parent);
    CHECK_EQ_INT(r.is_place, 1);
    CHECK_EQ_INT(sc.places[r.idx].id, id);
}

static void ok_obj(const char *path, uint32_t id, uint32_t parent) {
    if (res(path) != 0) {
        fprintf(stderr, "failing path: %s\n", path);
    }
    CHECK_EQ_INT(res(path), 0);
    CHECK_EQ_INT(r.kind, RES_OBJECT);
    CHECK_EQ_INT(r.id, id);
    CHECK_EQ_INT(r.parent_id, parent);
    CHECK_EQ_INT(r.is_place, 0);
    CHECK_EQ_INT(sc.objects[r.idx].id, id);
}

static void test_root_and_places(void) {
    CHECK_EQ_INT(res("/world"), 0);
    CHECK_EQ_INT(r.kind, RES_ROOT);
    CHECK_EQ_INT(res("/world/"), 0);
    CHECK_EQ_INT(r.kind, RES_ROOT);
    CHECK_EQ_INT(res(""), 0);
    CHECK_EQ_INT(r.kind, RES_ROOT);
    CHECK_EQ_INT(res("/"), 0);
    CHECK_EQ_INT(r.kind, RES_ROOT);
    ok_place("/world/shelf", P_SHELF, 0);
    ok_place("/world/shelf/upper", P_UPPER, P_SHELF);
    ok_place("/world/shelf/lower", P_LOWER, P_SHELF);
    ok_place("/world/orders", P_ORDERS, 0);
    ok_place("/world/orders/1043", P_T1043, P_ORDERS);
    ok_place("/world/orders/1043/", P_T1043, P_ORDERS);         /* mv gear /world/orders/1043/ */
    ok_place("/world/bin", P_BIN, 0);
    ok_place("shelf/upper", P_UPPER, P_SHELF);                  /* no /world: a resmgr's view */
    ok_place("/world/locked", P_LOCKED, 0);
    CHECK_EQ_INT(res("/world/shelf/nowhere"), ENOENT);
    CHECK_EQ_INT(res("/world/nowhere"), ENOENT);
    CHECK_EQ_INT(res("/worldwide"), ENOENT);                    /* not the /world prefix */
    CHECK_EQ_INT(res("/worl"), ENOENT);
}

static void test_objects(void) {
    ok_obj("/world/shelf/upper/gear", O_GEAR, P_UPPER);         /* spec 15.1 */
    ok_obj("/world/shelf/upper/bracket", O_BRACKET, P_UPPER);
    ok_obj("/world/shelf/lower/motor", O_MOTOR, P_LOWER);       /* spec 15.2 */
    ok_obj("/world/shelf/cog", O_COG, P_SHELF);
    ok_obj("/world/bench/tote", O_TOTE, P_BENCH);
    ok_obj("/world/bench/tote/apple", O_APPLE, O_TOTE);         /* nested in a container */
    ok_obj("/world/bench/tote/apple/", O_APPLE, O_TOTE);
    CHECK_EQ_INT(res("/world/shelf/gear"), ENOENT);             /* gear is on upper */
    CHECK_EQ_INT(res("/world/shelf/upper/ghost"), ENOENT);      /* a lost object is gone */
    CHECK_EQ_INT(res("/world/shelf/upper/gear/nothing"), ENOENT);
    CHECK_EQ_INT(res("/world/bench/apple"), ENOENT);
    CHECK_EQ_INT(res("/world/Shelf"), ENOENT);                  /* names are exact */
    /* After a move: the same object, a new parent (FS-13: the id does not change). */
    sc.objects[0].parent_id = P_T1043;
    ok_obj("/world/orders/1043/gear", O_GEAR, P_T1043);
    CHECK_EQ_INT(res("/world/shelf/upper/gear"), ENOENT);
    build();
}

static void test_dot_and_dotdot(void) {
    ok_obj("/world/shelf/./upper//gear/", O_GEAR, P_UPPER);
    ok_obj("/world/shelf/upper/../lower/../upper/gear", O_GEAR, P_UPPER);
    ok_place("/world/shelf/upper/..", P_SHELF, 0);
    ok_place("/world/shelf/upper/.", P_UPPER, P_SHELF);
    CHECK_EQ_INT(res("/world/.."), 0);                          /* the root's parent is itself */
    CHECK_EQ_INT(r.kind, RES_ROOT);
    CHECK_EQ_INT(res("/world/../../.."), 0);
    CHECK_EQ_INT(r.kind, RES_ROOT);
    /* ".." clamps at /world: a path that climbs out of the mount is the OS's business. */
    CHECK_EQ_INT(res("/world/../world/shelf/upper/gear"), ENOENT);
    CHECK_EQ_INT(res("/world/shelf/upper/gear/../../nowhere"), ENOENT);
    CHECK_EQ_INT(res("/world/shelf/..hidden"), ENOENT);
    CHECK_EQ_INT(res("/world/shelf/upper/..."), ENOENT);
}

/* Every property name in filesystem-spec 5.2 and content.md section 5. */
static void test_properties(void) {
    static const char *const obj_props[] = { ".pos", ".size", ".mass", ".class", ".color", ".conf",
        ".fragile", ".state", ".seen", ".pose", ".shape", ".confidence", ".history",
        ".image.jpg" };
    static const char *const place_props[] = { ".picklist", ".status", ".min" };
    char path[128];

    for (size_t i = 0; i < sizeof obj_props / sizeof obj_props[0]; i++) {
        snprintf(path, sizeof path, "/world/shelf/upper/gear/%s", obj_props[i]);
        CHECK_EQ_INT(res(path), 0);
        CHECK_EQ_INT(r.kind, RES_PROPERTY);
        CHECK_EQ_INT(r.id, O_GEAR);
        CHECK_EQ_INT(r.parent_id, O_GEAR);
        CHECK_EQ_INT(r.is_place, 0);
        CHECK(r.prop != PROP_NONE);
        CHECK_STR_EQ(props_info(r.prop)->name, obj_props[i]);
        snprintf(path, sizeof path, "/world/shelf/upper/gear/%s/", obj_props[i]);
        CHECK_EQ_INT(res(path), ENOTDIR);                        /* a file is not a directory */
        snprintf(path, sizeof path, "/world/shelf/upper/gear/%s/x", obj_props[i]);
        CHECK_EQ_INT(res(path), ENOTDIR);
        snprintf(path, sizeof path, "/world/shelf/upper/%s", obj_props[i]);
        CHECK_EQ_INT(res(path), ENOENT);                         /* object property on a place */
    }
    for (size_t i = 0; i < sizeof place_props / sizeof place_props[0]; i++) {
        snprintf(path, sizeof path, "/world/orders/1043/%s", place_props[i]);
        CHECK_EQ_INT(res(path), 0);
        CHECK_EQ_INT(r.kind, RES_PROPERTY);
        CHECK_EQ_INT(r.id, P_T1043);
        CHECK_EQ_INT(r.is_place, 1);
        snprintf(path, sizeof path, "/world/shelf/upper/gear/%s", place_props[i]);
        CHECK_EQ_INT(res(path), ENOENT);                         /* place property on an object */
    }
    CHECK_EQ_INT(res("/world/shelf/upper/gear/.bogus"), ENOENT);
    CHECK_EQ_INT(res("/world/shelf/upper/gear/.wfs"), ENOENT);
    CHECK_EQ_INT(res("/world/shelf/upper/gear/."), 0);          /* "." is the object itself */
    CHECK_EQ_INT(r.kind, RES_OBJECT);
    CHECK_EQ_INT(res("/world/shelf/upper/gear/.pos/."), ENOTDIR);
    CHECK_EQ_INT(res("/world/shelf/upper/gear/.pos/.."), ENOTDIR);
    CHECK_EQ_INT(res("/world/bench/tote/apple/.mass"), 0);       /* nested object, same rule */
    CHECK_EQ_INT(r.id, O_APPLE);
    CHECK_EQ_INT(res("/world/.pos"), ENOENT);                    /* the root has no properties */
    CHECK_EQ_INT(res("/world/shelf/.pos"), ENOENT);
}

static void test_control(void) {
    static const char *const names[] = { "status", "mode", "estop", "why", "plan", "rules",
                                         "events", "log", "timing", "version" };
    static const uint32_t modes[] = { 0444, 0664, 0666, 0444, 0666, 0664, 0444, 0440, 0444, 0444 };
    char path[64];

    CHECK_EQ_INT(res("/world/.wfs"), 0);
    CHECK_EQ_INT(r.kind, RES_CONTROL_DIR);
    CHECK_EQ_INT(res("/world/.wfs/"), 0);
    CHECK_EQ_INT(r.kind, RES_CONTROL_DIR);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        snprintf(path, sizeof path, "/world/.wfs/%s", names[i]);
        CHECK_EQ_INT(res(path), 0);
        CHECK_EQ_INT(r.kind, RES_CONTROL_FILE);
        CHECK_EQ_INT((int)r.ctl, (int)i);
        CHECK_STR_EQ(resolve_ctl_name(r.ctl), names[i]);
        CHECK_EQ_INT(resolve_ctl_mode(r.ctl), modes[i]);
        snprintf(path, sizeof path, "/world/.wfs/%s/", names[i]);
        CHECK_EQ_INT(res(path), ENOTDIR);
        snprintf(path, sizeof path, "/world/.wfs/%s/x", names[i]);
        CHECK_EQ_INT(res(path), ENOTDIR);
    }
    CHECK_EQ_INT(res("/world/.wfs/why"), 0);                    /* spec 15.2 */
    CHECK_EQ_INT(res("/world/.wfs/nothing"), ENOENT);
    CHECK_EQ_INT(res("/world/.wfs/.."), 0);
    CHECK_EQ_INT(r.kind, RES_ROOT);
    CHECK_EQ_INT(res("/world/shelf/.wfs"), ENOENT);             /* only at the top */
    CHECK_EQ_INT(res("/world/shelf/upper/gear/.wfs/why"), ENOENT);
    CHECK(resolve_ctl_name(CTL_COUNT) == NULL);
    CHECK_EQ_INT(resolve_ctl_mode(CTL_COUNT), 0);
}

static void test_lost_and_found(void) {
    CHECK_EQ_INT(res("/world/lost+found"), 0);
    CHECK_EQ_INT(r.kind, RES_LOSTFOUND);
    ok_obj("/world/lost+found/wanderer", O_WANDERER, 999);
    ok_obj("/world/lost+found/loose", O_LOOSE, 0);
    CHECK_EQ_INT(res("/world/lost+found/gear"), ENOENT);       /* gear has a place */
    CHECK_EQ_INT(res("/world/lost+found/wanderer/.pos"), 0);
    CHECK_EQ_INT(r.kind, RES_PROPERTY);
    CHECK_EQ_INT(res("/world/wanderer"), ENOENT);               /* not at the top level */
    CHECK(resolve_in_lostfound(&sc, 6));                        /* wanderer */
    CHECK(resolve_in_lostfound(&sc, 7));                        /* loose */
    CHECK(!resolve_in_lostfound(&sc, 0));                       /* gear */
    CHECK(!resolve_in_lostfound(&sc, -1));
    CHECK(!resolve_in_lostfound(&sc, 500));
}

static void test_views(void) {
    CHECK_EQ_INT(res("/world/by-class"), 0);
    CHECK_EQ_INT(r.kind, RES_VIEW_ROOT);
    CHECK_EQ_INT(r.view, RES_VIEW_CLASS);
    CHECK_EQ_INT(res("/world/by-color/"), 0);
    CHECK_EQ_INT(r.kind, RES_VIEW_ROOT);
    CHECK_EQ_INT(r.view, RES_VIEW_COLOR);

    CHECK_EQ_INT(res("/world/by-class/gear"), 0);
    CHECK_EQ_INT(r.kind, RES_VIEW_GROUP);
    CHECK_STR_EQ(r.group, "gear");
    CHECK_EQ_INT(res("/world/by-class/gear/gear"), 0);          /* FS-86: named as the object */
    CHECK_EQ_INT(r.kind, RES_VIEW_ENTRY);
    CHECK_EQ_INT(r.id, O_GEAR);
    CHECK_EQ_INT(r.rest_off, 0);
    CHECK_EQ_INT(res("/world/by-class/gear/cog"), 0);           /* the other gear */
    CHECK_EQ_INT(r.id, O_COG);
    CHECK_EQ_INT(res("/world/by-class/gear/motor"), ENOENT);    /* wrong class */
    CHECK_EQ_INT(res("/world/by-class/gear/ghost"), ENOENT);    /* lost objects are not listed */
    CHECK_EQ_INT(res("/world/by-class/nothing"), ENOENT);
    CHECK_EQ_INT(res("/world/by-class/gear/gear/.pos"), 0);     /* through the link */
    CHECK_EQ_INT(r.kind, RES_VIEW_ENTRY);
    CHECK_EQ_INT(r.id, O_GEAR);
    CHECK(r.rest_off > 0);
    CHECK_STR_EQ("/world/by-class/gear/gear/.pos" + r.rest_off, ".pos");
    CHECK_EQ_INT(res("/world/by-class/gear/gear/"), 0);         /* a trailing slash follows it */
    CHECK_EQ_INT(r.kind, RES_VIEW_ENTRY);
    CHECK_EQ_INT((int)strlen("/world/by-class/gear/gear/" + r.rest_off), 0);
    CHECK_EQ_INT(res("/world/by-class/bolt/wanderer"), 0);  /* lost+found objects are in views */

    CHECK_EQ_INT(res("/world/by-color/grey"), 0);
    CHECK_EQ_INT(r.kind, RES_VIEW_GROUP);
    CHECK_EQ_INT(r.view, RES_VIEW_COLOR);
    CHECK_EQ_INT(res("/world/by-color/grey/gear"), 0);
    CHECK_EQ_INT(r.id, O_GEAR);
    CHECK_EQ_INT(res("/world/by-color/red/apple"), 0);
    CHECK_EQ_INT(r.id, O_APPLE);
    CHECK_EQ_INT(res("/world/by-color/red/gear"), ENOENT);
    CHECK_EQ_INT(res("/world/by-color/purple"), ENOENT);
    CHECK_EQ_INT(res("/world/by-class/gear/.."), 0);
    CHECK_EQ_INT(r.kind, RES_VIEW_ROOT);
    CHECK_EQ_INT(res("/world/by-class/a-class-name-that-is-longer-than-the-limit-by-far"), ENOENT);
}

static void test_permissions(void) {
    wfs_cred_t agent, stock, root;
    memset(&agent, 0, sizeof agent);
    agent.uid = 1004;
    agent.gid = 100;
    stock = agent;
    stock.uid = 1001;
    stock.gid = 101;                       /* owner of locked, member of its group */
    memset(&root, 0, sizeof root);

    CHECK_EQ_INT(resolve_path(&sc, "/world/locked", &agent, &r), 0);  /* naming it is free */
    CHECK_EQ_INT(resolve_path(&sc, "/world/locked/solvent", &agent, &r), EACCES);   /* FS-22 */
    CHECK_EQ_INT(resolve_path(&sc, "/world/locked/solvent/.pos", &agent, &r), EACCES);
    CHECK_EQ_INT(resolve_path(&sc, "/world/locked/nothing", &agent, &r), EACCES);   /* no peeking */
    CHECK_EQ_INT(resolve_path(&sc, "/world/locked/solvent", &stock, &r), 0);
    CHECK_EQ_INT(resolve_path(&sc, "/world/locked/solvent", NULL, &r), 0); /* no creds */
    CHECK_EQ_INT(resolve_path(&sc, "/world/shelf/upper/gear", &agent, &r), 0);
    /* The object gear has mode 0664 (no x): its properties cannot be reached by an outsider. */
    CHECK_EQ_INT(resolve_path(&sc, "/world/shelf/upper/gear/.pos", &agent, &r), EACCES);
    CHECK_EQ_INT(resolve_path(&sc, "/world/shelf/upper/gear/.pos", &stock, &r), EACCES);
    sc.objects[0].mode = 0775;
    CHECK_EQ_INT(resolve_path(&sc, "/world/shelf/upper/gear/.pos", &agent, &r), 0);
    sc.places[P_SHELF - 1].mode = 0700;                          /* shelf closed to others */
    CHECK_EQ_INT(resolve_path(&sc, "/world/shelf/upper/gear", &agent, &r), EACCES);
    CHECK_EQ_INT(resolve_path(&sc, "/world/shelf", &agent, &r), 0);
    CHECK_EQ_INT(resolve_path(&sc, "/world/by-class/gear/gear", &agent, &r), 0); /* views: open */
    CHECK_EQ_INT(resolve_path(&sc, "/world/.wfs/why", &agent, &r), 0);
    CHECK_EQ_INT(resolve_path(&sc, "/world/locked/solvent", &root, &r), 0); /* root: x bit set */
    build();
}

static void test_split(void) {
    wfs_resolved_t par;
    char leaf[WFS_NAME_LEN];

    CHECK_EQ_INT(resolve_split(&sc, "/world/orders/1043/gear", NULL, &par, leaf, sizeof leaf), 0);
    CHECK_EQ_INT(par.kind, RES_PLACE);
    CHECK_EQ_INT(par.id, P_T1043);
    CHECK_STR_EQ(leaf, "gear");
    CHECK_EQ_INT(resolve_split(&sc, "/world/orders/1043/gear/", NULL, &par, leaf, sizeof leaf), 0);
    CHECK_STR_EQ(leaf, "gear");
    CHECK_EQ_INT(resolve_split(&sc, "/world/shelf/upper/gear", NULL, &par, leaf, sizeof leaf), 0);
    CHECK_EQ_INT(par.id, P_UPPER);
    CHECK_STR_EQ(leaf, "gear");                                  /* the leaf may exist too */
    CHECK_EQ_INT(resolve_split(&sc, "orders/sprocket", NULL, &par, leaf, sizeof leaf), 0);
    CHECK_EQ_INT(par.id, P_ORDERS);
    CHECK_STR_EQ(leaf, "sprocket");
    CHECK_EQ_INT(resolve_split(&sc, "/world/newzone", NULL, &par, leaf, sizeof leaf), 0);
    CHECK_EQ_INT(par.kind, RES_ROOT);
    CHECK_STR_EQ(leaf, "newzone");
    CHECK_EQ_INT(resolve_split(&sc, "/world/bench/tote/new", NULL, &par, leaf, sizeof leaf), 0);
    CHECK_EQ_INT(par.kind, RES_OBJECT);                          /* FS-54 is the caller's call */
    CHECK_EQ_INT(par.id, O_TOTE);

    CHECK_EQ_INT(resolve_split(&sc, "/world", NULL, &par, leaf, sizeof leaf), EINVAL);
    CHECK_EQ_INT(resolve_split(&sc, "/world/", NULL, &par, leaf, sizeof leaf), EINVAL);
    CHECK_EQ_INT(resolve_split(&sc, "", NULL, &par, leaf, sizeof leaf), EINVAL);
    CHECK_EQ_INT(resolve_split(&sc, "/world/shelf/.", NULL, &par, leaf, sizeof leaf), EINVAL);
    CHECK_EQ_INT(resolve_split(&sc, "/world/shelf/..", NULL, &par, leaf, sizeof leaf), EINVAL);
    CHECK_EQ_INT(resolve_split(&sc, "/world/nowhere/x", NULL, &par, leaf, sizeof leaf), ENOENT);
    CHECK_EQ_INT(resolve_split(&sc, "/world/shelf/upper/gear/.pos/x", NULL, &par, leaf,
                               sizeof leaf), ENOTDIR);
    CHECK_EQ_INT(resolve_split(&sc, "/world/.wfs/why/x", NULL, &par, leaf, sizeof leaf), ENOTDIR);
    CHECK_EQ_INT(resolve_split(&sc, "/world/shelf/a-name-that-does-not-fit-in-a-short-buffer", NULL,
                               &par, leaf, 8), EINVAL);
    CHECK_EQ_INT(resolve_split(&sc, "/world/by-class/gear/new", NULL, &par, leaf, sizeof leaf), 0);
    CHECK_EQ_INT(par.kind, RES_VIEW_GROUP);                      /* the caller answers EROFS */
    CHECK_EQ_INT(resolve_split(&sc, "/world/by-class/gear/gear/x", NULL, &par, leaf, sizeof leaf),
                 0);
    CHECK_EQ_INT(par.kind, RES_VIEW_ENTRY);                      /* a link in the way */
    CHECK(par.rest_off > 0);
    CHECK_STR_EQ(leaf, "x");

    wfs_cred_t agent;
    memset(&agent, 0, sizeof agent);
    agent.uid = 1004;
    agent.gid = 100;
    CHECK_EQ_INT(resolve_split(&sc, "/world/locked/x", &agent, &par, leaf, sizeof leaf), EACCES);
    CHECK_EQ_INT(resolve_split(&sc, "/world/orders/x", &agent, &par, leaf, sizeof leaf), 0);
}

/* Fill buf with a repeating three-byte pattern and end it with a NUL. */
static void fill_pattern(char *buf, size_t size, const char *pat) {
    for (size_t i = 0; i + 1 < size; i++) {
        buf[i] = pat[i % 3];
    }
    buf[size - 1] = '\0';
}

static void test_robustness(void) {
    static char longpath[20000];

    CHECK_EQ_INT(resolve_path(NULL, "/world", NULL, &r), EINVAL);
    CHECK_EQ_INT(resolve_path(&sc, NULL, NULL, &r), EINVAL);
    CHECK_EQ_INT(resolve_path(&sc, "/world", NULL, NULL), EINVAL);
    memset(longpath, 'a', sizeof longpath - 1);
    longpath[0] = '/';
    longpath[sizeof longpath - 1] = '\0';
    CHECK_EQ_INT(res(longpath), ENOENT);                         /* a 20 kB name */
    fill_pattern(longpath, sizeof longpath, "/a/");
    CHECK_EQ_INT(res(longpath), ENOENT);                         /* many components */
    fill_pattern(longpath, sizeof longpath, "/./");
    CHECK_EQ_INT(res(longpath), 0);                              /* many "." stay at the root */
    CHECK_EQ_INT(r.kind, RES_ROOT);
    fill_pattern(longpath, sizeof longpath, "/..");
    CHECK_EQ_INT(res(longpath), 0);                              /* many ".." stay at the root */
    CHECK_EQ_INT(r.kind, RES_ROOT);
    fill_pattern(longpath, sizeof longpath, "///");
    CHECK_EQ_INT(res(longpath), 0);                              /* only slashes */
    /* A corrupt scene: counts beyond the arrays must not read past them. */
    sc.n_objects = 0xFFFFFFF0u;
    sc.n_places = 0xFFFFFFF0u;
    CHECK_EQ_INT(res("/world/no/such/thing"), ENOENT);
    CHECK_EQ_INT(res("/world/by-class/nothing"), ENOENT);
    CHECK_EQ_INT(res("/world/lost+found/nothing"), ENOENT);
    build();
}

int main(void) {
    build();
    test_root_and_places();
    test_objects();
    test_dot_and_dotdot();
    test_properties();
    test_control();
    test_lost_and_found();
    test_views();
    test_permissions();
    test_split();
    test_robustness();
    return UT_DONE();
}
