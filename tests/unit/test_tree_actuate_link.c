// SOURCES: qnx/tree/actuate_link.c qnx/tree/props_actuate.c qnx/tree/perm_logic.c
// SOURCES: qnx/referee/actuate_table.c
/* tests/unit/test_tree_actuate_link.c -- the tree's end of the link to the plant's doors and
 * switches (qnx/tree/actuate_link.h): which datagrams are believed, what a write has to pass
 * before a command goes out, what the writer is told, what a read shows, and when the referee is
 * owed the table. The sockets are actuate_net.c's and are not here. */
#include <errno.h>
#include <string.h>

#include "../../qnx/tree/actuate_link.h"
#include "ut.h"

#define CABINET 3u
#define LAMP    9u
#define T0      5000000000ull          /* an arbitrary monotonic time, ns */
#define MS      1000000ull

static wfs_cred_t root_cred(void) {
    wfs_cred_t c;
    memset(&c, 0, sizeof c);
    return c;
}

static wfs_cred_t user_cred(uint32_t uid) {
    wfs_cred_t c = root_cred();
    c.uid = uid;
    c.gid = 100;
    return c;
}

static const props_actuate_world_t ACT = { 1, 0 };

/* A state message as the plant sends it, with the rows given. */
static size_t state_dgram(wfs_msg_actuate_state_t *m, uint32_t req_id, int n_rows,
                          const wfs_actuator_t *rows) {
    memset(m, 0, sizeof *m);
    wfs_hdr_init(&m->hdr, WFS_MSG_ACTUATE_STATE, req_id);
    m->acts.n = (uint32_t)n_rows;
    for (int i = 0; i < n_rows; i++) {
        m->acts.a[i] = rows[i];
    }
    return sizeof *m;
}

static const wfs_actuator_t KITCHEN[] = {
    { CABINET, ACTUATE_KIND_DOOR,  ACTUATE_DOOR_CLOSED, 0 },
    { LAMP,    ACTUATE_KIND_POWER, ACTUATE_POWER_OFF,   0 },
};

static void hear_kitchen(actuate_link_t *l, uint64_t now) {
    wfs_msg_actuate_state_t m;
    size_t n = state_dgram(&m, 0, 2, KITCHEN);
    CHECK_EQ_INT(actuate_link_on_state(l, &m, n, now), 0);
}

/* ---- what is believed --------------------------------------------------------------------- */

static void test_rx_kind(void) {
    wfs_msg_actuate_state_t s;
    wfs_msg_actuate_reply_t r;
    wfs_msg_actuate_cmd_t c;
    actuate_link_t l;
    actuate_link_init(&l);

    size_t n = state_dgram(&s, 0, 0, NULL);
    CHECK_EQ_INT(actuate_link_rx_kind(&s, n), ACT_RX_STATE);
    memset(&r, 0, sizeof r);
    wfs_hdr_init(&r.hdr, (uint16_t)(WFS_MSG_ACTUATE_CMD | WFS_MSG_REPLY_BIT), 1);
    CHECK_EQ_INT(actuate_link_rx_kind(&r, sizeof r), ACT_RX_REPLY);
    actuate_link_make_cmd(&l, CABINET, ACTUATE_KIND_DOOR, ACTUATE_DOOR_OPEN, &c);
    CHECK_EQ_INT(actuate_link_rx_kind(&c, sizeof c), ACT_RX_JUNK);   /* our own kind of message */
    CHECK_EQ_INT(actuate_link_rx_kind(&s, 7), ACT_RX_JUNK);          /* too short for a header */
    CHECK_EQ_INT(actuate_link_rx_kind(NULL, 100), ACT_RX_JUNK);
    s.hdr.version = WFS_IPC_VERSION + 1;
    CHECK_EQ_INT(actuate_link_rx_kind(&s, n), ACT_RX_JUNK);          /* another layout */
}

