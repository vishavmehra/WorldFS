/* qnx/whatif/whatif.c -- the copy-on-write overlay behind /whatif (see whatif.h). Pure logic. */
#include <errno.h>
#include <string.h>

#include "whatif.h"
#include "../eyes/sanitize.h"

/* ---- Lookups -------------------------------------------------------------------------------- */

static wfs_object_t *obj_by_id(wfs_scene_t *sc, uint32_t id) {
    uint32_t n = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < n; i++) {
        if (sc->objects[i].id == id) {
            return &sc->objects[i];
        }
    }
    return NULL;
}

static const wfs_object_t *cobj_by_id(const wfs_scene_t *sc, uint32_t id) {
    return obj_by_id((wfs_scene_t *)sc, id);
}

/* A place, or a container object, can hold objects. */
static int holds_objects(const wfs_scene_t *sc, uint32_t id) {
    uint32_t np = sc->n_places < WFS_MAX_PLACES ? sc->n_places : WFS_MAX_PLACES;
    for (uint32_t i = 0; i < np; i++) {
        if (sc->places[i].id == id) {
            return 1;
        }
    }
    const wfs_object_t *o = cobj_by_id(sc, id);
    return o != NULL && o->container != 0;
}

/* ---- Overlays ------------------------------------------------------------------------------- */

void whatif_init(wfs_whatif_t *w, uint32_t uid) {
    if (w != NULL) {
        memset(w, 0, sizeof *w);
        w->uid = uid;
        w->in_use = 1;
    }
}

void whatif_reset(wfs_whatif_t *w) {
    if (w != NULL) {
        uint32_t uid = w->uid, in_use = w->in_use;
        memset(w, 0, sizeof *w);
        w->uid = uid;
        w->in_use = in_use;
    }
}

uint32_t whatif_count(const wfs_whatif_t *w) {
    return w != NULL ? w->n_edits : 0;
}

const wfs_whatif_edit_t *whatif_edit_of(const wfs_whatif_t *w, uint32_t object_id) {
    for (uint32_t i = 0; w != NULL && i < w->n_edits; i++) {
        if (w->edit[i].object_id == object_id) {
            return &w->edit[i];
        }
    }
    return NULL;
}

void whatif_set_init(wfs_whatif_set_t *s) {
    if (s != NULL) {
        memset(s, 0, sizeof *s);
    }
}

wfs_whatif_t *whatif_set_get(wfs_whatif_set_t *s, uint32_t uid) {
    wfs_whatif_t *free_slot = NULL;
    for (int i = 0; s != NULL && i < WFS_WHATIF_USERS; i++) {
        if (s->slot[i].in_use && s->slot[i].uid == uid) {
            return &s->slot[i];
        }
        if (!s->slot[i].in_use && free_slot == NULL) {
            free_slot = &s->slot[i];
        }
    }
    if (free_slot != NULL) {
        whatif_init(free_slot, uid);
    }
    return free_slot;
}

void whatif_set_release(wfs_whatif_set_t *s, uint32_t uid) {
    for (int i = 0; s != NULL && i < WFS_WHATIF_USERS; i++) {
        if (s->slot[i].in_use && s->slot[i].uid == uid) {
            memset(&s->slot[i], 0, sizeof s->slot[i]);
        }
    }
}

/* ---- The view ------------------------------------------------------------------------------- */

int whatif_view(const wfs_whatif_t *w, const wfs_scene_t *base, wfs_scene_t *out) {
    if (w == NULL || base == NULL || out == NULL) {
        return -1;
    }
    if (out != base) {
        memcpy(out, base, sizeof *out);
    }
    out->seq = 0;
    int skipped = 0;
    uint32_t n = w->n_edits < WFS_WHATIF_MAX_EDITS ? w->n_edits : WFS_WHATIF_MAX_EDITS;
    for (uint32_t i = 0; i < n; i++) {
        const wfs_whatif_edit_t *e = &w->edit[i];
        wfs_object_t *o = obj_by_id(out, e->object_id);
        if (o == NULL || (e->parent_id != 0 && !holds_objects(out, e->parent_id))) {
            skipped++;
            continue;
        }
        if (e->parent_id != 0) {
            o->parent_id = e->parent_id;
            o->pose = e->pose;
            o->t_moved_ns = base->t_frame_ns;
        }
        if (e->name[0] != '\0') {
            memcpy(o->name, e->name, WFS_NAME_LEN);
            o->name[WFS_NAME_LEN - 1] = '\0';
        }
    }
    return skipped;
}

