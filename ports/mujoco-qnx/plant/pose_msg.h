/* ports/mujoco-qnx/plant/pose_msg.h -- ask wfs-plant where an object is (P1-18).
 *
 * wfs_arm_state_t carries the arm and the gripper only, so a test could not tell where a picked
 * part ended up. This message returns the pose of one free object (a body with a single free
 * joint: the gear, the vial, ...) from the plant's own model. It is defined here, not in ipc.h
 * (protected), and it is NOT part of the nine processes' link: nothing under qnx/ sends it. If the
 * project wants it in ipc.h, the type code below (WFS_MSG_BASE + 0x44) is free: 0x40/0x41 are the
 * arm records and 0x42/0x43 are qnx/referee/actuate_msg.h.
 *
 *   client -> plant   WFS_MSG_POSE_REQ                       wfs_pose_req_t, 40 bytes
 *   plant  -> client  WFS_MSG_POSE_REQ | WFS_MSG_REPLY_BIT   wfs_pose_reply_t, 72 bytes
 *
 * The request goes to the command port (the same socket as wfs_arm_cmd_t; the two are told apart
 * by size and type). The reply goes to the sender's IP at the state port, as state replies do.
 * A pose request is not a command: it does not step the model and does not change the tick, so it
 * can be sent between two commands or after the last one. Every request is answered, including
 * one for a name the plant does not know (err ENOENT), so a client never has to time out.
 *
 * pos is the free joint's translation (metres, world frame) and quat its rotation (w, x, y, z,
 * unit length), both exactly as mjData.qpos holds them; tick is the plant's tick count when the
 * answer was made. The reply's req_id echoes the request's. name is a NUL-terminated body name,
 * at most WFS_POSE_NAME_LEN - 1 characters; one that is not terminated is refused (err EINVAL).
 * All fields are little-endian, copied without conversion, like the arm records.
 *
 * Python struct formats (host/plant/bridges.py style): request '<HHI32s', reply '<HHIiI3d4d'.
 */
#ifndef WFS_PLANT_POSE_MSG_H
#define WFS_PLANT_POSE_MSG_H

#include <stdint.h>

#include "ipc.h"

#define WFS_MSG_POSE_REQ     (WFS_MSG_BASE + 0x44u)   /* client <-> plant, a datagram */
#define WFS_POSE_NAME_LEN    32

typedef struct {
    wfs_msg_hdr_t hdr;                 /* type WFS_MSG_POSE_REQ                       */
    char     name[WFS_POSE_NAME_LEN];  /* body name, NUL-terminated                   */
} wfs_pose_req_t;

typedef struct {
    wfs_msg_hdr_t hdr;                 /* type WFS_MSG_POSE_REQ | WFS_MSG_REPLY_BIT   */
    int32_t  err;                      /* 0, ENOENT (no such free object), EINVAL     */
    uint32_t tick;                     /* the plant's tick count                      */
    double   pos[3];                   /* m                                           */
    double   quat[4];                  /* w, x, y, z; all zero when err != 0          */
} wfs_pose_reply_t;

_Static_assert(sizeof(wfs_pose_req_t) == 40, "wfs_pose_req_t size");
_Static_assert(sizeof(wfs_pose_reply_t) == 72, "wfs_pose_reply_t size");
_Static_assert((WFS_MSG_POSE_REQ & WFS_MSG_REPLY_BIT) == 0, "type clashes with the reply bit");

#endif /* WFS_PLANT_POSE_MSG_H */
