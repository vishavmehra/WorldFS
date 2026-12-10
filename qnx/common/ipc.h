/* qnx/common/ipc.h -- message types, pulses, names and wire structs between the processes.
 *
 * PROTECTED (docs/constraints.md section 1). Bump WFS_IPC_VERSION on any layout change.
 *
 * Wire rules (technical-doc 4.3): every message starts with wfs_msg_hdr_t; fixed-width types
 * only; no pointers; padding written out as _padN so the layout is identical on x86_64 and
 * aarch64le; every struct size pinned by _Static_assert. No QNX headers here: this file must
 * compile on the host. "err" in a reply is 0 or an errno value from filesystem-spec 8.1.
 */
#ifndef WFS_IPC_H
#define WFS_IPC_H

#include <stdint.h>

#include "shm.h"

#define WFS_IPC_VERSION 2

typedef struct {
    uint16_t type;       /* one of WFS_MSG_*            */
    uint16_t version;    /* WFS_IPC_VERSION             */
    uint32_t req_id;     /* echoed in the reply         */
} wfs_msg_hdr_t;

/* ---- Message type codes --------------------------------------------------------------- */

// VERIFY IN QNX 8.0: user message types above _IO_MAX (0x01FF) never collide with the
// _IO_CONNECT that name_open() sends to a name_attach() channel.
#define WFS_MSG_BASE        0x0400u
#define WFS_MSG_REPLY_BIT   0x8000u   /* reply.hdr.type = request type | this bit */

#define WFS_MSG_JUDGE_REQ     (WFS_MSG_BASE + 0x01u)   /* tree -> referee */
#define WFS_MSG_PLAN_REQ      (WFS_MSG_BASE + 0x02u)   /* tree -> plan    */
#define WFS_MSG_EXEC_REQ      (WFS_MSG_BASE + 0x03u)   /* tree -> ctrl    */
#define WFS_MSG_VERIFY_REQ    (WFS_MSG_BASE + 0x04u)   /* tree -> scene   */
#define WFS_MSG_RULES_RELOAD  (WFS_MSG_BASE + 0x05u)   /* tree -> referee */
#define WFS_MSG_ESTOP         (WFS_MSG_BASE + 0x06u)   /* tree -> safety  */
#define WFS_MSG_RENAME_REQ    (WFS_MSG_BASE + 0x07u)   /* tree -> scene (architecture 6.1)  */
#define WFS_MSG_SETATTR_REQ   (WFS_MSG_BASE + 0x08u)   /* tree -> scene; FS-36, FS-39        */
#define WFS_MSG_PROPSET_REQ   (WFS_MSG_BASE + 0x09u)   /* tree -> scene; .class .mass .fragile, C7 */
#define WFS_MSG_ZONE_CREATE   (WFS_MSG_BASE + 0x0Au)   /* tree -> scene; mkdir, FS-24         */
#define WFS_MSG_ZONE_REMOVE   (WFS_MSG_BASE + 0x0Bu)   /* tree -> scene; rmdir, FS-27         */
#define WFS_MSG_ARM_STATE     (WFS_MSG_BASE + 0x40u)   /* /dev/arm0 read, plant UDP datagram */
#define WFS_MSG_ARM_CMD       (WFS_MSG_BASE + 0x41u)   /* /dev/arm0 write, plant UDP datagram */

/* ---- Pulse codes ---------------------------------------------------------------------- */

// VERIFY IN QNX 8.0: user pulse codes must lie in _PULSE_CODE_MINAVAIL.._PULSE_CODE_MAXAVAIL.
#define WFS_PULSE_TICK       1   /* timer -> ctrl                                     */
#define WFS_PULSE_HEARTBEAT  2   /* ctrl -> safety; value = tick counter              */
#define WFS_PULSE_FRAME      3   /* eyes -> scene                                     */
#define WFS_PULSE_EXEC_DONE  4   /* ctrl -> tree; value = WFS_EXEC_*                  */
/* technical-doc 4.2 lists HOLD_NOTIFY as a message with an ack. It is a pulse here because
 * 4.3 forbids wfs-ctrl from blocking on a slower process. value = WFS_HOLD_*. */
#define WFS_PULSE_HOLD       5   /* ctrl -> scene                                     */

/* EXEC_DONE pulse values */
#define WFS_EXEC_OK          0
#define WFS_EXEC_FAULT       1
#define WFS_EXEC_ESTOP       2
#define WFS_EXEC_GRASP_FAIL  3
#define WFS_EXEC_TRACK_ERR   4

/* HOLD pulse value: bit 31 set = held, clear = released; low 31 bits = object id */
#define WFS_HOLD_HELD_BIT    0x80000000u
#define WFS_HOLD_ID_MASK     0x7FFFFFFFu

