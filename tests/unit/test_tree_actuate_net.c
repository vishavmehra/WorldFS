// SOURCES: qnx/tree/actuate_net.c qnx/tree/actuate_link.c qnx/tree/props_actuate.c
// SOURCES: qnx/tree/perm_logic.c qnx/tree/tl_path.c
// SOURCES: qnx/referee/actuate_table.c qnx/referee/why.c
/* tests/unit/test_tree_actuate_net.c -- .door and .power from the file to the plant and back
 * (qnx/tree/actuate_net.h), against a scripted plant that stands where the socket would be and a
 * clock the test moves. The real socket is actuate_sock.c's; what is checked here is what the
 * tree says and when: the hello, the table, the referee's copy, what a write sends and what the
 * writer is told, the sentences, the audit line, and what happens when the plant is silent. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "../../qnx/tree/actuate_link.h"
#include "../../qnx/tree/actuate_net.h"
#include "../../qnx/tree/actuate_sock.h"
#include "../../qnx/tree/tl_log.h"
#include "ut.h"

#ifdef _WIN32
#define SETENV(s) _putenv(s)
#else
#define SETENV(s) putenv(s)
#endif

#define CABINET 3u
#define LAMP    9u
#define MS      1000000ull

/* ---- the clock, the seams of the process --------------------------------------------------- */

static uint64_t g_now = 100ull * 1000 * MS;
static int g_latched;
static uint64_t g_stop_wall;

uint64_t tree_mono_ns(void) { return g_now; }
uint64_t tree_now_ns(void) { return 1765000000ull * 1000 * MS; }
int tree_stop_latched(const tree_ctx_t *c) { (void)c; return g_latched; }
uint64_t tree_stop_wall_ns(const tree_ctx_t *c) { (void)c; return g_stop_wall; }

int tree_civil_of(uint64_t t_ns, wfs_civil_t *c, uint32_t *ms_of_day) {
    (void)t_ns;
    memset(c, 0, sizeof *c);
    c->hour = 10; c->min = 41; c->sec = 7;
    *ms_of_day = 0;
    return 0;
}

void tl_to_cred(const tl_cred_t *c, wfs_cred_t *w) {
    memset(w, 0, sizeof *w);
    w->uid = c->uid;
    w->gid = c->gid;
    w->ngroups = c->ngroups;
    memcpy(w->groups, c->groups, sizeof w->groups);
}

/* ---- what the tree wrote down and sent ------------------------------------------------------ */

static char g_why[512];
static int g_why_sets, g_why_clears;
static struct { char op[16], src[64], dst[16]; int verdict; int n; } g_audit;

void tree_why_set(tree_ctx_t *c, uint32_t uid, const char *text) {
    (void)c; (void)uid;
    snprintf(g_why, sizeof g_why, "%s", text);
    g_why_sets++;
}

void tree_why_clear(tree_ctx_t *c, uint32_t uid) {
    (void)c; (void)uid;
    g_why[0] = '\0';
    g_why_clears++;
}

void tree_audit(tree_ctx_t *c, const tl_cred_t *cr, const char *op, const char *src,
                const char *dst, int verdict, const char *rule, uint32_t dur_ms) {
    (void)c; (void)cr; (void)rule; (void)dur_ms;
    snprintf(g_audit.op, sizeof g_audit.op, "%s", op);
    snprintf(g_audit.src, sizeof g_audit.src, "%s", src);
    snprintf(g_audit.dst, sizeof g_audit.dst, "%s", dst);
    g_audit.verdict = verdict;
    g_audit.n++;
}

static int g_ref_err;                         /* what the referee answers: 0, or an errno */
static int g_ref_sends;
static wfs_msg_actuate_state_t g_ref_last;

int tree_send(int coid, const void *msg, size_t n, void *rep, size_t rep_cap) {
    const wfs_msg_actuate_state_t *m = msg;
    wfs_msg_status_t *r = rep;
    CHECK(coid == 7);
    CHECK_EQ_INT(n, sizeof *m);
    CHECK(rep_cap >= sizeof *r);
    CHECK_EQ_INT(m->hdr.type, WFS_MSG_ACTUATE_STATE);
    g_ref_sends++;
    g_ref_last = *m;
    memset(r, 0, sizeof *r);
    r->err = g_ref_err;
    return 0;
}

