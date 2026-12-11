// SOURCES: qnx/tree/links.c qnx/tree/views_logic.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/eyes/sanitize.c qnx/eyes/color.c
/* tests/unit/test_tree_links.c -- user symbolic links: FS-67 (create), FS-68 (stored by object
 * id, readlink gives the current path), FS-69 (a lost object), FS-23 (a path through a link
 * resolves to where the object is now), FS-61 (unlink removes the link only). */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/links.h"
#include "ut.h"

enum { P_SHELF = 1, P_UPPER, P_LOWER, P_BENCH, P_BIN, P_LOCKED, P_STICKY };
enum { O_GEAR = 20, O_BRACKET, O_MOTOR, O_TOTE, O_APPLE, O_GHOST, O_SOLVENT };

static wfs_scene_t sc;
static wfs_links_t lk;

static const wfs_cred_t A = { 1001, 200, 0, { 0 } };    /* owns the places, group 200 */
static const wfs_cred_t B = { 1002, 200, 0, { 0 } };    /* group 200: may write */
static const wfs_cred_t C = { 1004, 300, 0, { 0 } };    /* other: may not */
static const wfs_cred_t OP = { 1003, WFS_GID_OPERATOR, 0, { 0 } };

static void add_place(uint32_t id, uint32_t parent, const char *name, uint32_t mode) {
    wfs_place_t *p = &sc.places[sc.n_places++];
    p->id = id;
    p->parent_id = parent;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->uid = 1001;
    p->gid = 200;
    p->mode = mode;
}

static void add_obj(uint32_t id, uint32_t parent, const char *name, const char *cls) {
    wfs_object_t *o = &sc.objects[sc.n_objects++];
    o->id = id;
    o->parent_id = parent;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", cls);
    o->uid = 1001;
    o->gid = 200;
    o->mode = 0775;                                       /* an object is a directory: x */
    o->state = ST_RESTING;
}

static wfs_object_t *obj(uint32_t id) {
    for (uint32_t i = 0; i < sc.n_objects; i++) {
        if (sc.objects[i].id == id) {
            return &sc.objects[i];
        }
    }
    return NULL;
}

static void build(void) {
    memset(&sc, 0, sizeof sc);
    sc.version = WFS_SCENE_VERSION;
    add_place(P_SHELF, 0, "shelf", 0775);
    add_place(P_UPPER, P_SHELF, "upper", 0775);
    add_place(P_LOWER, P_SHELF, "lower", 0775);
    add_place(P_BENCH, 0, "bench", 0775);
    add_place(P_BIN, 0, "bin", 0775);
    add_place(P_LOCKED, 0, "locked", 0700);
    add_place(P_STICKY, 0, "sticky", 01777);
    add_obj(O_GEAR, P_UPPER, "gear", "gear");
    add_obj(O_BRACKET, P_UPPER, "bracket", "bracket");
    add_obj(O_MOTOR, P_LOWER, "motor", "motor");
    add_obj(O_TOTE, P_BENCH, "tote", "tote");
    add_obj(O_APPLE, O_TOTE, "apple", "apple");
    add_obj(O_GHOST, P_UPPER, "ghost", "gear");
    sc.objects[sc.n_objects - 1].state = ST_LOST;
    add_obj(O_SOLVENT, P_LOCKED, "solvent", "bottle");
    links_init(&lk);
}

/* symlink(target, link_path) as the glue would call it. */
static int mk(const char *link_path, const char *target, const wfs_cred_t *c, int *idx) {
    wfs_resolved_t parent;
    char leaf[WFS_NAME_LEN + 16];
    int idx_unused = -1;
    int rc = resolve_split(&sc, link_path, c, &parent, leaf, sizeof leaf);
    if (rc != 0) {
        return rc;
    }
    return links_create(&sc, &lk, &parent, leaf, link_path, target, c, idx != NULL ? idx : &idx_unused);
}

static links_res_t r;

