// SOURCES: qnx/tree/zones.c qnx/tree/links.c qnx/tree/views_logic.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/eyes/sanitize.c qnx/eyes/color.c
/* tests/unit/test_tree_zones.c -- zones: FS-24 to FS-26 and FS-64 (mkdir and mknod), FS-27 to
 * FS-29 (rmdir). */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/zones.h"
#include "ut.h"

enum { P_BENCH = 1, P_SHELF, P_UPPER, P_TOTE, P_STICKY, P_LOCKED, Z_LEFT, Z_FULL, Z_NEST,
       Z_SUB, Z_LINKED, Z_GHOST, Z_BY_B, Z_EMPTY };
enum { O_GEAR = 50, O_IN_FULL, O_LOST_IN_GHOST, O_ON_UPPER };

static wfs_scene_t sc;
static wfs_links_t lk;

static const wfs_cred_t A = { 1001, 200, 0, { 0 } };      /* owns the places, group 200 */
static const wfs_cred_t B = { 1002, 200, 0, { 0 } };      /* group 200: may write */
static const wfs_cred_t C = { 1004, 300, 0, { 0 } };      /* other: may not */
static const wfs_cred_t OP = { 1003, WFS_GID_OPERATOR, 1, { 200 } };   /* operator, and in 200 */

static wfs_place_t *add_place(uint32_t id, uint32_t parent, const char *name, double x, double y,
                              double z, double w, double d, uint32_t mode) {
    wfs_place_t *p = &sc.places[sc.n_places++];
    memset(p, 0, sizeof *p);
    p->id = id;
    p->parent_id = parent;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pose.p[0] = x, p->pose.p[1] = y, p->pose.p[2] = z, p->pose.q[0] = 1.0;
    p->extent[0] = w, p->extent[1] = d;
    p->uid = 1001, p->gid = 200, p->mode = mode;
    return p;
}