static void test_state_taken(void) {
    actuate_link_t l;
    actuate_link_init(&l);
    CHECK(!l.have);
    CHECK(!actuate_link_fwd_due(&l, T0));                            /* nothing known, nothing owed */

    hear_kitchen(&l, T0);
    CHECK(l.have);
    CHECK_EQ_INT(l.acts.n, 2);
    CHECK_EQ_INT(actuate_find_state(&l.acts, CABINET, ACTUATE_KIND_DOOR), ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(actuate_find_state(&l.acts, LAMP, ACTUATE_KIND_POWER), ACTUATE_POWER_OFF);
    CHECK_EQ_INT(l.last_rx_ns, T0);
    CHECK_EQ_INT(l.version, 1);

    /* the same table again changes nothing the referee has to hear about */
    hear_kitchen(&l, T0 + 10 * MS);
    CHECK_EQ_INT(l.version, 1);
    CHECK_EQ_INT(l.last_rx_ns, T0 + 10 * MS);
}

static void test_state_refused(void) {
    actuate_link_t l;
    wfs_msg_actuate_state_t m;
    actuate_link_init(&l);
    hear_kitchen(&l, T0);
    wfs_actuators_t before = l.acts;
    uint32_t v = l.version;

    size_t n = state_dgram(&m, 0, 2, KITCHEN);
    CHECK_EQ_INT(actuate_link_on_state(&l, &m, n - 1, T0), EBADMSG);       /* cut short */
    CHECK_EQ_INT(actuate_link_on_state(&l, &m, n + 8, T0), EBADMSG);       /* too long */

    n = state_dgram(&m, 0, 2, KITCHEN);
    m.acts.a[0].state = 7;                                                 /* a door cannot be 7 */
    CHECK_EQ_INT(actuate_link_on_state(&l, &m, n, T0), EBADMSG);

    n = state_dgram(&m, 0, 2, KITCHEN);
    m.acts.a[1].kind = 9;
    CHECK_EQ_INT(actuate_link_on_state(&l, &m, n, T0), EBADMSG);

    n = state_dgram(&m, 0, 2, KITCHEN);
    m.acts.a[0].target_id = 0;
    CHECK_EQ_INT(actuate_link_on_state(&l, &m, n, T0), EBADMSG);

    n = state_dgram(&m, 0, 2, KITCHEN);
    m.acts.n = ACTUATE_MAX + 1;                                            /* a count past the table */
    CHECK_EQ_INT(actuate_link_on_state(&l, &m, n, T0), EBADMSG);

    n = state_dgram(&m, 0, 2, KITCHEN);
    m.hdr.type = WFS_MSG_ACTUATE_CMD;
    CHECK_EQ_INT(actuate_link_on_state(&l, &m, n, T0), EBADMSG);

    CHECK_EQ_INT(actuate_link_on_state(NULL, &m, n, T0), EBADMSG);
    CHECK(memcmp(&before, &l.acts, sizeof before) == 0);                   /* nothing got in */
    CHECK_EQ_INT(l.version, v);
}

static void test_state_rows_past_n_are_not_kept(void) {
    actuate_link_t l, k;
    wfs_msg_actuate_state_t m;
    actuate_link_init(&l);
    actuate_link_init(&k);
    size_t n = state_dgram(&m, 0, 2, KITCHEN);
    CHECK_EQ_INT(actuate_link_on_state(&l, &m, n, T0), 0);
    m.acts.a[5].target_id = 77;                                           /* junk after the end */
    m.acts.a[5].kind = 1;
    CHECK_EQ_INT(actuate_link_on_state(&k, &m, n, T0), 0);
    CHECK(memcmp(&l.acts, &k.acts, sizeof l.acts) == 0);
    CHECK_EQ_INT(actuate_find_state(&k.acts, 77, 1), -1);
}

/* ---- a write ------------------------------------------------------------------------------ */

static perm_owner_t owner(uint32_t uid, uint32_t gid, uint32_t mode) {
    perm_owner_t o = { uid, gid, mode };
    return o;
}

static void test_prepare_ok(void) {
    actuate_link_t l;
    wfs_cred_t root = root_cred();
    perm_owner_t node = owner(0, 0, 0664);
    uint32_t want = 99;
    const char *why = "x";
    actuate_link_init(&l);
    hear_kitchen(&l, T0);

    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &ACT, "open\n", 5,
                                      &want, &why), 0);
    CHECK_EQ_INT(want, ACTUATE_DOOR_OPEN);
    CHECK(why == NULL);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &ACT, "closed", 6,
                                      &want, NULL), 0);
    CHECK_EQ_INT(want, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_POWER, LAMP, &root, &node, &ACT, "on\n", 3,
                                      &want, NULL), 0);
    CHECK_EQ_INT(want, ACTUATE_POWER_ON);
    /* a command to a door that is already open still goes out: the plant says what it measures */
    wfs_actuator_t open_row[] = { { CABINET, ACTUATE_KIND_DOOR, ACTUATE_DOOR_OPEN, 0 } };
    wfs_msg_actuate_state_t m;
    size_t n = state_dgram(&m, 0, 1, open_row);
    CHECK_EQ_INT(actuate_link_on_state(&l, &m, n, T0), 0);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &ACT, "open\n", 5,
                                      &want, NULL), 0);
}

