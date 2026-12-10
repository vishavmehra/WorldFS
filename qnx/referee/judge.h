/* qnx/referee/judge.h -- the working state of one referee_judge() call, shared by checks.c and
 * the files that hold its checks. Private to qnx/referee: not for other processes. */
#ifndef WFS_JUDGE_H
#define WFS_JUDGE_H

#include "checks.h"
#include "placement.h"
#include "rules.h"
#include "shm.h"

#define PATH_LEN  128

/* The destination, whether a place, a container object (a tote) or an object to stack on. */
typedef struct {
    const wfs_object_t *obj;      /* set when the destination is an object */
    const wfs_place_t  *place;    /* set when it is a place                */
    uint32_t    id;
    wfs_pose_t  surf;             /* centre of the top surface, bench frame */
    double      ext[2];           /* usable width and depth of the surface  */
    double      load_limit_kg;    /* 0 = none of its own                    */
    double      open_depth_m;     /* containers: how tall an item may be    */
    int         container;
    char        path[PATH_LEN];
} dest_t;

typedef struct {
    const wfs_scene_t *sc;
    const referee_request_t *rq;
    uint64_t now;
    const wfs_rules_t *rules;
    placement_grid_t *grid;
    const wfs_object_t *obj;
    dest_t d;
    char spath[PATH_LEN];         /* the place that holds the object now */
    char ocls[WFS_CLASS_LEN + 1]; /* class texts with a NUL: the shm field may fill all of it */
    char dcls[WFS_CLASS_LEN + 1];
    wfs_rules_effect_t eff;
    placement_foot_t foot;
    placement_pose_t pose;
    int loaded;                   /* carries contents: slow and level */
    double carried_kg;            /* raw mass of the object and what is in it, set by check 7 */
} judge_t;

#endif /* WFS_JUDGE_H */
