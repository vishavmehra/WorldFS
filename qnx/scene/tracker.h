/* qnx/scene/tracker.h -- object tracking: assignment, Kalman filter, states (pure logic).
 *
 * technical-doc 5.5. Detections come in once per camera frame; tracks live in a fixed array
 * inside wfs_tracker_t, so nothing is allocated. No OS calls: builds and tests on the host.
 *
 * States (shm.h): ST_RESTING is "visible and still", ST_MOVING "position changing, not held",
 * ST_OCCLUDED "not seen now, expected to still be there", ST_HELD "in the gripper", ST_LOST
 * "unseen past the limit". A track is tentative until WFS_TRACK_CONFIRM_HITS consecutive hits;
 * only then does it get its permanent id (monotonic, never reused) and appear in the scene.
 *
 * Units: metres, kilograms, seconds, nanoseconds in the time stamps. The Kalman noises
 * WFS_TRACK_Q_POS and WFS_TRACK_R_POS are variances per update (per frame), not per second.
 */
#ifndef WFS_TRACKER_H
#define WFS_TRACKER_H

#include <stdint.h>

#include "shm.h"

/* One blob from the vision pipeline. `label` is "" when no model named it.
 *
 * height_unknown is for a camera without depth: it sees where the object stands and how wide it
 * is, not how tall. Then centre[2] is the height of the object's BOTTOM (the surface it stands
 * on), and size[2] is not read (it may be anything, even NaN). The tracker takes the object to be
 * WFS_OBJ_MAX_M tall, the largest height the system recognises, with its centre half of that above
 * the bottom, and marks the track and the published object height_unknown (shm.h says what every
 * reader must then do). Any non-zero value counts as 1. A sphere's height is its width, so for
 * SHAPE_SPHERE the flag only changes how centre[2] is read: bottom + size[0]. */
typedef struct {
    double   centre[3];             /* base frame, metres                     */
    double   size[3];               /* as wfs_object_t.size                   */
    uint32_t shape;                 /* wfs_shape_e                            */
    uint8_t  color_rgb[3];
    char     label[WFS_CLASS_LEN];
    float    confidence;            /* label confidence, 0..1                 */
    uint8_t  height_unknown;        /* see above                              */
} wfs_detection_t;

typedef struct {
    uint32_t   id;                  /* 0 while tentative; permanent afterwards */
    uint32_t   hits;                /* consecutive frames seen, while tentative */
    uint32_t   state;               /* wfs_state_e; meaningless while tentative */
    uint32_t   shape;
    uint8_t    used;                /* slot in use: tentative, confirmed or lost */
    uint8_t    tentative;
    uint8_t    held;
    uint8_t    held_init;           /* held_rel captured on the first frame with a tool pose */
    uint8_t    just_released;       /* t_moved_ns is stamped by the next frame */
    uint8_t    mass_set;            /* mass_kg / mass_src are given, not a prior */
    uint8_t    pinned;              /* released at a known pose; matching favours it until
                                       pin_until_ns (tracker_detach) */
    uint8_t    height_unknown;      /* size[2] is the bound WFS_OBJ_MAX_M, not a measurement; the
                                       newest detection decides (0 or 1) */
    uint8_t    cls_user;            /* cls was set by a person (tracker_set_class): camera labels
                                       no longer change it */
    uint8_t    fragile_user;        /* 0 the class row decides, 1 a person said no, 2 said yes
                                       (tracker_set_fragile) */
    wfs_pose_t pose;                /* Kalman state (centre) and orientation */
    double     var[3];              /* Kalman variance per axis, m^2 */
    double     anchor[3];           /* position when the object last moved */
    wfs_pose_t held_rel;            /* pose in the tool frame, while held */
    double     size[3];
    uint8_t    color_rgb[3];
    char       cls[WFS_CLASS_LEN];
    float      confidence;
    double     mass_kg;
    uint32_t   mass_src;            /* wfs_mass_src_e */
    uint64_t   t_first_ns, t_seen_ns, t_moved_ns;
    uint64_t   pin_until_ns;        /* end of the verification window, while pinned */
} wfs_track_t;

