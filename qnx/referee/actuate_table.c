/* qnx/referee/actuate_table.c -- the table of door and switch states and the sentences about
 * them (pure; see actuate.h). Split from actuate.c so that wfs-tree, which keeps a copy of the
 * table and writes the sentences of a refused .door or .power write, links these without the
 * referee's judgement chain. */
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

int actuate_table_check(const wfs_actuators_t *acts) {
    if (acts == NULL || acts->n > ACTUATE_MAX) {
        return EBADMSG;
    }
    for (uint32_t i = 0; i < acts->n; i++) {
        const wfs_actuator_t *a = &acts->a[i];
        if (a->target_id == 0 || !state_ok(a->kind, a->state)) {
            return EBADMSG;
        }
    }
    return 0;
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
