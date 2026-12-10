/* qnx/scene/scene.h -- wfs-scene's world: everything the process does that is not an OS call.
 *
 * wfs-scene is the only writer of the shared scene block (flow.md 1). It reads the detections
 * wfs-eyes publishes, runs the pure tracker (tracker.h), builds the snapshot (scene_model.h),
 * publishes it through the sequence lock, serves the tree's VERIFY / RENAME / SETATTR requests
 * and keeps the name table file (names.h). Single-threaded: one MsgReceive loop, no locks (a
 * pulse from a timer does the housekeeping).
 *
 * This header and world.c are pure (c_pure_files): no clock, no message passing, no file. The
 * clock arrives as an argument, a parked VERIFY request leaves as a scene_settled_t that main.c
 * turns into a MsgReply, and the files are read by io.c into text that places.c and mass.h parse.
 */
#ifndef WFS_SCENE_H
#define WFS_SCENE_H

#include <stddef.h>
#include <stdint.h>

#include "cluster_block.h"
#include "ipc.h"
#include "mass.h"
#include "names.h"
#include "scene_model.h"
#include "shm.h"
#include "tracker.h"
#include "verify.h"

#ifndef WFS_SCENE_NAMES_PATH
#define WFS_SCENE_NAMES_PATH     "/var/worldfs/names"        /* CONFIG-REQUEST: env.template 4.1 */
#endif
#ifndef WFS_SCENE_PLACES_PATH
#define WFS_SCENE_PLACES_PATH    "/etc/worldfs.places"       /* CONFIG-REQUEST: env.template 4.1 */
#endif
#ifndef WFS_SCENE_CLASSES_PATH
#define WFS_SCENE_CLASSES_PATH   "/etc/worldfs.classes"      /* CONFIG-REQUEST: the csv */
#endif
#ifndef WFS_SCENE_TICK_MS
#define WFS_SCENE_TICK_MS        100                         /* CONFIG-REQUEST: move to config.h */
#endif
#ifndef WFS_SCENE_PENDING_MAX
#define WFS_SCENE_PENDING_MAX    4                           /* CONFIG-REQUEST: move to config.h */
#endif
#ifndef WFS_SCENE_RELEASES_MAX
#define WFS_SCENE_RELEASES_MAX   4                           /* CONFIG-REQUEST: move to config.h */
#endif
#ifndef WFS_SCENE_CLASSES_MAX
#define WFS_SCENE_CLASSES_MAX    8192                        /* CONFIG-REQUEST: bytes of the csv */
#endif
#ifndef WFS_SCENE_PLACES_MAX_BYTES
#define WFS_SCENE_PLACES_MAX_BYTES 8192                      /* CONFIG-REQUEST: bytes of the file */
#endif
#ifndef WFS_SCENE_POSE_MAX_AGE_NS
/* CONFIG-REQUEST: an arm pose older than this is treated as unknown */
#define WFS_SCENE_POSE_MAX_AGE_NS 1000000000ULL
#endif
#define WFS_SCENE_PULSE_TICK     (WFS_PULSE_HOLD + 1)        /* private to this process */
/* CONFIG-REQUEST: the owner, group and mode a new object gets (the example row of names.h). */
#ifndef WFS_SCENE_OBJ_UID
#define WFS_SCENE_OBJ_UID        1001
#endif
#ifndef WFS_SCENE_OBJ_GID
#define WFS_SCENE_OBJ_GID        100
#endif
#ifndef WFS_SCENE_OBJ_MODE
#define WFS_SCENE_OBJ_MODE       0664
#endif
/* CONFIG-REQUEST: places file mode, as the tree sees it. The group is WFS_GID_OPERATOR. */
#ifndef WFS_SCENE_PLACE_MODE
#define WFS_SCENE_PLACE_MODE     0775
#endif

/* CONFIG-REQUEST: move to config.h. The heaviest mass a person may state for an object; the same
 * number as WFS_PROPS_MASS_MAX_KG in qnx/tree/props_set.h (one name in config.h would serve both). */