static void test_prepare_refusals(void) {
    actuate_link_t l;
    wfs_cred_t root = root_cred(), joe = user_cred(1001);
    perm_owner_t node = owner(0, 0, 0664);          /* root's, group root, others read only */
    perm_owner_t mine = owner(1001, 100, 0664);
    props_actuate_world_t observe = { 0, 0 }, stopped = { 1, 1 }, both = { 0, 1 };
    uint32_t want = 0;
    const char *why = NULL;
    actuate_link_init(&l);
    hear_kitchen(&l, T0);

    /* the text first */
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &ACT, "ajar\n", 5,
                                      &want, NULL), EINVAL);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &ACT, "moving\n", 7,
                                      &want, NULL), EINVAL);        /* a state to read, not to write */
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &ACT, "", 0,
                                      &want, NULL), EINVAL);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_POWER, LAMP, &root, &node, &ACT, "open\n", 5,
                                      &want, NULL), EINVAL);        /* a switch has no "open" */
    /* then the stop, then the mode, then the w bit */
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &stopped,
                                      "open\n", 5, &want, &why), ECANCELED);
    CHECK(why == NULL);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &both, "open\n", 5,
                                      &want, &why), ECANCELED);     /* the stop wins over observe */
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &observe,
                                      "open\n", 5, &want, &why), EROFS);
    CHECK(why != NULL && strstr(why, "observe") != NULL);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &joe, &node, &ACT, "open\n", 5,
                                      &want, &why), EACCES);
    CHECK(why == NULL);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &joe, &mine, &ACT, "open\n", 5,
                                      &want, NULL), 0);             /* his own node: allowed */
}

static void test_prepare_by_the_plants_state(void) {
    actuate_link_t l;
    wfs_cred_t root = root_cred();
    perm_owner_t node = owner(0, 0, 0664);
    uint32_t want = 0;
    wfs_msg_actuate_state_t m;
    actuate_link_init(&l);

    /* nothing heard yet: nothing known, so nothing is sent */
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &ACT, "open\n", 5,
                                      &want, NULL), ENOTCONN);
    /* but who may not write is told that first, not that the world is silent */
    wfs_cred_t joe = user_cred(1001);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &joe, &node, &ACT, "open\n", 5,
                                      &want, NULL), EACCES);

    hear_kitchen(&l, T0);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, 55, &root, &node, &ACT, "open\n", 5,
                                      &want, NULL), ENOENT);        /* no such door */
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, LAMP, &root, &node, &ACT, "open\n", 5,
                                      &want, NULL), ENOENT);        /* a lamp has no door */

    /* the door is moving by the plant's last reading: EBUSY, from the measured state */
    wfs_actuator_t moving[] = { { CABINET, ACTUATE_KIND_DOOR, ACTUATE_DOOR_MOVING, 0 } };
    size_t n = state_dgram(&m, 0, 1, moving);
    CHECK_EQ_INT(actuate_link_on_state(&l, &m, n, T0), 0);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &ACT, "closed\n", 7,
                                      &want, NULL), EBUSY);
    CHECK_EQ_INT(actuate_link_prepare(&l, PROP_ACT_DOOR, CABINET, &root, &node, &ACT, "open\n", 5,
                                      &want, NULL), EBUSY);
}

