/* qnx/referee/checks.c -- the referee's checks, run in the fixed order of constraints 3.1.
 * Pure logic: no QNX call, no allocation, no printf. Sentences come from why.c. */
#include "checks.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "inputs.h"
#include "judge.h"
#include "math3d.h"
#include "payload.h"
#include "quota_check.h"
#include "stability.h"
#include "upright.h"
#include "why.h"

#define EPS       1e-9
#define DEPTH_MAX 6      /* nesting followed when walking parents and contents */

/* ---- Scene helpers ---------------------------------------------------------------------- */

static const wfs_object_t *find_object(const wfs_scene_t *sc, uint32_t id) {
    uint32_t n = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < n; i++) {
        if (sc->objects[i].id == id) {
            return &sc->objects[i];
        }
    }
    return NULL;
}

static const wfs_place_t *find_place(const wfs_scene_t *sc, uint32_t id) {
    uint32_t n = sc->n_places < WFS_MAX_PLACES ? sc->n_places : WFS_MAX_PLACES;
    for (uint32_t i = 0; i < n; i++) {
        if (sc->places[i].id == id) {
            return &sc->places[i];
        }
    }
    return NULL;
}

void referee_path_of(const wfs_scene_t *sc, uint32_t id, char *out, size_t len) {
    const char *names[DEPTH_MAX];
    int n = 0;
    for (uint32_t cur = id; cur != 0 && n < DEPTH_MAX; ) {
        const wfs_place_t *p = find_place(sc, cur);
        const wfs_object_t *o = p ? NULL : find_object(sc, cur);
        if (p == NULL && o == NULL) {
            break;
        }
        names[n++] = p ? p->name : o->name;
        cur = p ? p->parent_id : o->parent_id;
    }
    size_t used = 0;
    if (len == 0) {
        return;
    }
    out[0] = '\0';
    for (int i = n - 1; i >= 0 && used + 1 < len; i--) {
        int w = snprintf(out + used, len - used, "%s%.*s", used ? "/" : "", WFS_NAME_LEN, names[i]);
        used += (w > 0) ? (size_t)w : 0;
    }
}

static int is_child(const wfs_object_t *c, uint32_t parent_id) {
    return c->parent_id == parent_id && c->state != ST_LOST;
}

/* Mass of o and everything it carries: raw, and as the payload check treats it. */
static void mass_sum(const wfs_scene_t *sc, const wfs_object_t *o, int depth,
                     double *raw, double *treated) {
    *raw += o->mass_kg;
    *treated += o->mass_kg * (o->mass_src == MASS_MEASURED ? WFS_MASS_MARGIN_MEASURED
                                                           : WFS_MASS_MARGIN_ESTIMATED);
    if (depth >= DEPTH_MAX) {
        return;
    }
    uint32_t n = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < n; i++) {
        if (&sc->objects[i] != o && is_child(&sc->objects[i], o->id)) {
            mass_sum(sc, &sc->objects[i], depth + 1, raw, treated);
        }
    }
}

static int resolve_dest(judge_t *j, uint32_t id) {
    dest_t *d = &j->d;
    const wfs_place_t *p = find_place(j->sc, id);
    memset(d, 0, sizeof *d);
    d->id = id;
    if (p != NULL) {
        d->place = p;
        d->surf = p->pose;
        d->container = p->is_container != 0;
        d->ext[0] = d->container ? p->opening[0] : p->extent[0];
        d->ext[1] = d->container ? p->opening[1] : p->extent[1];
        d->open_depth_m = p->opening[2];
        d->load_limit_kg = p->load_limit_kg;
    } else {
        const wfs_object_t *o = find_object(j->sc, id);
        placement_foot_t f;
        if (o == NULL) {
            return -1;
        }
        placement_foot_of(o, &f);
        d->obj = o;
        d->surf = o->pose;
        d->surf.p[2] += 0.5 * f.height;       /* its top face; upright objects only */
        d->container = o->container != 0;
        d->ext[0] = 2.0 * f.hx;
        d->ext[1] = 2.0 * f.hy;
        d->open_depth_m = f.height;
    }
    referee_path_of(j->sc, id, d->path, sizeof d->path);
    return 0;
}