static int res(const char *path, const wfs_cred_t *c, int follow_last) {
    memset(&r, 0xEE, sizeof r);
    return links_resolve(&sc, &lk, path, c, follow_last, &r);
}

static void test_create(void) {                      /* FS-67, FS-68 */
    int idx = -1;
    build();
    CHECK_EQ_INT(mk("/world/bench/shortcut", "/world/shelf/upper/gear", &A, &idx), 0);
    CHECK_EQ_INT(idx, 0);
    CHECK_EQ_INT(lk.e[0].dir_id, P_BENCH);
    CHECK_EQ_INT(lk.e[0].target_id, O_GEAR);                 /* by object id, not by path */
    CHECK_EQ_INT(lk.e[0].uid, 1001);
    CHECK_STR_EQ(lk.e[0].name, "shortcut");
    CHECK_STR_EQ(lk.e[0].last_path, "/world/shelf/upper/gear");
    CHECK_EQ_INT(links_lookup(&lk, P_BENCH, "shortcut"), 0);
    CHECK_EQ_INT(links_lookup(&lk, P_SHELF, "shortcut"), -1);
    CHECK_EQ_INT(links_lookup(&lk, P_BENCH, "shortcu"), -1);

    CHECK_EQ_INT(mk("/world/bench/rel", "../shelf/lower/motor", &A, &idx), 0);   /* relative */
    CHECK_EQ_INT(lk.e[idx].target_id, O_MOTOR);
    CHECK_EQ_INT(mk("bench/rel2", "tote/apple", &B, &idx), 0);                    /* no /world */
    CHECK_EQ_INT(lk.e[idx].target_id, O_APPLE);                   /* inside a container object */
    CHECK_EQ_INT(lk.e[idx].uid, 1002);                            /* the caller owns it */
    CHECK_EQ_INT(mk("/world/bench/via-view", "/world/by-class/gear/gear", &A, &idx), 0);
    CHECK_EQ_INT(lk.e[idx].target_id, O_GEAR);                    /* through a view entry */
    CHECK_EQ_INT(mk("/world/bench/again", "/world/bench/shortcut", &A, &idx), 0);
    CHECK_EQ_INT(lk.e[idx].target_id, O_GEAR);                    /* through a link: the object */
    CHECK_EQ_INT(mk("/world/shelf/upper/in-upper", "/world/shelf/lower/motor", &A, &idx), 0);
    CHECK_EQ_INT(mk("/world/shelf/own", "upper/bracket", &A, &idx), 0);   /* relative to shelf */
    CHECK_EQ_INT(lk.e[idx].target_id, O_BRACKET);
}

