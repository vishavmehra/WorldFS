/* qnx/tree/actuate_link.c -- the tree's end of the link to the plant's doors and switches (pure).
 * See actuate_link.h for what each call is for. */
#include "actuate_link.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

/* The sentences are PLACEHOLDERs: content.md 4.2 has no rows for them. */
#define WHY_PATH_MAX (WFS_NAME_LEN * 4)

void actuate_link_init(actuate_link_t *l) {
    memset(l, 0, sizeof *l);
}

/* ---- what came in ------------------------------------------------------------------------- */

actuate_rx_e actuate_link_rx_kind(const void *buf, size_t n) {
    wfs_msg_hdr_t h;
    if (buf == NULL || n < sizeof h) {
        return ACT_RX_JUNK;
    }
    memcpy(&h, buf, sizeof h);
    if (h.version != WFS_IPC_VERSION) {
        return ACT_RX_JUNK;
    }
    if (h.type == WFS_MSG_ACTUATE_STATE) {
        return ACT_RX_STATE;
    }
    if (h.type == (uint16_t)(WFS_MSG_ACTUATE_CMD | WFS_MSG_REPLY_BIT)) {
        return ACT_RX_REPLY;
    }
    return ACT_RX_JUNK;
}

static void heard(actuate_link_t *l, uint64_t now_ns) {
    l->have = 1;
    l->last_rx_ns = now_ns;
}

void actuate_link_note_alive(actuate_link_t *l, uint64_t now_ns) {
    if (l != NULL) {
        l->last_rx_ns = now_ns;
    }
}

int actuate_link_on_state(actuate_link_t *l, const void *buf, size_t n, uint64_t now_ns) {
    wfs_msg_actuate_state_t m;
    if (l == NULL || actuate_link_rx_kind(buf, n) != ACT_RX_STATE || n != sizeof m) {
        return EBADMSG;
    }
    memcpy(&m, buf, sizeof m);                         /* the buffer may not be aligned */
    if (actuate_table_check(&m.acts) != 0) {
        return EBADMSG;
    }
    /* Rows from n up are not looked at by the check and not kept: only what was said is stored,
     * so two tables that say the same compare equal. */
    wfs_actuators_t t;
    memset(&t, 0, sizeof t);
    t.n = m.acts.n;
    memcpy(t.a, m.acts.a, m.acts.n * sizeof t.a[0]);
    if (!l->have || memcmp(&t, &l->acts, sizeof t) != 0) {
        l->acts = t;
        l->version++;
    }
    heard(l, now_ns);
    return 0;
}

int actuate_link_parse_reply(const void *buf, size_t n, uint32_t req_id,
                             wfs_msg_actuate_reply_t *out) {
    wfs_msg_actuate_reply_t r;
    if (actuate_link_rx_kind(buf, n) != ACT_RX_REPLY || n != sizeof r) {
        return ENOMSG;
    }
    memcpy(&r, buf, sizeof r);
    if (r.hdr.req_id != req_id) {
        return ENOMSG;                                 /* the answer to an older command */
    }
    *out = r;
    return 0;
}

void actuate_link_apply_reply(actuate_link_t *l, const wfs_msg_actuate_reply_t *r,
                              uint64_t now_ns) {
    if (l == NULL || r == NULL) {
        return;
    }
    l->last_rx_ns = now_ns;                            /* the plant is there; its table may not be */
    if (r->err != 0 && r->err != EBUSY) {
        return;
    }
    int before = actuate_find_state(&l->acts, r->target_id, r->kind);
    if (before == (int)r->state) {
        return;
    }
    wfs_actuators_t t = l->acts;
    if (actuate_set_state(&t, r->target_id, r->kind, r->state) != 0) {
        return;                                        /* a state the kind has not, or no room */
    }
    l->acts = t;
    l->version++;
}

/* ---- what goes out ------------------------------------------------------------------------ */

static uint32_t next_req(actuate_link_t *l) {
    if (++l->next_req == 0) {
        l->next_req = 1;                               /* 0 is "no command" in a state message */
    }
    return l->next_req;
}

uint32_t actuate_link_make_cmd(actuate_link_t *l, uint32_t target_id, uint32_t kind,
                               uint32_t state, wfs_msg_actuate_cmd_t *out) {
    uint32_t id = next_req(l);
    memset(out, 0, sizeof *out);
    wfs_hdr_init(&out->hdr, WFS_MSG_ACTUATE_CMD, id);
    out->target_id = target_id;
    out->kind = kind;
    out->state = state;
    return id;
}