/* ---- Verdict helpers -------------------------------------------------------------------- */

static void refuse(referee_verdict_t *v, wfs_check_e c, int err, uint32_t rule_line) {
    v->err = err;
    v->check_id = c;
    snprintf(v->check, sizeof v->check, "%s", wfs_check_name(c));
    v->rule_line = rule_line;
}

/* Fill the verdict and the sentence in one expression; evaluates to the errno. */
#define FAIL(vd, chk, errval, rl, fn, ...) \
    (refuse((vd), (chk), (errval), (rl)), fn((vd)->why, sizeof (vd)->why, __VA_ARGS__), (vd)->err)

/* ---- Checks 1 and 2 --------------------------------------------------------------------- */

static int chk_mode(judge_t *j, referee_verdict_t *v) {
    const referee_world_t *w = &j->rq->world;
    char t[sizeof w->estop_time];
    memcpy(t, w->estop_time, sizeof t);
    t[sizeof t - 1] = '\0';
    if (w->stopped) {
        return FAIL(v, WFS_CHECK_MODE, WFS_ERR_STOPPED, 0, why_format_stopped, t);
    }
    if (!w->act) {
        refuse(v, WFS_CHECK_MODE, wfs_check_errno(WFS_CHECK_MODE), 0);
        why_format_observe(v->why, sizeof v->why);
        return v->err;
    }
    return 0;
}

static int chk_exist(judge_t *j, referee_verdict_t *v) {
    const wfs_msg_judge_req_t *m = &j->rq->msg;
    j->obj = find_object(j->sc, m->object_id);
    if (j->obj == NULL) {
        return FAIL(v, WFS_CHECK_EXISTENCE, ENOENT, 0, why_format_missing, "object", m->object_id);
    }
    if (resolve_dest(j, m->dst_id) != 0) {
        return FAIL(v, WFS_CHECK_EXISTENCE, ENOENT, 0, why_format_missing, "place", m->dst_id);
    }
    placement_foot_of(j->obj, &j->foot);
    referee_path_of(j->sc, j->obj->parent_id, j->spath, sizeof j->spath);
    return 0;
}

/* ---- Checks 4 and 5 --------------------------------------------------------------------- */

static double secs(uint64_t ns) { return (double)ns / 1e9; }

static int chk_fresh(judge_t *j, referee_verdict_t *v) {
    uint64_t lim = WFS_STALE_LIMIT_NS;
    uint64_t scene_age = j->now > j->sc->t_frame_ns ? j->now - j->sc->t_frame_ns : 0;
    const wfs_object_t *ob[2] = {j->obj, j->d.obj};
    if (scene_age > lim) {
        return FAIL(v, WFS_CHECK_FRESHNESS, ESTALE, 0, why_format_scene_stale,
                    secs(scene_age), secs(lim));
    }
    for (int i = 0; i < 2; i++) {
        uint64_t age = (ob[i] && j->now > ob[i]->t_seen_ns) ? j->now - ob[i]->t_seen_ns : 0;
        if (age > lim) {
            return FAIL(v, WFS_CHECK_FRESHNESS, ESTALE, 0, why_format_not_visible,
                        ob[i]->name, secs(age));
        }
    }
    const char *bad = inputs_unsettled(j);      /* NaN, infinity, a negative size or mass */
    if (bad != NULL) {
        return FAIL(v, WFS_CHECK_FRESHNESS, ESTALE, 0, why_format_pos_uncertain, bad);
    }
    return 0;
}

static int chk_busy(judge_t *j, referee_verdict_t *v) {
    const wfs_object_t *ob[2] = {j->obj, j->d.obj};
    for (int i = 0; i < 2; i++) {
        if (ob[i] == NULL) {
            continue;
        }
        if (ob[i]->state == ST_HELD || ob[i]->state == ST_MOVING) {
            return FAIL(v, WFS_CHECK_AVAILABILITY, EBUSY, 0, why_format_busy_job,
                        ob[i]->name, j->rq->world.busy ? j->rq->world.active_job_id : 0u);
        }
        if (ob[i]->locked_by_pid != 0 && ob[i]->locked_by_pid != j->rq->caller_pid) {
            return FAIL(v, WFS_CHECK_AVAILABILITY, EBUSY, 0, why_format_locked,
                        ob[i]->name, ob[i]->locked_by_pid);
        }
    }
    return 0;
}

