/* qnx/referee/rearrange.c -- see rearrange.h. Pure: no allocation, no OS call, no clock. */
#include "rearrange.h"

#include <math.h>
#include <string.h>

#include "errmap.h"
#include "placement.h"

typedef struct {
    rearrange_work_t       *w;
    const referee_request_t *rq;
    uint64_t                now;
    const wfs_rules_t      *rules;
    placement_grid_t       *grid;
    const rearrange_hooks_t *hooks;
    rearrange_plan_t       *out;
    int                     judged;
} search_t;

/* Only a crowded destination is cured by moving something off it: no free spot (check 10) or the
 * destination's load limit (check 11). Fit and stability do not depend on the neighbours. */
static int crowded(const referee_verdict_t *v) {
    return v->err != 0 && (v->check_id == WFS_CHECK_CAPACITY || v->check_id == WFS_CHECK_LOAD);
}

static int judge(search_t *s, const referee_request_t *rq, referee_verdict_t *v) {
    s->judged++;
    return referee_judge(&s->w->scene, rq, s->now, s->rules, s->grid, v);
}

static uint32_t n_objects(const wfs_scene_t *sc) {
    return sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
}

static uint32_t n_places(const wfs_scene_t *sc) {
    return sc->n_places < WFS_MAX_PLACES ? sc->n_places : WFS_MAX_PLACES;
}

/* Something is on o: o would carry it away without it being moved, so o is not shifted. */
static int carries(const wfs_scene_t *sc, const wfs_object_t *o) {
    for (uint32_t i = 0; i < n_objects(sc); i++) {
        if (sc->objects[i].parent_id == o->id && sc->objects[i].state != ST_LOST) {
            return 1;
        }
    }
    return 0;
}

/* Indices of the objects that rest on dst_id and may be shifted, best first: the largest
 * footprint (it frees the most room), then the lowest id. At most max are returned. */
static int pick_blockers(const wfs_scene_t *sc, uint32_t dst_id, uint32_t mover, int *idx,
                         int max) {
    double area[WFS_MAX_OBJECTS];
    int n = 0;
    for (uint32_t i = 0; i < n_objects(sc); i++) {
        const wfs_object_t *o = &sc->objects[i];
        placement_foot_t f;
        if (o->parent_id != dst_id || o->id == mover || o->state != ST_RESTING ||
            o->locked_by_pid != 0 || carries(sc, o)) {
            continue;
        }
        placement_foot_of(o, &f);
        double a = placement_foot_area_m2(&f);
        int k = n++;
        while (k > 0 && (area[k - 1] < a ||
                         (area[k - 1] == a && sc->objects[idx[k - 1]].id > o->id))) {
            area[k] = area[k - 1];
            idx[k] = idx[k - 1];
            k--;
        }
        area[k] = a;
        idx[k] = (int)i;
    }
    return n < max ? n : max;
}

static double planar_dist(const wfs_pose_t *a, const wfs_pose_t *b) {
    return hypot(a->p[0] - b->p[0], a->p[1] - b->p[1]);
}

/* Indices of the places to try for blocker o, nearest first, then lowest id; not the
 * destination and not where it already is. */
static int pick_parks(const wfs_scene_t *sc, const wfs_object_t *o, uint32_t dst_id, int *idx,
                      int max) {
    double dist[WFS_MAX_PLACES];
    int n = 0;
    for (uint32_t i = 0; i < n_places(sc); i++) {
        const wfs_place_t *p = &sc->places[i];
        if (p->id == dst_id || p->id == o->parent_id) {
            continue;
        }
        double d = planar_dist(&o->pose, &p->pose);
        int k = n++;
        while (k > 0 && (dist[k - 1] > d ||
                         (dist[k - 1] == d && sc->places[idx[k - 1]].id > p->id))) {
            dist[k] = dist[k - 1];
            idx[k] = idx[k - 1];
            k--;
        }
        dist[k] = d;
        idx[k] = (int)i;
    }
    return n < max ? n : max;
}

