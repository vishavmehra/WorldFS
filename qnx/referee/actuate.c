/* qnx/referee/actuate.c -- doors and switches in the referee's judgement (pure; see actuate.h). */
#include "actuate.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

/* ---- The table -------------------------------------------------------------------------- */

static int state_ok(uint32_t kind, uint32_t state) {
    if (kind == ACTUATE_KIND_DOOR) {
        return state <= ACTUATE_DOOR_MOVING;
    }
    return kind == ACTUATE_KIND_POWER && state <= ACTUATE_POWER_ON;
}

static uint32_t count_of(const wfs_actuators_t *acts) {
    return acts->n < ACTUATE_MAX ? acts->n : ACTUATE_MAX;
}

int actuate_find_state(const wfs_actuators_t *acts, uint32_t target_id, uint32_t kind) {
    if (acts == NULL) {
        return -1;
    }
    for (uint32_t i = 0; i < count_of(acts); i++) {
        if (acts->a[i].target_id == target_id && acts->a[i].kind == kind) {
            return state_ok(kind, acts->a[i].state) ? (int)acts->a[i].state : -1;
        }
    }
    return -1;
}

int actuate_set_state(wfs_actuators_t *acts, uint32_t target_id, uint32_t kind, uint32_t state) {
    if (acts == NULL || target_id == 0 || !state_ok(kind, state)) {
        return EINVAL;
    }
    uint32_t n = count_of(acts);
    for (uint32_t i = 0; i < n; i++) {
        if (acts->a[i].target_id == target_id && acts->a[i].kind == kind) {
            acts->a[i].state = state;
            return 0;
        }
    }
    if (n >= ACTUATE_MAX) {
        return ENOSPC;
    }
    acts->a[n] = (wfs_actuator_t){target_id, kind, state, 0};
    acts->n = n + 1;
    return 0;
}

/* ---- Sentences (PLACEHOLDER: content.md 4.2 has no rows for these) ------------------------- */

static int say(char *buf, size_t len, const char *path, const char *tail) {
    if (buf == NULL || len == 0) {
        return -1;
    }
    int w = snprintf(buf, len, "%.*s %s\n", WFS_NAME_LEN * 4, path != NULL ? path : "", tail);
    return w < 0 ? -1 : ((size_t)w >= len ? (int)(len - 1) : w);
}

int actuate_format_closed(char *buf, size_t len, const char *path) {
    return say(buf, len, path, "is closed. Open it first.");
}

int actuate_format_moving(char *buf, size_t len, const char *path) {
    return say(buf, len, path, "is moving. Try again in a moment.");
}

int actuate_format_running(char *buf, size_t len, const char *path) {
    return say(buf, len, path, "is running. Switch it off first.");
}

/* ---- The walk up the parents ------------------------------------------------------------ */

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

/* What stops a hand at this one id: 1 a closed door, 2 a moving door, 3 a switch that is on,
 * 0 nothing. */
static int stops_at(const wfs_actuators_t *acts, uint32_t id) {
    int door = actuate_find_state(acts, id, ACTUATE_KIND_DOOR);
    if (door == ACTUATE_DOOR_CLOSED) {
        return 1;
    }
    if (door == ACTUATE_DOOR_MOVING) {
        return 2;
    }
    return actuate_find_state(acts, id, ACTUATE_KIND_POWER) == ACTUATE_POWER_ON ? 3 : 0;
}

/* Walks from start upward, at most ACTUATE_DEPTH_MAX ids (a cycle in a damaged scene ends there).
 * Returns what stops_at() says, with the id that stops the hand in *at. */
static int walk(const wfs_scene_t *sc, const wfs_actuators_t *acts, uint32_t start, uint32_t *at) {
    uint32_t cur = start;
    for (int depth = 0; cur != 0 && depth < ACTUATE_DEPTH_MAX; depth++) {
        int what = stops_at(acts, cur);
        if (what != 0) {
            *at = cur;
            return what;
        }
        uint32_t up;
        if (parent_of(sc, cur, &up) != 0) {
            break;
        }
        cur = up;
    }
    return 0;
}

int actuate_check_move(const wfs_scene_t *scene, const wfs_actuators_t *acts, uint32_t object_id,
                       uint32_t dst_id, uint32_t *blocker_id, char *why, size_t len) {
    uint32_t src_parent = 0, at = 0;
    int what = 0;

    if (blocker_id != NULL) {
        *blocker_id = 0;
    }
    if (why != NULL && len > 0) {
        why[0] = '\0';
    }
    if (scene == NULL || acts == NULL || acts->n == 0) {
        return 0;
    }
    if (parent_of(scene, object_id, &src_parent) == 0) {
        what = walk(scene, acts, src_parent, &at);
    }
    if (what == 0) {
        what = walk(scene, acts, dst_id, &at);
    }
    if (what == 0) {
        return 0;
    }
    if (blocker_id != NULL) {
        *blocker_id = at;
    }
    if (why != NULL && len > 0) {
        char path[WFS_NAME_LEN * 4];
        referee_path_of(scene, at, path, sizeof path);
        (what == 1 ? actuate_format_closed : what == 2 ? actuate_format_moving
                                                       : actuate_format_running)(why, len, path);
    }
    return EBUSY;
}

/* ---- referee_judge() with check 5 widened -------------------------------------------------- */

int actuate_judge_move(const wfs_scene_t *scene, const referee_request_t *request,
                       uint64_t now_ns, const wfs_rules_t *rules, placement_grid_t *grid,
                       const wfs_actuators_t *acts, referee_verdict_t *v) {
    int rc = referee_judge(scene, request, now_ns, rules, grid, v);
    if (acts == NULL || v == NULL || scene == NULL || request == NULL) {
        return rc;
    }
    /* Checks 1 to 5 run before the new one, so a refusal by any of them stands (FS-110). The
     * availability check's own refusals (a job running, a flock) stand too: they are the same
     * errno and the older cause. */
    if (rc != 0 && v->check_id <= WFS_CHECK_AVAILABILITY) {
        return rc;
    }
    char why[WFS_WHY_LEN];
    if (actuate_check_move(scene, acts, request->msg.object_id, request->msg.dst_id, NULL, why,
                           sizeof why) == 0) {
        return rc;
    }
    memset(v, 0, sizeof *v);               /* a refusal carries no placement, as in referee_judge */
    v->placement.q[0] = 1.0;
    v->speed_frac = 1.0;
    v->err = EBUSY;
    v->check_id = WFS_CHECK_AVAILABILITY;
    snprintf(v->check, sizeof v->check, "%s", wfs_check_name(WFS_CHECK_AVAILABILITY));
    snprintf(v->why, sizeof v->why, "%s", why);
    return v->err;
}