typedef struct {
    wfs_track_t tracks[WFS_MAX_OBJECTS];
    uint32_t    next_id;
    uint32_t    n_dropped;          /* detections dropped for lack of a free slot (cumulative) */
    float       cost[WFS_MAX_OBJECTS][WFS_MAX_OBJECTS];   /* scratch: track x detection */
} wfs_tracker_t;

/* Returns non-zero if the view of position p is blocked (by the arm or another object). */
typedef int (*tracker_blocked_fn)(void *ctx, const double p[3]);

typedef struct {
    uint64_t               t_ns;        /* time of the frame                            */
    const wfs_detection_t *dets;
    uint32_t               n_dets;      /* more than WFS_MAX_OBJECTS: the rest is ignored */
    const wfs_pose_t      *tool;        /* gripper pose, base frame; NULL if unknown      */
    tracker_blocked_fn     blocked;     /* NULL: the view is always clear                 */
    void                  *blocked_ctx;
} wfs_tracker_frame_t;

/* first_id is the first permanent object id handed out. The caller picks it so that object ids
 * never collide with place ids (both are inode numbers) or with ids in the name table. */
void tracker_init(wfs_tracker_t *tr, uint32_t first_id);

/* One camera frame: predict, assign greedily (lowest cost first), update, age the unseen,
 * spawn tentative tracks for what is left. Hungarian assignment is not needed at 64 objects:
 * the gate keeps candidate sets tiny and greedy is deterministic (ties go to the lower track
 * index, then the lower detection index). */
void tracker_update_frame(wfs_tracker_t *tr, const wfs_tracker_frame_t *frame);

/* After tracker_detach(), a detection within WFS_TRACK_PIN_GATE_M of the pinned pose gets its
 * matching cost multiplied by WFS_TRACK_PIN_PRIORITY (below 1), so the released object wins a
 * close contest against another track of the same class. Both are in config.h section 5. */

/* Mirrors the HOLD pulse from wfs-ctrl. While held the object's pose follows the tool pose given
 * with each frame. On release it continues from the release pose with the same id. Returns 0, or
 * -1 if id is not a live confirmed track. */
int tracker_set_held(wfs_tracker_t *tr, uint32_t id, int held);

/* Grasp, with the poses given instead of waited for. tool is the gripper pose at the grasp and
 * object the pose the object has then, both base frame. The object's pose in the tool frame is
 * fixed now; from here on, each frame's tool pose gives the object pose (tool composed with that
 * grasp offset), whatever the camera sees. State HELD. Returns 0, or -1 if id is not a live
 * confirmed track or a pose is NULL. Calling it again re-grasps with the new offset. */
int tracker_attach(wfs_tracker_t *tr, uint32_t id, const wfs_pose_t *tool,
                   const wfs_pose_t *object);

/* Release. The track stops following the tool and is pinned to the expected release pose (the
 * placement pose the planner used; NULL keeps the carried pose): its position is set there with
 * one measurement's worth of doubt, its state is OCCLUDED until the camera matches it, and for
 * WFS_VERIFY_TIMEOUT_MS from now_ns matching gives it priority inside WFS_TRACK_PIN_GATE_M. The
 * first match re-acquires it with the same id and ends the pin. Returns 0, or -1 if id is not a
 * confirmed track that is held. */
int tracker_detach(wfs_tracker_t *tr, uint32_t id, const wfs_pose_t *expected_release,
                   uint64_t now_ns);

/* Records a mass that is not the table prior (MASS_VLM or MASS_MEASURED). 0 or -1 as above. */
int tracker_set_mass(wfs_tracker_t *tr, uint32_t id, double kg, uint32_t mass_src);

/* C7: a person's class for the object (a sanitised class word). From now on the camera's labels do
 * not change it, and the confidence is 1 (a person is sure). 0, or -1 as above or for an empty or
 * too long word. */
int tracker_set_class(wfs_tracker_t *tr, uint32_t id, const char *cls);

/* C7: a person's fragile flag, in place of the class row's. 0, or -1 as above. */
int tracker_set_fragile(wfs_tracker_t *tr, uint32_t id, int fragile);

/* The confirmed track with this id (any state, LOST included), or NULL. */
const wfs_track_t *tracker_find_track(const wfs_tracker_t *tr, uint32_t id);

/* Position variance reported to the referee: the worst axis, m^2. */
double tracker_pos_var(const wfs_track_t *t);

#endif /* WFS_TRACKER_H */
