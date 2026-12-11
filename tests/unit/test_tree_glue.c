// SOURCES: qnx/tree/ctx.c qnx/tree/control.c qnx/tree/stream.c qnx/tree/tl_log.c qnx/tree/tl_adapter.c qnx/tree/tl_queue.c qnx/tree/tl_path.c qnx/tree/control_logic.c qnx/tree/queue_logic.c qnx/tree/events.c qnx/tree/audit.c qnx/tree/links.c qnx/tree/locks.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/tree/views_logic.c qnx/common/logring.c qnx/ctrl/timing.c qnx/eyes/sanitize.c qnx/eyes/color.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c qnx/tree/tl_props.c qnx/tree/props_obj.c qnx/tree/props_place.c qnx/tree/tl_lock.c qnx/tree/tl_propset.c qnx/tree/props_set.c qnx/tree/tl_zone.c qnx/tree/zones.c qnx/tree/audit_seal.c qnx/tree/audit_chain.c qnx/tree/sha256.c
/* The pure half of wfs-tree's process glue: ctx.c (snapshot, audit file, event ring, why and plan
 * of each caller), control.c (the files of .wfs: what they read and what a write does) and
 * stream.c (the clients parked on a live file). The OS calls they make (clocks, messages to other
 * processes, the move itself) are stubbed here; main.c and queue.c are the real ones. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>
#include <time.h>

#include "ut.h"
#include "../../qnx/tree/tree_ctx.h"
#include "../../qnx/tree/tl_log.h"
#include "../../qnx/eyes/thumb_shm.h"

/* ---- stubs for the glue --------------------------------------------------------------- */

static uint64_t now_ns = 1765000000ULL * 1000000000ULL;
static int estop_err, estop_sets, rules_err, rules_calls, move_calls, move_err;
static int latched;                      /* the stop latch behind the tree_stop_latched seam */
static struct { uint32_t obj, dst; int dry; char src[64], dst_path[64]; } last_move;

uint64_t tree_now_ns(void) { return now_ns; }
uint64_t tree_mono_ns(void) { return 5500000000ULL; }
int tree_stop_latched(const tree_ctx_t *c) { (void)c; return latched; }
uint64_t tree_stop_wall_ns(const tree_ctx_t *c) { (void)c; return 0; }

int tree_civil_of(uint64_t t_ns, wfs_civil_t *c, uint32_t *ms_of_day) {
    (void)t_ns;
    memset(c, 0, sizeof *c);
    c->year = 2026; c->mon = 12; c->day = 9; c->hour = 10; c->min = 41; c->sec = 7;
    *ms_of_day = (10 * 3600 + 41 * 60 + 7) * 1000u;
    return 0;
}

int tree_user_name(uint32_t uid, char *buf, size_t cap) {
    if (uid != 1001) return -1;
    snprintf(buf, cap, "vishav");
    return 0;
}

static int propset_err, propset_calls;
static wfs_msg_propset_req_t last_propset;
static int zone_err, zone_calls, zone_remove_calls;
static wfs_msg_zone_create_req_t last_zone;
static wfs_msg_zone_remove_req_t last_zone_remove;

