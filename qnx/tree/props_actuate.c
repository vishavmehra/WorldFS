/* qnx/tree/props_actuate.c -- ".door" and ".power" (pure; see props_actuate.h). */
#include "props_actuate.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "errmap.h"

#define PROP_TEXT_MAX 255   /* FS-73: a property is at most 255 bytes */

static const props_actuate_info_t table[] = {
    { ".door",  PROP_ACT_DOOR,  ACTUATE_KIND_DOOR,  PROP_ACT_ON_PLACE },
    { ".power", PROP_ACT_POWER, ACTUATE_KIND_POWER, PROP_ACT_ON_PLACE | PROP_ACT_ON_OBJECT },
};

const props_actuate_info_t *props_actuate_find(const char *name, size_t len) {
    if (name == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (strlen(table[i].name) == len && memcmp(table[i].name, name, len) == 0) {
            return &table[i];
        }
    }
    return NULL;
}

const props_actuate_info_t *props_actuate_info(props_actuate_id_e id) {
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (table[i].id == id) {
            return &table[i];
        }
    }
    return NULL;
}

/* The word for a state of a property, or NULL when the property has no such state. */
static const char *word_of(props_actuate_id_e id, uint32_t state) {
    static const char *const door[] = { "closed", "open", "moving" };
    static const char *const power[] = { "off", "on" };
    if (id == PROP_ACT_DOOR && state <= ACTUATE_DOOR_MOVING) {
        return door[state];
    }
    if (id == PROP_ACT_POWER && state <= ACTUATE_POWER_ON) {
        return power[state];
    }
    return NULL;
}

int props_actuate_format(props_actuate_id_e id, uint32_t state, char *buf, size_t n) {
    const char *w = word_of(id, state);
    if (w == NULL || buf == NULL || n == 0) {
        return -1;
    }
    int len = snprintf(buf, n, "%s\n", w);
    return (len < 0 || (size_t)len >= n) ? -1 : len;
}

int props_actuate_parse(props_actuate_id_e id, const char *text, size_t len, uint32_t *state) {
    if (text == NULL || state == NULL || len == 0 || len > PROP_TEXT_MAX) {
        return EINVAL;
    }
    if (text[len - 1] == '\n') {
        len--;                                  /* the one newline `echo` adds */
    }
    if (id != PROP_ACT_DOOR && id != PROP_ACT_POWER) {
        return EINVAL;
    }
    /* "moving" is a state to read, not a command: a write may name only the two stops. */
    uint32_t top = id == PROP_ACT_DOOR ? ACTUATE_DOOR_OPEN : ACTUATE_POWER_ON;
    for (uint32_t s = 0; s <= top; s++) {
        const char *w = word_of(id, s);
        if (w != NULL && strlen(w) == len && memcmp(w, text, len) == 0) {
            *state = s;
            return 0;
        }
    }
    return EINVAL;
}

int props_actuate_check_write(props_actuate_id_e id, const wfs_cred_t *cred,
                              const perm_owner_t *node, const props_actuate_world_t *world,
                              uint32_t current, const char **why) {
    if (why != NULL) {
        *why = NULL;
    }
    if (props_actuate_info(id) == NULL || cred == NULL || node == NULL || world == NULL) {
        return EINVAL;
    }
    if (world->stopped) {
        return ECANCELED;                       /* spec 8.1: world stopped */
    }
    if (!world->act) {
        if (why != NULL) {
            *why = PROPS_ACT_WHY_OBSERVE;
        }
        return EROFS;
    }
    int rc = perm_check_cred(cred, node, PERM_W);
    if (rc != 0) {
        return rc;
    }
    if (id == PROP_ACT_DOOR && current == ACTUATE_DOOR_MOVING) {
        return EBUSY;
    }
    return 0;
}