static wfs_object_t *add_obj(uint32_t id, uint32_t parent, const char *name, int shape, double sx,
                             double sy, double x, double y) {
    wfs_object_t *o = &sc.objects[sc.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->parent_id = parent;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", "thing");
    o->shape = (uint32_t)shape;
    o->size[0] = sx;
    o->size[1] = sy;
    o->size[2] = 0.05;
    o->pose.p[0] = x;
    o->pose.p[1] = y;
    o->pose.q[0] = 1.0;
    o->uid = 1001, o->gid = 200, o->mode = 0775, o->state = ST_RESTING;
    return o;
}

static wfs_place_t *zone(uint32_t id, uint32_t parent, const char *name, double x, double y,
                         double w, double d) {
    wfs_place_t *z = add_place(id, parent, name, x, y, 0.0, w, d, 0775);
    z->is_zone = 1;
    return z;
}

static void build(void) {
    memset(&sc, 0, sizeof sc);
    sc.version = WFS_SCENE_VERSION;
    links_init(&lk);
    add_place(P_BENCH, 0, "bench", 0.31, 0.0, 0.0, 1.02, 1.4, 0775)->load_limit_kg = 20.0;
    add_place(P_SHELF, 0, "shelf", 0.67, 0.0, 0.0, 0.24, 0.76, 0775);
    add_place(P_UPPER, P_SHELF, "upper", 0.73, 0.0, 0.10, 0.12, 0.76, 0775);
    add_place(P_TOTE, 0, "tote", 0.0, 0.45, 0.04, 0.34, 0.34, 0775)->is_container = 1;
    add_place(P_STICKY, 0, "sticky", 2.0, 0.0, 0.0, 1.0, 1.0, 01777);
    add_place(P_LOCKED, 0, "locked", 3.0, 0.0, 0.0, 1.0, 1.0, 0700);
    zone(Z_LEFT, P_BENCH, "left", 0.055, 0.0, 0.51, 1.4);        /* x from -0.2 to 0.31 */
    add_obj(O_GEAR, P_BENCH, "gear", SHAPE_CYLINDER, 0.03, 0.03, 0.73, -0.15);
    add_obj(O_ON_UPPER, P_UPPER, "bracket", SHAPE_BOX, 0.05, 0.05, 0.73, 0.0);
}

/* mkdir as the glue would run it: resolve the parent, then plan. */
static int mkd(const char *path, const wfs_cred_t *c, uint32_t mode, int is_dir, wfs_place_t *out) {
    wfs_resolved_t parent;
    char leaf[WFS_NAME_LEN + 16];
    int rc = resolve_split(&sc, path, c, &parent, leaf, sizeof leaf);
    return rc != 0 ? rc : zones_plan_mkdir(&sc, &lk, &parent, leaf, c, mode, is_dir, out);
}

/* What wfs-scene would do with an approved zone: give it an id and add it. */
static void publish(const wfs_place_t *z, uint32_t id) {
    sc.places[sc.n_places] = *z;
    sc.places[sc.n_places++].id = id;
}

static void test_create(void) {                                  /* FS-24 */
    wfs_place_t z;
    build();
    memset(&z, 0xEE, sizeof z);
    CHECK_EQ_INT(mkd("/world/bench/right", &A, 0777, 1, &z), 0);
    CHECK_STR_EQ(z.name, "right");
    CHECK_EQ_INT(z.id, 0);                                       /* wfs-scene gives the id */
    CHECK_EQ_INT(z.parent_id, P_BENCH);
    CHECK_EQ_INT(z.is_zone, 1);
    CHECK_EQ_INT(z.is_container, 0);
    CHECK_EQ_INT(z.uid, 1001);                                   /* owned by the caller */
    CHECK_EQ_INT(z.gid, 200);
    CHECK_EQ_INT(z.mode, 0775);                                  /* 0777 & 0775 */
    CHECK_NEAR(z.pose.p[0], 0.505, 1e-9);                        /* the right of the bench, */
    CHECK_NEAR(z.pose.p[1], 0.0, 1e-9);                          /* left of the gear: .39 x 1.4 */
    CHECK_NEAR(z.pose.p[2], 0.0, 0);
    CHECK_NEAR(z.pose.q[0], 1.0, 0);
    CHECK_NEAR(z.extent[0], 0.39, 1e-9);
    CHECK_NEAR(z.extent[1], 1.4, 1e-9);
    CHECK_NEAR(z.load_limit_kg, 20.0, 0);                        /* never looser than the parent */
    CHECK_NEAR(z.opening[0], 0.0, 0);
    CHECK_EQ_INT(z.t_changed_ns, 0);

    CHECK_EQ_INT(mkd("/world/bench/a", &B, 0700, 1, &z), 0);
    CHECK_EQ_INT(z.mode, 0700);
    CHECK_EQ_INT(z.uid, 1002);                                   /* B, not the bench's owner */
    CHECK_EQ_INT(mkd("/world/bench/b", &B, 0666, 1, &z), 0);
    CHECK_EQ_INT(z.mode, 0664);                                  /* 0666 & 0775 */
    CHECK_EQ_INT(mkd("/world/bench/c", &B, 07777, 1, &z), 0);
    CHECK_EQ_INT(z.mode, 0775);                                  /* sticky, setuid: masked off */
    CHECK_EQ_INT(mkd("bench/d", &A, 0755, 1, &z), 0);            /* no /world prefix */
    CHECK_EQ_INT(mkd("/world/bench/e", &OP, 0775, 1, &z), 0);
    CHECK_EQ_INT(z.gid, WFS_GID_OPERATOR);
}

static void test_regions_in_turn(void) {                         /* each zone takes what is left */
    wfs_place_t z;
    build();
    CHECK_EQ_INT(mkd("/world/bench/right", &A, 0775, 1, &z), 0);
    publish(&z, 100);
    CHECK_EQ_INT(mkd("/world/bench/again", &A, 0775, 1, &z), 0);
    CHECK_NEAR(z.extent[0], 0.12, 1e-9);                         /* beside the gear: 0.70 to 0.82 */
    CHECK_NEAR(z.extent[1], 0.82, 1e-9);                         /* and above it, -0.12 to 0.7 */
    CHECK_NEAR(z.pose.p[0], 0.76, 1e-9);
    CHECK_NEAR(z.pose.p[1], 0.29, 1e-9);
    publish(&z, 101);
    CHECK_EQ_INT(mkd("/world/bench/third", &A, 0775, 1, &z), 0);
    CHECK_NEAR(z.extent[0], 0.12, 1e-9);                         /* below the gear: -0.7 to -0.18 */
    CHECK_NEAR(z.extent[1], 0.52, 1e-9);
    CHECK_NEAR(z.pose.p[1], -0.44, 1e-9);
    publish(&z, 102);
    CHECK_EQ_INT(mkd("/world/bench/fourth", &A, 0775, 1, &z), 0); /* what is left: 0.06 wide */
    CHECK_NEAR(z.extent[0], 0.06, 1e-9);
    publish(&z, 103);
    CHECK_EQ_INT(mkd("/world/bench/fifth", &A, 0775, 1, &z), ENOSPC);   /* nothing big enough */
}

static void test_nested_and_nowhere(void) {
    wfs_place_t z;
    build();
    CHECK_EQ_INT(mkd("/world/bench/left/inner", &A, 0775, 1, &z), 0);   /* a zone is a surface */
    CHECK_EQ_INT(z.parent_id, Z_LEFT);
    CHECK_NEAR(z.extent[0], 0.51, 1e-9);                         /* all of left: nothing on it */
    CHECK_NEAR(z.pose.p[0], 0.055, 1e-9);
    CHECK_EQ_INT(mkd("/world/shelf/mid", &A, 0775, 1, &z), 0);   /* upper is an obstacle */
    CHECK_EQ_INT(z.parent_id, P_SHELF);
    CHECK_NEAR(z.extent[0], 0.12, 1e-9);                         /* upper covers the other half */
    CHECK_NEAR(z.pose.p[0], 0.61, 1e-9);

    zone(Z_FULL, P_BENCH, "everything", 0.31, 0.0, 1.02, 1.4);   /* the whole bench is taken */
    CHECK_EQ_INT(mkd("/world/bench/more", &A, 0775, 1, &z), ENOSPC);
    CHECK_EQ_INT(mkd("/world/bench/everything/in", &A, 0775, 1, &z), 0);   /* but inside it: free */
    build();
    sc.places[0].extent[1] = 0.0;                                /* a place with no area */
    CHECK_EQ_INT(mkd("/world/bench/x", &A, 0775, 1, &z), ENOSPC);
    build();
    while (sc.n_places < WFS_MAX_PLACES) {                       /* the scene block is full */
        char name[16];
        snprintf(name, sizeof name, "f%u", (unsigned)sc.n_places);
        add_place(100 + sc.n_places, P_SHELF, name, 0, 0, 0, 0.0, 0.0, 0775);
    }
    CHECK_EQ_INT(mkd("/world/bench/x", &A, 0775, 1, &z), ENOSPC);
}

static void test_refused(void) {                                 /* FS-25, FS-26, FS-64 */
    wfs_place_t z;
    build();
    CHECK_EQ_INT(mkd("/world/bench/gear/x", &A, 0775, 1, &z), EPERM);      /* an object */
    CHECK_EQ_INT(mkd("/world/tote/x", &A, 0775, 1, &z), EPERM);            /* a container place */
    CHECK_EQ_INT(mkd("/world/lost+found/x", &A, 0775, 1, &z), EPERM);
    CHECK_EQ_INT(mkd("/world/.wfs/x", &A, 0775, 1, &z), EPERM);
    CHECK_EQ_INT(mkd("/world/x", &A, 0775, 1, &z), EPERM);                 /* the root (FS-4) */
    CHECK_EQ_INT(mkd("/world/by-class/x", &A, 0775, 1, &z), EROFS);        /* D-96: views */
    CHECK_EQ_INT(mkd("/world/by-color/x", &A, 0775, 1, &z), EROFS);
    CHECK_EQ_INT(mkd("/world/by-class/thing/x", &A, 0775, 1, &z), EROFS);
    CHECK_EQ_INT(mkd("/world/by-class/thing/gear/x", &A, 0775, 1, &z), EROFS);
    CHECK_EQ_INT(mkd("/world/bench/x", &C, 0775, 1, &z), EACCES);          /* FS-26 */
    CHECK_EQ_INT(mkd("/world/locked/x", &C, 0775, 1, &z), EACCES);         /* no x either */
    CHECK_EQ_INT(mkd("/world/bench/left", &A, 0775, 1, &z), EEXIST);       /* a zone */
    CHECK_EQ_INT(mkd("/world/bench/gear", &A, 0775, 1, &z), EEXIST);       /* an object */
    CHECK_EQ_INT(mkd("/world/shelf/upper", &A, 0775, 1, &z), EEXIST);      /* a place */
    CHECK_EQ_INT(mkd("/world/bench/.hidden", &A, 0775, 1, &z), EINVAL);    /* FS-10 */
    CHECK_EQ_INT(mkd("/world/bench/Bad", &A, 0775, 1, &z), EINVAL);        /* FS-6 */
    CHECK_EQ_INT(mkd("/world/bench/gear/.pos/x", &A, 0775, 1, &z), ENOTDIR); /* a file as parent */
    CHECK_EQ_INT(mkd("/world/bench/x", &A, 0100644, 0, &z), EPERM);        /* FS-64: mknod */
    CHECK_EQ_INT(mkd("/world/bench/x", &C, 0100644, 0, &z), EPERM);        /* before permission */
    CHECK_EQ_INT(mkd("/world/by-class/x", &A, 0100644, 0, &z), EROFS);
    CHECK_EQ_INT(mkd("/world/bench/gear/x", &A, 0100644, 0, &z), EPERM);
    int idx;
    wfs_resolved_t par;
    char leaf[WFS_NAME_LEN];
    resolve_split(&sc, "/world/bench/shortcut", NULL, &par, leaf, sizeof leaf);
    CHECK_EQ_INT(links_create(&sc, &lk, &par, leaf, "/world/bench/shortcut", "/world/bench/gear",
                              &A, &idx), 0);
    CHECK_EQ_INT(mkd("/world/bench/shortcut", &A, 0775, 1, &z), EEXIST);   /* a link holds it */
    CHECK_EQ_INT(mkd("/world/bench/other", &A, 0775, 1, &z), 0);
    CHECK_EQ_INT(zones_plan_mkdir(&sc, NULL, &par, "shortcut", &A, 0775, 1, &z), 0);  /* no table */
}

static void test_args(void) {
    wfs_place_t z;
    wfs_resolved_t par;
    char leaf[WFS_NAME_LEN];
    build();
    resolve_split(&sc, "/world/bench/x", NULL, &par, leaf, sizeof leaf);
    CHECK_EQ_INT(zones_plan_mkdir(NULL, &lk, &par, "x", &A, 0775, 1, &z), EINVAL);
    CHECK_EQ_INT(zones_plan_mkdir(&sc, &lk, NULL, "x", &A, 0775, 1, &z), EINVAL);
    CHECK_EQ_INT(zones_plan_mkdir(&sc, &lk, &par, NULL, &A, 0775, 1, &z), EINVAL);
    CHECK_EQ_INT(zones_plan_mkdir(&sc, &lk, &par, "x", NULL, 0775, 1, &z), EINVAL);
    CHECK_EQ_INT(zones_plan_mkdir(&sc, &lk, &par, "x", &A, 0775, 1, NULL), EINVAL);
    par.idx = 99;                                                /* a resolver result gone stale */
    CHECK_EQ_INT(zones_plan_mkdir(&sc, &lk, &par, "x", &A, 0775, 1, &z), EINVAL);
    zone_region_t reg;
    CHECK_EQ_INT(zones_find_region(NULL, &sc.places[0], &reg), EINVAL);
    CHECK_EQ_INT(zones_find_region(&sc, NULL, &reg), EINVAL);
    CHECK_EQ_INT(zones_find_region(&sc, &sc.places[0], NULL), EINVAL);
    uint32_t id;
    CHECK_EQ_INT(zones_check_rmdir(NULL, &lk, &par, &A, &id), EINVAL);
    CHECK_EQ_INT(zones_check_rmdir(&sc, &lk, NULL, &A, &id), EINVAL);
    CHECK_EQ_INT(zones_check_rmdir(&sc, &lk, &par, NULL, &id), EINVAL);
    CHECK_EQ_INT(zones_check_rmdir(&sc, &lk, &par, &A, NULL), EINVAL);
}

/* ---- the region itself ------------------------------------------------------------------ */

static zone_region_t reg;

static int region(void) {
    return zones_find_region(&sc, &sc.places[0], &reg);          /* places[0] is the bench */
}

static void test_region_shapes(void) {
    build();
    sc.n_places = 1;                                             /* the bench alone */
    sc.n_objects = 0;
    CHECK_EQ_INT(region(), 0);
    CHECK_NEAR(reg.cx, 0.31, 1e-9);                              /* an empty surface: all of it */
    CHECK_NEAR(reg.cy, 0.0, 1e-9);
    CHECK_NEAR(reg.w, 1.02, 1e-9);
    CHECK_NEAR(reg.d, 1.4, 1e-9);

    add_obj(60, P_BENCH, "box", SHAPE_BOX, 0.2, 0.2, 0.31, 0.0);          /* in the middle */
    CHECK_EQ_INT(region(), 0);                                   /* top and bottom strips tie: */
    CHECK_NEAR(reg.w, 1.02, 1e-9);                               /* the lowest y wins */
    CHECK_NEAR(reg.d, 0.6, 1e-9);
    CHECK_NEAR(reg.cy, -0.4, 1e-9);
    sc.n_objects = 0;

    add_obj(61, P_BENCH, "cyl", SHAPE_CYLINDER, 0.1, 0.0, 0.31, 0.0);     /* r = 0.1 */
    CHECK_EQ_INT(region(), 0);
    CHECK_NEAR(reg.d, 0.6, 1e-9);
    sc.n_objects = 0;
    add_obj(62, P_BENCH, "ball", SHAPE_SPHERE, 0.1, 0.0, 0.31, 0.0);
    CHECK_EQ_INT(region(), 0);
    CHECK_NEAR(reg.d, 0.6, 1e-9);

    sc.objects[0].state = ST_LOST;                               /* lost: not on the surface */
    CHECK_EQ_INT(region(), 0);
    CHECK_NEAR(reg.d, 1.4, 1e-9);
    sc.objects[0].state = ST_RESTING;
    sc.objects[0].parent_id = 0;                                 /* held by the gripper */
    CHECK_EQ_INT(region(), 0);
    CHECK_NEAR(reg.d, 1.4, 1e-9);
    sc.objects[0].parent_id = P_SHELF;                           /* on another place */
    CHECK_EQ_INT(region(), 0);
    CHECK_NEAR(reg.d, 1.4, 1e-9);
    sc.objects[0].parent_id = P_BENCH;
    sc.objects[0].pose.p[0] = 5.0;                               /* far off the surface */
    CHECK_EQ_INT(region(), 0);
    CHECK_NEAR(reg.d, 1.4, 1e-9);
    sc.objects[0].pose.p[0] = -0.2;                              /* half over the left edge */
    CHECK_EQ_INT(region(), 0);                                   /* edge strip: 0.0 to 0.82 wide */
    CHECK_NEAR(reg.w, 0.92, 1e-9);                               /* the part past 0.1 */
    CHECK_NEAR(reg.d, 1.4, 1e-9);
    sc.objects[0].pose.p[0] = NAN;                               /* unknown: blocked, not free */
    CHECK_EQ_INT(region(), ENOSPC);
}

static void test_region_limits(void) {
    build();
    sc.n_places = 1;
    sc.n_objects = 0;
    zone(40, P_BENCH, "slab", 0.305, 0.0, 1.01, 1.4);            /* covers -0.2 to 0.81 */
    CHECK_EQ_INT(region(), ENOSPC);                              /* 1 cm left: too thin */
    sc.places[1].extent[0] = 0.99;                               /* 3 cm left */
    sc.places[1].pose.p[0] = 0.295;
    CHECK_EQ_INT(region(), 0);
    CHECK_NEAR(reg.w, 0.03, 1e-9);
    sc.n_places = 1;
    sc.places[0].extent[0] = NAN;
    CHECK_EQ_INT(region(), ENOSPC);
    sc.places[0].extent[0] = 1.02;
    sc.places[0].pose.p[1] = INFINITY;
    CHECK_EQ_INT(region(), ENOSPC);
    sc.places[0].pose.p[1] = 0.0;
    sc.places[0].extent[0] = -1.0;
    CHECK_EQ_INT(region(), ENOSPC);
    sc.places[0].extent[0] = 0.01;                               /* smaller than the least object */
    CHECK_EQ_INT(region(), ENOSPC);
}

/* A seeded generator: the same scenes on every machine. */
static uint32_t rng_state = 12345u;
static double rnd(double lo, double hi) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return lo + (hi - lo) * ((double)(rng_state >> 8) / 16777216.0);
}