/* ---- the command and its answer ----------------------------------------------------------- */

static void test_cmd_and_reply(void) {
    actuate_link_t l;
    wfs_msg_actuate_cmd_t c1, c2, h;
    wfs_msg_actuate_reply_t r, got;
    actuate_link_init(&l);
    hear_kitchen(&l, T0);

    uint32_t id1 = actuate_link_make_cmd(&l, CABINET, ACTUATE_KIND_DOOR, ACTUATE_DOOR_OPEN, &c1);
    uint32_t id2 = actuate_link_make_cmd(&l, LAMP, ACTUATE_KIND_POWER, ACTUATE_POWER_ON, &c2);
    CHECK(id1 != 0 && id2 != 0 && id1 != id2);
    CHECK_EQ_INT(c1.hdr.type, WFS_MSG_ACTUATE_CMD);
    CHECK_EQ_INT(c1.hdr.version, WFS_IPC_VERSION);
    CHECK_EQ_INT(c1.hdr.req_id, id1);
    CHECK_EQ_INT(c1.target_id, CABINET);
    CHECK_EQ_INT(c1.kind, ACTUATE_KIND_DOOR);
    CHECK_EQ_INT(c1.state, ACTUATE_DOOR_OPEN);
    CHECK_EQ_INT(c1._pad0, 0);

    uint32_t hid = actuate_link_make_hello(&l, &h);
    CHECK(hid != id1 && hid != id2);
    CHECK_EQ_INT(h.kind, ACTUATE_KIND_NONE);                       /* the plant refuses it, and learns us */
    CHECK_EQ_INT(h.target_id, 0);

    memset(&r, 0, sizeof r);
    wfs_hdr_init(&r.hdr, (uint16_t)(WFS_MSG_ACTUATE_CMD | WFS_MSG_REPLY_BIT), id1);
    r.err = 0;
    r.target_id = CABINET;
    r.kind = ACTUATE_KIND_DOOR;
    r.state = ACTUATE_DOOR_CLOSED;                                 /* told to open, not moved yet */
    CHECK_EQ_INT(actuate_link_parse_reply(&r, sizeof r, id1, &got), 0);
    CHECK_EQ_INT(got.err, 0);
    CHECK_EQ_INT(got.state, ACTUATE_DOOR_CLOSED);
    CHECK_EQ_INT(actuate_link_parse_reply(&r, sizeof r, id2, &got), ENOMSG);   /* an older answer */
    CHECK_EQ_INT(actuate_link_parse_reply(&r, sizeof r - 1, id1, &got), ENOMSG);
    CHECK_EQ_INT(actuate_link_parse_reply(&c1, sizeof c1, id1, &got), ENOMSG);
    r.hdr.version = 1;
    CHECK_EQ_INT(actuate_link_parse_reply(&r, sizeof r, id1, &got), ENOMSG);
}

static void test_req_id_never_zero(void) {
    actuate_link_t l;
    wfs_msg_actuate_cmd_t c;
    actuate_link_init(&l);
    l.next_req = 0xFFFFFFFFu;
    CHECK_EQ_INT(actuate_link_make_cmd(&l, CABINET, ACTUATE_KIND_DOOR, 1, &c), 1);
}