static void test_create_refused(void) {
    int idx = -1;
    build();
    CHECK_EQ_INT(mk("/world/by-class/gear/x", "/world/shelf/upper/gear", &A, &idx), EROFS);
    CHECK_EQ_INT(mk("/world/by-class/x", "/world/shelf/upper/gear", &A, &idx), EROFS);
    CHECK_EQ_INT(mk("/world/by-class/gear/gear/x", "/world/shelf/upper/gear", &A, &idx), EROFS);
    CHECK_EQ_INT(mk("/world/by-color/x", "/world/shelf/upper/gear", &A, &idx), EROFS);
    CHECK_EQ_INT(mk("/world/shelf/upper/gear/x", "/world/shelf/upper/bracket", &A, &idx), EPERM);
    CHECK_EQ_INT(mk("/world/x", "/world/shelf/upper/gear", &A, &idx), EPERM);        /* root */
    CHECK_EQ_INT(mk("/world/lost+found/x", "/world/shelf/upper/gear", &A, &idx), EPERM);
    CHECK_EQ_INT(mk("/world/.wfs/x", "/world/shelf/upper/gear", &A, &idx), EPERM);
    CHECK_EQ_INT(mk("/world/bench/.hidden", "/world/shelf/upper/gear", &A, &idx), EINVAL);
    CHECK_EQ_INT(mk("/world/bench/Bad", "/world/shelf/upper/gear", &A, &idx), EINVAL);
    CHECK_EQ_INT(mk("/world/bench/tote", "/world/shelf/upper/gear", &A, &idx), EEXIST); /* object */
    CHECK_EQ_INT(mk("/world/shelf/upper", "/world/shelf/upper/gear", &A, &idx), EEXIST); /* place */
    CHECK_EQ_INT(mk("/world/bench/ok", "/world/shelf/upper/gear", &C, &idx), EACCES);   /* no w */
    CHECK_EQ_INT(mk("/world/locked/ok", "/world/shelf/upper/gear", &C, &idx), EACCES);  /* no x */
    CHECK_EQ_INT(mk("/world/bench/ok", "/world/shelf/upper/nothing", &A, &idx), ENOENT);
    CHECK_EQ_INT(mk("/world/bench/ok", "", &A, &idx), ENOENT);
    CHECK_EQ_INT(mk("/world/bench/ok", "/world/shelf/upper/ghost", &A, &idx), ENOENT);  /* lost */
    CHECK_EQ_INT(mk("/world/bench/ok", "/world/locked/solvent", &C, &idx), EACCES);
    CHECK_EQ_INT(mk("/world/bench/ok", "/world/shelf", &A, &idx), EPERM);        /* a place */
    CHECK_EQ_INT(mk("/world/bench/ok", "/world", &A, &idx), EPERM);
    CHECK_EQ_INT(mk("/world/bench/ok", "/world/shelf/upper/gear/.pos", &A, &idx), EPERM);
    CHECK_EQ_INT(mk("/world/bench/ok", "/world/by-class/gear/gear/.pos", &A, &idx), EPERM);
    CHECK_EQ_INT(mk("/world/bench/ok", "/world/.wfs/status", &A, &idx), EPERM);
    CHECK_EQ_INT(mk("/world/bench/ok", "/tmp/x", &A, &idx), EPERM);      /* outside /world */
    CHECK_EQ_INT(mk("/world/bench/ok", "/worldly/x", &A, &idx), EPERM);
    CHECK_EQ_INT(mk("/world/bench/ok", "/world/shelf/upper/gear/.pos/x", &A, &idx), ENOTDIR);
    char longt[WFS_LINKS_PATH_MAX + 20];
    memset(longt, 'a', sizeof longt);
    longt[sizeof longt - 1] = '\0';
    longt[0] = '/';
    CHECK_EQ_INT(mk("/world/bench/ok", longt, &A, &idx), EPERM);                 /* not /world */
    memcpy(longt, "/world/", 7);
    CHECK_EQ_INT(mk("/world/bench/ok", longt, &A, &idx), ENAMETOOLONG);
    CHECK_EQ_INT(lk.e[0].dir_id, 0);                         /* nothing was stored */
    CHECK_EQ_INT(links_count_in(&lk, P_BENCH), 0);
    wfs_resolved_t par;
    resolve_split(&sc, "/world/bench/x", NULL, &par, (char[WFS_NAME_LEN]){ 0 }, WFS_NAME_LEN);
    CHECK_EQ_INT(links_create(NULL, &lk, &par, "x", "/world/bench/x", "/world/bench/tote", &A,
                              &idx), EINVAL);
    CHECK_EQ_INT(links_create(&sc, &lk, &par, "x", "/world/bench/x", NULL, &A, &idx), EINVAL);
    CHECK_EQ_INT(links_create(&sc, &lk, &par, "x", "/world/bench/x", "/world/bench/tote", NULL,
                              &idx), EINVAL);
}

static void test_table_full(void) {
    char name[40];
    int idx;
    build();
    for (int i = 0; i < WFS_LINKS_MAX; i++) {
        snprintf(name, sizeof name, "/world/bench/l%02d", i);
        CHECK_EQ_INT(mk(name, "/world/shelf/upper/gear", &A, &idx), 0);
    }
    CHECK_EQ_INT(mk("/world/bench/over", "/world/shelf/upper/gear", &A, &idx), ENOSPC);
    CHECK_EQ_INT(links_remove(&lk, &sc, 5, &A), 0);
    CHECK_EQ_INT(mk("/world/bench/over", "/world/shelf/upper/gear", &A, &idx), 0);
    CHECK_EQ_INT(idx, 5);                                        /* the freed slot is reused */
}

