/* qnx/referee/checks.h -- the referee's judgement of one move (pure; design-doc 11.2).
 *
 * referee_judge() runs the checks in the fixed order of docs/constraints.md 3.1 and stops at
 * the first failure, so the same request in the same scene always gets the same errno
 * (FS-109, FS-110):
 *
 *    1 mode          2 existence     (3 permission: wfs-tree, before the referee is asked)
 *    4 freshness     5 availability  6 site rules
 *    7 payload       8 graspable     9 clear to lift
 *   10 capacity     11 load         12 fit          13 stability (chooses the placement)
 *   (14 reach and 15 path belong to wfs-plan; errmap.h and why.h name them for it.)
 *   16 quota        kilograms moved per hour per user (quota.h); only when the request names
 *                   a ledger. It only looks: the caller charges after a real move is approved.
 *
 * No QNX call, no allocation, no printf. The scene is a consistent copy that the caller took
 * under the seqlock. The dry-run flag in the request does not change the verdict: the tree
 * simply does not queue a move after an approved dry run.
 */
#ifndef WFS_CHECKS_H
#define WFS_CHECKS_H

#include <stddef.h>
#include <stdint.h>

#include "errmap.h"
#include "ipc.h"
#include "placement.h"
#include "quota.h"
#include "rules.h"
#include "shm.h"

/* What the referee must be told about the world that is not in the scene block. A zeroed
 * struct means "observe, not stopped": the safe reading (FS-3). wfs-referee fills it from the
 * judge request: the flags WFS_REQ_F_ACT, _STOPPED, _HAND_PRESENT and _BUSY, and the fields
 * active_job_id and estop_time (ipc.h). */
typedef struct {
    uint32_t act;             /* the world takes moves: mode simulate or act; 0 is observe */
    uint32_t stopped;         /* the emergency stop is latched                        */
    uint32_t hand_present;    /* a hand is in the work area, for `zone ... when`      */
    uint32_t busy;            /* a job is executing now; active_job_id is valid       */
    uint32_t active_job_id;   /* that job (FS-114), for the busy sentence             */
    char     estop_time[16];  /* "HH:MM:SS" when the stop was set                     */
} referee_world_t;

typedef struct {
    wfs_msg_judge_req_t msg;  /* as received from the tree                            */
    referee_world_t     world;
    uint32_t caller_pid;      /* 0 if unknown; lets the holder of a flock() pass      */
    /* Optional group-name lookup for `unless group=<name>` (see rules.h). */
    int (*gid_is_named)(void *ctx, uint32_t gid, const char *name);
    void *ctx;
    /* Check 16 (quota.h). No quota unless both are set. quota_look is quota_check() of quota.c,
     * handed in so that checks.c links without quota.c. It only looks: referee_judge never
     * charges the ledger, the process that owns it does, after a real move is approved. */
    const quota_ledger_t *quota;
    int (*quota_look)(const quota_ledger_t *l, uint32_t uid, double mass_kg, uint64_t now_s,
                      quota_verdict_t *v);
} referee_request_t;

typedef struct {
    int32_t     err;                      /* 0 = approved, else an errno (errmap.h)    */
    wfs_check_e check_id;                 /* the check that refused; NONE if approved  */
    char        check[WFS_CHECK_LEN];     /* its name, wfs_check_name()                */
    uint32_t    rule_line;                /* site rule that decided it, else 0         */
    wfs_pose_t  placement;                /* where the object will rest (approved)     */
    double      speed_frac;               /* 0..1 of the normal trajectory speed       */
    double      carried_kg;               /* raw mass the arm carries; what a quota charges */
    char        why[WFS_WHY_LEN];         /* one sentence, empty when approved         */
} referee_verdict_t;

/* Judges moving request.msg.object_id into request.msg.dst_id. Returns v->err. grid is work
 * space for the placement search (one per thread, static in the process). rules may be NULL.
 * A NULL scene, request, grid or verdict is a caller bug: it returns EINVAL, or EIO if there
 * is a verdict to fill. */
int referee_judge(const wfs_scene_t *scene, const referee_request_t *request, uint64_t now_ns,
                  const wfs_rules_t *rules, placement_grid_t *grid, referee_verdict_t *v);

/* Tree path of an object or place without /world/, e.g. "shelf/upper/gear". */
void referee_path_of(const wfs_scene_t *scene, uint32_t id, char *out, size_t len);

#endif /* WFS_CHECKS_H */