int tree_send(int coid, const void *msg, size_t n, void *rep, size_t rep_cap) {
    (void)coid;
    if (((const wfs_msg_hdr_t *)msg)->type == WFS_MSG_PROPSET_REQ) {      /* C7: tl_propset.c */
        CHECK_EQ_INT(n, sizeof last_propset);
        CHECK(rep_cap >= sizeof(wfs_msg_status_t));
        memcpy(&last_propset, msg, sizeof last_propset);
        propset_calls++;
        wfs_msg_status_t *st = rep;
        memset(st, 0, sizeof *st);
        st->err = propset_err;
        return 0;
    }
    if (((const wfs_msg_hdr_t *)msg)->type == WFS_MSG_ZONE_CREATE) {      /* mkdir: tl_zone.c */
        CHECK_EQ_INT(n, sizeof last_zone);
        CHECK(rep_cap >= sizeof(wfs_msg_zone_reply_t));
        memcpy(&last_zone, msg, sizeof last_zone);
        zone_calls++;
        wfs_msg_zone_reply_t *zr = rep;
        memset(zr, 0, sizeof *zr);
        zr->err = zone_err;
        zr->id = zone_err == 0 ? 77 : 0;
        return 0;
    }
    if (((const wfs_msg_hdr_t *)msg)->type == WFS_MSG_ZONE_REMOVE) {      /* rmdir: tl_zone.c */
        CHECK_EQ_INT(n, sizeof last_zone_remove);
        memcpy(&last_zone_remove, msg, sizeof last_zone_remove);
        zone_remove_calls++;
        wfs_msg_status_t *zs = rep;
        memset(zs, 0, sizeof *zs);
        zs->err = zone_err;
        return 0;
    }
    const wfs_msg_estop_req_t *rq = msg;
    wfs_msg_estop_reply_t *rp = rep;
    CHECK(rep_cap >= sizeof *rp);
    if (rq->hdr.type == WFS_MSG_ESTOP) estop_sets += rq->set;
    memset(rp, 0, sizeof *rp);
    rp->err = estop_err;
    return 0;
}

int tree_send_rules(int coid, const wfs_msg_rules_reload_req_t *hdr, const char *text, size_t len,
                    wfs_msg_rules_reload_reply_t *rep) {
    (void)coid; (void)text;
    CHECK_EQ_INT(hdr->text_len, len);
    rules_calls++;
    memset(rep, 0, sizeof *rep);
    rep->err = rules_err;
    rep->error_line = rules_err ? 3 : 0;
    return 0;
}

int tree_move(tree_ctx_t *c, const tl_cred_t *cr, const tree_move_req_t *req) {
    move_calls++;
    last_move.obj = req->obj_id;
    last_move.dst = req->dst_id;
    last_move.dry = req->dry_run;
    snprintf(last_move.src, sizeof last_move.src, "%s", req->src);
    snprintf(last_move.dst_path, sizeof last_move.dst_path, "%s", req->dst);
    if (move_err) {
        tree_why_set(c, cr->uid, "It is too heavy.\n");
        return move_err;
    }
    tree_plan_set(c, cr->uid, "would succeed\nduration about 7.9 s\n");
    return 0;
}

/* ---- a small world --------------------------------------------------------------------- */

static wfs_scene_t scene;
static wfs_timing_t timing;

static tree_ctx_t ctx;
static const tl_cred_t USER = { .uid = 1001, .gid = 50, .ngroups = 1, .groups = { 50 } };
static const tl_cred_t LEAD = { .uid = 1002, .gid = 100, .ngroups = 1, .groups = { 100 } };

static void place(uint32_t id, const char *name) {
    wfs_place_t *p = &scene.places[scene.n_places++];
    p->id = id;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->uid = 1001;
    p->gid = 100;
    p->mode = 0775;
}

static void setup(void) {
    memset(&scene, 0, sizeof scene);
    scene.version = WFS_SCENE_VERSION;
    scene.t_frame_ns = 5400000000ULL;
    place(1, "shelf");
    place(2, "orders");
    place(3, "bin");
    wfs_object_t *g = &scene.objects[scene.n_objects++];
    g->id = 20;
    g->parent_id = 1;
    snprintf(g->name, sizeof g->name, "gear");
    snprintf(g->cls, sizeof g->cls, "gear");
    g->uid = 1001;
    g->gid = 100;
    g->mode = 0775;
    g->state = ST_RESTING;
    latched = 0;
    timing_init(&timing, 1000);
    tree_ctx_init(&ctx);
    pthread_mutex_init(&ctx.lock, NULL);
    pthread_cond_init(&ctx.cv, NULL);
    pthread_mutex_init(&ctx.audit_lock, NULL);
    ctx.scene = &scene;
    ctx.timing = &timing;
    snprintf(ctx.audit_path, sizeof ctx.audit_path, "build/test_tree_glue.log");
    estop_err = estop_sets = rules_err = rules_calls = move_calls = move_err = 0;
}