static void test_resolve(void) {                             /* FS-23 */
    int idx;
    build();
    CHECK_EQ_INT(mk("/world/bench/shortcut", "/world/shelf/upper/gear", &A, &idx), 0);
    CHECK_EQ_INT(res("/world/bench/shortcut", &A, 1), 0);
    CHECK_EQ_INT(r.node.kind, RES_OBJECT);
    CHECK_EQ_INT(r.node.id, O_GEAR);
    CHECK_EQ_INT(r.hops, 1);
    CHECK_EQ_INT(r.link_idx, -1);
    CHECK_STR_EQ(r.path, "/shelf/upper/gear");
    CHECK_EQ_INT(res("bench/shortcut", NULL, 1), 0);             /* no /world, no credentials */
    CHECK_EQ_INT(r.node.id, O_GEAR);
    CHECK_EQ_INT(res("/world/bench/shortcut/.pos", &A, 1), 0);   /* and on into the object */
    CHECK_EQ_INT(r.node.kind, RES_PROPERTY);
    CHECK_EQ_INT(r.node.prop, PROP_POS);
    CHECK_EQ_INT(r.node.id, O_GEAR);
    CHECK_EQ_INT(res("/world/bench/shortcut/", &A, 0), 0);       /* a trailing slash follows */
    CHECK_EQ_INT(r.node.id, O_GEAR);
    CHECK_EQ_INT(res("/world/bench/./shortcut/.", &A, 1), 0);
    CHECK_EQ_INT(r.node.id, O_GEAR);
    CHECK_EQ_INT(res("/world/bench/shortcut/..", &A, 1), 0);     /* .. leaves the OBJECT's place */
    CHECK_EQ_INT(r.node.kind, RES_PLACE);
    CHECK_EQ_INT(r.node.id, P_UPPER);
    CHECK_EQ_INT(res("/world/bench/shortcut/../bracket", &A, 1), 0);
    CHECK_EQ_INT(r.node.id, O_BRACKET);

    CHECK_EQ_INT(res("/world/bench/shortcut", &A, 0), 0);       /* unlink and readlink stop here */
    CHECK_EQ_INT(r.link_idx, idx);
    CHECK_EQ_INT(r.node.kind, RES_PLACE);
    CHECK_EQ_INT(r.node.id, P_BENCH);
    CHECK_EQ_INT(r.hops, 0);
    CHECK_STR_EQ(r.path, "/bench");
    CHECK_EQ_INT(res("/world/bench/shortcut/.pos", &A, 0), 0);   /* only the LAST is not followed */
    CHECK_EQ_INT(r.node.kind, RES_PROPERTY);
    CHECK_EQ_INT(r.link_idx, -1);

    CHECK_EQ_INT(res("/world/bench/tote", &A, 1), 0);            /* real nodes are untouched */
    CHECK_EQ_INT(r.node.id, O_TOTE);
    CHECK_EQ_INT(r.hops, 0);
    CHECK_EQ_INT(res("/world/bench", &A, 0), 0);
    CHECK_EQ_INT(r.node.id, P_BENCH);
    CHECK_EQ_INT(res("/world", NULL, 1), 0);
    CHECK_EQ_INT(r.node.kind, RES_ROOT);
    CHECK_STR_EQ(r.path, "");

    CHECK_EQ_INT(res("/world/bench/nolink", &A, 1), ENOENT);
    CHECK_EQ_INT(res("/world/bench/nolink", &A, 0), ENOENT);     /* not a link either */
    CHECK_EQ_INT(res("/world/shelf/upper/gear/shortcut", &A, 1), ENOENT);   /* links: places only */
    CHECK_EQ_INT(res("/world/bench/shortcut/.pos/x", &A, 1), ENOTDIR);
    CHECK_EQ_INT(res("/world/bench/shortcut/nothing", &A, 1), ENOENT);
    CHECK_EQ_INT(res("/world/by-class/gear/gear", &A, 1), 0);    /* views still come back as such */
    CHECK_EQ_INT(r.node.kind, RES_VIEW_ENTRY);
    CHECK_EQ_INT(links_resolve(NULL, &lk, "/world", &A, 1, &r), EINVAL);
    CHECK_EQ_INT(links_resolve(&sc, &lk, NULL, &A, 1, &r), EINVAL);
    CHECK_EQ_INT(links_resolve(&sc, &lk, "/world", &A, 1, NULL), EINVAL);
    CHECK_EQ_INT(links_resolve(&sc, NULL, "/world/bench/tote", &A, 1, &r), 0);   /* no table */
    CHECK_EQ_INT(r.node.id, O_TOTE);
    CHECK_EQ_INT(links_resolve(&sc, NULL, "/world/bench/shortcut", &A, 1, &r), ENOENT);
}