/* 1 if the rectangle overlaps r (touching is not overlap). */
static int overlaps(double x0, double x1, double y0, double y1, const double *r) {
    return x0 < r[1] - 1e-9 && x1 > r[0] + 1e-9 && y0 < r[3] - 1e-9 && y1 > r[2] + 1e-9;
}

/* The slow, independent answer: try every rectangle whose edges sit on a box or obstacle edge. */
static double oracle(const double *box, const double (*obs)[4], int n) {
    double xs[16], ys[16], best = 0.0;
    int nx = 0, ny = 0;
    xs[nx++] = box[0]; xs[nx++] = box[1]; ys[ny++] = box[2]; ys[ny++] = box[3];
    for (int i = 0; i < n; i++) {
        xs[nx++] = fmin(fmax(obs[i][0], box[0]), box[1]);
        xs[nx++] = fmin(fmax(obs[i][1], box[0]), box[1]);
        ys[ny++] = fmin(fmax(obs[i][2], box[2]), box[3]);
        ys[ny++] = fmin(fmax(obs[i][3], box[2]), box[3]);
    }
    for (int a = 0; a < nx; a++) for (int b = 0; b < nx; b++) {
        for (int c = 0; c < ny; c++) for (int d = 0; d < ny; d++) {
            double w = xs[b] - xs[a], h = ys[d] - ys[c];
            int free_ = w >= WFS_OBJ_MIN_M && h >= WFS_OBJ_MIN_M;
            for (int i = 0; free_ && i < n; i++) {
                free_ = !overlaps(xs[a], xs[b], ys[c], ys[d], obs[i]);
            }
            if (free_ && w * h > best) {
                best = w * h;
            }
        }
    }
    return best;
}