/* ---- Check 6: site rules ---------------------------------------------------------------- */

static int chk_rules(judge_t *j, referee_verdict_t *v) {
    const referee_request_t *q = j->rq;
    wfs_rules_caller_t who;
    wfs_rules_thing_t ot, dt;
    memset(&who, 0, sizeof who);
    who.uid = q->msg.uid;
    who.gid = q->msg.gid;
    who.ngroups = q->msg.ngroups < WFS_IPC_MAX_GROUPS ? q->msg.ngroups : WFS_IPC_MAX_GROUPS;
    memcpy(who.groups, q->msg.groups, who.ngroups * sizeof who.groups[0]);
    who.gid_is_named = q->gid_is_named;
    who.ctx = q->ctx;
    /* SEC-47: obj->cls is an array, never NULL. A label that sanitised to nothing is "" and so
     * must read as an unsure label, not as a sure one of no class: confidence 0 fails closed. */
    memcpy(j->ocls, j->obj->cls, WFS_CLASS_LEN);   /* j is zeroed: the last byte stays NUL */
    ot = (wfs_rules_thing_t){j->ocls, j->obj->name, j->spath,
                             j->obj->cls[0] != '\0' ? j->obj->confidence : 0.0,
                             j->obj->fragile, j->obj->container};
    if (j->d.obj != NULL) {
        memcpy(j->dcls, j->d.obj->cls, WFS_CLASS_LEN);
        dt = (wfs_rules_thing_t){j->dcls, j->d.obj->name, j->d.path, j->d.obj->confidence,
                                 j->d.obj->fragile, j->d.obj->container};
    } else {
        dt = (wfs_rules_thing_t){"", j->d.place->name, j->d.path, 1.0, 0, j->d.container};
    }
    rules_match(j->rules, &who, &ot, &dt, (int)q->world.hand_present, &j->eff);
    if (j->eff.unloaded) {
        /* The rules file did not load (SEC-06): no rules is not the same as these rules. */
        return FAIL(v, WFS_CHECK_RULES, wfs_check_errno(WFS_CHECK_RULES), 0,
                    why_format_rules_failed, j->rules->fail_file, j->rules->fail_line,
                    rules_error_text(j->rules->fail_code));
    }
    if (j->eff.deny_line != 0) {
        const wfs_rule_t *r = rules_find_line(j->rules, j->eff.deny_line);
        if (j->eff.deny_uncertain != 0) {      /* SEC-01: it fired because a label is uncertain */
            const char *who_name = (j->eff.deny_uncertain & 1) ? ot.name : dt.name;
            return FAIL(v, WFS_CHECK_RULES, wfs_check_errno(WFS_CHECK_RULES), j->eff.deny_line,
                        why_format_rule_unsure, j->eff.deny_line, r ? r->text : "", who_name);
        }
        return FAIL(v, WFS_CHECK_RULES, wfs_check_errno(WFS_CHECK_RULES), j->eff.deny_line,
                    why_format_rule, j->eff.deny_line, r ? r->text : "");
    }
    if (j->eff.upright_line != 0 && !upright_ok(j->obj->pose.q, WFS_LOADED_TILT_MAX_RAD)) {
        const wfs_rule_t *r = rules_find_line(j->rules, j->eff.upright_line);
        return FAIL(v, WFS_CHECK_RULES, wfs_check_errno(WFS_CHECK_RULES), j->eff.upright_line,
                    why_format_rule, j->eff.upright_line, r ? r->text : "");
    }
    return 0;
}

/* ---- Checks 7 to 9: the object alone ---------------------------------------------------- */