static tl_node_t ctl(int sel) {
    tl_node_t n;
    memset(&n, 0, sizeof n);
    n.kind = TK_CTRL_FILE;
    n.sel = (uint32_t)sel;
    return n;
}

static const char *render(int sel, const tl_cred_t *c, uint32_t *cursor) {
    static char buf[WFS_TREE_VAL_MAX];
    tl_node_t n = ctl(sel);
    size_t k = tree_control_render(&ctx, &n, c->uid, cursor, buf, sizeof buf - 1);
    buf[k] = '\0';
    return buf;
}

static int wr(int sel, const tl_cred_t *c, const char *text) {
    tl_node_t n = ctl(sel);
    return tree_control_write(&ctx, &n, c, text, strlen(text));
}

/* ---- ctx.c ----------------------------------------------------------------------------- */

static void test_ctx(void) {
    setup();
    wfs_scene_t *copy = malloc(sizeof *copy);
    CHECK_EQ_INT(tree_snapshot(&ctx, copy), 0);
    CHECK_EQ_INT(copy->n_objects, 1);
    CHECK_EQ_INT(tree_scene_stale(copy), 0);              /* 0.1 s old */
    copy->t_frame_ns = 3000000000ULL;
    CHECK_EQ_INT(tree_scene_stale(copy), 1);              /* 2.5 s old (FS-117) */
    copy->t_frame_ns = 0;
    CHECK_EQ_INT(tree_scene_stale(copy), 1);              /* never had a frame */
    scene.version = WFS_SCENE_VERSION + 1;
    CHECK(tree_snapshot(&ctx, copy) != 0);                /* another layout is never read */
    free(copy);

    /* Why and plan texts are the caller's own (FS-83) and why is cleared after a success. */
    char out[WFS_WHY_LEN];
    tree_why_set(&ctx, 1001, "No.\n");
    tree_plan_set(&ctx, 1001, "plan A\n");
    tree_why_get(&ctx, 1002, out, sizeof out);
    CHECK_STR_EQ(out, "");
    tree_why_get(&ctx, 1001, out, sizeof out);
    CHECK_STR_EQ(out, "No.\n");
    tree_plan_get(&ctx, 1001, out, sizeof out);
    CHECK_STR_EQ(out, "plan A\n");
    tree_why_clear(&ctx, 1001);
    tree_why_get(&ctx, 1001, out, sizeof out);
    CHECK_STR_EQ(out, "");
    tree_plan_get(&ctx, 1001, out, sizeof out);
    CHECK_STR_EQ(out, "plan A\n");

    /* The audit line goes to the file; a lost file degrades the log and nothing else (FS-123). */
    remove(ctx.audit_path);
    ctx.audit_fp = fopen(ctx.audit_path, "ab");
    CHECK(ctx.audit_fp != NULL);
    tree_audit(&ctx, &USER, "mv", "shelf/gear", "orders/1042", 0, NULL, 8200);
    tree_audit(&ctx, &USER, "mv", "bench/motor", "shelf/top", EFBIG, NULL, 0);
    CHECK_EQ_INT(ctx.audit_degraded, 0);
    fclose(ctx.audit_fp);
    ctx.audit_fp = NULL;
    tree_audit(&ctx, &USER, "mv", "a", "b", 0, NULL, 0);
    CHECK_EQ_INT(ctx.audit_degraded, 1);
    const char *log = render(TC_LOG, &USER, NULL);
    CHECK(strstr(log, "vishav") != NULL);
    CHECK(strstr(log, "ok") != NULL && strstr(log, "mv shelf/gear -> orders/1042 8.2 s") != NULL);
    CHECK(strstr(log, "refused") != NULL && strstr(log, "EFBIG") != NULL);
    remove(ctx.audit_path);

    /* The refused event carries the errno's name (FS-111); a code outside the table, its number. */
    uint32_t cur = 0;
    tree_event_refused(&ctx, EFBIG, "bench/motor");
    tree_event_refused(&ctx, 4242, "bench/odd");
    const char *ev = render(TC_EVENTS, &USER, &cur);
    CHECK(strstr(ev, "10:41:07.000 refused bench/motor EFBIG\n") != NULL);
    CHECK(strstr(ev, "refused bench/odd E4242\n") != NULL);
    tree_event_to(&ctx, "moved", "shelf/gear", "orders/1042");
    tree_event_to(&ctx, "renamed", "shelf/object-3", "shelf/gear");
    ev = render(TC_EVENTS, &USER, &cur);
    CHECK(strstr(ev, "10:41:07.000 moved shelf/gear -> orders/1042\n") != NULL);
    CHECK(strstr(ev, "renamed shelf/object-3 -> shelf/gear\n") != NULL);

    /* The last line of .wfs/status (content.md 6.1): time, word, op, paths, seconds, user. */
    tree_last_set(&ctx, &USER, "mv", "shelf/gear", "orders/1042", 0, 8200);
    CHECK(strstr(render(TC_STATUS, &USER, NULL),
                 "last    10:41:07 ok   mv shelf/gear -> orders/1042   8.2 s   by vishav\n") != NULL);
    tree_last_set(&ctx, &LEAD, "mv", "bench/mo\ntor", "shelf/top", EFBIG, 0);
    const char *st = render(TC_STATUS, &USER, NULL);       /* a typed newline cannot split the line */
    CHECK(strstr(st, "last    10:41:07 refused mv bench/mo?tor -> shelf/top   0.0 s   by uid1002\n") != NULL);
}

