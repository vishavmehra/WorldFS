/* qnx/tree/actuate_net.c -- .door and .power, from the file to the plant and back (see
 * actuate_net.h). What to say and when; the socket itself is actuate_sock.c's, and the checks and
 * the datagram layouts are actuate_link.c's. Built with the pure files: it makes no QNX call
 * of its own. */
#include "actuate_net.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "actuate_link.h"
#include "actuate_sock.h"
#include "tl_log.h"
#include "../referee/why.h"

#define RX_BUF        1024              /* a state message is 528 bytes; a longer datagram is junk */
#define OPEN_RETRY_NS (5ull * 1000000000ull)
#define MS_NS         1000000ull

struct tree_actuate {
    actuate_link_t  link;               /* the table and the timers; `lock` guards it */
    pthread_mutex_t lock;               /* short: never held across a socket wait or a message */
    pthread_mutex_t io;                 /* the socket: held by a write from its send to its answer */
    int      fd;                        /* -1 while the socket is not open */
    uint64_t next_open_ns;              /* the earliest time of the next try to open it */
    int      said_up, said_down;        /* one line each in the log per episode, not one per pass */
};

static props_actuate_id_e prop_of(const tl_node_t *n) {
    return n->sel == RES_SEL_DOOR ? PROP_ACT_DOOR : PROP_ACT_POWER;
}

static struct tree_actuate *make(void) {
    struct tree_actuate *ta = calloc(1, sizeof *ta);
    if (ta == NULL) {
        return NULL;
    }
    actuate_link_init(&ta->link);
    pthread_mutex_init(&ta->lock, NULL);
    pthread_mutex_init(&ta->io, NULL);
    ta->fd = -1;
    return ta;
}

/* Made on first use, once: the pointer never changes after that. */
static struct tree_actuate *get(tree_ctx_t *c) {
    pthread_mutex_lock(&c->lock);
    if (c->actuate == NULL) {
        c->actuate = make();
    }
    struct tree_actuate *ta = c->actuate;
    pthread_mutex_unlock(&c->lock);
    return ta;
}

/* ---- the socket ---------------------------------------------------------------------------- */

static uint16_t plant_port(void) {
    const char *e = getenv("WFS_PLANT_ACTUATE_PORT");
    char *end = NULL;
    unsigned long v = e != NULL ? strtoul(e, &end, 10) : 0;
    return (e != NULL && *e != '\0' && *end == '\0' && v >= 1 && v <= 65535)
               ? (uint16_t)v : (uint16_t)WFS_TREE_ACTUATE_PORT;
}

/* Caller holds io. */
static void try_open(struct tree_actuate *ta, uint64_t now) {
    if (ta->fd >= 0 || now < ta->next_open_ns) {
        return;
    }
    ta->next_open_ns = now + OPEN_RETRY_NS;
    const char *ip = getenv("WFS_HOST_ADDR");
    if (ip == NULL || ip[0] == '\0') {
        if (!ta->said_down) {
            fprintf(stderr, "wfs-tree: WFS_HOST_ADDR is not set; .door and .power cannot reach "
                            "the plant\n");
            ta->said_down = 1;
        }
        return;
    }
    int fd = act_sock_open(ip, plant_port());
    if (fd < 0) {
        if (!ta->said_down) {
            fprintf(stderr, "wfs-tree: the plant link to %s did not open (errno %d); trying again "
                            "every few seconds\n", ip, -fd);
            ta->said_down = 1;
        }
        return;
    }
    ta->fd = fd;
    ta->said_down = 0;
}

/* One datagram from the plant. A state goes into the table; a reply that is not the one being
 * waited for (want_req 0 waits for none) only shows the plant is there. Returns 1 when it is the
 * reply to want_req. Caller holds io. */
static int take(struct tree_actuate *ta, const void *buf, size_t n, uint32_t want_req,
                wfs_msg_actuate_reply_t *reply) {
    uint64_t now = tree_mono_ns();
    int got = 0;
    pthread_mutex_lock(&ta->lock);
    switch (actuate_link_rx_kind(buf, n)) {
    case ACT_RX_STATE:
        if (actuate_link_on_state(&ta->link, buf, n, now) == 0 && !ta->said_up) {
            fprintf(stderr, "wfs-tree: the plant answers; %u doors and switches\n",
                    (unsigned)ta->link.acts.n);
            ta->said_up = 1;
        }
        break;
    case ACT_RX_REPLY:
        if (want_req != 0 && actuate_link_parse_reply(buf, n, want_req, reply) == 0) {
            got = 1;
        } else if (n == sizeof(wfs_msg_actuate_reply_t)) {
            actuate_link_note_alive(&ta->link, now);
        }
        break;
    default:
        break;
    }
    pthread_mutex_unlock(&ta->lock);
    return got;
}