/* ---- a scripted plant behind the socket ---------------------------------------------------- */

typedef struct { uint8_t b[600]; size_t n; } dgram_t;

static struct {
    int opened, closed;
    int open_err;                            /* minus errno to return from open, 0 for a good one */
    char ip[32];
    int port;
    int silent;                              /* it reads and answers nothing */
    int sends, cmds, hellos;                 /* datagrams out, commands among them, hellos among them */
    wfs_actuators_t table;                   /* what the plant measures */
    int known_peer;                          /* it has heard from the tree */
    int recv_err;                            /* an errno recv answers instead of a datagram */
    int stale_first;                         /* an answer to an older command comes ahead of the real one */
    dgram_t q[16];
    int qn;
} P;

static void queue_dgram(const void *b, size_t n) {
    CHECK(P.qn < 16 && n <= sizeof P.q[0].b);
    memcpy(P.q[P.qn].b, b, n);
    P.q[P.qn].n = n;
    P.qn++;
}

static void plant_state_out(uint32_t req_id) {
    wfs_msg_actuate_state_t m;
    memset(&m, 0, sizeof m);
    wfs_hdr_init(&m.hdr, WFS_MSG_ACTUATE_STATE, req_id);
    m.acts = P.table;
    queue_dgram(&m, sizeof m);
}

static void plant_reset(void) {
    memset(&P, 0, sizeof P);
    actuate_set_state(&P.table, CABINET, ACTUATE_KIND_DOOR, ACTUATE_DOOR_CLOSED);
    actuate_set_state(&P.table, LAMP, ACTUATE_KIND_POWER, ACTUATE_POWER_OFF);
}

static wfs_msg_actuate_reply_t make_reply(uint32_t id, int err, uint32_t t, uint32_t k, uint32_t s) {
    wfs_msg_actuate_reply_t r;
    memset(&r, 0, sizeof r);
    wfs_hdr_init(&r.hdr, (uint16_t)(WFS_MSG_ACTUATE_CMD | WFS_MSG_REPLY_BIT), id);
    r.err = err; r.target_id = t; r.kind = k; r.state = s;
    return r;
}

int act_sock_open(const char *ip, uint16_t port) {
    P.opened++;
    snprintf(P.ip, sizeof P.ip, "%s", ip);
    P.port = port;
    return P.open_err != 0 ? P.open_err : 5;
}

void act_sock_close(int fd) { (void)fd; P.closed++; }

/* The plant: a hello gets EINVAL and the table (it has a new sender); a command is applied, the
 * answer carries the state measured BEFORE the door has moved, and the new table follows. */
int act_sock_send(int fd, const void *buf, size_t n) {
    CHECK_EQ_INT(fd, 5);
    P.sends++;
    if (P.silent) {
        return 0;
    }
    wfs_msg_actuate_cmd_t c;
    CHECK_EQ_INT(n, sizeof c);
    memcpy(&c, buf, sizeof c);
    CHECK_EQ_INT(c.hdr.type, WFS_MSG_ACTUATE_CMD);
    CHECK_EQ_INT(c.hdr.version, WFS_IPC_VERSION);
    P.cmds++;
    wfs_msg_actuate_reply_t r;
    if (c.kind == ACTUATE_KIND_NONE) {
        P.hellos++;
        r = make_reply(c.hdr.req_id, EINVAL, 0, 0, 0);
        queue_dgram(&r, sizeof r);
        if (!P.known_peer) {
            P.known_peer = 1;
            plant_state_out(0);
        }
        return 0;
    }
    int cur = actuate_find_state(&P.table, c.target_id, c.kind);
    if (cur < 0) {
        r = make_reply(c.hdr.req_id, ENOENT, c.target_id, c.kind, 0);
        queue_dgram(&r, sizeof r);
        return 0;
    }
    if (c.kind == ACTUATE_KIND_DOOR && cur == ACTUATE_DOOR_MOVING) {
        r = make_reply(c.hdr.req_id, EBUSY, c.target_id, c.kind, (uint32_t)cur);
        queue_dgram(&r, sizeof r);
        return 0;
    }
    if (P.stale_first) {
        wfs_msg_actuate_reply_t old = make_reply(c.hdr.req_id - 1, EBUSY, c.target_id, c.kind,
                                                 ACTUATE_DOOR_OPEN);
        queue_dgram(&old, sizeof old);
    }
    r = make_reply(c.hdr.req_id, 0, c.target_id, c.kind, (uint32_t)cur);
    queue_dgram(&r, sizeof r);
    /* the door starts to move; a lamp is on at once */
    uint32_t next = c.kind == ACTUATE_KIND_DOOR
                        ? (c.state == ACTUATE_DOOR_OPEN ? ACTUATE_DOOR_MOVING : ACTUATE_DOOR_CLOSED)
                        : c.state;
    actuate_set_state(&P.table, c.target_id, c.kind, next);
    plant_state_out(c.hdr.req_id);
    return 0;
}

