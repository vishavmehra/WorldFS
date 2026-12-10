/* qnx/referee/actuate_msg.h -- the messages that carry door and switch commands and states
 * between the tree and the plant (pure; P1-6, P1-7).
 *
 * IPC-REQUEST. ipc.h is protected, so the layouts are proposed here. The block guarded by
 * WFS_IPC_ACTUATE_DEFINED holds the type codes and the three structs. When ipc.h takes the
 * messages over it defines that macro after its own copy and the block drops out; the size
 * checks below the block stay, and then apply to ipc.h's types by name. The host plant mirrors
 * the layouts in host/plant/actuate_cmd.py, and tests/py/test_actuate_cmd.py compares the two
 * against the compiled sizes of this header.
 *
 *   tree  -> plant   WFS_MSG_ACTUATE_CMD     one command: open or close a door, switch on or off.
 *                                            The tree sends it after a .door or .power write
 *                                            has passed the mode, stop and w-bit checks and the
 *                                            referee's judgement (props_actuate.h).
 *   plant -> tree    WFS_MSG_ACTUATE_CMD | WFS_MSG_REPLY_BIT
 *                                            the answer, with the state the plant reads back.
 *   plant -> tree    WFS_MSG_ACTUATE_STATE   the whole table: after every command the plant
 *                                            applied, whenever a state changes on its own (a
 *                                            door that reached its stop), and to a new sender.
 *                                            The tree hands a copy to the referee.
 *
 * The plant owns the state: a command is not a state. A reply says what the plant measures after
 * it took the command in (a door that was told to open still reads closed until it has moved).
 * A command the plant cannot apply changes nothing. The err of a reply is 0 or:
 *   EINVAL   a version, size, kind or state it does not know (a door cannot be told "moving")
 *   ENOENT   no door or switch of that kind on that target
 *   EBUSY    the door is moving (the reply's state says ACTUATE_DOOR_MOVING); try again
 *            once it has stopped
 *
 * The messages travel as datagrams like WFS_MSG_ARM_CMD, so a message that is cut short or
 * oversize arrives whole or not at all: the plant refuses it (EINVAL) or drops it, and never
 * applies half of it.
 */
#ifndef WFS_ACTUATE_MSG_H
#define WFS_ACTUATE_MSG_H

#include <errno.h>
#include <stdint.h>

#include "actuate.h"
#include "ipc.h"

#ifndef WFS_IPC_ACTUATE_DEFINED
#define WFS_IPC_ACTUATE_DEFINED

#define WFS_MSG_ACTUATE_CMD    (WFS_MSG_BASE + 0x42u)   /* tree <-> plant, a datagram */
#define WFS_MSG_ACTUATE_STATE  (WFS_MSG_BASE + 0x43u)   /* plant -> tree, a datagram  */

typedef struct {
    wfs_msg_hdr_t hdr;         /* type WFS_MSG_ACTUATE_CMD                                    */
    uint32_t      target_id;   /* id of the place or object that has the door or the switch   */
    uint32_t      kind;        /* actuate_kind_e                                              */
    uint32_t      state;       /* wanted: ACTUATE_DOOR_CLOSED or _OPEN; ACTUATE_POWER_OFF or _ON */
    uint32_t      _pad0;
} wfs_msg_actuate_cmd_t;

typedef struct {
    wfs_msg_hdr_t hdr;         /* type WFS_MSG_ACTUATE_CMD | WFS_MSG_REPLY_BIT, req_id echoed */
    int32_t       err;         /* 0, EINVAL, ENOENT or EBUSY                                  */
    uint32_t      target_id;   /* as in the command                                           */
    uint32_t      kind;        /* as in the command                                           */
    uint32_t      state;       /* the state the plant measures now (0 for EINVAL, ENOENT)     */
} wfs_msg_actuate_reply_t;

typedef struct {
    wfs_msg_hdr_t   hdr;       /* type WFS_MSG_ACTUATE_STATE; req_id of the command behind it  */
                               /* (0 when no command is)                                       */
    wfs_actuators_t acts;
} wfs_msg_actuate_state_t;

#endif /* WFS_IPC_ACTUATE_DEFINED */

_Static_assert(sizeof(wfs_msg_actuate_cmd_t) == 24, "wfs_msg_actuate_cmd_t size");
_Static_assert(sizeof(wfs_msg_actuate_reply_t) == 24, "wfs_msg_actuate_reply_t size");
_Static_assert(sizeof(wfs_msg_actuate_state_t) == 8 + sizeof(wfs_actuators_t),
               "wfs_msg_actuate_state_t size");
_Static_assert((WFS_MSG_ACTUATE_CMD & WFS_MSG_REPLY_BIT) == 0, "type clashes with the reply bit");
_Static_assert((WFS_MSG_ACTUATE_STATE & WFS_MSG_REPLY_BIT) == 0, "type clashes with the reply bit");

#endif /* WFS_ACTUATE_MSG_H */
