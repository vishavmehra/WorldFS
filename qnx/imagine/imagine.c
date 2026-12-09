/* qnx/imagine/imagine.c -- imagination: when to ask for a rollout, the request, and the verdict
 * read from the answer (see imagine.h). Pure logic. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imagine.h"
#include "math3d.h"
#include "../referee/stability.h"

/* ---- Scene look-ups ------------------------------------------------------------------------- */

static const wfs_place_t *find_place(const wfs_scene_t *sc, uint32_t id) {
    uint32_t n = sc->n_places < WFS_MAX_PLACES ? sc->n_places : WFS_MAX_PLACES;
    for (uint32_t i = 0; i < n; i++) {
        if (sc->places[i].id == id) {
            return &sc->places[i];
        }
    }
    return NULL;
}

static const wfs_object_t *find_object(const wfs_scene_t *sc, uint32_t id) {
    uint32_t n = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < n; i++) {
        if (sc->objects[i].id == id && sc->objects[i].state != ST_LOST) {
            return &sc->objects[i];
        }
    }
    return NULL;
}

static const char *name_of(const wfs_scene_t *sc, uint32_t id) {
    const wfs_place_t *p = find_place(sc, id);
    const wfs_object_t *o = p != NULL ? NULL : find_object(sc, id);
    return p != NULL ? p->name : (o != NULL ? o->name : "the object");
}

/* Half extents of the bounding box of an object in its own frame. */
static void object_half(const wfs_object_t *o, double h[3]) {
    if (o->shape == SHAPE_BOX) {
        math3d_set_v3(h, o->size[0] * 0.5, o->size[1] * 0.5, o->size[2] * 0.5);
    } else if (o->shape == SHAPE_CYLINDER) {
        math3d_set_v3(h, o->size[0], o->size[0], o->size[2] * 0.5);
    } else {
        math3d_set_v3(h, o->size[0], o->size[0], o->size[0]);
    }
}

static double object_height(const wfs_object_t *o) {
    return o->shape == SHAPE_SPHERE ? 2.0 * o->size[0] : o->size[2];
}

/* ---- Risk ----------------------------------------------------------------------------------- */

/* Height over the narrower side of the footprint; 1 for a sphere. */
static double aspect(const wfs_object_t *o) {
    double narrow;
    if (o->shape == SHAPE_BOX) {
        narrow = o->size[0] < o->size[1] ? o->size[0] : o->size[1];
    } else if (o->shape == SHAPE_CYLINDER) {
        narrow = 2.0 * o->size[0];
    } else {
        return 1.0;
    }
    return narrow > 0.0 ? o->size[2] / narrow : 0.0;
}

/* Rotation about the vertical of q, radians (the object's yaw is all the footprint needs). */
static double yaw_of(const double q[4]) {
    return atan2(2.0 * (q[0] * q[3] + q[1] * q[2]), 1.0 - 2.0 * (q[2] * q[2] + q[3] * q[3]));
}

/* The geometric rule's margin against what it needs, at the pose the referee chose. */
static int edge_is_close(const wfs_object_t *o, const wfs_place_t *pl, const wfs_pose_t *at) {
    double inv[4], rel[4], d[3], loc[3], h[3];
    math3d_conj_quat(pl->pose.q, inv);
    math3d_sub_v3(at->p, pl->pose.p, d);
    math3d_rotate_v3(inv, d, loc);
    math3d_mul_quat(inv, at->q, rel);
    object_half(o, h);
    double yaw = yaw_of(rel), c = fabs(cos(yaw)), s = fabs(sin(yaw));
    double ex = c * h[0] + s * h[1], ey = s * h[0] + c * h[1];
    stability_result_t res;
    stability_on_surface(ex, ey, loc[0], loc[1], pl->extent[0] * 0.5, pl->extent[1] * 0.5,
                         object_height(o), &res);
    return res.margin_m < WFS_IMAGINE_EDGE_FACTOR * res.need_m;
}

unsigned imagine_risk(const wfs_scene_t *sc, uint32_t object_id, uint32_t dst_id,
                      const wfs_pose_t *placement) {
    if (sc == NULL || placement == NULL) {
        return 0;
    }
    const wfs_object_t *o = find_object(sc, object_id);
    const wfs_place_t *pl = find_place(sc, dst_id);
    const wfs_object_t *so = pl != NULL ? NULL : find_object(sc, dst_id);
    if (o == NULL || (pl == NULL && so == NULL) || (pl != NULL && pl->is_zone)) {
        return 0;
    }
    unsigned r = 0;
    if (aspect(o) > WFS_IMAGINE_ASPECT) {
        r |= IMAGINE_RISK_THIN;
    }
    if (so != NULL) {
        r |= IMAGINE_RISK_STACK;
    }
    if (o->fragile) {
        r |= IMAGINE_RISK_FRAGILE;
    }
    if (o->shape == SHAPE_SPHERE && !(pl != NULL && pl->is_container)) {
        r |= IMAGINE_RISK_ROLLS;
    }
    if (pl != NULL && !pl->is_container && edge_is_close(o, pl, placement)) {
        r |= IMAGINE_RISK_EDGE;
    }
    return r;
}