int act_sock_recv(int fd, void *buf, size_t cap, int timeout_ms, size_t *n) {
    CHECK_EQ_INT(fd, 5);
    if (P.recv_err != 0) {
        return P.recv_err;
    }
    if (P.qn > 0) {
        CHECK(P.q[0].n <= cap);
        memcpy(buf, P.q[0].b, P.q[0].n);
        *n = P.q[0].n;
        memmove(&P.q[0], &P.q[1], (size_t)(P.qn - 1) * sizeof P.q[0]);
        P.qn--;
        return 0;
    }
    g_now += (uint64_t)timeout_ms * MS;        /* nothing came: the wait took its whole time */
    return EAGAIN;
}

/* ---- the world -------------------------------------------------------------------------------- */

static tree_ctx_t ctx;

static void world(int mode) {
    memset(&ctx, 0, sizeof ctx);
    pthread_mutex_init(&ctx.lock, NULL);
    ctx.mode = (uint32_t)mode;
    ctx.referee_coid = 7;
    plant_reset();
    g_latched = 0;
    g_stop_wall = 0;
    g_ref_err = 0;
    g_ref_sends = 0;
    memset(&g_audit, 0, sizeof g_audit);
    g_why[0] = '\0';
    g_why_sets = g_why_clears = 0;
    g_now = 100ull * 1000 * MS;
    SETENV("WFS_HOST_ADDR=10.0.2.2");
    SETENV("WFS_PLANT_ACTUATE_PORT=");
}

static tree_open_t cabinet_door(uint32_t uid, uint32_t node_uid) {
    tree_open_t o;
    memset(&o, 0, sizeof o);
    o.node.kind = TK_PROPERTY;
    o.node.id = CABINET;
    o.node.sel = RES_SEL_DOOR;
    o.node.uid = node_uid;
    o.node.gid = 100;
    o.node.mode = 0664;
    o.node.writable = 1;
    o.cred.uid = uid;
    o.cred.gid = 100;
    snprintf(o.path, sizeof o.path, "kitchen/cabinet/.door");
    return o;
}

static tree_open_t lamp_power(uint32_t uid) {
    tree_open_t o = cabinet_door(uid, 0);
    o.node.id = LAMP;
    o.node.sel = RES_SEL_POWER;
    snprintf(o.path, sizeof o.path, "lamp/.power");
    return o;
}

/* Passes a pulse or two: the tree opens the socket, says hello, learns the table. */
static void bring_up(void) {
    tree_actuate_poll(&ctx);
    tree_actuate_poll(&ctx);
}

static char read_door(char *buf, size_t cap, int *err) {
    tree_open_t o = cabinet_door(0, 0);
    size_t len = 0;
    buf[0] = '\0';
    *err = tree_actuate_render(&ctx, &o.node, buf, cap, &len);
    return buf[0];
}

/* ---- tests ------------------------------------------------------------------------------------ */