static void test_moved_and_lost(void) {                      /* FS-23, FS-68, FS-69 */
    char buf[WFS_LINKS_PATH_MAX];
    size_t len = 0;
    int idx;
    build();
    CHECK_EQ_INT(mk("/world/bench/shortcut", "/world/shelf/upper/gear", &A, &idx), 0);
    CHECK_EQ_INT(links_read(&lk, &sc, idx, buf, sizeof buf, &len), 0);
    CHECK_STR_EQ(buf, "/world/shelf/upper/gear");
    CHECK_EQ_INT((int)len, 23);

    obj(O_GEAR)->parent_id = P_BIN;                           /* the arm moved it */
    CHECK_EQ_INT(res("/world/bench/shortcut", &A, 1), 0);     /* FS-23: where it is NOW */
    CHECK_EQ_INT(r.node.id, O_GEAR);
    CHECK_STR_EQ(r.path, "/bin/gear");
    CHECK_EQ_INT(links_read(&lk, &sc, idx, buf, sizeof buf, &len), 0);
    CHECK_STR_EQ(buf, "/world/bin/gear");                     /* FS-68 */
    obj(O_GEAR)->parent_id = O_TOTE;                          /* into a container object */
    CHECK_EQ_INT(links_read(&lk, &sc, idx, buf, sizeof buf, &len), 0);
    CHECK_STR_EQ(buf, "/world/bench/tote/gear");
    obj(O_GEAR)->name[0] = 'G';                               /* a bad name: no path is made */
    CHECK_EQ_INT(links_target_path(&sc, O_GEAR, buf, sizeof buf), -1);
    obj(O_GEAR)->name[0] = 'g';
    obj(O_GEAR)->parent_id = 4040;                            /* nothing supports it */
    CHECK_EQ_INT(res("/world/bench/shortcut", &A, 1), 0);
    CHECK_STR_EQ(r.path, "/lost+found/gear");
    obj(O_GEAR)->parent_id = P_BIN;

    links_refresh(&lk, &sc);                                  /* remembers /world/bin/gear */
    obj(O_GEAR)->state = ST_LOST;                             /* FS-69 */
    CHECK_EQ_INT(res("/world/bench/shortcut", &A, 1), ENOENT);        /* opening through it */
    CHECK_EQ_INT(res("/world/bench/shortcut/.pos", &A, 1), ENOENT);
    CHECK_EQ_INT(res("/world/bench/shortcut", &A, 0), 0);             /* the link itself is there */
    CHECK_EQ_INT(r.link_idx, idx);
    CHECK_EQ_INT(links_read(&lk, &sc, idx, buf, sizeof buf, &len), 0);
    CHECK_STR_EQ(buf, "/world/bin/gear");                     /* the last known path */
    CHECK_EQ_INT(links_target_path(&sc, O_GEAR, buf, sizeof buf), -1);
    CHECK_STR_EQ(buf, "");

    obj(O_GEAR)->state = ST_RESTING;                          /* found again, somewhere else */
    obj(O_GEAR)->parent_id = P_LOWER;
    CHECK_EQ_INT(res("/world/bench/shortcut", &A, 1), 0);
    CHECK_STR_EQ(r.path, "/shelf/lower/gear");
    links_refresh(&lk, &sc);
    sc.n_objects = 0;                                         /* gone from the scene altogether */
    CHECK_EQ_INT(res("/world/bench/shortcut", &A, 1), ENOENT);
    CHECK_EQ_INT(links_read(&lk, &sc, idx, buf, sizeof buf, &len), 0);
    CHECK_STR_EQ(buf, "/world/shelf/lower/gear");             /* still the last it was seen */
}

