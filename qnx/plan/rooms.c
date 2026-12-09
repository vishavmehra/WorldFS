/* qnx/plan/rooms.c -- rooms and a mobile base (pure; see rooms.h). */
#include "rooms.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "math3d.h"

#define PI 3.14159265358979323846
#define LINE_MAX_BYTES 200

/* ---- The table --------------------------------------------------------------------------- */

static void fail(char *err, size_t len, int line, const char *what) {
    if (err != NULL && len > 0) {
        snprintf(err, len, "line %d: %s", line, what);
    }
}

/* A room name is a path component: not empty, short enough for a place, no slash, no leading dot
 * (that is a property file), no control character or space. */
static int name_ok(const char *s, size_t n) {
    if (n == 0 || n >= WFS_NAME_LEN || s[0] == '.') {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c <= ' ' || c == '/' || c >= 0x7F) {
            return 0;
        }
    }
    return 1;
}

static int number(const char *tok, size_t n, double lo, double hi, double *out) {
    char buf[32];
    if (n == 0 || n >= sizeof buf) {
        return 0;
    }
    memcpy(buf, tok, n);
    buf[n] = '\0';
    char *end = NULL;
    double v = strtod(buf, &end);
    if (end != buf + n || !isfinite(v) || v < lo || v > hi) {
        return 0;
    }
    *out = v;
    return 1;
}

/* Splits a line into at most max whitespace-separated tokens; returns the count, or max + 1 when
 * there are more. */
static int tokens(const char *s, size_t n, const char *tok[], size_t tlen[], int max) {
    int k = 0;
    size_t i = 0;
    while (i < n) {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) {
            i++;
        }
        if (i >= n || s[i] == '#') {
            break;
        }
        size_t b = i;
        while (i < n && s[i] != ' ' && s[i] != '\t' && s[i] != '\r') {
            i++;
        }
        if (k == max) {
            return max + 1;
        }
        tok[k] = s + b;
        tlen[k] = i - b;
        k++;
    }
    return k;
}

static int parse_line(const char *s, size_t n, rooms_table_t *t, char *err, size_t el, int line) {
    const char *tok[5];
    size_t tl[5];
    int k = tokens(s, n, tok, tl, 5);
    if (k == 0) {
        return 0;
    }
    if (k != 5 || tl[0] != 4 || memcmp(tok[0], "room", 4) != 0) {
        fail(err, el, line, "a room line is: room <name> <x_m> <y_m> <yaw_deg>");
        return EINVAL;
    }
    double x, y, yaw;
    if (!name_ok(tok[1], tl[1])) {
        fail(err, el, line, "the room name is empty, too long, or has a slash, a space or a leading dot");
        return EINVAL;
    }
    if (!number(tok[2], tl[2], -WFS_ROOMS_COORD_MAX_M, WFS_ROOMS_COORD_MAX_M, &x) ||
        !number(tok[3], tl[3], -WFS_ROOMS_COORD_MAX_M, WFS_ROOMS_COORD_MAX_M, &y)) {
        fail(err, el, line, "the dock position must be a number of metres within the room limit");
        return EINVAL;
    }
    if (!number(tok[4], tl[4], -360.0, 360.0, &yaw)) {
        fail(err, el, line, "the dock heading must be a number of degrees from -360 to 360");
        return EINVAL;
    }
    for (uint32_t i = 0; i < t->n; i++) {
        if (strlen(t->room[i].name) == tl[1] && memcmp(t->room[i].name, tok[1], tl[1]) == 0) {
            fail(err, el, line, "this room name is already used");
            return EEXIST;
        }
    }
    if (t->n >= WFS_ROOMS_MAX) {
        fail(err, el, line, "too many rooms");
        return ENOSPC;
    }
    rooms_room_t *r = &t->room[t->n++];
    memset(r, 0, sizeof *r);
    memcpy(r->name, tok[1], tl[1]);
    r->x_m = x;
    r->y_m = y;
    r->yaw_rad = yaw * PI / 180.0;
    const double ez[3] = {0.0, 0.0, 1.0};
    r->dock.p[0] = x;
    r->dock.p[1] = y;
    math3d_make_quat(ez, r->yaw_rad, r->dock.q);
    return 0;
}