static void test_is_prop(void) {
    tl_node_t n;
    memset(&n, 0, sizeof n);
    n.kind = TK_PROPERTY;
    n.sel = RES_SEL_DOOR;
    CHECK(tree_actuate_is_prop(&n));
    n.sel = RES_SEL_POWER;
    CHECK(tree_actuate_is_prop(&n));
    n.sel = 3;                                              /* some other property */
    CHECK(!tree_actuate_is_prop(&n));
    n.sel = RES_SEL_DOOR;
    n.kind = TK_OBJECT;
    CHECK(!tree_actuate_is_prop(&n));
    CHECK(!tree_actuate_is_prop(NULL));
}

static void test_bring_up(void) {
    char buf[32];
    int err;
    world(TREE_MODE_ACT);

    read_door(buf, sizeof buf, &err);
    CHECK_EQ_INT(err, ENOTCONN);                           /* before anything: no state known */
    tree_actuate_poll(&ctx);                               /* opens the socket, says hello */
    CHECK_EQ_INT(P.opened, 1);
    CHECK_STR_EQ(P.ip, "10.0.2.2");
    CHECK_EQ_INT(P.port, WFS_TREE_ACTUATE_PORT);
    CHECK_EQ_INT(P.hellos, 1);
    read_door(buf, sizeof buf, &err);
    CHECK_EQ_INT(err, ENOTCONN);                           /* its answer is still in the queue */
    tree_actuate_poll(&ctx);                               /* reads the table */
    read_door(buf, sizeof buf, &err);
    CHECK_EQ_INT(err, 0);
    CHECK_STR_EQ(buf, "closed\n");
    CHECK_EQ_INT(P.opened, 1);                             /* once */
    CHECK_EQ_INT(P.hellos, 1);                             /* the plant is talking: no more hellos */

    /* the referee got the table the plant measured, once */
    CHECK_EQ_INT(g_ref_sends, 1);
    CHECK_EQ_INT(g_ref_last.acts.n, 2);
    CHECK_EQ_INT(actuate_find_state(&g_ref_last.acts, CABINET, ACTUATE_KIND_DOOR), ACTUATE_DOOR_CLOSED);
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(g_ref_sends, 1);
}

static void test_port_from_the_environment(void) {
    world(TREE_MODE_ACT);
    SETENV("WFS_PLANT_ACTUATE_PORT=47010");
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(P.port, 47010);

    world(TREE_MODE_ACT);
    SETENV("WFS_PLANT_ACTUATE_PORT=abc");
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(P.port, WFS_TREE_ACTUATE_PORT);

    world(TREE_MODE_ACT);
    SETENV("WFS_PLANT_ACTUATE_PORT=70000");
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(P.port, WFS_TREE_ACTUATE_PORT);
}

static void test_no_address_no_link(void) {
    char buf[32];
    int err;
    world(TREE_MODE_ACT);
    SETENV("WFS_HOST_ADDR=");
    bring_up();
    CHECK_EQ_INT(P.opened, 0);                             /* there is no default address */
    read_door(buf, sizeof buf, &err);
    CHECK_EQ_INT(err, ENOTCONN);
    tree_open_t o = cabinet_door(0, 0);
    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "open\n", 5), ENOTCONN);
    CHECK_EQ_INT(P.sends, 0);
    CHECK_EQ_INT(g_audit.verdict, ENOTCONN);
    CHECK(strstr(g_why, "cannot be reached") != NULL);
}

static void test_open_retries(void) {
    world(TREE_MODE_ACT);
    P.open_err = -ENETDOWN;                                /* io-sock is not up yet */
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(P.opened, 1);
    g_now += 1000 * MS;
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(P.opened, 1);                             /* not on every pulse */
    g_now += 5000 * MS;
    P.open_err = 0;
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(P.opened, 2);
    CHECK_EQ_INT(P.hellos, 1);                             /* and it is up */
}