/* ---- control.c ------------------------------------------------------------------------- */

static void test_render(void) {
    setup();
    CHECK_STR_EQ(render(TC_MODE, &USER, NULL), "observe\n");
    CHECK_STR_EQ(render(TC_ESTOP, &USER, NULL), "0\n");
    latched = 1;
    CHECK_STR_EQ(render(TC_ESTOP, &USER, NULL), "1\n");
    latched = 0;
    const char *st = render(TC_STATUS, &USER, NULL);
    CHECK(strstr(st, "WorldFS 0.1.0   mode: observe   stop: clear\n") == st);
    CHECK(strstr(st, "loop 1000 Hz") != NULL);
    CHECK(strstr(st, "scene   1 objects, 0.10 s old\n") != NULL);
    CHECK(strstr(st, "queue   0 waiting\nlast    none\n") != NULL);
    scene.version = WFS_SCENE_VERSION + 1;                 /* a layout we cannot read says so */
    CHECK(strstr(render(TC_STATUS, &USER, NULL), "UNHEALTHY") != NULL);
    scene.version = WFS_SCENE_VERSION;
    char vhead[64];                                        /* the protocol version it was built with */
    snprintf(vhead, sizeof vhead, "WorldFS 0.1.0 (ipc %d, shm ", WFS_IPC_VERSION);
    CHECK(strstr(render(TC_VERSION, &USER, NULL), vhead) == render(TC_VERSION, &USER, NULL));
    CHECK(strstr(render(TC_TIMING, &USER, NULL), "period_us 1000\nsamples 0\n") != NULL);
    tree_why_set(&ctx, 1001, "The mode is observe.");
    CHECK_STR_EQ(render(TC_WHY, &USER, NULL), "The mode is observe.\n");   /* a newline is added */
    CHECK_STR_EQ(render(TC_WHY, &LEAD, NULL), "");                          /* not the other's */
    CHECK_STR_EQ(render(TC_RULES, &USER, NULL), "");
    CHECK_STR_EQ(render(TC_PLAN, &USER, NULL), "");
}