/* ---- Server names --------------------------------------------------------------------- */

// VERIFY IN QNX 8.0: name_attach() naming, technical-doc 4.4.
#define WFS_NAME_TREE     "wfs/tree"
#define WFS_NAME_REFEREE  "wfs/referee"
#define WFS_NAME_PLAN     "wfs/plan"
#define WFS_NAME_CTRL     "wfs/ctrl"
#define WFS_NAME_SCENE    "wfs/scene"
#define WFS_NAME_SAFETY   "wfs/safety"

/* ---- Sizes and flags ------------------------------------------------------------------ */

#define WFS_IPC_MAX_GROUPS   8
#define WFS_WHY_LEN          256
#define WFS_CHECK_LEN        16
#define WFS_RULES_MAX_BYTES  16384

#define WFS_REQ_F_DRY_RUN    0x1u
/* The world the tree tells the referee about; they ride in the judge request flags because the
 * scene block does not hold them (checks.h referee_world_t). */
#define WFS_REQ_F_ACT          0x2u   /* the world takes moves (mode simulate or act) */
#define WFS_REQ_F_STOPPED      0x4u   /* the emergency stop is latched                */
#define WFS_REQ_F_HAND_PRESENT 0x8u   /* a hand is in the work area                   */
#define WFS_REQ_F_BUSY         0x10u  /* a job is executing now; active_job_id is set */

#define WFS_TIME_LEN         16       /* "HH:MM:SS", its NUL, and room                */

#define WFS_ATTR_UID         0x1u
#define WFS_ATTR_GID         0x2u
#define WFS_ATTR_MODE        0x4u

/* PROPSET_REQ.which: the property that was written (filesystem-spec 5.2). */
#define WFS_PROPSET_CLASS    1u
#define WFS_PROPSET_MASS     2u
#define WFS_PROPSET_FRAGILE  3u
#define WFS_PROPSET_F_MEASURED 0x1u   /* mass: an operator's measurement, else an estimate */

/* ---- Generic reply -------------------------------------------------------------------- */

typedef struct {
    wfs_msg_hdr_t hdr;
    int32_t  err;
    uint32_t _pad0;
} wfs_msg_status_t;

/* ---- tree -> referee ------------------------------------------------------------------ */

typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t object_id;
    uint32_t dst_id;
    uint32_t uid;
    uint32_t gid;
    uint32_t flags;                        /* WFS_REQ_F_* */
    uint32_t ngroups;
    uint32_t groups[WFS_IPC_MAX_GROUPS];
    uint32_t active_job_id;                /* the running job, valid when WFS_REQ_F_BUSY    */
    uint32_t caller_pid;                   /* who asked; 0 if unknown; a flock() holder     */
    char     estop_time[WFS_TIME_LEN];     /* "HH:MM:SS" the stop was set; empty if not     */
} wfs_msg_judge_req_t;

typedef struct {
    wfs_msg_hdr_t hdr;
    int32_t  err;
    uint32_t rule_line;
    char     check[WFS_CHECK_LEN];
    wfs_pose_t placement;
    double   speed_frac;
    char     why[WFS_WHY_LEN];
} wfs_msg_judge_reply_t;

typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t text_len;   /* followed by text_len bytes, at most WFS_RULES_MAX_BYTES */
    uint32_t _pad0;
} wfs_msg_rules_reload_req_t;

typedef struct {
    wfs_msg_hdr_t hdr;
    int32_t  err;
    uint32_t n_rules;
    uint32_t error_line;
    uint32_t _pad0;
} wfs_msg_rules_reload_reply_t;

/* ---- tree -> plan --------------------------------------------------------------------- */

typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t object_id;
    uint32_t dst_id;
    uint32_t flags;
    uint32_t keepout_places;   /* bit i: places[i] volume must not be entered, FS-45 */
    wfs_pose_t placement;
    double   speed_frac;
} wfs_msg_plan_req_t;

typedef struct {
    wfs_msg_hdr_t hdr;
    int32_t  err;
    uint32_t handle;       /* slot handle in the wfs_traj_buf_t */
    uint32_t n_samples;
    uint32_t _pad0;
    double   duration_s;
    char     why[WFS_WHY_LEN];
} wfs_msg_plan_reply_t;

/* ---- tree -> ctrl --------------------------------------------------------------------- */

typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t handle;
    uint32_t object_id;
} wfs_msg_exec_req_t;

/* ---- tree -> scene -------------------------------------------------------------------- */

typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t object_id;
    uint32_t expected_parent;
    wfs_pose_t expected;
} wfs_msg_verify_req_t;

typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t confirmed;
    uint32_t actual_parent;
    wfs_pose_t actual;
} wfs_msg_verify_reply_t;

typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t object_id;
    uint32_t user_named;
    char     name[WFS_NAME_LEN];
} wfs_msg_rename_req_t;

typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t object_id;
    uint32_t which;        /* WFS_ATTR_* bits */
    uint32_t uid;
    uint32_t gid;
    uint32_t mode;
    uint32_t _pad0;
} wfs_msg_setattr_req_t;

/* C7, correcting the model: `echo mug > /world/<place>/<obj>/.class`. The tree has checked who may
 * write and parsed the text; wfs-scene owns the class, mass and fragile of the object, so it applies
 * them and keeps them against the camera's own labels (technical-doc 5.7). Reply: wfs_msg_status_t,
 * err 0, ENOENT (no such object), EINVAL (which unknown, or the value is not usable). cls is a
 * sanitised class word (sanitize_label), NUL-terminated; mass_kg is finite and above 0; fragile is
 * 0 or 1. Only the field named by `which` is read. */
typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t object_id;
    uint32_t which;        /* WFS_PROPSET_* */
    uint32_t flags;        /* WFS_PROPSET_F_* */
    uint32_t fragile;      /* 1 yes, 0 no */
    double   mass_kg;
    uint32_t uid;          /* who wrote it, for the scene's log */
    uint32_t _pad0;
    char     cls[WFS_CLASS_LEN];
    uint32_t _pad1;
} wfs_msg_propset_req_t;

/* Zones by mkdir and rmdir (FS-24, FS-27). The tree has judged the request (zones.h) and carries the
 * zone it worked out: parent_id, name, pose, extent, load limit, owner and mode; id is 0. wfs-scene
 * checks it again (the parent is a surface, the name is free, the rectangle lies in the parent's and
 * overlaps no sibling), gives the permanent id (FS-12) and publishes. A zone lives as long as
 * wfs-scene does: it is not written to a file. Reply: wfs_msg_zone_reply_t, err 0, ENOENT (no such
 * parent), EPERM (the parent is no surface), EINVAL, EEXIST, ENOSPC (no free slot, or the rectangle
 * is no longer free); id is the new zone's. Remove: wfs_msg_status_t, err 0, ENOENT, EPERM (a
 * configured place, which the places file owns), ENOTEMPTY. */
typedef struct {
    wfs_msg_hdr_t hdr;
    wfs_place_t   zone;
} wfs_msg_zone_create_req_t;

typedef struct {
    wfs_msg_hdr_t hdr;
    int32_t  err;
    uint32_t id;
} wfs_msg_zone_reply_t;

typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t zone_id;
    uint32_t uid;          /* who removed it, for the scene's log */
} wfs_msg_zone_remove_req_t;

/* ---- tree -> safety ------------------------------------------------------------------- */

typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t set;          /* 1 stop, 0 re-arm */
    uint32_t uid;
    uint32_t gid;
    uint32_t ngroups;
    uint32_t groups[WFS_IPC_MAX_GROUPS];
} wfs_msg_estop_req_t;

typedef struct {
    wfs_msg_hdr_t hdr;
    int32_t  err;
    uint32_t latched;
} wfs_msg_estop_reply_t;

/* ---- Arm records (technical-doc 6.2 and 6.4) -------------------------------------------
 * Little-endian. Byte for byte identical to the packed UDP datagrams the plant sends and
 * receives, so the driver forwards them without conversion. */

#define WFS_ARM_F_ENABLED       0x1u
#define WFS_ARM_F_BRAKED        0x2u
#define WFS_ARM_F_FAULT         0x4u
#define WFS_ARM_F_GRIP_CONTACT  0x8u
#define WFS_ARM_F_REJECTED      0x10u

#define WFS_ARM_MODE_TORQUE     0u
#define WFS_ARM_MODE_POSITION   1u

/* Python struct format: '<HHIII22d' */
typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t tick;
    uint32_t flags;                    /* WFS_ARM_F_* */
    double   q[WFS_ARM_NJOINTS];       /* rad    */
    double   qd[WFS_ARM_NJOINTS];      /* rad/s  */
    double   tau[WFS_ARM_NJOINTS];     /* N*m    */
    double   grip_m;                   /* gripper opening, m */
} wfs_arm_state_t;

/* Python struct format: '<HHIII9d' */
typedef struct {
    wfs_msg_hdr_t hdr;
    uint32_t tick;
    uint32_t mode;                     /* WFS_ARM_MODE_* */
    double   val[WFS_ARM_NJOINTS];     /* torques (N*m) or positions (rad), by mode */
    double   grip_target_m;
    double   grip_force_n;
} wfs_arm_cmd_t;