static void test_readlink_edges(void) {
    char buf[WFS_LINKS_PATH_MAX], tiny[8];
    size_t len = 99;
    int idx;
    build();
    CHECK_EQ_INT(mk("/world/bench/shortcut", "/world/shelf/upper/gear", &A, &idx), 0);
    CHECK_EQ_INT(links_read(&lk, &sc, idx, tiny, sizeof tiny, &len), ENAMETOOLONG);
    CHECK_EQ_INT(links_read(&lk, &sc, idx, buf, 23, &len), ENAMETOOLONG);     /* no room for NUL */
    CHECK_EQ_INT(links_read(&lk, &sc, idx, buf, 24, &len), 0);
    CHECK_EQ_INT(links_read(&lk, &sc, -1, buf, sizeof buf, &len), ENOENT);
    CHECK_EQ_INT(links_read(&lk, &sc, WFS_LINKS_MAX, buf, sizeof buf, &len), ENOENT);
    CHECK_EQ_INT(links_read(&lk, &sc, idx + 1, buf, sizeof buf, &len), ENOENT);   /* free slot */
    CHECK_EQ_INT(links_read(NULL, &sc, idx, buf, sizeof buf, &len), ENOENT);
    lk.e[idx].last_path[0] = '\0';                            /* never known, and now lost */
    obj(O_GEAR)->state = ST_LOST;
    CHECK_EQ_INT(links_read(&lk, &sc, idx, buf, sizeof buf, &len), ENOENT);
    CHECK_EQ_INT(links_target_path(NULL, O_GEAR, buf, sizeof buf), -1);
    CHECK_EQ_INT(links_target_path(&sc, 0, buf, sizeof buf), -1);
    CHECK_EQ_INT(links_target_path(&sc, O_GEAR, NULL, 0), -1);
    links_refresh(NULL, &sc);                                 /* no crash */
    links_refresh(&lk, NULL);
}

static void test_real_wins(void) {
    int idx;
    build();
    CHECK_EQ_INT(mk("/world/bench/shortcut", "/world/shelf/upper/gear", &A, &idx), 0);
    add_obj(40, P_BENCH, "shortcut", "bolt");                 /* perception names a new object so */
    CHECK_EQ_INT(res("/world/bench/shortcut", &A, 1), 0);
    CHECK_EQ_INT(r.node.kind, RES_OBJECT);
    CHECK_EQ_INT(r.node.id, 40);                              /* the object hides the link */
    CHECK_EQ_INT(r.link_idx, -1);
    CHECK_EQ_INT(mk("/world/bench/shortcut", "/world/shelf/upper/gear", &A, &idx), EEXIST);
}

static void test_loops(void) {                               /* a hop limit, never a hang */
    char path[400];
    size_t used;
    int idx;
    build();
    CHECK_EQ_INT(mk("/world/shelf/upper/l", "/world/shelf/upper/gear", &A, &idx), 0);
    for (int hops = 1; hops <= WFS_LINKS_HOP_MAX + 2; hops++) {
        used = (size_t)snprintf(path, sizeof path, "/world/shelf/upper/l");
        for (int i = 1; i < hops; i++) {
            used += (size_t)snprintf(path + used, sizeof path - used, "/../l");
        }
        int rc = res(path, &A, 1);
        if (hops <= WFS_LINKS_HOP_MAX) {
            CHECK_EQ_INT(rc, 0);
            CHECK_EQ_INT(r.hops, hops);
            CHECK_EQ_INT(r.node.id, O_GEAR);
        } else {
            CHECK_EQ_INT(rc, ELOOP);
        }
    }
}