static wfs_msg_actuate_reply_t reply_of(uint32_t id, int err, uint32_t t, uint32_t kind,
                                        uint32_t state) {
    wfs_msg_actuate_reply_t r;
    memset(&r, 0, sizeof r);
    wfs_hdr_init(&r.hdr, (uint16_t)(WFS_MSG_ACTUATE_CMD | WFS_MSG_REPLY_BIT), id);
    r.err = err;
    r.target_id = t;
    r.kind = kind;
    r.state = state;
    return r;
}

static void test_apply_reply(void) {
    actuate_link_t l;
    actuate_link_init(&l);
    hear_kitchen(&l, T0);
    uint32_t v = l.version;

    wfs_msg_actuate_reply_t same = reply_of(1, 0, CABINET, ACTUATE_KIND_DOOR, ACTUATE_DOOR_CLOSED);
    actuate_link_apply_reply(&l, &same, T0 + MS);
    CHECK_EQ_INT(l.version, v);                                    /* nothing new */
    CHECK_EQ_INT(l.last_rx_ns, T0 + MS);

    wfs_msg_actuate_reply_t moved = reply_of(2, 0, CABINET, ACTUATE_KIND_DOOR, ACTUATE_DOOR_MOVING);
    actuate_link_apply_reply(&l, &moved, T0 + 2 * MS);
    CHECK_EQ_INT(actuate_find_state(&l.acts, CABINET, ACTUATE_KIND_DOOR), ACTUATE_DOOR_MOVING);
    CHECK_EQ_INT(l.version, v + 1);

    /* a busy answer carries the state too; the other refusals carry none */
    wfs_msg_actuate_reply_t busy = reply_of(3, EBUSY, CABINET, ACTUATE_KIND_DOOR, ACTUATE_DOOR_OPEN);
    actuate_link_apply_reply(&l, &busy, T0 + 3 * MS);
    CHECK_EQ_INT(actuate_find_state(&l.acts, CABINET, ACTUATE_KIND_DOOR), ACTUATE_DOOR_OPEN);
    wfs_msg_actuate_reply_t gone = reply_of(4, ENOENT, CABINET, ACTUATE_KIND_DOOR, 0);
    actuate_link_apply_reply(&l, &gone, T0 + 4 * MS);
    wfs_msg_actuate_reply_t bad = reply_of(5, EINVAL, 0, 0, 0);
    actuate_link_apply_reply(&l, &bad, T0 + 5 * MS);
    CHECK_EQ_INT(actuate_find_state(&l.acts, CABINET, ACTUATE_KIND_DOOR), ACTUATE_DOOR_OPEN);
    CHECK_EQ_INT(l.last_rx_ns, T0 + 5 * MS);

    /* an answer with a state its kind does not have is not stored */
    wfs_msg_actuate_reply_t odd = reply_of(6, 0, LAMP, ACTUATE_KIND_POWER, 5);
    uint32_t v2 = l.version;
    actuate_link_apply_reply(&l, &odd, T0 + 6 * MS);
    CHECK_EQ_INT(actuate_find_state(&l.acts, LAMP, ACTUATE_KIND_POWER), ACTUATE_POWER_OFF);
    CHECK_EQ_INT(l.version, v2);

    /* an answer before any table is not a table: the link has not "heard" the plant's state */
    actuate_link_t k;
    actuate_link_init(&k);
    actuate_link_apply_reply(&k, &moved, T0);
    CHECK(!k.have);
    CHECK_EQ_INT(k.last_rx_ns, T0);
}

/* ---- a read ------------------------------------------------------------------------------- */