/* ---- Frame header of the plant's TCP frame link ----------------------------------------
 * technical-doc 6.4 says "16-byte header", but the fields it lists do not fit in 16 bytes.
 * This header also carries the camera intrinsics and pose, so wfs-eyes needs no calibration
 * file (decision record pending).
 * Followed on the wire by color_len bytes of JPEG, then depth_len bytes of depth. */

#define WFS_FRAME_MAGIC            0x46534657u   /* bytes "WFSF" in little-endian */
#define WFS_FRAME_ENC_JPEG         0x1u
#define WFS_FRAME_ENC_DEPTH_PNG16  0x2u
#define WFS_FRAME_ENC_DEPTH_RAW16  0x4u  /* width*height little-endian uint16 millimetres */

/* Python struct format: '<IHHHHIQII4f7d' */
typedef struct {
    uint32_t magic;       /* WFS_FRAME_MAGIC */
    uint16_t version;
    uint16_t encoding;    /* WFS_FRAME_ENC_* bits */
    uint16_t width;
    uint16_t height;
    uint32_t seq;
    uint64_t t_ns;
    uint32_t color_len;
    uint32_t depth_len;
    float    fx, fy, cx, cy;   /* intrinsics, pixels */
    wfs_pose_t cam_pose;       /* camera-to-base, base frame */
} wfs_frame_hdr_t;

/* ---- Size pins ------------------------------------------------------------------------ */

_Static_assert(sizeof(wfs_msg_hdr_t) == 8, "wfs_msg_hdr_t size");
_Static_assert(sizeof(wfs_msg_status_t) == 16, "wfs_msg_status_t size");
_Static_assert(sizeof(wfs_msg_judge_req_t) == 88, "wfs_msg_judge_req_t size");
_Static_assert(sizeof(wfs_msg_judge_reply_t) == 352, "wfs_msg_judge_reply_t size");
_Static_assert(sizeof(wfs_msg_plan_req_t) == 88, "wfs_msg_plan_req_t size");
_Static_assert(sizeof(wfs_msg_plan_reply_t) == 288, "wfs_msg_plan_reply_t size");
_Static_assert(sizeof(wfs_msg_exec_req_t) == 16, "wfs_msg_exec_req_t size");
_Static_assert(sizeof(wfs_msg_verify_req_t) == 72, "wfs_msg_verify_req_t size");
_Static_assert(sizeof(wfs_msg_verify_reply_t) == 72, "wfs_msg_verify_reply_t size");
_Static_assert(sizeof(wfs_msg_rename_req_t) == 64, "wfs_msg_rename_req_t size");
_Static_assert(sizeof(wfs_msg_setattr_req_t) == 32, "wfs_msg_setattr_req_t size");
_Static_assert(sizeof(wfs_msg_propset_req_t) == 80, "wfs_msg_propset_req_t size");
_Static_assert(sizeof(wfs_msg_zone_create_req_t) == 8 + sizeof(wfs_place_t),
               "wfs_msg_zone_create_req_t size");
_Static_assert(sizeof(wfs_msg_zone_reply_t) == 16, "wfs_msg_zone_reply_t size");
_Static_assert(sizeof(wfs_msg_zone_remove_req_t) == 16, "wfs_msg_zone_remove_req_t size");
_Static_assert(sizeof(wfs_msg_rules_reload_req_t) == 16, "wfs_msg_rules_reload_req_t size");
_Static_assert(sizeof(wfs_msg_rules_reload_reply_t) == 24, "wfs_msg_rules_reload_reply_t size");
_Static_assert(sizeof(wfs_msg_estop_req_t) == 56, "wfs_msg_estop_req_t size");
_Static_assert(sizeof(wfs_msg_estop_reply_t) == 16, "wfs_msg_estop_reply_t size");
_Static_assert(sizeof(wfs_arm_state_t) == 192, "wfs_arm_state_t size");
_Static_assert(sizeof(wfs_arm_cmd_t) == 88, "wfs_arm_cmd_t size");
_Static_assert(sizeof(wfs_frame_hdr_t) == 104, "wfs_frame_hdr_t size");

/* ---- Header helpers ------------------------------------------------------------------- */

static inline void wfs_hdr_init(wfs_msg_hdr_t *h, uint16_t type, uint32_t req_id) {
    h->type = type;
    h->version = WFS_IPC_VERSION;
    h->req_id = req_id;
}

/* True when the type matches and the sender speaks our layout version. */
static inline int wfs_hdr_ok(const wfs_msg_hdr_t *h, uint16_t type) {
    return h->type == type && h->version == WFS_IPC_VERSION;
}

#endif /* WFS_IPC_H */