static void test_region_against_oracle(void) {
    double box[4] = { -0.2, 0.82, -0.7, 0.7 };
    int found = 0, refused = 0;

    for (int round = 0; round < 300; round++) {
        double obs[6][4];
        int n = 1 + (int)rnd(0, 4.99);
        build();
        sc.n_places = 1;
        sc.n_objects = 0;
        for (int i = 0; i < n; i++) {               /* centre anywhere near the bench, any size */
            double cx = rnd(-0.3, 0.92), cy = rnd(-0.8, 0.8);
            double hx = rnd(0.01, 0.35), hy = rnd(0.01, 0.5);
            obs[i][0] = cx - hx; obs[i][1] = cx + hx; obs[i][2] = cy - hy; obs[i][3] = cy + hy;
            if (i % 2 == 0) {
                zone((uint32_t)(40 + i), P_BENCH, "z", cx, cy, 2 * hx, 2 * hy);
            } else {
                add_obj((uint32_t)(70 + i), P_BENCH, "o", SHAPE_BOX, 2 * hx, 2 * hy, cx, cy);
            }
        }
        if (round % 10 < 2) {              /* now and then: nothing left, or only a 1 cm sliver */
            double edge = round % 10 == 0 ? 0.82 : 0.81;          /* right edge of the cover */
            obs[n][0] = -0.2; obs[n][1] = edge; obs[n][2] = -0.7; obs[n][3] = 0.7;
            zone((uint32_t)(60 + n), P_BENCH, "cover", 0.5 * (edge - 0.2), 0.0, edge + 0.2, 1.4);
            n++;
        }
        double want = oracle(box, (const double (*)[4])obs, n);
        int rc = region();
        if (want == 0.0) {
            CHECK_EQ_INT(rc, ENOSPC);
            refused++;
            continue;
        }
        found++;
        CHECK_EQ_INT(rc, 0);
        if (rc != 0) {
            continue;
        }
        double r[4] = { reg.cx - 0.5 * reg.w, reg.cx + 0.5 * reg.w,
                        reg.cy - 0.5 * reg.d, reg.cy + 0.5 * reg.d };
        int clash = 0;
        for (int i = 0; i < n; i++) {
            clash |= overlaps(r[0], r[1], r[2], r[3], obs[i]);
        }
        CHECK_EQ_INT(clash, 0);                                  /* really free */
        CHECK(r[0] >= box[0] - 1e-9 && r[1] <= box[1] + 1e-9);   /* and on the surface */
        CHECK(r[2] >= box[2] - 1e-9 && r[3] <= box[3] + 1e-9);
        CHECK_NEAR(reg.w * reg.d, want, 1e-9);                   /* and the largest */
    }
    CHECK(found > 100 && refused > 5);                           /* the scenes were not trivial */
}

