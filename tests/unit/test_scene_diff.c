// SOURCES:
/* qnx/scene/scene_diff.h: appear, vanish, state, nudged and moved from two looks at the scene. */
#include <stdlib.h>
#include "ut.h"
#include "../../qnx/scene/scene_diff.h"

#define MS 1000000ull

static scene_diff_t sd;
static wfs_scene_t sc;
static sdiff_event_t ev[SDIFF_EVENTS_MAX];
static uint64_t now;

static void place(uint32_t id, uint32_t parent, const char *name) {
    wfs_place_t *p = &sc.places[sc.n_places++];
    memset(p, 0, sizeof *p);
    p->id = id; p->parent_id = parent;
    snprintf(p->name, sizeof p->name, "%s", name);
}

static wfs_object_t *obj(uint32_t id, uint32_t parent, const char *name, double x, double y) {
    wfs_object_t *o = &sc.objects[sc.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id; o->parent_id = parent; o->state = ST_RESTING;
    snprintf(o->name, sizeof o->name, "%s", name);
    o->pose.p[0] = x; o->pose.p[1] = y; o->pose.p[2] = 0.05;
    return o;
}

static wfs_object_t *get(uint32_t id) {
    for (uint32_t i = 0; i < sc.n_objects; i++) if (sc.objects[i].id == id) return &sc.objects[i];
    return NULL;
}

static void drop(uint32_t id) {
    for (uint32_t i = 0; i < sc.n_objects; i++) {
        if (sc.objects[i].id == id) {
            sc.objects[i] = sc.objects[--sc.n_objects];
            return;
        }
    }
}

/* run the step every 50 ms for ms milliseconds; return the events of the whole span in out */
static int run(int ms, sdiff_event_t *out, int cap) {
    int n = 0;
    for (int t = 0; t < ms; t += 50) {
        now += 50 * MS;
        int k = sdiff_step(&sd, &sc, now, ev, SDIFF_EVENTS_MAX);
        for (int i = 0; i < k && n < cap; i++) out[n++] = ev[i];
    }
    return n;
}

static void world(void) {
    memset(&sc, 0, sizeof sc);
    sdiff_reset(&sd);
    now = 1000 * MS;
    place(1, 0, "shelf");
    place(2, 0, "bench");
    place(3, 2, "tote");
    obj(10, 1, "gear", 0.30, 0.10);
    obj(11, 1, "cup", 0.40, 0.10);
}

static void test_baseline_is_quiet(void) {
    sdiff_event_t out[16];
    world();
    CHECK_EQ_INT(run(1000, out, 16), 0);
}

static void test_appear_after_confirm(void) {
    sdiff_event_t out[16];
    world();
    run(500, out, 16);
    obj(12, 1, "bolt", 0.5, 0.1);
    int n = run(60, out, 16);                     /* one look: not yet */
    CHECK_EQ_INT(n, 0);
    n = run(300, out, 16);
    CHECK_EQ_INT(n, 1);
    CHECK_EQ_INT(out[0].kind, SDIFF_APPEAR);
    CHECK_STR_EQ(out[0].path, "shelf/bolt");
    CHECK_EQ_INT(run(1000, out, 16), 0);          /* said once */
}

static void test_glitch_is_not_announced(void) {
    sdiff_event_t out[16];
    world();
    run(500, out, 16);
    obj(12, 1, "ghost", 0.5, 0.1);
    run(50, out, 16);
    drop(12);
    CHECK_EQ_INT(run(1000, out, 16), 0);          /* never appeared, so it never vanishes */
}

static void test_vanish(void) {
    sdiff_event_t out[16];
    world();
    run(500, out, 16);
    drop(11);
    int n = run(400, out, 16);
    CHECK_EQ_INT(n, 1);
    CHECK_EQ_INT(out[0].kind, SDIFF_VANISH);
    CHECK_STR_EQ(out[0].path, "shelf/cup");
    CHECK_EQ_INT(run(1000, out, 16), 0);
}

static void test_flicker_is_not_a_vanish(void) {
    sdiff_event_t out[16];
    world();
    run(500, out, 16);
    wfs_object_t saved = *get(11);
    drop(11);
    run(50, out, 16);                              /* gone for one look */
    sc.objects[sc.n_objects++] = saved;
    CHECK_EQ_INT(run(1000, out, 16), 0);
}

static void test_nudged_same_parent(void) {
    sdiff_event_t out[16];
    world();
    run(500, out, 16);
    wfs_object_t *g = get(10);
    g->state = ST_MOVING;
    g->pose.p[0] += 0.08;
    run(500, out, 16);
    g->state = ST_RESTING;
    int n = run(500, out, 16), nud = 0;
    for (int i = 0; i < n; i++) {
        if (out[i].kind == SDIFF_NUDGED) {
            nud++;
            CHECK_STR_EQ(out[i].path, "shelf/gear");
            CHECK_NEAR(out[i].dist_m, 0.08, 1e-9);
        }
    }
    CHECK_EQ_INT(nud, 1);
}

static void test_small_shift_is_not_nudged(void) {
    sdiff_event_t out[16];
    world();
    run(500, out, 16);
    wfs_object_t *g = get(10);
    g->state = ST_MOVING;
    g->pose.p[0] += 0.004;                         /* under WFS_MOVE_THRESH_M */
    run(100, out, 16);
    g->state = ST_RESTING;
    int n = run(500, out, 16);
    for (int i = 0; i < n; i++) CHECK(out[i].kind != SDIFF_NUDGED && out[i].kind != SDIFF_MOVED);
}

static void test_moved_other_parent(void) {
    sdiff_event_t out[16];
    world();
    run(500, out, 16);
    wfs_object_t *g = get(10);
    g->state = ST_MOVING;
    g->parent_id = 3;                              /* into the tote, by a hand */
    g->pose.p[0] = 0.6;
    run(500, out, 16);
    g->state = ST_RESTING;
    int n = run(500, out, 16), mv = 0;
    for (int i = 0; i < n; i++) {
        if (out[i].kind == SDIFF_MOVED) {
            mv++;
            CHECK_STR_EQ(out[i].path, "shelf/gear");
            CHECK_STR_EQ(out[i].to_path, "bench/tote/gear");
        }
    }
    CHECK_EQ_INT(mv, 1);
}

static void test_arm_job_is_not_nudged(void) {
    sdiff_event_t out[16];
    world();
    run(500, out, 16);
    wfs_object_t *g = get(10);
    g->state = ST_HELD;
    g->pose.p[0] = 0.7;
    run(1000, out, 16);
    g->state = ST_MOVING;
    g->parent_id = 3;
    run(500, out, 16);
    g->state = ST_RESTING;
    int n = run(1000, out, 16);
    for (int i = 0; i < n; i++) CHECK(out[i].kind != SDIFF_NUDGED && out[i].kind != SDIFF_MOVED);
    /* and the next nudge after the job is still seen against the new resting place */
    g->state = ST_MOVING;
    g->pose.p[1] += 0.05;
    run(500, out, 16);
    g->state = ST_RESTING;
    n = run(500, out, 16);
    int nud = 0;
    for (int i = 0; i < n; i++) {
        if (out[i].kind != SDIFF_NUDGED) continue;
        nud++;
        CHECK_STR_EQ(out[i].path, "bench/tote/gear");
    }
    CHECK_EQ_INT(nud, 1);
}

static void test_state_events_debounced(void) {
    sdiff_event_t out[16];
    world();
    run(500, out, 16);
    wfs_object_t *c = get(11);
    c->state = ST_OCCLUDED;                        /* the arm's shadow for 200 ms */
    CHECK_EQ_INT(run(200, out, 16), 0);
    c->state = ST_RESTING;
    CHECK_EQ_INT(run(1000, out, 16), 0);
    c->state = ST_LOST;                            /* and now for good */
    int n = run(600, out, 16);
    CHECK_EQ_INT(n, 1);
    CHECK_EQ_INT(out[0].kind, SDIFF_STATE);
    CHECK_EQ_INT(out[0].state, ST_LOST);
    CHECK_STR_EQ(out[0].path, "shelf/cup");
}

static void test_reset_is_a_new_baseline(void) {
    sdiff_event_t out[16];
    world();
    run(500, out, 16);
    sdiff_reset(&sd);                              /* the scene was stale or restarted */
    drop(10); drop(11);
    obj(20, 1, "lid", 0.2, 0.2);
    CHECK_EQ_INT(run(1000, out, 16), 0);           /* no vanish for the old two, no appear */
}

static void test_event_cap_loses_nothing(void) {
    sdiff_event_t out[64];
    world();
    run(500, out, 64);
    for (int i = 0; i < 20; i++) {
        char nm[16];
        snprintf(nm, sizeof nm, "p%d", i);
        obj(100 + i, 1, nm, 0.1 + 0.01 * i, 0.3);
    }
    int n = 0;
    for (int t = 0; t < 2000; t += 50) {
        now += 50 * MS;
        n += sdiff_step(&sd, &sc, now, ev, 4);     /* a small cap */
    }
    CHECK_EQ_INT(n, 20);
}

int main(void) {
    test_baseline_is_quiet();
    test_appear_after_confirm();
    test_glitch_is_not_announced();
    test_vanish();
    test_flicker_is_not_a_vanish();
    test_nudged_same_parent();
    test_small_shift_is_not_nudged();
    test_moved_other_parent();
    test_arm_job_is_not_nudged();
    test_state_events_debounced();
    test_reset_is_a_new_baseline();
    test_event_cap_loses_nothing();
    return UT_DONE();
}