static int chk_payload(judge_t *j, referee_verdict_t *v) {
    double raw = 0.0, treated = 0.0;
    payload_result_t lim;
    mass_sum(j->sc, j->obj, 0, &raw, &treated);
    j->carried_kg = raw;
    /* Flat limit, then joint torques with the tool pointing down at two points: the centre of
     * the object where it is now, and the centre of the surface it goes to (payload.h). */
    if (payload_judge(treated, j->obj->pose.p, j->d.surf.p, &lim)) {
        return FAIL(v, WFS_CHECK_PAYLOAD, wfs_check_errno(WFS_CHECK_PAYLOAD), 0,
                    why_format_too_heavy, j->obj->name, raw, j->obj->mass_src != MASS_MEASURED,
                    treated, lim.limit_kg);
    }
    /* D-119, D-122, FS-110: right after the payload limit, same errno (FS-126). The raw mass is
     * compared, since the cap already holds its margin (config-thresholds); NaN is refused. */
    if (j->obj->fragile && !(raw <= WFS_FRAGILE_MASS_MAX_KG)) {
        return FAIL(v, WFS_CHECK_PAYLOAD, wfs_check_errno(WFS_CHECK_PAYLOAD), 0,
                    why_format_fragile_heavy, j->obj->name, raw, WFS_FRAGILE_MASS_MAX_KG);
    }
    return 0;
}

static int chk_grasp(judge_t *j, referee_verdict_t *v) {
    /* Narrowest way across: the smaller footprint width or the height, whichever is less. A
     * container is no different: the planner's top-down grasp closes across the object, and
     * nothing in the docs grasps a container by its rim. Objects thinner than
     * WFS_ARM_GRIP_MIN_M are not judged: perception drops them first. */
    double width = 2.0 * fmin(j->foot.hx, j->foot.hy);
    if (!j->obj->height_unknown) {          /* else size[2] is a bound, not a height (shm.h) */
        width = fmin(width, j->foot.height);
    }
    if (width <= WFS_ARM_GRIP_MAX_M + EPS) {
        return 0;
    }
    return FAIL(v, WFS_CHECK_GRASPABLE, wfs_check_errno(WFS_CHECK_GRASPABLE), 0,
                why_format_too_wide, j->obj->name, width, WFS_ARM_GRIP_MAX_M);
}

static int chk_clear(judge_t *j, referee_verdict_t *v) {
    uint32_t n = j->sc->n_objects < WFS_MAX_OBJECTS ? j->sc->n_objects : WFS_MAX_OBJECTS;
    double top = j->obj->pose.p[2] + 0.5 * j->foot.height;
    for (uint32_t i = 0; i < n; i++) {
        const wfs_object_t *c = &j->sc->objects[i];
        placement_foot_t cf;
        if (c == j->obj || !is_child(c, j->obj->id)) {
            continue;
        }
        placement_foot_of(c, &cf);
        /* Contents of a container ride along when they sit below its rim (A5). */
        double c_top = c->pose.p[2] + 0.5 * cf.height;
        if (j->obj->container && c_top <= top - WFS_CONTAINER_RIM_M + EPS) {
            j->loaded = 1;
            continue;
        }
        return FAIL(v, WFS_CHECK_CLEAR, wfs_check_errno(WFS_CHECK_CLEAR), 0, why_format_on_top,
                    c->name, j->obj->name);
    }
    return 0;
}

/* ---- Checks 10 to 13: the destination --------------------------------------------------- */

/* The margin the footprint keeps from the edge of the region it is placed in. */
static double edge_margin(const judge_t *j) {
    if (j->d.container) {
        return WFS_CONTAINER_RIM_M;           /* inside the opening, below the rim */
    }
    if (j->d.obj != NULL) {
        return 0.0;                           /* stacking: stability_stack_ok decides */
    }
    return stability_margin_m(j->foot.height);   /* a place: the support margin of 5.9 */
}

static int chk_capacity(judge_t *j, referee_verdict_t *v) {
    placement_rect_t obst[WFS_MAX_OBJECTS];
    uint32_t n = j->sc->n_objects < WFS_MAX_OBJECTS ? j->sc->n_objects : WFS_MAX_OBJECTS;
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) {
        const wfs_object_t *c = &j->sc->objects[i];
        if (c != j->obj && is_child(c, j->d.id)) {
            placement_rect_of(c, &j->d.surf, &obst[k++]);
        }
    }
    placement_region_t reg = {{j->d.ext[0], j->d.ext[1]}, edge_margin(j), WFS_CLEARANCE_M};
    if (placement_find(j->grid, &reg, obst, k, &j->foot, &j->pose) == 0) {
        return 0;
    }
    return FAIL(v, WFS_CHECK_CAPACITY, wfs_check_errno(WFS_CHECK_CAPACITY), 0, why_format_no_room,
                j->obj->name, j->d.path, fmin(j->foot.hx, j->foot.hy) + reg.edge_margin_m,
                WFS_CLEARANCE_M);
}