int rooms_parse(const char *text, size_t len, rooms_table_t *t, char *err, size_t err_len) {
    if (err != NULL && err_len > 0) {
        err[0] = '\0';
    }
    if (t == NULL || (text == NULL && len > 0)) {
        return EINVAL;
    }
    memset(t, 0, sizeof *t);
    size_t at = 0;
    int line = 0;
    while (at < len) {
        size_t e = at;
        while (e < len && text[e] != '\n') {
            if (text[e] == '\0') {
                fail(err, err_len, line + 1, "the text has a NUL byte");
                memset(t, 0, sizeof *t);
                return EINVAL;
            }
            e++;
        }
        line++;
        int rc = 0;
        if (e - at > LINE_MAX_BYTES) {
            fail(err, err_len, line, "the line is too long");
            rc = EINVAL;
        } else {
            rc = parse_line(text + at, e - at, t, err, err_len, line);
        }
        if (rc != 0) {
            memset(t, 0, sizeof *t);
            return rc;
        }
        at = e + 1;
    }
    return 0;
}

int rooms_find(const rooms_table_t *t, const char *name) {
    if (t == NULL || name == NULL) {
        return -1;
    }
    for (uint32_t i = 0; i < t->n && i < WFS_ROOMS_MAX; i++) {
        if (strcmp(t->room[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

int rooms_bind(rooms_table_t *t, const wfs_scene_t *scene) {
    int found = 0;
    if (t == NULL || scene == NULL) {
        return 0;
    }
    uint32_t np = scene->n_places < WFS_MAX_PLACES ? scene->n_places : WFS_MAX_PLACES;
    for (uint32_t i = 0; i < t->n && i < WFS_ROOMS_MAX; i++) {
        t->room[i].place_id = 0;
        for (uint32_t j = 0; j < np; j++) {
            const wfs_place_t *p = &scene->places[j];
            if (p->parent_id == 0 && p->id != 0 && strncmp(p->name, t->room[i].name, WFS_NAME_LEN) == 0) {
                t->room[i].place_id = p->id;
                found++;
                break;
            }
        }
    }
    return found;
}

/* The parent of a place or an object, or -1 when the id is in neither list. */
static int parent_of(const wfs_scene_t *sc, uint32_t id, uint32_t *parent) {
    uint32_t np = sc->n_places < WFS_MAX_PLACES ? sc->n_places : WFS_MAX_PLACES;
    uint32_t no = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < np; i++) {
        if (sc->places[i].id == id) {
            *parent = sc->places[i].parent_id;
            return 0;
        }
    }
    for (uint32_t i = 0; i < no; i++) {
        if (sc->objects[i].id == id) {
            *parent = sc->objects[i].parent_id;
            return 0;
        }
    }
    return -1;
}

int rooms_room_of(const rooms_table_t *t, const wfs_scene_t *scene, uint32_t id) {
    if (t == NULL || scene == NULL) {
        return -1;
    }
    uint32_t cur = id;
    for (int depth = 0; depth <= WFS_ROOMS_DEPTH_MAX && cur != 0; depth++) {
        for (uint32_t i = 0; i < t->n && i < WFS_ROOMS_MAX; i++) {
            if (t->room[i].place_id == cur) {
                return (int)i;
            }
        }
        uint32_t up;
        if (parent_of(scene, cur, &up) != 0) {
            return -1;
        }
        cur = up;
    }
    return -1;
}

/* ---- The base ---------------------------------------------------------------------------- */

/* The signed angle a - b folded into (-pi, pi]. */
static double fold(double a) {
    double r = fmod(a + PI, 2.0 * PI);
    if (r <= 0.0) {
        r += 2.0 * PI;
    }
    return r - PI;
}

int rooms_drive(const rooms_table_t *t, int from, int to, rooms_drive_t *d) {
    if (t == NULL || d == NULL || from < 0 || to < 0 || (uint32_t)from >= t->n ||
        (uint32_t)to >= t->n || t->n > WFS_ROOMS_MAX) {
        return EINVAL;
    }
    memset(d, 0, sizeof *d);
    if (from == to) {
        return 0;
    }
    const rooms_room_t *a = &t->room[from], *b = &t->room[to];
    /* the pre-dock points: WFS_ROOMS_DOCK_CLEAR_M behind each dock, on its heading */
    double ax = a->x_m - WFS_ROOMS_DOCK_CLEAR_M * cos(a->yaw_rad);
    double ay = a->y_m - WFS_ROOMS_DOCK_CLEAR_M * sin(a->yaw_rad);
    double bx = b->x_m - WFS_ROOMS_DOCK_CLEAR_M * cos(b->yaw_rad);
    double by = b->y_m - WFS_ROOMS_DOCK_CLEAR_M * sin(b->yaw_rad);
    d->back_m = WFS_ROOMS_DOCK_CLEAR_M;
    d->dist_m = hypot(bx - ax, by - ay);
    double course = d->dist_m < 1e-6 ? a->yaw_rad : atan2(by - ay, bx - ax);
    if (d->dist_m < 1e-6) {
        d->dist_m = 0.0;
    }
    d->turn_before_rad = fabs(fold(course - a->yaw_rad));
    d->turn_after_rad = fabs(fold(b->yaw_rad - course));
    d->time_s = (2.0 * d->back_m + d->dist_m) / WFS_ROOMS_BASE_SPEED_MPS +
                (d->turn_before_rad + d->turn_after_rad) / WFS_ROOMS_BASE_TURN_RAD_S;
    return 0;
}

void rooms_tray_box(const wfs_pose_t *base, wfs_obb_t *box) {
    wfs_pose_t local = {{WFS_ROOMS_TRAY_X_M, WFS_ROOMS_TRAY_Y_M, 0.5 * WFS_ROOMS_TRAY_TOP_M},
                        {1.0, 0.0, 0.0, 0.0}};
    handoff_pose_to_world(base, &local, &box->pose);
    box->half[0] = WFS_ROOMS_TRAY_HALF_M;
    box->half[1] = WFS_ROOMS_TRAY_HALF_M;
    box->half[2] = 0.5 * WFS_ROOMS_TRAY_TOP_M;
}

void rooms_tray_rest(const wfs_object_t *obj, const wfs_pose_t *base, wfs_pose_t *rest) {
    wfs_pose_t none = {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0, 0.0}};
    wfs_obb_t b = handoff_object_box(obj, &none);
    wfs_pose_t local = {{WFS_ROOMS_TRAY_X_M, WFS_ROOMS_TRAY_Y_M, WFS_ROOMS_TRAY_TOP_M + b.half[2]},
                        {1.0, 0.0, 0.0, 0.0}};
    handoff_pose_to_world(base, &local, rest);
}

/* ---- A move across rooms ----------------------------------------------------------------- */

static int req_ok(const rooms_table_t *t, const rooms_req_t *rq, const rooms_work_t *work,
                  const wfs_seg_scratch_t *s, const handoff_out_t *out, const rooms_plan_t *plan) {
    return t != NULL && rq != NULL && work != NULL && s != NULL && out != NULL && plan != NULL &&
           rq->obj != NULL && out->a != NULL && out->park != NULL && out->b != NULL &&
           rq->n_obstacles >= 0 && rq->n_obstacles <= WFS_SEG_MAX_OBSTACLES - 2 &&
           (rq->n_obstacles == 0 || rq->obstacles != NULL);
}

static handoff_leg_t leg_of(const rooms_req_t *rq, const wfs_pose_t *base, int n) {
    handoff_leg_t leg;
    memset(&leg, 0, sizeof leg);
    leg.req_id = rq->req_id;
    leg.dest_id = rq->dest_id;
    leg.n_obstacles = n;
    leg.base = *base;
    memcpy(leg.q_start, rq->q_start, sizeof leg.q_start);
    leg.speed_frac = rq->speed_frac;
    leg.now_ms = rq->now_ms;
    leg.clock_ctx = rq->clock_ctx;
    return leg;
}

int rooms_plan_move(const rooms_table_t *t, const rooms_req_t *rq, rooms_work_t *work,
                    wfs_seg_scratch_t *scratch, const handoff_out_t *out, rooms_plan_t *plan) {
    if (!req_ok(t, rq, work, scratch, out, plan)) {
        return HANDOFF_ERR_ARGS;
    }
    memset(plan, 0, sizeof *plan);
    if (rq->from_room < 0 || rq->to_room < 0 || (uint32_t)rq->from_room >= t->n ||
        (uint32_t)rq->to_room >= t->n || t->n > WFS_ROOMS_MAX) {
        return ROOMS_ERR_ROOM;
    }
    const wfs_pose_t *dock_a = &t->room[rq->from_room].dock;
    const wfs_pose_t *dock_b = &t->room[rq->to_room].dock;
    plan->cross = rq->from_room != rq->to_room;

    /* the obstacles, with the tray as the last box of the list */
    int n = rq->n_obstacles;
    if (n > 0) {
        memcpy(work->world, rq->obstacles, (size_t)n * sizeof work->world[0]);
    }
    handoff_leg_t a = leg_of(rq, dock_a, n);
    a.obj = rq->obj;
    a.obstacles = work->world;
    a.pick_support = rq->pick_support;

    /* inside one room: one leg, object to destination */
    if (!plan->cross) {
        a.dest = rq->dest;
        a.place_support = rq->place_support;
        plan->fail_leg = 1;
        int s = handoff_plan_leg(&a, &work->hand, scratch, out->a, out->cap_a, &plan->plan_a);
        if (s < 0) {
            return s;
        }
        plan->n_a = s;
        plan->fail_leg = 0;
        return 0;
    }

    /* 1. in the object's room: object onto the tray */
    rooms_tray_box(dock_a, &work->world[n]);
    rooms_tray_rest(rq->obj, dock_a, &a.dest);
    a.n_obstacles = n + 1;
    a.place_support = n;
    plan->fail_leg = 1;
    int s = handoff_plan_leg(&a, &work->hand, scratch, out->a, out->cap_a, &plan->plan_a);
    if (s < 0) {
        return s;
    }
    plan->n_a = s;

    /* 2. fold the arm back to where it started */
    plan->fail_leg = 2;
    s = handoff_plan_home(&a, &work->hand, scratch, out->a[plan->n_a - 1].q, rq->q_start,
                          out->park, out->cap_park);
    if (s < 0) {
        return s;
    }
    plan->n_home = s;

    /* 3. the base drives */
    (void)rooms_drive(t, rq->from_room, rq->to_room, &plan->drive);

    /* 4. in the destination's room: tray to destination */
    wfs_object_t on_tray = *rq->obj;
    rooms_tray_rest(rq->obj, dock_b, &on_tray.pose);
    rooms_tray_box(dock_b, &work->world[n]);
    handoff_leg_t b = leg_of(rq, dock_b, n + 1);
    b.obj = &on_tray;
    b.obstacles = work->world;
    b.dest = rq->dest;
    b.pick_support = n;
    b.place_support = rq->place_support;
    plan->fail_leg = 3;
    s = handoff_plan_leg(&b, &work->hand, scratch, out->b, out->cap_b, &plan->plan_b);
    if (s < 0) {
        return s;
    }
    plan->n_b = s;
    plan->fail_leg = 0;
    return 0;
}