#ifndef WFS_SCENE_MASS_MAX_KG
#define WFS_SCENE_MASS_MAX_KG    1000.0
#endif

/* The class an entry carries while no model has named the object (names.h wants a valid one). */
#define SCENE_CLASS_UNKNOWN "unknown"

/* A VERIFY_REQ parked until the camera confirms the object or the window runs out. One
 * wfs_verify_t per move in flight (verify.h). */
typedef struct {
    int      used;
    int      rcvid;
    uint32_t req_id;
    wfs_verify_t verify;
} scene_pending_t;

/* When wfs-ctrl last let go of an object: the start of its verification window. */
typedef struct {
    uint32_t id;                    /* 0 = free */
    uint64_t t_ns;
} scene_release_t;

/* A parked request the verifier has decided: main.c logs `failed` ones and MsgReplys `reply`. */
typedef struct {
    int      rcvid;
    int      failed;                /* 1: log obj_id / why / dist_m (reply.confirmed is 0)    */
    uint32_t obj_id;
    uint32_t why;                   /* wfs_verify_why_e                                       */
    double   dist_m;
    wfs_msg_verify_reply_t reply;
} scene_settled_t;

/* All of the process's state, one instance, static in main.c (CLAUDE.md 4.1). */
typedef struct {
    wfs_tracker_t      tracker;
    wfs_name_table_t   names;
    int                names_dirty;
    wfs_class_table_t  classes;
    int                have_classes;
    /* One slot more than the scene holds, so a places file with too many rows is seen and refused
     * by scene_model_check_places instead of being cut at WFS_MAX_PLACES (SEC-84). */
    wfs_place_t        places[WFS_MAX_PLACES + 1];
    uint32_t           n_places;
    uint32_t           n_config_places;   /* the first n of places[] are the places file's; the rest
                                             are zones made by mkdir (ZONE_CREATE) */
    wfs_scene_t        image;       /* built here, then copied under the seqlock by main.c */
    wfs_detection_t    dets[WFS_MAX_OBJECTS];
    scene_pending_t    pending[WFS_SCENE_PENDING_MAX];
    scene_release_t    releases[WFS_SCENE_RELEASES_MAX];
    uint64_t           t_frame_ns;
    uint64_t           names_start_ns;   /* first accepted frame: opens the name window */
    int                place_refused_said;
} scene_world_t;

/* ---- start-up --------------------------------------------------------------------------- */

void scene_world_init(scene_world_t *w);

/* places.c: the places file. One line per place:
 *   place <id> <parent> <name> <x> <y> <z> <extent_w> <extent_d> <load_kg> <container> <zone>
 * '#' starts a comment. The line format is a PLACEHOLDER: env.template.md names the file but no
 * doc defines its lines. A line that does not parse, has a number that is not finite, or is longer
 * than 255 bytes is skipped, never half-read. Returns the number of places read (at most cap). */
int scene_places_parse(const char *text, size_t len, wfs_place_t *out, uint32_t cap);

/* Checks (scene_model_check_places) and takes the places. 0, or -1 with a one-line reason in why. */
int scene_world_set_places(scene_world_t *w, const wfs_place_t *p, uint32_t n, char *why,
                           size_t why_sz);

/* The class table's text (data/class_properties.csv). 0, or -1: the text is not a valid table,
 * which is fatal (mass_parse_table). The caller says "no table" itself when there is no file;
 * then every object gets the unknown row. */
int scene_world_set_classes(scene_world_t *w, const char *text, size_t len);

/* The name table is loaded by the caller into w->names (names_load); this starts the tracker,
 * whose first object id lies above every place id and every id in the name table. */
void scene_world_start(scene_world_t *w);

/* ---- one frame, one hold pulse ---------------------------------------------------------- */

/* The scene as it is now, from the tracker and the name table, into w->image. 0, or -1 when the
 * place list was refused (not expected after scene_world_set_places; the image then has no places
 * and every move is refused, the safe state). */
