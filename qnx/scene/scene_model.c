/* qnx/scene/scene_model.c -- see scene_model.h. */
#include "scene_model.h"

#include <stdio.h>
#include <string.h>

#include "relations.h"

static int in_scene(const wfs_track_t *t) {
    return t->used && !t->tentative && t->state != ST_LOST;
}

/* Track slot indices of the objects to publish, ascending by id (insertion sort: at most 64). */
static uint32_t sorted_slots(const wfs_tracker_t *tr, uint8_t slot[WFS_MAX_OBJECTS]) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < WFS_MAX_OBJECTS; i++) {
        if (!in_scene(&tr->tracks[i])) {
            continue;
        }
        uint32_t k = n++;
        while (k > 0 && tr->tracks[slot[k - 1]].id > tr->tracks[i].id) {
            slot[k] = slot[k - 1];
            k--;
        }
        slot[k] = (uint8_t)i;
    }
    return n;
}

static const wfs_scene_name_t *find_name(const wfs_scene_name_t *names, uint32_t n, uint32_t id) {
    for (uint32_t i = 0; names != NULL && i < n; i++) {
        if (names[i].id == id) {
            return &names[i];
        }
    }
    return NULL;
}

static void fill_object(wfs_object_t *o, const wfs_track_t *t, const wfs_scene_name_t *nm,
                        const wfs_class_table_t *classes, const wfs_scene_params_t *p) {
    wfs_class_row_t row;
    mass_lookup_class(classes, t->cls, &row);

    memset(o, 0, sizeof *o);
    o->id = t->id;
    if (nm != NULL) {
        memcpy(o->name, nm->name, sizeof o->name);
        o->name[sizeof o->name - 1] = '\0';
    } else {
        snprintf(o->name, sizeof o->name, "obj%u", (unsigned)t->id);
    }
    memcpy(o->cls, t->cls, sizeof o->cls);
    o->shape = t->shape;
    memcpy(o->size, t->size, sizeof o->size);
    o->height_unknown = t->height_unknown != 0;
    o->pose = t->pose;
    o->pos_var = tracker_pos_var(t);
    if (t->mass_set) {
        o->mass_kg = t->mass_kg;
        o->mass_src = t->mass_src;
    } else {
        o->mass_kg = mass_prior_kg(&row, t->shape, t->size);
        o->mass_src = MASS_PRIOR;
    }
    o->confidence = t->confidence;
    memcpy(o->color_rgb, t->color_rgb, sizeof o->color_rgb);
    o->fragile = row.fragile;
    o->container = row.container;
    o->state = t->state;
    o->uid = nm != NULL ? nm->uid : p->default_uid;
    o->gid = nm != NULL ? nm->gid : p->default_gid;
    o->mode = nm != NULL ? nm->mode : p->default_mode;
    o->t_first_ns = t->t_first_ns;
    o->t_seen_ns = t->t_seen_ns;
    o->t_moved_ns = t->t_moved_ns;
}

void scene_model_build(wfs_scene_t *out, const wfs_tracker_t *tr,
                       const wfs_place_t *places, uint32_t n_places,
                       const wfs_scene_name_t *names, uint32_t n_names,
                       const wfs_class_table_t *classes, const wfs_scene_params_t *params) {
    uint8_t slot[WFS_MAX_OBJECTS];

    memset(out, 0, sizeof *out);
    out->version = WFS_SCENE_VERSION;
    out->t_frame_ns = params->t_frame_ns;

    out->n_places = n_places < WFS_MAX_PLACES ? n_places : WFS_MAX_PLACES;
    if (out->n_places > 0) {
        memcpy(out->places, places, out->n_places * sizeof out->places[0]);
    }

    out->n_objects = sorted_slots(tr, slot);
    for (uint32_t i = 0; i < out->n_objects; i++) {
        const wfs_track_t *t = &tr->tracks[slot[i]];
        fill_object(&out->objects[i], t, find_name(names, n_names, t->id), classes, params);
    }
    relations_assign_parents(out->objects, out->n_objects, out->places, out->n_places);
}
