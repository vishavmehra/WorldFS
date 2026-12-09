/* qnx/plan/rooms.h -- rooms and a mobile base (pure; P1-8).
 *
 * A room is a top-level place of /world, and each room has a dock: the pose the base parks at
 * while the arm works in that room. The arm is bolted to the base, so a move inside one room is
 * the ordinary planner with the base at the room's dock (handoff.h does the frame change).
 *
 * A move between rooms uses a tray that is fixed to the base, in front of the arm:
 *   1. in the object's room the arm puts the object on the tray;
 *   2. the arm folds back to the pose it started in (the base must not drive with the arm out);
 *   3. the base drives to the other room's dock: back out of the dock, turn, straight line, turn,
 *      drive forward into the dock (a dock is open floor in front of work surfaces: the base
 *      never turns or drives with a table beside it, so the drive needs no obstacle search);
 *   4. in the destination's room the arm takes the object from the tray to its place.
 * Both arm plans are real segments_plan_move() calls; the tray is a support like any shelf.
 * The drive is not planned round obstacles: the caller chooses docks so that the straight line
 * between the two points WFS_ROOMS_DOCK_CLEAR_M behind them crosses open floor.
 *
 * Rooms come from a small text file (data/rooms.site), one room per line:
 *     room <name> <x_m> <y_m> <yaw_deg>        # dock pose; the yaw in degrees, user-facing
 * Nothing is allocated; the caller owns every buffer.
 */
#ifndef WFS_ROOMS_H
#define WFS_ROOMS_H

#include <stddef.h>
#include <stdint.h>

#include "handoff.h"

/* ---- Limits (CONFIG-REQUEST: move to config.h, section 5, then document in
 * config-thresholds.md) ---------------------------------------------------------------------- */
#define WFS_ROOMS_MAX             8      /* rooms in the table                                    */
#define WFS_ROOMS_DEPTH_MAX       8      /* parents followed from an object up to its room        */
#define WFS_ROOMS_COORD_MAX_M     50.0   /* a dock may lie within this distance of the origin     */
#define WFS_ROOMS_BASE_SPEED_MPS  0.25   /* base driving speed                                    */
#define WFS_ROOMS_BASE_TURN_RAD_S 0.6    /* base turning speed                                    */
#define WFS_ROOMS_TRAY_X_M        0.45   /* tray centre, forward of the arm base, in the arm frame */
#define WFS_ROOMS_TRAY_Y_M        0.0    /* tray centre, to the left of the arm base               */
#define WFS_ROOMS_TRAY_HALF_M     0.10   /* tray half-width and half-depth                        */
#define WFS_ROOMS_TRAY_TOP_M      0.02   /* tray surface height above the base                    */
#define WFS_ROOMS_DOCK_CLEAR_M    0.80   /* the base backs out of, and creeps into, a dock this far */

#define ROOMS_ERR_ROOM            (-30)  /* an object or place that is in no room                  */

typedef struct {
    char       name[WFS_NAME_LEN];
    uint32_t   place_id;      /* the top-level place of this name, 0 until rooms_bind() finds it */
    double     x_m, y_m;      /* dock position in the world frame                               */
    double     yaw_rad;       /* dock heading                                                    */
    wfs_pose_t dock;          /* the arm's base frame at the dock, world frame                   */
} rooms_room_t;

typedef struct {
    uint32_t     n;
    uint32_t     _pad0;
    rooms_room_t room[WFS_ROOMS_MAX];
} rooms_table_t;

/* What the base does between two docks: back out of the first by back_m, turn on the spot toward
 * the second's pre-dock point, drive dist_m in a straight line, turn on the spot to the second
 * dock's heading, drive forward back_m into it. The turns are sizes (unsigned). All zero when the
 * two docks are the same. */
typedef struct {
    double back_m;
    double dist_m;
    double turn_before_rad;
    double turn_after_rad;
    double time_s;
} rooms_drive_t;

/* ---- The table --------------------------------------------------------------------------- */