static int shift_ok(search_t *s, const wfs_object_t *b, const wfs_place_t *park,
                    referee_verdict_t *v) {
    referee_request_t step = *s->rq;
    step.msg.object_id = b->id;
    step.msg.dst_id = park->id;
    if (s->hooks != NULL && s->hooks->may_move != NULL &&
        !s->hooks->may_move(s->hooks->may_ctx, b, park->id)) {
        return 0;
    }
    if (judge(s, &step, v) != 0) {
        return 0;
    }
    return s->hooks == NULL || s->hooks->motion_ok == NULL ||
           s->hooks->motion_ok(s->hooks->motion_ctx, &s->w->scene, &step, v) != 0;
}

/* The request is refused for want of room on the scene as it now stands (verdict v), after
 * `depth` shifts. Tries one more shift. Returns 1 with the plan in s->out, else 0 with the
 * scene as it was. */
static int solve(search_t *s, int depth) {
    wfs_scene_t *sc = &s->w->scene;
    int bi[WFS_REARRANGE_BLOCKERS_MAX], pi[WFS_REARRANGE_PARKS_MAX];
    int nb = pick_blockers(sc, s->rq->msg.dst_id, s->rq->msg.object_id, bi,
                           WFS_REARRANGE_BLOCKERS_MAX);
    for (int b = 0; b < nb; b++) {
        wfs_object_t *blk = &sc->objects[bi[b]];
        int np = pick_parks(sc, blk, s->rq->msg.dst_id, pi, WFS_REARRANGE_PARKS_MAX);
        for (int p = 0; p < np; p++) {
            referee_verdict_t sv, rv;
            if (s->judged >= WFS_REARRANGE_JUDGES_MAX) {
                return 0;
            }
            const wfs_place_t *park = &sc->places[pi[p]];
            if (!shift_ok(s, blk, park, &sv)) {
                continue;
            }
            uint32_t old_parent = blk->parent_id;
            wfs_pose_t old_pose = blk->pose;
            blk->parent_id = park->id;
            blk->pose = sv.placement;
            s->out->shift[depth].object_id = blk->id;
            s->out->shift[depth].dst_id = park->id;
            s->out->shift[depth].placement = sv.placement;
            if (s->judged < WFS_REARRANGE_JUDGES_MAX) {
                if (judge(s, s->rq, &rv) == 0) {
                    s->out->n_shifts = depth + 1;
                    s->out->final = rv;
                    return 1;
                }
                if (crowded(&rv) && depth + 1 < WFS_REARRANGE_DEPTH_MAX && solve(s, depth + 1)) {
                    return 1;
                }
            }
            blk->parent_id = old_parent;
            blk->pose = old_pose;
        }
    }
    return 0;
}

int rearrange_plan(const wfs_scene_t *scene, const referee_request_t *rq, uint64_t now_ns,
                   const wfs_rules_t *rules, placement_grid_t *grid, rearrange_work_t *work,
                   const rearrange_hooks_t *hooks, rearrange_plan_t *out) {
    if (out == NULL) {
        return REARRANGE_ARGS;
    }
    memset(out, 0, sizeof *out);
    if (scene == NULL || rq == NULL || grid == NULL || work == NULL) {
        return REARRANGE_ARGS;
    }
    work->scene = *scene;
    search_t s = {work, rq, now_ns, rules, grid, hooks, out, 0};
    referee_verdict_t v0;
    if (judge(&s, rq, &v0) == 0) {
        out->final = v0;
        out->judged = s.judged;
        return REARRANGE_NOT_NEEDED;
    }
    out->final = v0;
    int st = REARRANGE_REFUSED;
    if (crowded(&v0)) {
        st = solve(&s, 0) ? REARRANGE_OK : REARRANGE_NONE;
        if (st == REARRANGE_NONE) {
            memset(out->shift, 0, sizeof out->shift);
            out->n_shifts = 0;
            out->final = v0;
        }
    }
    out->judged = s.judged;
    return st;
}