static void test_write_mode_estop(void) {
    setup();
    CHECK_EQ_INT(wr(TC_MODE, &USER, "act\n"), EACCES);          /* operators only */
    CHECK_STR_EQ(render(TC_MODE, &USER, NULL), "observe\n");
    CHECK(strlen(render(TC_WHY, &USER, NULL)) > 0);             /* and it says why */
    CHECK_EQ_INT(wr(TC_MODE, &LEAD, "turbo\n"), EINVAL);
    CHECK_EQ_INT(wr(TC_MODE, &LEAD, "simulate\n"), 0);
    CHECK_STR_EQ(render(TC_MODE, &USER, NULL), "simulate\n");
    latched = 1;
    CHECK_EQ_INT(wr(TC_MODE, &LEAD, "act\n"), EBUSY);           /* FS-85 */
    CHECK_STR_EQ(render(TC_MODE, &USER, NULL), "simulate\n");
    latched = 0;
    CHECK_EQ_INT(wr(TC_MODE, &LEAD, "act\n"), 0);
    uint32_t cur = 0;
    CHECK(strstr(render(TC_EVENTS, &USER, &cur), "mode act") != NULL);

    CHECK_EQ_INT(wr(TC_ESTOP, &USER, "1\n"), 0);                /* anyone may stop (FS-81) */
    CHECK_EQ_INT(estop_sets, 1);
    estop_err = EPERM;
    CHECK_EQ_INT(wr(TC_ESTOP, &LEAD, "0\n"), EPERM);            /* safety said no */
    CHECK(strstr(render(TC_WHY, &LEAD, NULL), "operator") != NULL);
    estop_err = 0;
    CHECK_EQ_INT(wr(TC_ESTOP, &USER, "banana"), EINVAL);
    CHECK_EQ_INT(wr(TC_STATUS, &LEAD, "x"), EACCES);            /* read-only file */
    tl_node_t bad = ctl(99);
    CHECK_EQ_INT(tree_control_write(&ctx, &bad, &LEAD, "x", 1), EINVAL);
}

static void test_write_rules_plan(void) {
    setup();
    CHECK_EQ_INT(wr(TC_RULES, &USER, "limit 3 kg\n"), EACCES);
    CHECK_EQ_INT(rules_calls, 0);
    CHECK_EQ_INT(wr(TC_RULES, &LEAD, "limit 3 kg\n"), 0);
    CHECK_STR_EQ(render(TC_RULES, &USER, NULL), "limit 3 kg\n");
    rules_err = EINVAL;
    CHECK_EQ_INT(wr(TC_RULES, &LEAD, "nonsense\n"), EINVAL);
    CHECK_STR_EQ(render(TC_RULES, &USER, NULL), "limit 3 kg\n");   /* the old rules stay */
    CHECK(strstr(render(TC_WHY, &LEAD, NULL), "line 3") != NULL);  /* FS-84 */

    /* A dry run: the answer is read from .wfs/plan afterwards (content.md 6.5). */
    CHECK_EQ_INT(wr(TC_PLAN, &USER, "mv shelf/gear orders\n"), 0);
    CHECK_EQ_INT(move_calls, 1);
    CHECK_EQ_INT(last_move.obj, 20);
    CHECK_EQ_INT(last_move.dst, 2);
    CHECK_EQ_INT(last_move.dry, 1);
    CHECK_STR_EQ(last_move.src, "shelf/gear");
    CHECK_STR_EQ(last_move.dst_path, "orders");
    CHECK_STR_EQ(render(TC_PLAN, &USER, NULL),
                 "shelf/gear -> orders\nwould succeed\nduration about 7.9 s\n");
    CHECK_EQ_INT(wr(TC_PLAN, &USER, "rm shelf/gear\n"), 0);      /* a discard is a move to bin */
    CHECK_EQ_INT(last_move.dst, 3);
    CHECK_STR_EQ(last_move.dst_path, "bin");
    move_err = EFBIG;
    CHECK_EQ_INT(wr(TC_PLAN, &USER, "mv shelf/gear orders\n"), 0);   /* the write works ... */
    CHECK(strstr(render(TC_PLAN, &USER, NULL), "would be refused: ") != NULL);  /* ... the answer is no */
    CHECK(strstr(render(TC_PLAN, &USER, NULL), "too heavy") != NULL);
    CHECK_EQ_INT(wr(TC_PLAN, &USER, "mv shelf/none orders\n"), ENOENT);
    CHECK_EQ_INT(wr(TC_PLAN, &USER, "mv shelf orders\n"), EINVAL);   /* a place is not an object */
    CHECK_EQ_INT(wr(TC_PLAN, &USER, "dance\n"), EINVAL);
}

