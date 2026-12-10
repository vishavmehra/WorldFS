/* qnx/tree/rearrange_perm.c -- see rearrange_perm.h. Pure: no allocation, no OS call. */
#include "rearrange_perm.h"

#include <stddef.h>

/* Owner of the place or object with this id; 0 and *out filled when found. */
static int owner_of(const wfs_scene_t *sc, uint32_t id, perm_owner_t *out) {
    uint32_t np = sc->n_places < WFS_MAX_PLACES ? sc->n_places : WFS_MAX_PLACES;
    uint32_t no = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < np; i++) {
        if (sc->places[i].id == id) {
            out->uid = sc->places[i].uid;
            out->gid = sc->places[i].gid;
            out->mode = sc->places[i].mode;
            return 0;
        }
    }
    for (uint32_t i = 0; i < no; i++) {
        if (sc->objects[i].id == id) {
            out->uid = sc->objects[i].uid;
            out->gid = sc->objects[i].gid;
            out->mode = sc->objects[i].mode;
            return 0;
        }
    }
    return -1;
}

int rearrange_perm_may_move(void *ctx, const wfs_object_t *blocker, uint32_t park_id) {
    const rearrange_perm_t *c = ctx;
    perm_owner_t obj, src, dst;
    if (c == NULL || c->scene == NULL || blocker == NULL) {
        return 0;
    }
    obj.uid = blocker->uid;
    obj.gid = blocker->gid;
    obj.mode = blocker->mode;
    if (owner_of(c->scene, blocker->parent_id, &src) != 0 ||
        owner_of(c->scene, park_id, &dst) != 0) {
        return 0;
    }
    return acl_check_move(c->acl, &c->cred, blocker->id, &obj, blocker->parent_id, &src, park_id,
                          &dst, c->operator_gid) == 0;
}
