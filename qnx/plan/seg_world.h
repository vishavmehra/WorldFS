/* qnx/plan/seg_world.h -- what segments.c asks the collision checks (internal, pure).
 *
 * Header-only on purpose: segments.c is the one user, and the dry-run diagnostics
 * (tests/dry) include segments.c itself, so a second .c file would need adding to their build.
 */
#ifndef WFS_SEG_WORLD_H
#define WFS_SEG_WORLD_H

#include "collide.h"
#include "kin.h"
#include "segments.h"

/* What the collision callback checks: boxes, and the object in the hand if any. On a contact
 * stage `support` is the surface the gripper is next to on purpose: the arm's links keep clear
 * of it, the hand, fingers and held object are let past, and instead the fingertips must stay
 * above floor_z. */
typedef struct {
    const wfs_obb_t     *obs;
    int                  n;
    const wfs_capsule_t *held;
    const wfs_obb_t     *support;
    double               floor_z;
} seg_world_t;

static inline int seg_is_free(const double q[WFS_ARM_NJOINTS], void *ctx) {
    const seg_world_t *w = ctx;
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(q, f);
    if (collide_check_arm_contact(f, w->held, w->obs, w->n, w->support, NULL) != 0) {
        return 0;
    }
    return !w->support || collide_lowest_finger_z(f) >= w->floor_z;
}

/* The request's obstacles, copied to the scratch without box `support` (-1: all of them, no
 * contact stage); that box becomes the world's contact support. */
static inline void world_set(seg_world_t *w, const wfs_move_req_t *rq, wfs_seg_scratch_t *s,
                      int support, const wfs_capsule_t *held) {
    int n = 0;
    for (int i = 0; i < rq->n_obstacles; i++) {
        if (i != support) {
            s->obs[n++] = rq->obstacles[i];
        }
    }
    w->obs = s->obs;
    w->n = n;
    w->held = held;
    w->support = support >= 0 ? &rq->obstacles[support] : NULL;
    w->floor_z = support >= 0 ? collide_box_top_z(w->support) + WFS_GRASP_FINGER_CLEAR_M : 0.0;
}

#endif /* WFS_SEG_WORLD_H */