static void test_write_door(void) {
    char buf[32];
    int err;
    world(TREE_MODE_ACT);
    bring_up();
    tree_open_t o = cabinet_door(0, 0);
    int sends = P.sends;

    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "open\n", 5), 0);
    CHECK_EQ_INT(P.sends, sends + 1);
    CHECK_EQ_INT(P.cmds, 2);                               /* the hello and this */
    CHECK_STR_EQ(g_audit.op, "door");
    CHECK_STR_EQ(g_audit.src, "kitchen/cabinet/.door");
    CHECK_STR_EQ(g_audit.dst, "open");
    CHECK_EQ_INT(g_audit.verdict, 0);
    CHECK_EQ_INT(g_why_clears, 1);
    /* the answer said "closed" (not moved yet): a read right after is not ahead of the plant */
    read_door(buf, sizeof buf, &err);
    CHECK_STR_EQ(buf, "closed\n");
    /* the plant's own table, with the door on its way, arrives with the next pulse and reaches
     * the referee: the move check sees "moving" */
    int fwd = g_ref_sends;
    tree_actuate_poll(&ctx);
    read_door(buf, sizeof buf, &err);
    CHECK_STR_EQ(buf, "moving\n");
    CHECK(g_ref_sends > fwd);
    CHECK_EQ_INT(actuate_find_state(&g_ref_last.acts, CABINET, ACTUATE_KIND_DOOR), ACTUATE_DOOR_MOVING);

    /* a command to a door that is moving is refused before it is sent */
    sends = P.sends;
    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "closed\n", 7), EBUSY);
    CHECK_EQ_INT(P.sends, sends);
    CHECK(strstr(g_why, "moving") != NULL);
    CHECK_EQ_INT(g_audit.verdict, EBUSY);
}

static void test_write_power(void) {
    world(TREE_MODE_ACT);
    bring_up();
    tree_open_t o = lamp_power(0);
    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "on\n", 3), 0);
    CHECK_STR_EQ(g_audit.op, "power");
    CHECK_STR_EQ(g_audit.dst, "on");
    tree_actuate_poll(&ctx);
    size_t len = 0;
    char buf[16];
    CHECK_EQ_INT(tree_actuate_render(&ctx, &o.node, buf, sizeof buf, &len), 0);
    CHECK_STR_EQ(buf, "on\n");
}

static void test_refusals_send_nothing(void) {
    world(TREE_MODE_OBSERVE);
    bring_up();
    tree_open_t o = cabinet_door(0, 0);
    int sends = P.sends;

    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "open\n", 5), EROFS);
    CHECK(strstr(g_why, "observe") != NULL);
    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "ajar\n", 5), EINVAL);
    CHECK_STR_EQ(g_audit.dst, "");                         /* no word to write down */
    ctx.mode = TREE_MODE_ACT;
    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "moving\n", 7), EINVAL);

    tree_open_t joe = cabinet_door(1001, 0);               /* not his node, not his group */
    joe.cred.gid = 50;
    CHECK_EQ_INT(tree_actuate_write(&ctx, &joe, "open\n", 5), EACCES);
    CHECK_EQ_INT(g_audit.verdict, EACCES);

    g_latched = 1;
    g_stop_wall = 1765000000ull * 1000 * MS;
    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "open\n", 5), ECANCELED);
    CHECK(strstr(g_why, "10:41:07") != NULL);              /* the stop sentence, with its time */
    g_latched = 0;

    CHECK_EQ_INT(P.sends, sends);                          /* not one of them reached the plant */
}

static void test_plant_says_no(void) {
    world(TREE_MODE_ACT);
    bring_up();
    tree_open_t o = cabinet_door(0, 0);
    o.node.id = LAMP;                                       /* a lamp has no door: the table says so */
    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "open\n", 5), ENOENT);
    CHECK(strstr(g_why, "has no door") != NULL);
    CHECK_STR_EQ(g_audit.op, "door");
}

static void test_plant_silent(void) {
    world(TREE_MODE_ACT);
    bring_up();
    P.silent = 1;
    tree_open_t o = cabinet_door(0, 0);
    uint64_t t0 = g_now;
    int sends = P.sends;
    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "open\n", 5), ETIMEDOUT);
    CHECK_EQ_INT(P.sends, sends + 1);
    CHECK(g_now - t0 >= (uint64_t)WFS_TREE_ACTUATE_REPLY_MS * MS);
    CHECK(g_now - t0 < (uint64_t)(WFS_TREE_ACTUATE_REPLY_MS + 5) * MS);
    CHECK(strstr(g_why, "Nothing was changed.") != NULL);
    CHECK_EQ_INT(g_audit.verdict, ETIMEDOUT);
}

