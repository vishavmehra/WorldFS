/* qnx/scene/verify.h -- did the move end where it was meant to? (pure logic, no OS calls)
 *
 * The queue moves a job from VERIFYING to DONE only on VERIFIED (filesystem-spec FS-49: zero
 * only after the camera confirmed the object at the destination). This module is the predicate.
 * It reads one scene snapshot (a wfs_scene_t the caller got through the seqlock) and keeps a few
 * counters in a wfs_verify_t that the caller owns, one per move in flight. No allocation.
 *
 * Use: scene_verify_start() when the arm has released the object (the same instant the caller
 * gives tracker_detach()), then scene_verify_move() after each new scene frame until the status is
 * not NOT_YET. The window is WFS_VERIFY_TIMEOUT_MS from the start.
 *
 * What counts as seeing the object again: its state is RESTING or MOVING (only a camera match sets
 * those; a track the camera has not matched since the release stays OCCLUDED) and it was last seen
 * strictly after the start. An object that is merely expected to be there verifies nothing.
 */
#ifndef WFS_VERIFY_H
#define WFS_VERIFY_H

#include <stdint.h>

#include "shm.h"

typedef enum {
    WFS_VERIFY_NOT_YET   = 0,   /* keep asking: unseen, settling, or too few frames */
    WFS_VERIFY_VERIFIED  = 1,   /* seen, settled, in the destination, within WFS_VERIFY_TOL_M */
    WFS_VERIFY_FAILED    = 2    /* it did not end up where it was meant to; see the reason */
} wfs_verify_status_e;

/* Why a move failed. Each maps to one sentence of content.md 4.2 (built by lane L5's why.c): the
 * caller fills {obj}, {place} and {where} and picks the formatter. */
typedef enum {
    WFS_VERIFY_WHY_NONE          = 0,   /* VERIFIED or NOT_YET                                   */
    WFS_VERIFY_WHY_SLIPPED       = 1,   /* seen outside the destination: why_format_slipped()    */
    WFS_VERIFY_WHY_NOT_CONFIRMED = 2,   /* seen in the destination but not at the expected pose,
                                           or never settled: why_format_not_confirmed()          */
    WFS_VERIFY_WHY_LOST          = 3    /* not seen after the move: why_format_lost()            */
} wfs_verify_why_e;

typedef struct {
    uint32_t   obj_id;
    uint32_t   dest_place_id;
    wfs_pose_t expected;        /* the placement pose the planner was given                      */
    uint64_t   start_ns;        /* release time: frames and sightings up to it do not count */
    uint64_t   last_frame_ns;   /* newest scene frame already judged                             */
    uint32_t   frames_ok;       /* consecutive judged frames in place and settled                */
    uint32_t   _pad;
} wfs_verify_t;

typedef struct {
    uint32_t   status;          /* wfs_verify_status_e */
    uint32_t   why;             /* wfs_verify_why_e; non-zero only with FAILED */
    int        where_known;     /* 1: where / where_parent / dist_m describe the object as seen */
    wfs_pose_t where;           /* where the camera has it now                                   */
    uint32_t   where_parent;    /* its parent_id in the scene (0 = nothing supports it)          */
    double     dist_m;          /* distance from the expected pose, metres                       */
} wfs_verify_result_t;

void scene_verify_start(wfs_verify_t *v, uint32_t obj_id, uint32_t dest_place_id,
                        const wfs_pose_t *expected, uint64_t start_ns);

/* Judges the snapshot at time now_ns (the caller's clock, the same one as the frame stamps) and
 * stores the details in *res. Returns res->status. Calling again with the same frame changes
 * nothing; frames are counted once. Decision table, first row that fits (a result that is not
 * settled, RESTING, waits for the window instead of failing at once):
 *   object not in the scene (unknown id, or lost)       FAILED LOST
 *   not seen again since the start                      NOT_YET; past the window FAILED LOST
 *   seen, not in the destination place (directly, or
 *     on an object that is)                             RESTING: FAILED SLIPPED
 *   seen in the destination, farther than
 *     WFS_VERIFY_TOL_M                                  RESTING: FAILED NOT_CONFIRMED
 *   seen in place and RESTING, WFS_VERIFY_FRAMES
 *     frames in a row                                   VERIFIED
 *   anything else (moving, or too few frames yet)       NOT_YET; past the window FAILED, with
 *                                                       the reason of the row it matched */
int scene_verify_move(wfs_verify_t *v, const wfs_scene_t *scene, uint64_t now_ns,
                      wfs_verify_result_t *res);

/* "slipped", "not_confirmed", "lost", or "" for WHY_NONE: for audit-log lines and test messages. */
const char *scene_verify_why_name(uint32_t why);

#endif /* WFS_VERIFY_H */