static void test_permissions(void) {
    int idx;
    build();
    CHECK_EQ_INT(mk("/world/locked/inner", "/world/locked/solvent", &A, &idx), 0);
    CHECK_EQ_INT(res("/world/locked/inner", &A, 1), 0);
    CHECK_EQ_INT(r.node.id, O_SOLVENT);
    CHECK_EQ_INT(res("/world/locked/inner", &C, 1), EACCES);  /* the name is never shown */
    CHECK_EQ_INT(res("/world/locked/nothing", &C, 1), EACCES);        /* same as no link: no leak */
    CHECK_EQ_INT(mk("/world/bench/to-locked", "/world/locked/solvent", &A, &idx), 0);
    CHECK_EQ_INT(res("/world/bench/to-locked", &C, 1), EACCES);       /* x on the target's place */
    CHECK_EQ_INT(res("/world/bench/to-locked", &C, 0), 0);            /* the link itself: fine */
    CHECK_EQ_INT(res("/world/bench/to-locked", &A, 1), 0);
}

static void test_remove(void) {                              /* FS-61 */
    int idx;
    wfs_scene_t before;
    build();
    CHECK_EQ_INT(mk("/world/bench/shortcut", "/world/shelf/upper/gear", &A, &idx), 0);
    before = sc;
    CHECK_EQ_INT(links_remove(&lk, &sc, idx, &C), EACCES);    /* no w on bench */
    CHECK_EQ_INT(links_lookup(&lk, P_BENCH, "shortcut"), idx);
    CHECK_EQ_INT(links_remove(&lk, &sc, idx, &B), 0);         /* w on the place is enough */
    CHECK_EQ_INT(links_lookup(&lk, P_BENCH, "shortcut"), -1);
    CHECK_EQ_INT(lk.e[idx].dir_id, 0);
    CHECK(memcmp(&before, &sc, sizeof sc) == 0);              /* the scene is the same: only */
    CHECK_EQ_INT(res("/world/shelf/upper/gear", &A, 1), 0);   /* the link went; the object is */
    CHECK_EQ_INT(r.node.id, O_GEAR);                          /* where it was                  */
    CHECK_EQ_INT(res("/world/bench/shortcut", &A, 1), ENOENT);
    CHECK_EQ_INT(links_remove(&lk, &sc, idx, &A), ENOENT);    /* already gone */
    CHECK_EQ_INT(links_remove(&lk, &sc, -1, &A), ENOENT);
    CHECK_EQ_INT(links_remove(&lk, &sc, WFS_LINKS_MAX, &A), ENOENT);
    CHECK_EQ_INT(links_remove(NULL, &sc, 0, &A), ENOENT);
    CHECK_EQ_INT(links_remove(&lk, &sc, 0, NULL), ENOENT);
}

static void test_remove_sticky(void) {                       /* FS-44's rule applies to links */
    int idx;
    build();
    CHECK_EQ_INT(mk("/world/sticky/b-link", "/world/shelf/upper/gear", &B, &idx), 0);
    CHECK_EQ_INT(links_remove(&lk, &sc, idx, &C), EACCES);    /* w from "other", but not its */
    CHECK_EQ_INT(links_remove(&lk, &sc, idx, &A), 0);         /* owner: the place's owner can */
    CHECK_EQ_INT(mk("/world/sticky/b-link", "/world/shelf/upper/gear", &B, &idx), 0);
    CHECK_EQ_INT(links_remove(&lk, &sc, idx, &OP), 0);        /* an operator can */
    CHECK_EQ_INT(mk("/world/sticky/b-link", "/world/shelf/upper/gear", &B, &idx), 0);
    CHECK_EQ_INT(links_remove(&lk, &sc, idx, &B), 0);         /* its owner can */
}