/* ---- stream.c -------------------------------------------------------------------------- */

static int replies;
static char reply_text[64];
static int reply_rcvid;

static void on_reply(int rcvid, tree_open_t *op, const char *data, size_t n, void *arg) {
    (void)op; (void)arg;
    replies++;
    reply_rcvid = rcvid;
    snprintf(reply_text, sizeof reply_text, "%.*s", (int)n, data);
}

static void test_stream(void) {
    setup();
    tree_open_t op;
    memset(&op, 0, sizeof op);
    op.node = ctl(TC_MODE);
    op.cred = USER;
    op.val = malloc(WFS_TREE_VAL_MAX);
    memcpy(op.val, "observe\n", 8);
    op.val_len = 8;
    op.val_taken = 1;

    CHECK_EQ_INT(tree_stream_add(&ctx, 77, &op, 100), 0);
    replies = 0;
    CHECK_EQ_INT(tree_stream_scan(&ctx, on_reply, NULL), 0);    /* nothing changed: no answer */
    CHECK_EQ_INT(replies, 0);
    ctx.mode = TREE_MODE_ACT;
    CHECK_EQ_INT(tree_stream_scan(&ctx, on_reply, NULL), 1);
    CHECK_EQ_INT(reply_rcvid, 77);
    CHECK_STR_EQ(reply_text, "act\n");
    CHECK_EQ_INT((int)op.val_len, 4);                           /* the open holds the new value */
    CHECK_EQ_INT(tree_stream_scan(&ctx, on_reply, NULL), 0);    /* released: answered once */

    /* The client may ask for fewer bytes than the new value has. */
    CHECK_EQ_INT(tree_stream_add(&ctx, 78, &op, 2), 0);
    ctx.mode = TREE_MODE_OBSERVE;
    CHECK_EQ_INT(tree_stream_scan(&ctx, on_reply, NULL), 1);
    CHECK_STR_EQ(reply_text, "ob");

    /* An interrupted client (FS-80) and a closed open leave the table. */
    CHECK_EQ_INT(tree_stream_add(&ctx, 79, &op, 100), 0);
    CHECK_EQ_INT(tree_stream_drop(&ctx, 79), 1);
    CHECK_EQ_INT(tree_stream_drop(&ctx, 79), 0);
    CHECK_EQ_INT(tree_stream_add(&ctx, 80, &op, 100), 0);
    tree_stream_forget(&ctx, &op);
    ctx.mode = TREE_MODE_ACT;
    CHECK_EQ_INT(tree_stream_scan(&ctx, on_reply, NULL), 0);

    /* A full table says EAGAIN rather than losing a client silently. */
    for (int i = 0; i < WFS_TREE_WAITERS; i++) CHECK_EQ_INT(tree_stream_add(&ctx, 100 + i, &op, 1), 0);
    CHECK_EQ_INT(tree_stream_add(&ctx, 999, &op, 1), EAGAIN);
    free(op.val);
}

#include "tree_glue_props.inc"
#include "tree_glue_watch.inc"
#include "tree_glue_propset.inc"
#include "tree_glue_zone.inc"

int main(void) {
    test_ctx();
    test_render();
    test_write_mode_estop();
    test_write_rules_plan();
    test_stream();
    test_props();
    test_forget_waits_for_scan();
    test_watch();
    test_locks();
    test_propset();
    test_zone();
    return UT_DONE();
}