/* Parses text (len bytes, NUL not needed) into *t. A line is blank, a # comment, or
 * "room <name> <x_m> <y_m> <yaw_deg>". Returns 0, or EINVAL (a bad line), EEXIST (a name twice) or
 * ENOSPC (more than WFS_ROOMS_MAX rooms); then *t is empty and err (when not NULL) holds one
 * sentence that starts "line N:". */
int rooms_parse(const char *text, size_t len, rooms_table_t *t, char *err, size_t err_len);

/* Index of the room of that name, or -1. */
int rooms_find(const rooms_table_t *t, const char *name);

/* Sets place_id of every room to the top-level place of the same name. Returns how many rooms
 * found their place; the others keep place_id 0 and take no part in rooms_room_of(). */
int rooms_bind(rooms_table_t *t, const wfs_scene_t *scene);

/* The room that holds a place or an object: walks up the parents (at most WFS_ROOMS_DEPTH_MAX)
 * until a room's place. Returns the room index, or -1 when none (including an unknown id). */
int rooms_room_of(const rooms_table_t *t, const wfs_scene_t *scene, uint32_t id);

/* ---- The base ---------------------------------------------------------------------------- */

/* The drive from one room's dock to another's, and how long it takes at the base's speeds. Returns
 * 0, or EINVAL for an index out of the table. */
int rooms_drive(const rooms_table_t *t, int from, int to, rooms_drive_t *d);

/* The tray as a box, and where the centre of a resting object sits on it, both in the world frame
 * for a base at `base`. The object stands upright whatever its attitude was. */
void rooms_tray_box(const wfs_pose_t *base, wfs_obb_t *box);
void rooms_tray_rest(const wfs_object_t *obj, const wfs_pose_t *base, wfs_pose_t *rest);

/* ---- A move across rooms ----------------------------------------------------------------- */

typedef struct {
    uint32_t            req_id;
    uint32_t            dest_id;       /* the destination place, for the planner seed             */
    const wfs_object_t *obj;           /* where it is now, world frame                            */
    wfs_pose_t          dest;          /* where its centre must end, world frame                  */
    const wfs_obb_t    *obstacles;     /* everything else, world frame; NOT the object, NOT the tray */
    int                 n_obstacles;   /* at most WFS_SEG_MAX_OBSTACLES - 2                       */
    int                 pick_support;  /* index in obstacles[], or -1                             */
    int                 place_support; /* index in obstacles[], or -1                             */
    int                 from_room;     /* the object's room, from rooms_room_of()                 */
    int                 to_room;       /* the destination's room                                  */
    double              q_start[WFS_ARM_NJOINTS];
    double              speed_frac;
    wfs_now_ms_fn_t     now_ms;
    void               *clock_ctx;
} rooms_req_t;

typedef struct {
    int             cross;             /* 0: one room, only plan A; 1: two rooms                  */
    int             n_a, n_home, n_b;  /* samples; n_home and n_b are 0 inside one room           */
    int             fail_leg;          /* 0 on success; 1 pick, 2 fold, 3 place                   */
    rooms_drive_t   drive;             /* zero inside one room                                    */
    wfs_move_plan_t plan_a, plan_b;    /* tool poses in the arm frame                             */
} rooms_plan_t;

/* Work space; static in the process. world[] is the caller's obstacles plus the tray. */
typedef struct {
    wfs_obb_t      world[WFS_SEG_MAX_OBSTACLES];
    handoff_work_t hand;
} rooms_work_t;

/* Plans the arm motions (out->a, out->park as the fold, out->b) and the drive. Returns 0 or a
 * negative code: ROOMS_ERR_ROOM, HANDOFF_ERR_ARGS, or the planner's own (then plan->fail_leg
 * says which leg). plan must not be NULL. */
int rooms_plan_move(const rooms_table_t *t, const rooms_req_t *rq, rooms_work_t *work,
                    wfs_seg_scratch_t *scratch, const handoff_out_t *out, rooms_plan_t *plan);

#endif /* WFS_ROOMS_H */