static void remove_edit(wfs_whatif_t *w, uint32_t i) {
    w->n_edits--;
    if (i != w->n_edits) {
        w->edit[i] = w->edit[w->n_edits];
    }
    memset(&w->edit[w->n_edits], 0, sizeof w->edit[w->n_edits]);
}

int whatif_prune(wfs_whatif_t *w, const wfs_scene_t *base) {
    int dropped = 0;
    if (w == NULL || base == NULL) {
        return 0;
    }
    for (uint32_t i = 0; i < w->n_edits; ) {
        wfs_whatif_edit_t *e = &w->edit[i];
        const wfs_object_t *o = cobj_by_id(base, e->object_id);
        if (o == NULL || (e->parent_id != 0 && !holds_objects(base, e->parent_id))) {
            remove_edit(w, i);
            dropped++;
            continue;
        }
        if (e->parent_id == o->parent_id) {
            e->parent_id = 0;
            memset(&e->pose, 0, sizeof e->pose);
        }
        if (strncmp(e->name, o->name, WFS_NAME_LEN) == 0) {
            memset(e->name, 0, sizeof e->name);
        }
        if (e->parent_id == 0 && e->name[0] == '\0') {
            remove_edit(w, i);
            dropped++;
            continue;
        }
        i++;
    }
    return dropped;
}

/* ---- Editing -------------------------------------------------------------------------------- */

int whatif_name_check(const wfs_scene_t *view, uint32_t object_id, uint32_t parent_id,
                      const char *name) {
    if (view == NULL || name == NULL) {
        return EINVAL;
    }
    const wfs_object_t *self = cobj_by_id(view, object_id);
    if (self == NULL) {
        return ENOENT;
    }
    /* FS-6 and FS-10: the pattern needs a first character in [a-z0-9], so a dot fails it. */
    if (!sanitize_name_ok(name, WFS_NAME_LEN - 1)) {
        return EINVAL;
    }
    uint32_t parent = parent_id != 0 ? parent_id : self->parent_id;
    uint32_t no = view->n_objects < WFS_MAX_OBJECTS ? view->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < no; i++) {
        const wfs_object_t *o = &view->objects[i];
        if (o->id != object_id && o->parent_id == parent && o->state != ST_LOST &&
            strncmp(o->name, name, WFS_NAME_LEN) == 0) {
            return EEXIST;
        }
    }
    uint32_t np = view->n_places < WFS_MAX_PLACES ? view->n_places : WFS_MAX_PLACES;
    for (uint32_t i = 0; i < np; i++) {
        if (view->places[i].parent_id == parent &&
            strncmp(view->places[i].name, name, WFS_NAME_LEN) == 0) {
            return EEXIST;
        }
    }
    return 0;
}

static wfs_whatif_edit_t *edit_slot(wfs_whatif_t *w, uint32_t object_id) {
    for (uint32_t i = 0; i < w->n_edits; i++) {
        if (w->edit[i].object_id == object_id) {
            return &w->edit[i];
        }
    }
    if (w->n_edits >= WFS_WHATIF_MAX_EDITS) {
        return NULL;
    }
    wfs_whatif_edit_t *e = &w->edit[w->n_edits++];
    memset(e, 0, sizeof *e);
    e->object_id = object_id;
    return e;
}

int whatif_set_move(wfs_whatif_t *w, uint32_t object_id, uint32_t dst_id, const wfs_pose_t *pose,
                    const char *name) {
    if (w == NULL || pose == NULL || object_id == 0 || dst_id == 0 ||
        (name != NULL && strlen(name) >= WFS_NAME_LEN)) {
        return EINVAL;
    }
    wfs_whatif_edit_t *e = edit_slot(w, object_id);
    if (e == NULL) {
        return ENOSPC;      /* more edits than objects: only a corrupt overlay gets here */
    }
    e->parent_id = dst_id;
    e->pose = *pose;
    if (name != NULL && name[0] != '\0') {
        memset(e->name, 0, sizeof e->name);
        memcpy(e->name, name, strlen(name));
    }
    return 0;
}

int whatif_set_name(wfs_whatif_t *w, const wfs_scene_t *view, uint32_t object_id,
                    const char *name) {
    if (w == NULL) {
        return EINVAL;
    }
    int rc = whatif_name_check(view, object_id, 0, name);
    if (rc != 0) {
        return rc;
    }
    wfs_whatif_edit_t *e = edit_slot(w, object_id);
    if (e == NULL) {
        return ENOSPC;
    }
    memset(e->name, 0, sizeof e->name);
    memcpy(e->name, name, strlen(name));      /* whatif_name_check kept it under WFS_NAME_LEN */
    return 0;
}
