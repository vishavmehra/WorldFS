/* qnx/tree/actuate_link.h -- the tree's end of the link to the plant's doors and switches (pure;
 * P1-6, P1-7).
 *
 * A write to .door or .power is a command to the world: it goes to the plant as a
 * WFS_MSG_ACTUATE_CMD datagram, and the plant answers with the state it measures afterwards. The
 * plant also sends the whole table of states (WFS_MSG_ACTUATE_STATE) after every command it took,
 * whenever a state changes on its own, and to a sender it has not heard from. This file holds
 * everything about that exchange that needs no socket and no clock of its own: what a datagram has
 * to look like to be believed, the table the tree keeps of the plant's last word, the checks a
 * write has to pass before it is sent, the errno the writer gets back, the text of a read, and
 * when the referee is owed the table. actuate_net.c (glue) holds the socket and calls these.
 *
 * What a write answers, in the order it is looked for:
 *   EINVAL     the text is not exactly one of the words of props_actuate.h
 *   ECANCELED  the emergency stop is latched              (props_actuate_check_write)
 *   EROFS      the mode is observe                        (props_actuate_check_write)
 *   EACCES     the caller has no w bit on the node        (props_actuate_check_write)
 *   EBUSY      the door is moving, by the plant's own last reading
 *   ENOTCONN   the plant has not answered yet, so no state is known
 *   ENOENT     the plant's table has no such door or switch
 *   ETIMEDOUT  the command went out and no answer came in time          (actuate_net.c)
 *   then the err of the plant's reply: 0, EINVAL, ENOENT or EBUSY (actuate_msg.h).
 * PROPOSED: ENOTCONN and ETIMEDOUT are this lane's choice; spec 8.1 has no row for a world that
 * does not answer.
 *
 * No QNX call, no allocation, no clock: callers pass the time in.
 */
#ifndef WFS_ACTUATE_LINK_H
#define WFS_ACTUATE_LINK_H

#include <stddef.h>
#include <stdint.h>

#include "props_actuate.h"
#include "../referee/actuate.h"
#include "../referee/actuate_msg.h"

/* CONFIG-REQUEST (all five): tunables for wfs-tree's plant link; move to config.h. */
#define WFS_TREE_ACTUATE_PORT       47005   /* the plant's command port (env WFS_PLANT_ACTUATE_PORT) */
#define WFS_TREE_ACTUATE_REPLY_MS   1000    /* longest a write waits for the plant's answer */
#define WFS_TREE_ACTUATE_HELLO_MS   1000    /* silence after which the tree says hello again */
#define WFS_TREE_ACTUATE_RESEND_MS  1000    /* how often the referee gets the table again */
#define WFS_TREE_ACTUATE_RX_MAX     16      /* datagrams one pass reads, so a flood cannot hold it */

typedef struct {
    wfs_actuators_t acts;       /* the plant's last table; all zero until the first one arrives */
    int      have;              /* 1 once the plant has said anything that was believed */
    uint32_t next_req;          /* the req_id of the last command made (never 0) */
    uint32_t version;           /* changes whenever acts does, so a forward knows it is owed */
    uint32_t sent_version;      /* the version the referee last got */
    int      fwd_failed;        /* the last forward to the referee did not get through */
    uint64_t last_rx_ns;        /* the last datagram that was believed */
    uint64_t last_hello_ns;
    uint64_t last_fwd_ns;
} actuate_link_t;

void actuate_link_init(actuate_link_t *l);

/* What a datagram from the plant is, by its header alone: no checks of the rest. */
typedef enum { ACT_RX_JUNK = 0, ACT_RX_STATE, ACT_RX_REPLY } actuate_rx_e;
actuate_rx_e actuate_link_rx_kind(const void *buf, size_t n);

/* A state message: believed only if it is the right size, type and version and the table passes
 * actuate_table_check. 0 and the table replaced, or EBADMSG and the table left as it was. */
int actuate_link_on_state(actuate_link_t *l, const void *buf, size_t n, uint64_t now_ns);

/* The plant is there (it answered something) though it told nothing new. */
void actuate_link_note_alive(actuate_link_t *l, uint64_t now_ns);

/* The command for a write. Returns its req_id. */
uint32_t actuate_link_make_cmd(actuate_link_t *l, uint32_t target_id, uint32_t kind,
                               uint32_t state, wfs_msg_actuate_cmd_t *out);

/* A command that names no kind: the plant refuses it (EINVAL) but learns who is writing and sends
 * the whole table. It is how the tree makes itself known after either side restarts. */
uint32_t actuate_link_make_hello(actuate_link_t *l, wfs_msg_actuate_cmd_t *out);

/* Is the datagram the answer to command req_id? 0 and *out filled, or ENOMSG (another message, an
 * answer to an older command, a wrong size or version: keep waiting). */
int actuate_link_parse_reply(const void *buf, size_t n, uint32_t req_id,
                             wfs_msg_actuate_reply_t *out);

/* What an answer says about the state of its target goes into the table, so a read right after a
 * write is not behind the plant. Only an answer with err 0 or EBUSY carries a state. */
void actuate_link_apply_reply(actuate_link_t *l, const wfs_msg_actuate_reply_t *r,
                              uint64_t now_ns);

/* The checks of a write, before anything is sent. 0 and *want set, or one of the errnos above up
 * to ENOENT. On EROFS *why is the sentence of content.md 4.2 (props_actuate_check_write); else NULL. */
int actuate_link_prepare(const actuate_link_t *l, props_actuate_id_e id, uint32_t target_id,
                         const wfs_cred_t *cred, const perm_owner_t *node,
                         const props_actuate_world_t *world, const char *text, size_t len,
                         uint32_t *want, const char **why);

/* The text of a read: 0 and *len set, ENOTCONN (no table yet), ENOENT (the table has no such
 * entry) or EFBIG (buf is too small). */
int actuate_link_render(const actuate_link_t *l, props_actuate_id_e id, uint32_t target_id,
                        char *buf, size_t cap, size_t *len);

/* The sentence that goes with a refusal, for the writer's .wfs/why: the length, or -1 when there
 * is none for this err. path is the place's name below /world. Covers ENOENT, EBUSY, ENOTCONN and
 * ETIMEDOUT; the others have their own (ECANCELED, EROFS) or none. PLACEHOLDER: content.md 4.2
 * has no rows for these. */
int actuate_link_why(int err, props_actuate_id_e id, const char *path, char *buf, size_t cap);

/* The silence is long enough for a hello (also true before the first word ever came). */
int  actuate_link_hello_due(const actuate_link_t *l, uint64_t now_ns);
void actuate_link_hello_sent(actuate_link_t *l, uint64_t now_ns);

/* Is the referee owed the table? A change goes out at once unless the last try failed, then
 * every WFS_TREE_ACTUATE_RESEND_MS; an unchanged table goes out that often, so a referee that
 * restarted learns it again. Nothing goes before the plant has said anything. */
int  actuate_link_fwd_due(const actuate_link_t *l, uint64_t now_ns);
/* The message to send; the table is copied, so the caller may send it without holding a lock. */
void actuate_link_fwd_make(const actuate_link_t *l, wfs_msg_actuate_state_t *out,
                           uint32_t *version);
/* After the send: ok is 1 when the referee answered with no error. version is what fwd_make gave. */
void actuate_link_fwd_done(actuate_link_t *l, uint32_t version, int ok, uint64_t now_ns);

#endif /* WFS_ACTUATE_LINK_H */