/* Reads what is queued, a bounded number of datagrams. Caller holds io. */
static void drain(struct tree_actuate *ta) {
    unsigned char buf[RX_BUF];
    size_t n = 0;
    for (int i = 0; i < WFS_TREE_ACTUATE_RX_MAX; i++) {
        if (act_sock_recv(ta->fd, buf, sizeof buf, 0, &n) != 0) {
            break;
        }
        (void)take(ta, buf, n, 0, NULL);
    }
}

/* One command and its answer. 0 with *reply set, or the errno of the failure to get one:
 * ETIMEDOUT when the plant did not answer in time. Caller holds io. */
static int exchange(struct tree_actuate *ta, const wfs_msg_actuate_cmd_t *cmd,
                    wfs_msg_actuate_reply_t *reply) {
    unsigned char buf[RX_BUF];
    size_t n = 0;
    drain(ta);                                      /* an old answer must not be taken for this one */
    int err = act_sock_send(ta->fd, cmd, sizeof *cmd);
    if (err != 0) {
        return err;
    }
    uint64_t deadline = tree_mono_ns() + (uint64_t)WFS_TREE_ACTUATE_REPLY_MS * MS_NS;
    for (;;) {
        uint64_t now = tree_mono_ns();
        if (now >= deadline) {
            return ETIMEDOUT;
        }
        int ms = (int)((deadline - now + MS_NS - 1) / MS_NS);
        err = act_sock_recv(ta->fd, buf, sizeof buf, ms, &n);
        if (err == EAGAIN || err == EINTR) {
            continue;                               /* the deadline above decides when to stop */
        }
        if (err != 0) {
            return err;
        }
        if (take(ta, buf, n, cmd->hdr.req_id, reply)) {
            return 0;
        }
    }
}

/* ---- the referee's copy -------------------------------------------------------------------- */

static void forward(tree_ctx_t *c, struct tree_actuate *ta) {
    wfs_msg_actuate_state_t m;
    wfs_msg_status_t rep;
    uint32_t version = 0;
    pthread_mutex_lock(&ta->lock);
    int due = actuate_link_fwd_due(&ta->link, tree_mono_ns());
    if (due) {
        actuate_link_fwd_make(&ta->link, &m, &version);
    }
    pthread_mutex_unlock(&ta->lock);
    if (!due) {
        return;
    }
    memset(&rep, 0, sizeof rep);
    int err = tree_send(c->referee_coid, &m, sizeof m, &rep, sizeof rep);
    int ok = err == 0 && rep.err == 0;
    pthread_mutex_lock(&ta->lock);
    actuate_link_fwd_done(&ta->link, version, ok, tree_mono_ns());
    pthread_mutex_unlock(&ta->lock);
}

void tree_actuate_poll(tree_ctx_t *c) {
    struct tree_actuate *ta = get(c);
    if (ta == NULL) {
        return;
    }
    if (pthread_mutex_trylock(&ta->io) == 0) {      /* a write is talking to the plant: not now */
        uint64_t now = tree_mono_ns();
        try_open(ta, now);
        if (ta->fd >= 0) {
            drain(ta);
            pthread_mutex_lock(&ta->lock);
            int hello = actuate_link_hello_due(&ta->link, now);
            wfs_msg_actuate_cmd_t h;
            if (hello) {
                (void)actuate_link_make_hello(&ta->link, &h);
                actuate_link_hello_sent(&ta->link, now);
            }
            pthread_mutex_unlock(&ta->lock);
            if (hello) {
                (void)act_sock_send(ta->fd, &h, sizeof h);
            }
        }
        pthread_mutex_unlock(&ta->io);
    }
    forward(c, ta);
}

/* ---- a read -------------------------------------------------------------------------------- */

int tree_actuate_render(tree_ctx_t *c, const tl_node_t *n, char *buf, size_t cap, size_t *len) {
    *len = 0;
    struct tree_actuate *ta = get(c);
    if (ta == NULL) {
        return ENOTCONN;
    }
    pthread_mutex_lock(&ta->lock);
    int err = actuate_link_render(&ta->link, prop_of(n), n->id, buf, cap, len);
    pthread_mutex_unlock(&ta->lock);
    return err;
}

