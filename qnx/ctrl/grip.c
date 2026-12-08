/* qnx/ctrl/grip.c -- closing force for the held object (pure). See grip.h. */
#include "grip.h"

#include <stddef.h>

double grip_force_for_object(const wfs_scene_t *scene, uint32_t object_id) {
    if (scene == NULL || scene->version != WFS_SCENE_VERSION || object_id == 0 ||
        scene->n_objects > WFS_MAX_OBJECTS) {
        return WFS_ARM_GRIP_FORCE_FRAGILE_N;
    }
    for (uint32_t i = 0; i < scene->n_objects; i++) {
        if (scene->objects[i].id == object_id) {
            return scene->objects[i].fragile != 0 ? WFS_ARM_GRIP_FORCE_FRAGILE_N
                                                  : WFS_ARM_GRIP_FORCE_N;
        }
    }
    return WFS_ARM_GRIP_FORCE_FRAGILE_N;
}