static void test_remove_holder_gone(void) {
    int idx;
    build();
    CHECK_EQ_INT(mk("/world/bench/shortcut", "/world/shelf/upper/gear", &A, &idx), 0);
    sc.n_places = P_BENCH - 1;                                /* bench is no longer in the scene */
    CHECK_EQ_INT(links_remove(&lk, &sc, idx, &C), EACCES);
    CHECK_EQ_INT(links_remove(&lk, &sc, idx, &B), EACCES);    /* group w means nothing now */
    CHECK_EQ_INT(links_remove(&lk, &sc, idx, &OP), 0);
    build();
    CHECK_EQ_INT(mk("/world/bench/shortcut", "/world/shelf/upper/gear", &A, &idx), 0);
    sc.n_places = P_BENCH - 1;
    CHECK_EQ_INT(links_remove(&lk, &sc, idx, &A), 0);         /* its owner */
}

static void test_list(void) {
    int idx[8], n;
    build();
    mk("/world/bench/zeta", "/world/shelf/upper/gear", &A, NULL);
    mk("/world/bench/alpha", "/world/shelf/upper/gear", &A, NULL);
    mk("/world/bench/mid", "/world/shelf/upper/gear", &A, NULL);
    mk("/world/shelf/other", "/world/shelf/upper/gear", &A, NULL);
    n = links_list(&lk, P_BENCH, idx, 8);                     /* FS-15: sorted by name */
    CHECK_EQ_INT(n, 3);
    CHECK_STR_EQ(lk.e[idx[0]].name, "alpha");
    CHECK_STR_EQ(lk.e[idx[1]].name, "mid");
    CHECK_STR_EQ(lk.e[idx[2]].name, "zeta");
    n = links_list(&lk, P_BENCH, idx, 2);                     /* the first two, not the last */
    CHECK_EQ_INT(n, 2);
    CHECK_STR_EQ(lk.e[idx[1]].name, "mid");
    CHECK_EQ_INT(links_list(&lk, P_BENCH, idx, 0), 0);
    CHECK_EQ_INT(links_list(&lk, P_BIN, idx, 8), 0);
    CHECK_EQ_INT(links_list(NULL, P_BENCH, idx, 8), 0);
    CHECK_EQ_INT(links_count_in(&lk, P_BENCH), 3);
    CHECK_EQ_INT(links_count_in(&lk, P_SHELF), 1);
    CHECK_EQ_INT(links_count_in(&lk, 0), 0);
    CHECK_EQ_INT(links_drop_dir(&lk, P_BENCH), 3);            /* a place that is gone */
    CHECK_EQ_INT(links_count_in(&lk, P_BENCH), 0);
    CHECK_EQ_INT(links_count_in(&lk, P_SHELF), 1);
    CHECK_EQ_INT(links_drop_dir(&lk, P_BENCH), 0);
    CHECK_EQ_INT(links_name_taken(&sc, &lk, P_SHELF, "other"), 1);
    CHECK_EQ_INT(links_name_taken(&sc, &lk, P_SHELF, "upper"), 1);    /* a place */
    CHECK_EQ_INT(links_name_taken(&sc, &lk, P_UPPER, "gear"), 1);     /* an object */
    CHECK_EQ_INT(links_name_taken(&sc, &lk, P_UPPER, "ghost"), 0);    /* lost: not shown */
    CHECK_EQ_INT(links_name_taken(&sc, NULL, P_SHELF, "other"), 0);
    CHECK_EQ_INT(links_name_taken(&sc, &lk, P_SHELF, "free"), 0);
}

int main(void) {
    test_create();
    test_create_refused();
    test_table_full();
    test_resolve();
    test_moved_and_lost();
    test_readlink_edges();
    test_real_wins();
    test_loops();
    test_permissions();
    test_remove();
    test_remove_sticky();
    test_remove_holder_gone();
    test_list();
    return UT_DONE();
}