/* ---- a write ------------------------------------------------------------------------------- */

/* The sentence of content.md 4.2 for a stopped world, with the time of the stop. */
static void why_stopped(tree_ctx_t *c, uint32_t uid) {
    char why[WFS_WHY_LEN], hms[WFS_TIME_LEN];
    wfs_civil_t civ;
    uint32_t ms = 0;
    uint64_t t_ns = tree_stop_wall_ns(c);
    hms[0] = '\0';
    if (t_ns != 0 && tree_civil_of(t_ns, &civ, &ms) == 0) {
        snprintf(hms, sizeof hms, "%02d:%02d:%02d", civ.hour, civ.min, civ.sec);
    }
    why_format_stopped(why, sizeof why, hms[0] != '\0' ? hms : "an earlier time");
    tree_why_set(c, uid, why);
}

/* What the writer is told in .wfs/why, and the audit line. why is the sentence the checks gave
 * (observe), or NULL. */
static void report(tree_ctx_t *c, const tree_open_t *o, props_actuate_id_e id, int err,
                   const char *data, size_t len, const char *why, uint64_t t0) {
    char word[16] = "", place[TL_MAX_PATH], leaf[TL_MAX_PATH], text[WFS_WHY_LEN];
    uint32_t state = 0;
    if (props_actuate_parse(id, data, len, &state) == 0 &&
        props_actuate_format(id, state, word, sizeof word) > 0) {
        word[strcspn(word, "\n")] = '\0';
    } else {
        word[0] = '\0';
    }
    if (err == 0) {
        tree_why_clear(c, o->cred.uid);
    } else if (err == ECANCELED) {
        why_stopped(c, o->cred.uid);
    } else if (why != NULL) {
        tree_why_set(c, o->cred.uid, why);
    } else if (tl_path_split(o->path, place, sizeof place, leaf, sizeof leaf) == 0 &&
               actuate_link_why(err, id, place, text, sizeof text) > 0) {
        tree_why_set(c, o->cred.uid, text);
    }
    uint64_t dt_ms = (tree_mono_ns() - t0) / MS_NS;
    tree_audit(c, &o->cred, id == PROP_ACT_DOOR ? "door" : "power", o->path, word, err, NULL,
               dt_ms > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)dt_ms);
}

int tree_actuate_write(tree_ctx_t *c, const tree_open_t *o, const char *data, size_t len) {
    const tl_node_t *n = &o->node;
    props_actuate_id_e id = prop_of(n);
    const props_actuate_info_t *info = props_actuate_info(id);
    uint64_t t0 = tree_mono_ns();
    wfs_cred_t cred;
    perm_owner_t owner = { n->uid, n->gid, n->mode };
    props_actuate_world_t world;
    const char *why = NULL;
    uint32_t want = 0;
    int err;

    tl_to_cred(&o->cred, &cred);
    pthread_mutex_lock(&c->lock);
    world.act = c->mode != TREE_MODE_OBSERVE;
    pthread_mutex_unlock(&c->lock);
    world.stopped = tree_stop_latched(c) != 0;

    struct tree_actuate *ta = get(c);
    if (ta == NULL || info == NULL) {
        err = ENOMEM;
    } else {
        wfs_msg_actuate_cmd_t cmd;
        wfs_msg_actuate_reply_t reply;
        pthread_mutex_lock(&ta->io);                /* one write at the plant at a time */
        pthread_mutex_lock(&ta->lock);
        err = actuate_link_prepare(&ta->link, id, n->id, &cred, &owner, &world, data, len, &want,
                                   &why);
        if (err == 0) {
            (void)actuate_link_make_cmd(&ta->link, n->id, info->kind, want, &cmd);
        }
        pthread_mutex_unlock(&ta->lock);
        if (err == 0) {
            err = ta->fd < 0 ? ENOTCONN : exchange(ta, &cmd, &reply);
            if (err == 0) {                         /* the plant answered: its word is the result */
                pthread_mutex_lock(&ta->lock);
                actuate_link_apply_reply(&ta->link, &reply, tree_mono_ns());
                pthread_mutex_unlock(&ta->lock);
                err = reply.err;
            }
        }
        pthread_mutex_unlock(&ta->io);
        forward(c, ta);                             /* the new state reaches the referee at once */
    }
    report(c, o, id, err, data, len, why, t0);
    return err;
}