/* ---- rmdir ------------------------------------------------------------------------------ */

static void build_rmdir(void) {
    build();
    zone(Z_FULL, P_BENCH, "full", 0.0, 0.0, 0.1, 0.1);
    add_obj(O_IN_FULL, Z_FULL, "thing", SHAPE_BOX, 0.02, 0.02, 0.0, 0.0);
    zone(Z_NEST, P_BENCH, "nest", 0.1, 0.0, 0.1, 0.1);
    zone(Z_SUB, Z_NEST, "sub", 0.1, 0.0, 0.05, 0.05);
    zone(Z_LINKED, P_BENCH, "linked", 0.2, 0.0, 0.1, 0.1);
    zone(Z_GHOST, P_BENCH, "ghosted", 0.3, 0.0, 0.1, 0.1);
    add_obj(O_LOST_IN_GHOST, Z_GHOST, "lost-thing", SHAPE_BOX, 0.02, 0.02, 0.3, 0.0)->state =
        ST_LOST;
    zone(Z_EMPTY, P_BENCH, "empty", 0.4, 0.0, 0.1, 0.1);
    zone(Z_BY_B, P_STICKY, "bees", 2.0, 0.0, 0.5, 0.5)->uid = 1002;
    wfs_resolved_t par;
    char leaf[WFS_NAME_LEN];
    int idx;
    resolve_split(&sc, "/world/bench/linked/ln", NULL, &par, leaf, sizeof leaf);
    links_create(&sc, &lk, &par, leaf, "/world/bench/linked/ln", "/world/bench/gear", &A, &idx);
}