static int chk_load(judge_t *j, referee_verdict_t *v) {
    uint32_t n = j->sc->n_objects < WFS_MAX_OBJECTS ? j->sc->n_objects : WFS_MAX_OBJECTS;
    double now = 0.0, adds = 0.0, unused = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        const wfs_object_t *c = &j->sc->objects[i];
        if (c != j->obj && is_child(c, j->d.id)) {
            mass_sum(j->sc, c, 0, &now, &unused);
        }
    }
    mass_sum(j->sc, j->obj, 0, &adds, &unused);
    int has_rule = j->eff.limit_line != 0, has_own = j->d.load_limit_kg > 0.0;
    int over_rule = has_rule && now + adds > j->eff.limit_kg + EPS;
    int over_own = has_own && now + adds > j->d.load_limit_kg + EPS;
    if (over_rule && (!over_own || j->eff.limit_kg <= j->d.load_limit_kg)) {
        const wfs_rule_t *r = rules_find_line(j->rules, j->eff.limit_line);
        return FAIL(v, WFS_CHECK_LOAD, WFS_ERR_RULE_LIMIT, j->eff.limit_line, why_format_rule,
                    j->eff.limit_line, r ? r->text : "");
    }
    if (over_own) {
        return FAIL(v, WFS_CHECK_LOAD, wfs_check_errno(WFS_CHECK_LOAD), 0, why_format_load_limit,
                    j->d.path, now, j->d.load_limit_kg, j->obj->name, adds);
    }
    return 0;
}

static int chk_fit(judge_t *j, referee_verdict_t *v) {
    if (j->d.container && j->d.obj != NULL && j->d.obj->height_unknown) {
        return FAIL(v, WFS_CHECK_FIT, wfs_check_errno(WFS_CHECK_FIT), 0,    /* depth not known */
                    why_format_height_unknown, j->d.path, WHY_HU_PLACE_IN);
    }
    if (!j->d.container || j->foot.height <= j->d.open_depth_m + EPS) {
        return 0;       /* the footprint already fitted the opening in check 10 */
    }
    if (j->obj->height_unknown) {       /* too tall by the bound only: say so, not "250 mm tall" */
        return FAIL(v, WFS_CHECK_FIT, wfs_check_errno(WFS_CHECK_FIT), 0,
                    why_format_height_unknown, j->obj->name, WHY_HU_FIT);
    }
    return FAIL(v, WFS_CHECK_FIT, wfs_check_errno(WFS_CHECK_FIT), 0, why_format_no_fit,
                j->obj->name, j->d.path, j->foot.height, j->d.open_depth_m);
}

static int chk_stability(judge_t *j, referee_verdict_t *v) {
    if (j->d.container) {
        return 0;       /* the walls hold it upright */
    }
    double ex, ey, sx = 0.5 * j->d.ext[0], sy = 0.5 * j->d.ext[1];
    stability_result_t r;
    const wfs_object_t *s = j->d.obj;
    placement_foot_box(&j->foot, j->pose.yaw_rad, &ex, &ey);
    if (s != NULL && s->shape == SHAPE_SPHERE) {
        sx = sy = 0.0;                        /* a sphere touches at one point */
    }
    if (s != NULL && s->height_unknown) {   /* its top is not known: nothing rests on it */
        return FAIL(v, WFS_CHECK_STABILITY, wfs_check_errno(WFS_CHECK_STABILITY), 0,
                    why_format_height_unknown, j->d.path, WHY_HU_STACK_ON);
    }
    if (s != NULL && s->fragile) {
        return FAIL(v, WFS_CHECK_STABILITY, wfs_check_errno(WFS_CHECK_STABILITY), 0,
                    why_format_fragile_support, j->d.path);
    }
    int stack_ok = s == NULL || stability_stack_ok(s->shape, s->fragile, stability_top_area_m2(s),
                                                   placement_foot_area_m2(&j->foot));
    int rests = stability_on_surface(ex, ey, j->pose.cx, j->pose.cy, sx, sy, j->foot.height, &r);
    if (stack_ok && rests) {
        return 0;
    }
    if (j->obj->height_unknown && stack_ok && r.overhang_m <= 0.0 &&
        r.margin_m >= stability_margin_m(WFS_OBJ_MIN_M) - EPS) {   /* only its bound is too tall */
        return FAIL(v, WFS_CHECK_STABILITY, wfs_check_errno(WFS_CHECK_STABILITY), 0,
                    why_format_height_unknown, j->obj->name, WHY_HU_STAND);
    }
    /* How far it overhangs: the real overhang, or for a top too small to count, how far the
     * footprint's outermost point lies beyond the support's. */
    double over = r.overhang_m;
    if (!stack_ok) {
        double foot_r = j->foot.round ? ex : hypot(ex, ey);
        over = fmax(over, foot_r - fmin(sx, sy));
    } else if (over <= 0.0) {
        over = r.need_m - r.margin_m;         /* too narrow to rest even when it fits */
    }
    return FAIL(v, WFS_CHECK_STABILITY, wfs_check_errno(WFS_CHECK_STABILITY), 0,
                why_format_unstable, j->obj->name, j->d.path, over, r.need_m);
}