/* ---- The request ---------------------------------------------------------------------------- */

static void put_box(wfs_imagine_box_t *b, const wfs_pose_t *frame, const double off[3],
                    const double half[3]) {
    math3d_apply_pose(frame, off, b->p);
    math3d_copy_quat(frame->q, b->q);
    math3d_copy_v3(half, b->half);
}

/* A tote: the floor the object stands on and four walls to the rim (pose.z is the rim, the floor
 * is opening[2] below it; the same geometry the arm planner is given, commit_plan.c). */
static uint32_t fill_container(wfs_imagine_box_t *b, const wfs_place_t *p) {
    const double hx = p->extent[0] * 0.5, hy = p->extent[1] * 0.5, t = WFS_IMAGINE_WALL_M;
    const double depth = p->opening[2] > t ? p->opening[2] : t, wz = -depth * 0.5;
    const double fl[3] = {0.0, 0.0, -depth - WFS_IMAGINE_FLOOR_M * 0.5};
    const double fh[3] = {hx, hy, WFS_IMAGINE_FLOOR_M * 0.5};
    const double wx_h[3] = {t * 0.5, hy, depth * 0.5}, wy_h[3] = {hx - t, t * 0.5, depth * 0.5};
    const double w[4][3] = {{hx - t * 0.5, 0.0, wz}, {-hx + t * 0.5, 0.0, wz},
                            {0.0, hy - t * 0.5, wz}, {0.0, -hy + t * 0.5, wz}};
    put_box(&b[0], &p->pose, fl, fh);
    for (int i = 0; i < 4; i++) {
        put_box(&b[1 + i], &p->pose, w[i], i < 2 ? wx_h : wy_h);
    }
    return 5;
}

/* A surface: only its top matters, so a thin slab under it. */
static uint32_t fill_surface(wfs_imagine_box_t *b, const wfs_place_t *p) {
    const double off[3] = {0.0, 0.0, -WFS_IMAGINE_SLAB_M * 0.5};
    const double h[3] = {p->extent[0] * 0.5, p->extent[1] * 0.5, WFS_IMAGINE_SLAB_M * 0.5};
    put_box(&b[0], &p->pose, off, h);
    return 1;
}

static uint32_t fill_object_support(wfs_imagine_box_t *b, const wfs_object_t *o) {
    const double zero[3] = {0.0, 0.0, 0.0};
    double h[3];
    object_half(o, h);
    put_box(b, &o->pose, zero, h);
    return 1;
}

static void fill_body(wfs_imagine_body_t *b, const wfs_object_t *o, const wfs_pose_t *at) {
    b->shape = o->shape;
    b->id = o->id;
    math3d_copy_v3(o->size, b->size);
    math3d_copy_v3(at->p, b->p);
    math3d_copy_quat(at->q, b->q);
    b->mass_kg = o->mass_kg;
}

static double flat_dist(const double a[3], const double b[3]) {
    return hypot(a[0] - b[0], a[1] - b[1]);
}

/* The nearest unused neighbour of the destination within the radius, or NULL. */
static const wfs_object_t *nearest_unused(const wfs_scene_t *sc, uint32_t object_id,
                                          uint32_t dst_id, const double at[3], uint8_t *used) {
    const wfs_object_t *best = NULL;
    double best_d = WFS_IMAGINE_RADIUS_M;
    uint32_t n = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < n; i++) {
        const wfs_object_t *o = &sc->objects[i];
        if (used[i] || o->id == object_id || o->parent_id != dst_id || o->state == ST_LOST) {
            continue;
        }
        double d = flat_dist(o->pose.p, at);
        if (d < best_d || (best == NULL && d <= best_d)) {   /* a tie goes to the lower index */
            best_d = d;
            best = o;
        }
    }
    if (best != NULL) {
        used[best - sc->objects] = 1;
    }
    return best;
}

int imagine_build(const wfs_scene_t *sc, uint32_t object_id, uint32_t dst_id,
                  const wfs_pose_t *placement, uint32_t req_id, wfs_msg_imagine_req_t *out) {
    if (sc == NULL || placement == NULL || out == NULL) {
        return EINVAL;
    }
    const wfs_object_t *o = find_object(sc, object_id);
    const wfs_place_t *pl = find_place(sc, dst_id);
    const wfs_object_t *so = pl != NULL ? NULL : find_object(sc, dst_id);
    if (o == NULL || (pl == NULL && so == NULL)) {
        return ENOENT;
    }
    memset(out, 0, sizeof *out);
    wfs_hdr_init(&out->hdr, (uint16_t)WFS_MSG_IMAGINE_REQ, req_id);
    out->dst_id = dst_id;
    out->friction = WFS_IMAGINE_FRICTION;
    out->sim_s = WFS_IMAGINE_SIM_S;
    if (pl != NULL) {
        out->n_static = pl->is_container ? fill_container(out->box, pl)
                                         : fill_surface(out->box, pl);
    } else {
        out->n_static = fill_object_support(out->box, so);
    }
    fill_body(&out->body[0], o, placement);
    out->n_bodies = 1;
    uint8_t used[WFS_MAX_OBJECTS];
    memset(used, 0, sizeof used);
    const wfs_object_t *nb;
    while (out->n_bodies < WFS_IMAGINE_MAX_BODIES &&
           (nb = nearest_unused(sc, object_id, dst_id, placement->p, used)) != NULL) {
        fill_body(&out->body[out->n_bodies++], nb, &nb->pose);
    }
    return 0;
}