static void test_render(void) {
    actuate_link_t l;
    char buf[16];
    size_t len = 99;
    actuate_link_init(&l);

    CHECK_EQ_INT(actuate_link_render(&l, PROP_ACT_DOOR, CABINET, buf, sizeof buf, &len), ENOTCONN);
    CHECK_EQ_INT(len, 0);
    hear_kitchen(&l, T0);
    CHECK_EQ_INT(actuate_link_render(&l, PROP_ACT_DOOR, CABINET, buf, sizeof buf, &len), 0);
    CHECK_STR_EQ(buf, "closed\n");
    CHECK_EQ_INT(len, 7);
    CHECK_EQ_INT(actuate_link_render(&l, PROP_ACT_POWER, LAMP, buf, sizeof buf, &len), 0);
    CHECK_STR_EQ(buf, "off\n");
    CHECK_EQ_INT(actuate_link_render(&l, PROP_ACT_POWER, CABINET, buf, sizeof buf, &len), ENOENT);
    CHECK_EQ_INT(actuate_link_render(&l, PROP_ACT_DOOR, 55, buf, sizeof buf, &len), ENOENT);
    CHECK_EQ_INT(actuate_link_render(&l, PROP_ACT_DOOR, CABINET, buf, 4, &len), EFBIG);
    CHECK_EQ_INT(actuate_link_render(&l, PROP_ACT_NONE, CABINET, buf, sizeof buf, &len), ENOENT);
    CHECK_EQ_INT(actuate_link_render(NULL, PROP_ACT_DOOR, CABINET, buf, sizeof buf, &len), ENOENT);
}

static void test_why(void) {
    char buf[WFS_WHY_LEN];
    CHECK(actuate_link_why(EBUSY, PROP_ACT_DOOR, "kitchen/cabinet", buf, sizeof buf) > 0);
    CHECK(strstr(buf, "kitchen/cabinet") != NULL && strstr(buf, "moving") != NULL);
    CHECK(actuate_link_why(ENOENT, PROP_ACT_DOOR, "bench", buf, sizeof buf) > 0);
    CHECK_STR_EQ(buf, "bench has no door.\n");
    CHECK(actuate_link_why(ENOENT, PROP_ACT_POWER, "bench", buf, sizeof buf) > 0);
    CHECK_STR_EQ(buf, "bench has no switch.\n");
    CHECK(actuate_link_why(ENOTCONN, PROP_ACT_DOOR, "cabinet", buf, sizeof buf) > 0);
    CHECK(buf[strlen(buf) - 1] == '\n');
    CHECK(actuate_link_why(ETIMEDOUT, PROP_ACT_DOOR, "cabinet", buf, sizeof buf) > 0);
    CHECK(strstr(buf, "Nothing was changed.") != NULL);
    /* an err with no sentence of its own, no buffer, and a buffer too small */
    CHECK_EQ_INT(actuate_link_why(EACCES, PROP_ACT_DOOR, "cabinet", buf, sizeof buf), -1);
    CHECK_EQ_INT(actuate_link_why(0, PROP_ACT_DOOR, "cabinet", buf, sizeof buf), -1);
    CHECK_EQ_INT(actuate_link_why(ETIMEDOUT, PROP_ACT_DOOR, "cabinet", NULL, 8), -1);
    CHECK_EQ_INT(actuate_link_why(ETIMEDOUT, PROP_ACT_DOOR, "cabinet", buf, 0), -1);
    char small[10];
    int n = actuate_link_why(ETIMEDOUT, PROP_ACT_DOOR, "cabinet", small, sizeof small);
    CHECK(n > 0 && (size_t)n < sizeof small && strlen(small) == (size_t)n);
}

/* ---- the hello and the referee's copy ----------------------------------------------------- */

