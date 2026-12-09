/* tests/unit/props_scene.h -- a scene block to count objects in, for the place-property tests.
 * Only parent_id, cls and state matter to props_place.c. */
#ifndef WFS_TEST_PROPS_SCENE_H
#define WFS_TEST_PROPS_SCENE_H

#include <string.h>

#include "shm.h"

static wfs_scene_t g_scene;   /* static: the block is 22 KB, and zero means empty and resting */

static inline void scene_clear(void) {
    memset(&g_scene, 0, sizeof g_scene);
    g_scene.version = WFS_SCENE_VERSION;
}

/* Adds one object of class cls under place_id; returns its index. */
static inline uint32_t scene_add(uint32_t place_id, const char *cls, uint32_t state) {
    uint32_t i = g_scene.n_objects++;
    wfs_object_t *o = &g_scene.objects[i];

    o->id = 100 + i;
    o->parent_id = place_id;
    strncpy(o->cls, cls, WFS_CLASS_LEN - 1);
    o->state = state;
    return i;
}

/* Removes object i by moving it to place 0, as a move out of the tote does. */
static inline void scene_move_out(uint32_t i) {
    g_scene.objects[i].parent_id = 0;
}

#endif /* WFS_TEST_PROPS_SCENE_H */
