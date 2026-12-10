/* tests/py/actuate_msg_shim.c -- host stand-in that lets Python read the numbers of
 * qnx/referee/actuate_msg.h as the compiler sees them (tests/py/test_actuate_cmd.py compares them
 * with the struct formats of host/plant/actuate_cmd.py). Not part of the QNX build. */
#include <errno.h>
#include <stddef.h>

#include "../../qnx/referee/actuate_msg.h"

size_t msg_size(int what) {
    switch (what) {
    case 0: return sizeof(wfs_msg_hdr_t);
    case 1: return sizeof(wfs_msg_actuate_cmd_t);
    case 2: return sizeof(wfs_msg_actuate_reply_t);
    case 3: return sizeof(wfs_msg_actuate_state_t);
    default: return 0;
    }
}

/* Offsets of the fields after the header, in the order the struct formats list them. */
size_t msg_off(int what) {
    switch (what) {
    case 0: return offsetof(wfs_msg_actuate_cmd_t, target_id);
    case 1: return offsetof(wfs_msg_actuate_cmd_t, kind);
    case 2: return offsetof(wfs_msg_actuate_cmd_t, state);
    case 3: return offsetof(wfs_msg_actuate_reply_t, err);
    case 4: return offsetof(wfs_msg_actuate_reply_t, target_id);
    case 5: return offsetof(wfs_msg_actuate_reply_t, kind);
    case 6: return offsetof(wfs_msg_actuate_reply_t, state);
    case 7: return offsetof(wfs_msg_actuate_state_t, acts);
    default: return (size_t)-1;
    }
}

int msg_const(int what) {
    switch (what) {
    case 0: return WFS_MSG_ACTUATE_CMD;
    case 1: return WFS_MSG_ACTUATE_STATE;
    case 2: return WFS_MSG_REPLY_BIT;
    case 3: return WFS_MSG_BASE;
    case 4: return WFS_IPC_VERSION;
    case 5: return ENOENT;
    case 6: return EBUSY;
    case 7: return EINVAL;
    default: return -1;
    }
}