static uint32_t zid;

static int rmd(const char *path, const wfs_cred_t *c) {
    wfs_resolved_t n;
    int rc = resolve_path(&sc, path, c, &n);
    zid = 0xDEAD;
    return rc != 0 ? rc : zones_check_rmdir(&sc, &lk, &n, c, &zid);
}

static void test_rmdir(void) {                                   /* FS-27, FS-28, FS-29 */
    build_rmdir();
    CHECK_EQ_INT(rmd("/world/bench/empty", &A), 0);              /* FS-27 */
    CHECK_EQ_INT(zid, Z_EMPTY);
    CHECK_EQ_INT(rmd("/world/bench/empty", &B), 0);              /* w on the bench is enough */
    CHECK_EQ_INT(rmd("/world/bench/empty", &OP), 0);
    CHECK_EQ_INT(rmd("/world/bench/ghosted", &A), 0);            /* only a lost object: empty */
    CHECK_EQ_INT(zid, Z_GHOST);
    CHECK_EQ_INT(rmd("/world/bench/full", &A), ENOTEMPTY);       /* FS-28: an object */
    CHECK_EQ_INT(zid, 0);
    CHECK_EQ_INT(rmd("/world/bench/nest", &A), ENOTEMPTY);       /* a zone */
    CHECK_EQ_INT(rmd("/world/bench/nest/sub", &A), 0);           /* the inner one is empty */
    CHECK_EQ_INT(rmd("/world/bench/linked", &A), ENOTEMPTY);     /* a user link */
    CHECK_EQ_INT(rmd("/world/bench/empty", &C), EACCES);         /* no w on the bench */
    CHECK_EQ_INT(zid, 0);
    CHECK_EQ_INT(rmd("/world/bench/full", &C), EACCES);          /* permission before content */
    CHECK_EQ_INT(rmd("/world/sticky/bees", &C), EACCES);         /* sticky: not its owner */
    CHECK_EQ_INT(rmd("/world/sticky/bees", &B), 0);              /* its owner */
    CHECK_EQ_INT(rmd("/world/sticky/bees", &A), 0);              /* the place's owner */
    CHECK_EQ_INT(rmd("/world/sticky/bees", &OP), 0);             /* an operator */
}

