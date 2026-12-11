/* qnx/tree/actuate_net.h -- .door and .power, from the file to the plant and back (P1-6, P1-7).
 *
 * The three calls the glue of wfs-tree makes. A write to .door or .power that passes its checks
 * (actuate_link.h) becomes a WFS_MSG_ACTUATE_CMD datagram to the plant, and the writer is
 * answered with the errno of the plant's reply. A read shows the state the plant last reported.
 * Every state the plant reports is also sent on to wfs-referee, so a move into a closed cabinet
 * is refused (EBUSY) by the measured state and not by what anybody asked for.
 *
 * Where the plant is: the environment, like wfs-armdrv. WFS_HOST_ADDR is the plant's address
 * (no default: a wrong one looks healthy and reaches the wrong machine); WFS_PLANT_ACTUATE_PORT
 * is its command port (default WFS_TREE_ACTUATE_PORT). With no address the link stays down and
 * the files answer ENOTCONN. The state lives in tree_ctx_t::actuate, made on first use.
 *
 * Threads: the resource manager's pool calls render and write; the timer pulse calls poll. One
 * lock, inside the link, covers the table and the socket, and a write holds it from the send to
 * the reply (at most WFS_TREE_ACTUATE_REPLY_MS), so the poll skips its turn rather than wait.
 */
#ifndef WFS_ACTUATE_NET_H
#define WFS_ACTUATE_NET_H

#include <stddef.h>

#include "resolve.h"
#include "tree_ctx.h"

/* Is this node a .door or a .power file? */
static inline int tree_actuate_is_prop(const tl_node_t *n) {
    return n != NULL && n->kind == TK_PROPERTY &&
           (n->sel == RES_SEL_DOOR || n->sel == RES_SEL_POWER);
}

/* The text of the file into buf. 0 and *len, or ENOTCONN (the plant has said nothing yet),
 * ENOENT (it has no such door or switch), EFBIG. */
int  tree_actuate_render(tree_ctx_t *c, const tl_node_t *n, char *buf, size_t cap, size_t *len);

/* A write of data[0..len) by the opener of o. 0, or the errno the writer sees (actuate_link.h
 * lists them). Sets .wfs/why for a refusal that has a sentence, clears it after a success, and
 * writes an audit line either way. */
int  tree_actuate_write(tree_ctx_t *c, const tree_open_t *o, const char *data, size_t len);

/* Called from the timer pulse: opens the socket when it is not open, reads what the plant sent,
 * says hello when it has been silent, and keeps the referee's copy of the table up to date. */
void tree_actuate_poll(tree_ctx_t *c);

#endif /* WFS_ACTUATE_NET_H */
