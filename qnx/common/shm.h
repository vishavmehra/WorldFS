/* qnx/common/shm.h -- shared-memory layouts: the scene block, the trajectory buffer and the
 * thumbnail block.
 *
 * PROTECTED (docs/constraints.md section 1). Bump WFS_SCENE_VERSION on any layout change of
 * the scene types, WFS_TRAJ_VERSION on any layout change of the trajectory types, and
 * WFS_THUMB_VERSION on any layout change of the thumbnail types.
 *
 * Layout rule (checklist C3/C4): the same bytes on x86_64 and aarch64le. So enums are stored as
 * uint32_t, padding is written out as _padN fields, and every size is pinned by _Static_assert.
 * Seqlock helpers live in seqlock.h, not here. No functions in this file.
 */
#ifndef WFS_SHM_H
#define WFS_SHM_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"

/* ---- Scene block (technical-doc 3.1 to 3.3) --------------------------------------------- */

#define WFS_SCENE_VERSION   4   /* 4: hand_present and t_hand_ns appended (a hand in the work area);
                                 * 3: WFS_CLASS_LEN 32 -> 36 (cls and shape grew, _pad0 gone);
                                 * 2: wfs_object_t.height_unknown (was _pad1[0]) */
#define WFS_MAX_OBJECTS     64
#define WFS_MAX_PLACES      32
#define WFS_NAME_LEN        48
/* A class is a sanitised label (sanitize_label, at most WFS_LABEL_MAX characters), so it must fit
 * with its NUL without being cut: a rule on class=<name> compares the whole string. */
#define WFS_CLASS_LEN       36
_Static_assert(WFS_CLASS_LEN > WFS_LABEL_MAX, "a class holds the longest label plus its NUL");

// VERIFY IN QNX 8.0: shm_open() name rules and read-only mapping by non-owner processes.
#define WFS_SCENE_SHM_NAME  "/wfs_scene"

// VERIFY IN QNX 8.0: same shm_open() rules as above. The ring itself is qnx/ctrl/timing.h.
#define WFS_TIMING_SHM_NAME "/wfs_timing"

// VERIFY IN QNX 8.0: same shm_open() rules. The block itself is qnx/safety/status.h, which keeps
// its own copy of this define (same tokens), so wfs-eyes, wfs-scene and wfs-tree need not include
// a safety header only to open the block.
#define WFS_SAFETY_SHM_NAME "/wfs_safety"

typedef enum { SHAPE_BOX, SHAPE_CYLINDER, SHAPE_SPHERE } wfs_shape_e;
typedef enum { ST_RESTING, ST_HELD, ST_MOVING, ST_OCCLUDED, ST_LOST } wfs_state_e;
typedef enum { MASS_PRIOR, MASS_VLM, MASS_MEASURED } wfs_mass_src_e;

typedef struct {
    double p[3];          /* position, metres, base frame            */
    double q[4];          /* orientation quaternion (w, x, y, z)     */
} wfs_pose_t;

/* height_unknown (set by a camera without depth, which sees where an object stands and how wide
 * it is, not how tall). When it is 1:
 *   - size[2] is the largest height the system recognises (WFS_OBJ_MAX_M), so every check that
 *     only needs "no taller than" (collision, stability, fit, mass prior) is conservative on
 *     its own. A sphere never has the flag: its height is its width.
 *   - pose.p[2] is the bottom of the object plus size[2] / 2: the bottom, i.e. where it stands,
 *     is as good as for any other object; the centre and the top are not.
 *   - the top of the object is unknown: it is no support surface for another object, and
 *     mass_kg (MASS_PRIOR) is a ceiling taken from the bound, not an estimate.
 * A check that would approve something because the object is short must refuse instead (a
 * grasp height chosen from size[2], a stack onto it, a fit under a lid). A reader that does not
 * know this field must not map the block: that is why WFS_SCENE_VERSION was bumped. */
typedef struct {
    uint32_t  id;             /* permanent; also the inode number   */
    uint32_t  parent_id;      /* place or object that supports it   */
    char      name[WFS_NAME_LEN];
    char      cls[WFS_CLASS_LEN];
    uint32_t  shape;          /* wfs_shape_e                        */
    double    size[3];        /* box: w,d,h. cyl: r,r,h. sphere: r,r,r */
    wfs_pose_t pose;
    double    pos_var;        /* position variance, m^2             */
    double    mass_kg;
    uint32_t  mass_src;       /* wfs_mass_src_e                     */
    float     confidence;     /* label confidence, 0..1             */
    uint8_t   color_rgb[3];
    uint8_t   fragile;
    uint8_t   container;
    uint8_t   height_unknown; /* 1: size[2] is NOT a measurement, see above. 0 or 1 only       */
    uint8_t   _pad1[2];
    uint32_t  state;          /* wfs_state_e                        */
    uint32_t  uid, gid, mode; /* POSIX ownership and mode           */
    uint64_t  t_first_ns;     /* first seen                         */
    uint64_t  t_seen_ns;      /* last confirmed by the camera       */
    uint64_t  t_moved_ns;     /* last moved more than 1 cm          */
    uint32_t  locked_by_pid;  /* 0 if not reserved                  */
    uint32_t  _pad2;
} wfs_object_t;