int scene_world_build(scene_world_t *w);

/* One camera frame: detections, tracker, names. tool is the gripper pose or NULL when the arm
 * pose is unknown or stale. Returns the result of naming: 0 or more is fine, below 0 is
 * names_assign's error (a table full of live and user names), to be said once. The caller then
 * calls scene_world_build, publishes, and calls scene_world_settle. */
int scene_world_frame(scene_world_t *w, const wfs_cluster_block_t *b, const wfs_pose_t *tool,
                      uint64_t now_ns);

/* wfs-ctrl closed or opened the gripper on an object (v = WFS_HOLD_*). 0, or -1 when the id is no
 * track (nothing changed: the caller does not republish). */
int scene_world_hold(scene_world_t *w, uint32_t v, const wfs_pose_t *tool, uint64_t now_ns);

/* ---- the requests ----------------------------------------------------------------------- */

/* VERIFY: parks the request. 0 = parked (no reply now, scene_world_settle answers), otherwise the
 * errno to reply: ENOENT for an object that is no track, EBUSY when every slot is taken. */
int scene_world_verify(scene_world_t *w, int rcvid, const wfs_msg_verify_req_t *req,
                       uint64_t now_ns);

/* The reply for a VERIFY that was refused (scene_world_verify returned an errno, or the request
 * spoke another layout): a verify reply with confirmed 0, never a status reply, whose errno would
 * sit where `confirmed` is. */
void scene_verify_reply_no(wfs_msg_verify_reply_t *rep, uint32_t req_id);

/* Every parked request the verifier has decided at now_ns, up to cap, each parked slot freed.
 * The verifier owns the window (WFS_VERIFY_TIMEOUT_MS from the release), so a request cannot stay
 * parked. Returns how many entries of out are filled. */
int scene_world_settle(scene_world_t *w, uint64_t now_ns, scene_settled_t *out, int cap);

/* RENAME and SETATTR: 0 or the errno to reply. On 0 the table changed and names_dirty is set;
 * the caller builds, publishes and saves the table at once. */
int scene_world_rename(scene_world_t *w, const wfs_msg_rename_req_t *req);
int scene_world_setattr(scene_world_t *w, const wfs_msg_setattr_req_t *req);

/* PROPSET (C7): a person's class, mass or fragile flag for an object. The tree has checked who may
 * write; this process owns the values, so it checks the request again (I-11) and keeps what it
 * is told against the camera's own labels. 0 or the errno to reply: ENOENT (no such object),
 * EINVAL (which unknown, a class that is not a sanitised word, a mass that is not finite or is
 * above WFS_SCENE_MASS_MAX_KG, a fragile that is not 0 or 1). On 0 the caller builds and
 * publishes at once (the class also changes the name table, so names_dirty may be set). */
int scene_world_propset(scene_world_t *w, const wfs_msg_propset_req_t *req);

/* ZONE_CREATE and ZONE_REMOVE (FS-24, FS-27; ipc.h says what each checks): 0 or the errno to reply.
 * On 0 the caller publishes at once. *id_out is the new zone's permanent id, or 0. A zone is a
 * place appended after the configured ones and is not saved: it ends with this process. */
int scene_world_zone_create(scene_world_t *w, const wfs_msg_zone_create_req_t *req,
                            uint32_t *id_out);
int scene_world_zone_remove(scene_world_t *w, const wfs_msg_zone_remove_req_t *req);

/* 1 when the name table should be written now: it changed and WFS_NAMETABLE_SAVE_S have passed
 * since last_save_ns. */
int scene_world_save_due(const scene_world_t *w, uint64_t now_ns, uint64_t last_save_ns);

/* io.c: a file of the image's file system as text, for scene_places_parse and the class parser.
 * Returns the byte count, or -1: no file, unreadable, or too big for buf. */
int scene_read_text_file(const char *path, char *buf, size_t cap);

#endif /* WFS_SCENE_H */