static void test_old_answer_is_not_this_one(void) {
    world(TREE_MODE_ACT);
    bring_up();
    tree_open_t o = cabinet_door(0, 0);
    /* an answer to a command of long ago, and junk, are queued ahead of the real one */
    wfs_msg_actuate_reply_t old = make_reply(9999, EBUSY, CABINET, ACTUATE_KIND_DOOR, ACTUATE_DOOR_OPEN);
    queue_dgram(&old, sizeof old);
    uint8_t junk[7] = { 1, 2, 3, 4, 5, 6, 7 };
    queue_dgram(junk, sizeof junk);
    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "open\n", 5), 0);       /* not EBUSY from the old one */
}

static void test_junk_state_is_not_believed(void) {
    char buf[32];
    int err;
    world(TREE_MODE_ACT);
    bring_up();
    wfs_msg_actuate_state_t m;
    memset(&m, 0, sizeof m);
    wfs_hdr_init(&m.hdr, WFS_MSG_ACTUATE_STATE, 0);
    m.acts.n = 1;
    m.acts.a[0].target_id = CABINET;
    m.acts.a[0].kind = ACTUATE_KIND_DOOR;
    m.acts.a[0].state = 9;                                  /* a door cannot be in state 9 */
    queue_dgram(&m, sizeof m);
    queue_dgram(&m, sizeof m - 4);                          /* and one that is cut short */
    tree_actuate_poll(&ctx);
    read_door(buf, sizeof buf, &err);
    CHECK_STR_EQ(buf, "closed\n");
    CHECK_EQ_INT(g_ref_last.acts.n, 2);
}

static void test_referee_copy(void) {
    world(TREE_MODE_ACT);
    g_ref_err = EIO;                                        /* the referee is not there */
    bring_up();
    CHECK_EQ_INT(g_ref_sends, 1);
    g_now += 100 * MS;
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(g_ref_sends, 1);                           /* not again on every pulse */
    g_ref_err = 0;
    g_now += (uint64_t)WFS_TREE_ACTUATE_RESEND_MS * MS;
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(g_ref_sends, 2);                           /* after a gap, and it got through */
    g_now += 100 * MS;
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(g_ref_sends, 2);
    g_now += (uint64_t)WFS_TREE_ACTUATE_RESEND_MS * MS;
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(g_ref_sends, 3);                           /* a refresh: a restarted referee learns it */
}

static void test_hello_after_silence(void) {
    world(TREE_MODE_ACT);
    bring_up();
    CHECK_EQ_INT(P.hellos, 1);
    g_now += (uint64_t)WFS_TREE_ACTUATE_HELLO_MS * MS;
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(P.hellos, 2);                              /* it keeps the plant's peer fresh */
    tree_actuate_poll(&ctx);
    CHECK_EQ_INT(P.hellos, 2);
}

static void test_recv_failure_reaches_the_writer(void) {
    world(TREE_MODE_ACT);
    bring_up();
    tree_open_t o = cabinet_door(0, 0);
    P.recv_err = ECONNREFUSED;                              /* an ICMP "port unreachable" came back */
    CHECK_EQ_INT(tree_actuate_write(&ctx, &o, "open\n", 5), ECONNREFUSED);
}

int main(void) {
    test_is_prop();
    test_bring_up();
    test_port_from_the_environment();
    test_no_address_no_link();
    test_open_retries();
    test_write_door();
    test_write_power();
    test_refusals_send_nothing();
    test_plant_says_no();
    test_plant_silent();
    test_old_answer_is_not_this_one();
    test_junk_state_is_not_believed();
    test_referee_copy();
    test_hello_after_silence();
    test_recv_failure_reaches_the_writer();
    return UT_DONE();
}