uint32_t actuate_link_make_hello(actuate_link_t *l, wfs_msg_actuate_cmd_t *out) {
    return actuate_link_make_cmd(l, 0, ACTUATE_KIND_NONE, 0, out);
}

/* ---- a write and a read ------------------------------------------------------------------- */

int actuate_link_prepare(const actuate_link_t *l, props_actuate_id_e id, uint32_t target_id,
                         const wfs_cred_t *cred, const perm_owner_t *node,
                         const props_actuate_world_t *world, const char *text, size_t len,
                         uint32_t *want, const char **why) {
    if (why != NULL) {
        *why = NULL;
    }
    const props_actuate_info_t *info = props_actuate_info(id);
    if (l == NULL || info == NULL || want == NULL) {
        return EINVAL;
    }
    int err = props_actuate_parse(id, text, len, want);
    if (err != 0) {
        return err;
    }
    int cur = actuate_find_state(&l->acts, target_id, info->kind);
    err = props_actuate_check_write(id, cred, node, world, cur < 0 ? 0u : (uint32_t)cur, why);
    if (err != 0) {
        return err;
    }
    if (cur < 0) {
        return l->have ? ENOENT : ENOTCONN;
    }
    return 0;
}

int actuate_link_render(const actuate_link_t *l, props_actuate_id_e id, uint32_t target_id,
                        char *buf, size_t cap, size_t *len) {
    const props_actuate_info_t *info = props_actuate_info(id);
    *len = 0;
    if (l == NULL || info == NULL) {
        return ENOENT;
    }
    int cur = actuate_find_state(&l->acts, target_id, info->kind);
    if (cur < 0) {
        return l->have ? ENOENT : ENOTCONN;
    }
    int n = props_actuate_format(id, (uint32_t)cur, buf, cap);
    if (n < 0) {
        return EFBIG;
    }
    *len = (size_t)n;
    return 0;
}

int actuate_link_why(int err, props_actuate_id_e id, const char *path, char *buf, size_t cap) {
    const char *what = id == PROP_ACT_DOOR ? "door" : "switch";
    int w;
    if (buf == NULL || cap == 0) {
        return -1;
    }
    if (path == NULL) {
        path = "";
    }
    switch (err) {
    case EBUSY:
        return actuate_format_moving(buf, cap, path);
    case ENOENT:
        w = snprintf(buf, cap, "%.*s has no %s.\n", WHY_PATH_MAX, path, what);
        break;
    case ENOTCONN:
        w = snprintf(buf, cap, "%.*s cannot be reached: the world has not answered yet.\n",
                     WHY_PATH_MAX, path);
        break;
    case ETIMEDOUT:
        w = snprintf(buf, cap, "%.*s did not answer in time. Nothing was changed.\n",
                     WHY_PATH_MAX, path);
        break;
    default:
        return -1;
    }
    return w < 0 ? -1 : ((size_t)w >= cap ? (int)(cap - 1) : w);
}

/* ---- the hello and the referee's copy ------------------------------------------------------ */

#define MS_NS 1000000ull

int actuate_link_hello_due(const actuate_link_t *l, uint64_t now_ns) {
    uint64_t gap = (uint64_t)WFS_TREE_ACTUATE_HELLO_MS * MS_NS;
    if (!l->have) {
        return l->last_hello_ns == 0 || now_ns - l->last_hello_ns >= gap;
    }
    return now_ns - l->last_rx_ns >= gap && now_ns - l->last_hello_ns >= gap;
}

void actuate_link_hello_sent(actuate_link_t *l, uint64_t now_ns) {
    l->last_hello_ns = now_ns;
}

int actuate_link_fwd_due(const actuate_link_t *l, uint64_t now_ns) {
    uint64_t gap = (uint64_t)WFS_TREE_ACTUATE_RESEND_MS * MS_NS;
    if (!l->have) {
        return 0;
    }
    int aged = l->last_fwd_ns == 0 || now_ns - l->last_fwd_ns >= gap;
    if (l->version != l->sent_version) {
        return !l->fwd_failed || aged;
    }
    return aged;
}

void actuate_link_fwd_make(const actuate_link_t *l, wfs_msg_actuate_state_t *out,
                           uint32_t *version) {
    memset(out, 0, sizeof *out);
    wfs_hdr_init(&out->hdr, WFS_MSG_ACTUATE_STATE, 0);
    out->acts = l->acts;
    *version = l->version;
}

void actuate_link_fwd_done(actuate_link_t *l, uint32_t version, int ok, uint64_t now_ns) {
    l->last_fwd_ns = now_ns;
    l->fwd_failed = !ok;
    if (ok) {
        l->sent_version = version;
    }
}