static void test_rmdir_never(void) {                             /* FS-29 and D-96 */
    build_rmdir();
    CHECK_EQ_INT(rmd("/world/shelf", &A), EPERM);                /* a configured place */
    CHECK_EQ_INT(rmd("/world/shelf/upper", &A), EPERM);
    CHECK_EQ_INT(rmd("/world/bench", &A), EPERM);
    CHECK_EQ_INT(rmd("/world/tote", &A), EPERM);                 /* a container place */
    CHECK_EQ_INT(rmd("/world/bench/gear", &A), EPERM);           /* an object (D-116) */
    CHECK_EQ_INT(rmd("/world/bench/gear", &OP), EPERM);
    CHECK_EQ_INT(rmd("/world", &A), EPERM);
    CHECK_EQ_INT(rmd("/world/lost+found", &A), EPERM);
    CHECK_EQ_INT(rmd("/world/.wfs", &A), EPERM);
    CHECK_EQ_INT(rmd("/world/by-class", &A), EPERM);             /* the view directory itself */
    CHECK_EQ_INT(rmd("/world/by-color", &A), EPERM);
    CHECK_EQ_INT(rmd("/world/by-class/thing", &A), EROFS);       /* below a view */
    CHECK_EQ_INT(rmd("/world/by-class/thing/gear", &A), EROFS);
    CHECK_EQ_INT(rmd("/world/bench/gear/.pos", &A), ENOTDIR);    /* a file */
    CHECK_EQ_INT(rmd("/world/.wfs/status", &A), ENOTDIR);
    CHECK_EQ_INT(rmd("/world/bench/nothing", &A), ENOENT);
    CHECK_EQ_INT(zid, 0xDEAD);                                   /* never reached the check */
    wfs_resolved_t n;
    resolve_path(&sc, "/world/bench/empty", NULL, &n);
    sc.places[n.idx].parent_id = 0;                              /* a "zone" with no surface */
    CHECK_EQ_INT(zones_check_rmdir(&sc, &lk, &n, &A, &zid), EPERM);
    n.idx = 99;
    CHECK_EQ_INT(zones_check_rmdir(&sc, &lk, &n, &A, &zid), EINVAL);
    resolve_path(&sc, "/world/bench/full", NULL, &n);
    CHECK_EQ_INT(zones_check_rmdir(&sc, NULL, &n, &A, &zid), ENOTEMPTY);   /* no link table */
}

int main(void) {
    test_create();
    test_regions_in_turn();
    test_nested_and_nowhere();
    test_refused();
    test_args();
    test_region_shapes();
    test_region_limits();
    test_region_against_oracle();
    test_rmdir();
    test_rmdir_never();
    return UT_DONE();
}