/* ---- The verdict ---------------------------------------------------------------------------- */

static int usable(const wfs_msg_imagine_req_t *rq, const wfs_msg_imagine_reply_t *rp) {
    if (!wfs_hdr_ok(&rp->hdr, (uint16_t)WFS_MSG_IMAGINE_REPLY) ||
        rp->hdr.req_id != rq->hdr.req_id || rp->err != 0 || rq->n_bodies == 0 ||
        rq->n_bodies > WFS_IMAGINE_MAX_BODIES || rp->n_bodies != rq->n_bodies) {
        return 0;
    }
    for (uint32_t i = 0; i < rp->n_bodies; i++) {      /* a run that diverged says nothing */
        const wfs_imagine_result_t *r = &rp->res[i];
        if (!isfinite(r->moved_m) || !isfinite(r->tilt_rad) || !isfinite(r->drop_m) ||
            !isfinite(r->speed_mps)) {
            return 0;
        }
    }
    return 1;
}

#define DEG_PER_RAD (180.0 / 3.14159265358979323846)

static void begin_refusal(wfs_imagine_verdict_t *v) {
    v->err = ENOSPC;
    snprintf(v->check, sizeof v->check, "%s", wfs_check_name(WFS_CHECK_STABILITY));
}

/* Height of a body in the request: shm.h gives a sphere's radius in all three sizes. */
static double body_height(const wfs_imagine_body_t *b) {
    return b->shape == SHAPE_SPHERE ? 2.0 * b->size[0] : b->size[2];
}

/* The object itself: fell, tipped, slid, or is still moving. A tall thing that topples lowers its
 * centre too, but never by more than its own height; a drop beyond that, or one with no tilt, is
 * a fall off the support, and the sentence should say which it was. */
static int judge_object(const wfs_imagine_body_t *b, const wfs_imagine_result_t *r,
                        const char *obj, const char *dst, wfs_imagine_verdict_t *v) {
    char *w = v->why;
    size_t n = sizeof v->why;
    int tipped = r->tilt_rad > WFS_IMAGINE_TILT_RAD && r->drop_m <= body_height(b);
    if (r->drop_m > WFS_IMAGINE_DROP_M && !tipped) {
        snprintf(w, n, "%.40s would fall off %.40s. A simulated placement dropped it %.0f mm.\n",
                 obj, dst, r->drop_m * 1000.0);
    } else if (r->tilt_rad > WFS_IMAGINE_TILT_RAD) {
        snprintf(w, n, "%.40s would tip over on %.40s. A simulated placement tilted it %.0f "
                 "degrees.\n", obj, dst, r->tilt_rad * DEG_PER_RAD);
    } else if (r->moved_m > WFS_IMAGINE_MOVED_M) {
        snprintf(w, n, "%.40s would slide off its place on %.40s. A simulated placement moved it "
                 "%.0f mm.\n", obj, dst, r->moved_m * 1000.0);
    } else if (r->speed_mps > WFS_IMAGINE_SPEED_MPS) {
        snprintf(w, n, "%.40s would keep rolling on %.40s. It was still moving at %.0f mm/s after "
                 "a simulated placement.\n", obj, dst, r->speed_mps * 1000.0);
    } else {
        return 0;
    }
    begin_refusal(v);
    return 1;
}

int imagine_judge(const wfs_scene_t *sc, const wfs_msg_imagine_req_t *rq,
                  const wfs_msg_imagine_reply_t *rp, wfs_imagine_verdict_t *v) {
    if (v == NULL) {
        return IMAGINE_NO_ANSWER;
    }
    memset(v, 0, sizeof *v);
    if (sc == NULL || rq == NULL || rp == NULL || !usable(rq, rp)) {
        return IMAGINE_NO_ANSWER;
    }
    const char *dst = name_of(sc, rq->dst_id);
    if (judge_object(&rq->body[0], &rp->res[0], name_of(sc, rq->body[0].id), dst, v)) {
        return IMAGINE_REFUSED;
    }
    for (uint32_t i = 1; i < rq->n_bodies; i++) {
        const wfs_imagine_result_t *r = &rp->res[i];
        if (r->moved_m > WFS_IMAGINE_NEIGHBOUR_M || r->tilt_rad > WFS_IMAGINE_NEIGHBOUR_RAD) {
            snprintf(v->why, sizeof v->why, "Placing %.40s on %.40s would disturb %.40s in a "
                     "simulated placement.\n", name_of(sc, rq->body[0].id), dst,
                     name_of(sc, rq->body[i].id));
            begin_refusal(v);
            return IMAGINE_REFUSED;
        }
    }
    return IMAGINE_OK;
}