static void test_hello_timing(void) {
    actuate_link_t l;
    actuate_link_init(&l);
    uint64_t gap = (uint64_t)WFS_TREE_ACTUATE_HELLO_MS * MS;

    CHECK(actuate_link_hello_due(&l, T0));                         /* never said anything */
    actuate_link_hello_sent(&l, T0);
    CHECK(!actuate_link_hello_due(&l, T0 + gap - 1));              /* once a gap while it is silent */
    CHECK(actuate_link_hello_due(&l, T0 + gap));

    hear_kitchen(&l, T0 + 2 * gap);
    CHECK(!actuate_link_hello_due(&l, T0 + 2 * gap + gap - 1));    /* the plant is talking */
    CHECK(actuate_link_hello_due(&l, T0 + 3 * gap));               /* it went quiet */
    actuate_link_hello_sent(&l, T0 + 3 * gap);
    CHECK(!actuate_link_hello_due(&l, T0 + 3 * gap + 1));
}

static void test_forward(void) {
    actuate_link_t l;
    wfs_msg_actuate_state_t m;
    uint32_t ver = 0;
    uint64_t gap = (uint64_t)WFS_TREE_ACTUATE_RESEND_MS * MS;
    actuate_link_init(&l);

    CHECK(!actuate_link_fwd_due(&l, T0));
    hear_kitchen(&l, T0);
    CHECK(actuate_link_fwd_due(&l, T0));                           /* the first table is owed */
    actuate_link_fwd_make(&l, &m, &ver);
    CHECK_EQ_INT(m.hdr.type, WFS_MSG_ACTUATE_STATE);
    CHECK_EQ_INT(m.hdr.version, WFS_IPC_VERSION);
    CHECK_EQ_INT(m.acts.n, 2);
    CHECK(memcmp(&m.acts, &l.acts, sizeof m.acts) == 0);
    CHECK_EQ_INT(ver, l.version);
    actuate_link_fwd_done(&l, ver, 1, T0);
    CHECK(!actuate_link_fwd_due(&l, T0 + gap - 1));                /* nothing changed: wait */
    CHECK(actuate_link_fwd_due(&l, T0 + gap));                     /* a refresh, for a restarted referee */

    /* a change goes out at once, not at the next refresh */
    wfs_msg_actuate_reply_t moved = reply_of(2, 0, CABINET, ACTUATE_KIND_DOOR, ACTUATE_DOOR_MOVING);
    actuate_link_apply_reply(&l, &moved, T0 + 10 * MS);
    CHECK(actuate_link_fwd_due(&l, T0 + 10 * MS));

    /* the referee was not there: try again after a gap, not on every pass */
    actuate_link_fwd_make(&l, &m, &ver);
    actuate_link_fwd_done(&l, ver, 0, T0 + 20 * MS);
    CHECK(!actuate_link_fwd_due(&l, T0 + 30 * MS));
    CHECK(actuate_link_fwd_due(&l, T0 + 20 * MS + gap));
    actuate_link_fwd_make(&l, &m, &ver);
    actuate_link_fwd_done(&l, ver, 1, T0 + 20 * MS + gap);
    CHECK(!actuate_link_fwd_due(&l, T0 + 20 * MS + gap + 1));

    /* a change that lands while a forward is on its way is not lost: the version it carried is
     * what counts as sent */
    actuate_link_fwd_make(&l, &m, &ver);
    wfs_msg_actuate_reply_t shut = reply_of(3, 0, CABINET, ACTUATE_KIND_DOOR, ACTUATE_DOOR_CLOSED);
    actuate_link_apply_reply(&l, &shut, T0 + 40 * MS + gap);
    actuate_link_fwd_done(&l, ver, 1, T0 + 40 * MS + gap);
    CHECK(actuate_link_fwd_due(&l, T0 + 40 * MS + gap + 1));
}

int main(void) {
    test_rx_kind();
    test_state_taken();
    test_state_refused();
    test_state_rows_past_n_are_not_kept();
    test_prepare_ok();
    test_prepare_refusals();
    test_prepare_by_the_plants_state();
    test_cmd_and_reply();
    test_req_id_never_zero();
    test_apply_reply();
    test_render();
    test_why();
    test_hello_timing();
    test_forward();
    return UT_DONE();
}