/* ---- The whole judgement ---------------------------------------------------------------- */

typedef int (*check_fn)(judge_t *j, referee_verdict_t *v);

/* Permission (3) is wfs-tree's and is not here; reach (14) and path (15) are wfs-plan's. */
static const check_fn CHAIN[] = {chk_mode, chk_exist, chk_fresh, chk_busy, chk_rules, chk_payload,
                                 chk_grasp, chk_clear, chk_capacity, chk_load, chk_fit,
                                 chk_stability, chk_quota};

/* Checks 3 and later read j->obj and the destination, which check 2 sets. Check 2 always runs
 * first, so this cannot be false for any request; if the chain is ever edited so that it is, the
 * request is refused (EIO) and not dereferenced. */
static int judge_ready(const judge_t *j) {
    return j->obj != NULL && (j->d.obj != NULL || j->d.place != NULL);
}

static void verdict_init(referee_verdict_t *v) {
    memset(v, 0, sizeof *v);
    v->check_id = WFS_CHECK_NONE;
    v->placement.q[0] = 1.0;
    v->speed_frac = 1.0;
}

int referee_judge(const wfs_scene_t *scene, const referee_request_t *request, uint64_t now_ns,
                  const wfs_rules_t *rules, placement_grid_t *grid, referee_verdict_t *v) {
    if (v == NULL) {
        return EINVAL;
    }
    verdict_init(v);
    if (scene == NULL || request == NULL || grid == NULL) {
        v->err = EIO;
        return v->err;
    }
    judge_t j;
    memset(&j, 0, sizeof j);
    j.sc = scene;
    j.rq = request;
    j.now = now_ns;
    j.rules = rules;
    j.grid = grid;
    for (size_t i = 0; i < sizeof CHAIN / sizeof CHAIN[0]; i++) {
        if (CHAIN[i] != chk_mode && CHAIN[i] != chk_exist && !judge_ready(&j)) {
            return FAIL(v, WFS_CHECK_EXISTENCE, EIO, 0, why_format_missing,
                        j.obj == NULL ? "object" : "place",
                        j.obj == NULL ? request->msg.object_id : request->msg.dst_id);
        }
        if (CHAIN[i](&j, v) != 0) {
            return v->err;
        }
    }
    /* Approved: say where it will rest and how fast it may go. */
    double z_above = 0.5 * j.foot.height - (j.d.container ? j.d.open_depth_m : 0.0);
    placement_to_world(&j.d.surf, j.pose.cx, j.pose.cy, z_above, j.pose.yaw_rad, &v->placement);
    if (j.obj->fragile) {
        v->speed_frac = fmin(v->speed_frac, WFS_FRAGILE_SPEED_FRAC);
    }
    if (j.loaded) {
        v->speed_frac = fmin(v->speed_frac, WFS_LOADED_SPEED_FRAC);
    }
    if (j.eff.slow_line != 0) {
        v->speed_frac = fmin(v->speed_frac, j.eff.speed_frac);
    }
    return 0;
}
