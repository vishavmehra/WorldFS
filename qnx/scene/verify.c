/* qnx/scene/verify.c -- see verify.h. Pure logic: no OS calls, no allocation. */
#include "verify.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "math3d.h"

#define NS_PER_MS 1000000ULL
#define CHAIN_MAX 4          /* object-on-object-on-object depth that still counts as "in" */

static const wfs_object_t *find_object(const wfs_scene_t *s, uint32_t id) {
    uint32_t n = s->n_objects < WFS_MAX_OBJECTS ? s->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; id != 0 && i < n; i++) {
        if (s->objects[i].id == id) {
            return &s->objects[i];
        }
    }
    return NULL;
}

/* True if the object stands on the destination, directly or through a few objects (a gear on
 * a gear in the tote is still in the tote). */
static int rooted_in(const wfs_scene_t *s, const wfs_object_t *o, uint32_t dest) {
    for (int depth = 0; o != NULL && depth < CHAIN_MAX; depth++) {
        if (o->parent_id == dest) {
            return 1;
        }
        o = find_object(s, o->parent_id);
    }
    return 0;
}

void scene_verify_start(wfs_verify_t *v, uint32_t obj_id, uint32_t dest_place_id,
                        const wfs_pose_t *expected, uint64_t start_ns) {
    memset(v, 0, sizeof *v);
    v->obj_id = obj_id;
    v->dest_place_id = dest_place_id;
    if (expected != NULL) {
        v->expected = *expected;
    }
    v->start_ns = start_ns;
}

static int finish(wfs_verify_result_t *res, uint32_t status, uint32_t why) {
    res->status = status;
    res->why = why;
    return (int)status;
}

/* Not done yet: wait inside the window, fail with `why` once it has passed. */
static int wait_or_fail(wfs_verify_result_t *res, int timed_out, uint32_t why) {
    return timed_out ? finish(res, WFS_VERIFY_FAILED, why)
                     : finish(res, WFS_VERIFY_NOT_YET, WFS_VERIFY_WHY_NONE);
}

int scene_verify_move(wfs_verify_t *v, const wfs_scene_t *scene, uint64_t now_ns,
                      wfs_verify_result_t *res) {
    memset(res, 0, sizeof *res);
    int timed_out = now_ns > v->start_ns &&
                    now_ns - v->start_ns >= (uint64_t)WFS_VERIFY_TIMEOUT_MS * NS_PER_MS;
    const wfs_object_t *o = find_object(scene, v->obj_id);

    if (o == NULL) {
        return finish(res, WFS_VERIFY_FAILED, WFS_VERIFY_WHY_LOST);
    }
    int seen = (o->state == ST_RESTING || o->state == ST_MOVING) &&
               o->t_seen_ns > v->start_ns && scene->t_frame_ns > v->start_ns;
    if (!seen) {
        v->frames_ok = 0;
        return wait_or_fail(res, timed_out, WFS_VERIFY_WHY_LOST);
    }

    res->where_known = 1;
    res->where = o->pose;
    res->where_parent = o->parent_id;
    res->dist_m = math3d_dist_v3(o->pose.p, v->expected.p);
    int settled = o->state == ST_RESTING;
    int in_dest = rooted_in(scene, o, v->dest_place_id);

    if (!in_dest || res->dist_m > WFS_VERIFY_TOL_M) {
        v->frames_ok = 0;
        uint32_t why = in_dest ? WFS_VERIFY_WHY_NOT_CONFIRMED : WFS_VERIFY_WHY_SLIPPED;
        return settled ? finish(res, WFS_VERIFY_FAILED, why) : wait_or_fail(res, timed_out, why);
    }
    if (!settled) {
        v->frames_ok = 0;
        return wait_or_fail(res, timed_out, WFS_VERIFY_WHY_NOT_CONFIRMED);
    }
    if (scene->t_frame_ns > v->last_frame_ns) {      /* each frame counts once */
        v->last_frame_ns = scene->t_frame_ns;
        v->frames_ok++;
    }
    if (v->frames_ok >= WFS_VERIFY_FRAMES) {
        return finish(res, WFS_VERIFY_VERIFIED, WFS_VERIFY_WHY_NONE);
    }
    return wait_or_fail(res, timed_out, WFS_VERIFY_WHY_NOT_CONFIRMED);
}

const char *scene_verify_why_name(uint32_t why) {
    switch (why) {
    case WFS_VERIFY_WHY_SLIPPED:       return "slipped";
    case WFS_VERIFY_WHY_NOT_CONFIRMED: return "not_confirmed";
    case WFS_VERIFY_WHY_LOST:          return "lost";
    default:                           return "";
    }
}
