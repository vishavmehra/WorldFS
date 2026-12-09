/* tests/unit/ref_world.h -- a small standard world for contract tests that ask the real referee:
 * shelf (0.30, 0.20, 0.40) 0.40 x 0.30; orders/1042 tote at (0.20, -0.30, 0.30), opening
 * 0.30 x 0.20, depth 0.10; a gear 6 x 6 x 4 cm, 0.2 kg, on the shelf. The same numbers as
 * test_referee_allow.c, where the gear going into the tote is approved. Metres, base frame.
 * Include after "../../qnx/referee/checks.h" and "ut.h". Not a test by itself. */
#ifndef WFS_REF_WORLD_H
#define WFS_REF_WORLD_H

#include <stdio.h>
#include <string.h>

#define RW_SEC    1000000000ULL
#define RW_NOW_NS (100ULL * RW_SEC)

enum { RW_SHELF = 1, RW_ORDERS, RW_TOTE };
enum { RW_GEAR = 10 };

static wfs_scene_t rw_sc;
static placement_grid_t rw_grid;
static wfs_rules_t rw_rules;
static referee_request_t rw_rq;
static referee_verdict_t rw_v;

static inline wfs_place_t *rw_add_place(uint32_t id, uint32_t parent, const char *name,
                                        double x, double y, double z, double w, double d) {
    wfs_place_t *p = &rw_sc.places[rw_sc.n_places++];
    memset(p, 0, sizeof *p);
    p->id = id;
    p->parent_id = parent;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pose.p[0] = x; p->pose.p[1] = y; p->pose.p[2] = z; p->pose.q[0] = 1.0;
    p->extent[0] = w; p->extent[1] = d;
    p->uid = 1001; p->gid = 100; p->mode = 0775;
    return p;
}

/* Frame stamped a tenth of a second before RW_NOW_NS, gear seen a fifth of a second before. */
static inline void rw_world(void) {
    memset(&rw_sc, 0, sizeof rw_sc);
    memset(&rw_rules, 0, sizeof rw_rules);
    rw_sc.version = WFS_SCENE_VERSION;
    rw_sc.t_frame_ns = RW_NOW_NS - RW_SEC / 10;
    rw_add_place(RW_SHELF, 0, "shelf", 0.30, 0.20, 0.40, 0.40, 0.30);
    rw_add_place(RW_ORDERS, 0, "orders", 0.20, -0.30, 0.30, 0.60, 0.40);
    wfs_place_t *t = rw_add_place(RW_TOTE, RW_ORDERS, "1042", 0.20, -0.30, 0.30, 0.30, 0.20);
    t->is_container = 1;
    t->opening[0] = 0.30; t->opening[1] = 0.20; t->opening[2] = 0.10;
    t->load_limit_kg = 2.0;
    wfs_object_t *o = &rw_sc.objects[rw_sc.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = RW_GEAR;
    o->parent_id = RW_SHELF;
    snprintf(o->name, sizeof o->name, "gear");
    snprintf(o->cls, sizeof o->cls, "gear");
    o->shape = SHAPE_BOX;
    o->size[0] = 0.06; o->size[1] = 0.06; o->size[2] = 0.04;
    o->pose.p[0] = 0.30; o->pose.p[1] = 0.20; o->pose.p[2] = 0.42; o->pose.q[0] = 1.0;
    o->pos_var = 1e-6;
    o->mass_kg = 0.2;
    o->mass_src = MASS_MEASURED;
    o->confidence = 0.9f;
    o->state = ST_RESTING;
    o->uid = 1001; o->gid = 100; o->mode = 0775;
    o->t_first_ns = o->t_seen_ns = RW_NOW_NS - RW_SEC / 5;
}

/* Judge "mv gear into the tote" at time now_ns, in mode act, for a caller with these
 * credentials (as they would arrive in the message), with the stop latch as given. */
static inline int rw_judge_move(uint32_t uid, uint32_t gid, uint32_t ngroups,
                                const uint32_t *groups, uint32_t stopped, uint64_t now_ns) {
    memset(&rw_rq, 0, sizeof rw_rq);
    rw_rq.msg.object_id = RW_GEAR;
    rw_rq.msg.dst_id = RW_TOTE;
    rw_rq.msg.uid = uid;
    rw_rq.msg.gid = gid;
    rw_rq.msg.ngroups = ngroups;
    for (uint32_t i = 0; i < ngroups && i < WFS_IPC_MAX_GROUPS; i++) {
        rw_rq.msg.groups[i] = groups[i];
    }
    rw_rq.world.act = 1;
    rw_rq.world.stopped = stopped;
    return referee_judge(&rw_sc, &rw_rq, now_ns, &rw_rules, &rw_grid, &rw_v);
}

#endif /* WFS_REF_WORLD_H */