typedef struct {
    uint32_t  id;
    uint32_t  parent_id;       /* 0 for top-level places            */
    char      name[WFS_NAME_LEN];
    wfs_pose_t pose;           /* centre of the top surface         */
    double    extent[2];       /* surface width and depth, metres   */
    double    load_limit_kg;   /* 0 = unlimited                     */
    double    opening[3];      /* containers: opening w, d, depth   */
    uint8_t   is_container;
    uint8_t   is_zone;
    uint8_t   _pad0[2];
    uint32_t  uid, gid, mode;
    uint64_t  t_changed_ns;
} wfs_place_t;

typedef struct {
    uint32_t  version;         /* WFS_SCENE_VERSION                 */
    volatile uint32_t seq;     /* odd while the writer is writing   */
    uint64_t  t_frame_ns;      /* time of the frame this reflects   */
    uint32_t  n_objects, n_places;
    wfs_object_t objects[WFS_MAX_OBJECTS];
    wfs_place_t  places[WFS_MAX_PLACES];
    uint32_t  hand_present;    /* 1: wfs-eyes saw a hand or body in the work area (debounced) */
    uint32_t  _pad_hand;
    uint64_t  t_hand_ns;       /* CLOCK_MONOTONIC time of the frame that verdict came from   */
} wfs_scene_t;

/* ---- Trajectory buffer (technical-doc 4.3: trajectories pass by handle) ------------------ */

#define WFS_TRAJ_VERSION      2

// VERIFY IN QNX 8.0: shm_open() name rules and read-only mapping by non-owner processes.
#define WFS_TRAJ_SHM_NAME     "/wfs_traj"

#define WFS_TRAJ_MAX_SAMPLES  40000   /* 40 s at 1 kHz; array size */
#define WFS_TRAJ_SLOTS        2

typedef struct {
    double q[WFS_ARM_NJOINTS];      /* rad                           */
    double qd[WFS_ARM_NJOINTS];     /* rad/s                         */
    double qdd[WFS_ARM_NJOINTS];    /* rad/s^2                       */
    double grip_m;                  /* gripper opening target, m     */
} wfs_traj_sample_t;

typedef struct {
    uint32_t handle;
    uint32_t n_samples;
    uint32_t object_id;
    uint32_t _pad0;
    double   duration_s;
    wfs_traj_sample_t s[WFS_TRAJ_MAX_SAMPLES];
} wfs_traj_slot_t;

typedef struct {
    uint32_t version;               /* WFS_TRAJ_VERSION              */
    volatile uint32_t seq;
    wfs_traj_slot_t slot[WFS_TRAJ_SLOTS];
} wfs_traj_buf_t;

/* ---- Size pins: the layout must be identical on every target ----------------------------- */

_Static_assert(sizeof(wfs_pose_t) == 56, "wfs_pose_t size");
_Static_assert(sizeof(wfs_object_t) == 256, "wfs_object_t size");
_Static_assert(sizeof(wfs_place_t) == 184, "wfs_place_t size");
_Static_assert(sizeof(wfs_scene_t) == 22312, "wfs_scene_t size");
_Static_assert(sizeof(wfs_traj_sample_t) == 176, "wfs_traj_sample_t size");
_Static_assert(sizeof(wfs_traj_slot_t) == 7040024, "wfs_traj_slot_t size");
_Static_assert(sizeof(wfs_traj_buf_t) == 14080056, "wfs_traj_buf_t size");

/* ---- Thumbnail block (wfs-eyes writes, wfs-tree reads; protocol in qnx/eyes/thumb_shm.h) --- */

#define WFS_THUMB_VERSION   1

// VERIFY IN QNX 8.0: shm_open() name rules and read-only mapping by non-owner processes.
#define WFS_THUMB_SHM_NAME  "/wfs_thumb"

/* The newest picture of one object, for its .image.jpg: a baseline JPEG, at most
 * WFS_THUMB_MAX_BYTES long. One slot per object the scene can hold, found by object_id. */
typedef struct {
    volatile uint32_t seq;      /* odd while the writer is writing this slot (own seqlock)    */
    uint32_t  object_id;        /* wfs_object_t.id the picture belongs to; 0 = slot unused    */
    uint32_t  len;              /* bytes of jpeg in use: 1..WFS_THUMB_MAX_BYTES, 0 = unused   */
    uint32_t  generation;       /* +1 on every write to this slot; a reader that sees the same
                                 * object_id and generation again has the same picture        */
    uint64_t  t_ns;             /* time stamp of the frame it was cut from (as t_seen_ns)     */
    uint8_t   jpeg[WFS_THUMB_MAX_BYTES];
} wfs_thumb_slot_t;

typedef struct {
    uint32_t  version;          /* WFS_THUMB_VERSION                                          */
    uint32_t  n_slots;          /* WFS_MAX_OBJECTS                                            */
    wfs_thumb_slot_t slot[WFS_MAX_OBJECTS];
} wfs_thumb_block_t;

_Static_assert(offsetof(wfs_thumb_slot_t, jpeg) == 24, "wfs_thumb_slot_t jpeg offset");
_Static_assert(sizeof(wfs_thumb_slot_t) == 24 + WFS_THUMB_MAX_BYTES, "wfs_thumb_slot_t size");
_Static_assert(offsetof(wfs_thumb_block_t, slot) == 8, "wfs_thumb_block_t slot offset");
_Static_assert(sizeof(wfs_thumb_block_t) == 8 + WFS_MAX_OBJECTS * (24 + WFS_THUMB_MAX_BYTES),
               "wfs_thumb_block_t size");

#endif /* WFS_SHM_H */
