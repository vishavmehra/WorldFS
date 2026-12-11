// SOURCES: qnx/tree/ctx.c qnx/tree/control.c qnx/tree/stream.c qnx/tree/tl_log.c qnx/tree/tl_adapter.c qnx/tree/tl_queue.c qnx/tree/tl_path.c qnx/tree/control_logic.c qnx/tree/queue_logic.c qnx/tree/events.c qnx/tree/audit.c qnx/tree/links.c qnx/tree/locks.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/tree/views_logic.c qnx/common/logring.c qnx/ctrl/timing.c qnx/eyes/sanitize.c qnx/eyes/color.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c qnx/tree/tl_props.c qnx/tree/props_obj.c qnx/tree/props_place.c qnx/tree/tl_lock.c qnx/tree/audit_seal.c qnx/tree/audit_chain.c qnx/tree/sha256.c
/* wfs-tree's scene events: the hook in stream.c turns what scene_diff.h finds into the lines of
 * .wfs/events (filesystem-spec 6.2): appear, vanish, nudged, moved, state. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/tree/tree_ctx.h"
#include "../../qnx/tree/tl_log.h"
#include "../../qnx/eyes/thumb_shm.h"

/* ---- stubs for the glue --------------------------------------------------------------- */

#define MS 1000000ull
static uint64_t mono = 10000 * MS;

uint64_t tree_now_ns(void) { return 1765000000ULL * 1000000000ULL; }
uint64_t tree_mono_ns(void) { return mono; }
int tree_stop_latched(const tree_ctx_t *c) { (void)c; return 0; }
uint64_t tree_stop_wall_ns(const tree_ctx_t *c) { (void)c; return 0; }

int tree_civil_of(uint64_t t_ns, wfs_civil_t *c, uint32_t *ms_of_day) {
    (void)t_ns;
    memset(c, 0, sizeof *c);
    c->year = 2026; c->mon = 12; c->day = 10; c->hour = 10; c->min = 40; c->sec = 12;
    *ms_of_day = (10 * 3600 + 40 * 60 + 12) * 1000u;
    return 0;
}

int tree_user_name(uint32_t uid, char *buf, size_t cap) {
    (void)uid; (void)buf; (void)cap;
    return -1;
}

int tree_send(int coid, const void *msg, size_t n, void *rep, size_t rep_cap) {
    (void)coid; (void)msg; (void)n;
    memset(rep, 0, rep_cap);
    return 0;
}

int tree_send_rules(int coid, const wfs_msg_rules_reload_req_t *hdr, const char *text, size_t len,
                    wfs_msg_rules_reload_reply_t *rep) {
    (void)coid; (void)hdr; (void)text; (void)len;
    memset(rep, 0, sizeof *rep);
    return 0;
}

int tree_move(tree_ctx_t *c, const tl_cred_t *cr, const tree_move_req_t *req) {
    (void)c; (void)cr; (void)req;
    return 0;
}

static void on_reply(int rcvid, tree_open_t *op, const char *data, size_t n, void *arg) {
    (void)rcvid; (void)op; (void)data; (void)n; (void)arg;
}

/* ---- a small world --------------------------------------------------------------------- */

static wfs_scene_t scene;
static wfs_timing_t timing;
static tree_ctx_t ctx;
static uint32_t cursor;

static void place(uint32_t id, const char *name) {
    wfs_place_t *p = &scene.places[scene.n_places++];
    p->id = id;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->mode = 0775;
}

static wfs_object_t *obj(uint32_t id, uint32_t parent, const char *name, double x) {
    wfs_object_t *o = &scene.objects[scene.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->parent_id = parent;
    o->state = ST_RESTING;
    o->pose.p[0] = x;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", name);
    o->mode = 0775;
    return o;
}

static void setup(void) {
    memset(&scene, 0, sizeof scene);
    scene.version = WFS_SCENE_VERSION;
    place(1, "shelf");
    place(2, "orders");
    obj(20, 1, "gear", 0.30);
    timing_init(&timing, 1000);
    tree_ctx_init(&ctx);
    pthread_mutex_init(&ctx.lock, NULL);
    pthread_cond_init(&ctx.cv, NULL);
    pthread_mutex_init(&ctx.audit_lock, NULL);
    ctx.scene = &scene;
    ctx.timing = &timing;
    snprintf(ctx.audit_path, sizeof ctx.audit_path, "build/test_tree_scene_events.log");
    cursor = 0;
    scene.t_frame_ns = 0;                      /* a stale look: the scene diff starts afresh */
    (void)tree_stream_scan(&ctx, on_reply, NULL);
}

/* the scene is fresh from here on; run ms milliseconds of 50 ms timer passes */
static void run(int ms) {
    for (int t = 0; t < ms; t += 50) {
        mono += 50 * MS;
        scene.t_frame_ns = mono;
        (void)tree_stream_scan(&ctx, on_reply, NULL);
    }
}

static const char *events(void) {
    static char buf[WFS_TREE_VAL_MAX];
    tl_node_t n;
    memset(&n, 0, sizeof n);
    n.kind = TK_CTRL_FILE;
    n.sel = TC_EVENTS;
    size_t k = tree_control_render(&ctx, &n, 1001, &cursor, buf, sizeof buf - 1);
    buf[k] = '\0';
    return buf;
}

static void test_quiet_world(void) {
    setup();
    run(1000);
    CHECK_STR_EQ(events(), "");
}

static void test_appear_and_vanish(void) {
    setup();
    run(500);
    obj(21, 1, "bolt", 0.40);
    run(400);
    CHECK_STR_EQ(events(), "10:40:12.000 appear shelf/bolt\n");
    scene.n_objects--;                         /* the bolt is gone */
    run(400);
    CHECK_STR_EQ(events(), "10:40:12.000 vanish shelf/bolt\n");
}

static void test_nudge_and_state(void) {
    setup();
    run(500);
    scene.objects[0].state = ST_MOVING;
    scene.objects[0].pose.p[0] += 0.04;
    run(500);
    scene.objects[0].state = ST_RESTING;
    run(500);
    const char *ev = events();
    CHECK(strstr(ev, "10:40:12.000 state shelf/gear moving\n") != NULL);
    CHECK(strstr(ev, "10:40:12.000 nudged shelf/gear 0.04 m\n") != NULL);
    CHECK(strstr(ev, "10:40:12.000 state shelf/gear visible\n") != NULL);
}

static void test_moved_under_other_parent(void) {
    setup();
    run(500);
    scene.objects[0].state = ST_MOVING;
    scene.objects[0].parent_id = 2;
    scene.objects[0].pose.p[0] = 0.8;
    run(500);
    scene.objects[0].state = ST_RESTING;
    run(500);
    CHECK(strstr(events(), "10:40:12.000 moved shelf/gear -> orders\n") != NULL);
}

static void test_stale_scene_says_nothing(void) {
    setup();
    run(500);
    scene.n_objects = 0;                       /* the camera died with an empty block */
    mono += 3000 * MS;                         /* and the frame is old: 3 s */
    (void)tree_stream_scan(&ctx, on_reply, NULL);
    CHECK_STR_EQ(events(), "");
    run(500);                                  /* fresh again, empty: a new baseline, no vanish */
    CHECK_STR_EQ(events(), "");
    scene.version = WFS_SCENE_VERSION + 1;     /* another layout: nothing either */
    run(500);
    CHECK_STR_EQ(events(), "");
}

int main(void) {
    test_quiet_world();
    test_appear_and_vanish();
    test_nudge_and_state();
    test_moved_under_other_parent();
    test_stale_scene_says_nothing();
    return UT_DONE();
}
