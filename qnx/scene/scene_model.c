/* qnx/scene/scene_model.c -- see scene_model.h. */
#include "scene_model.h"

#include <stdio.h>
#include <string.h>

#include "../eyes/sanitize.h"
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

/* Copies the text at src (at most cap - 1 characters, never past the cap bytes of the array)
 * into dst[cap] and zeroes the rest, so a stale byte after the NUL never reaches shared memory. */
static void copy_text(char *dst, size_t cap, const char *src) {
    size_t n = 0;
    while (n + 1 < cap && src[n] != '\0') {
        n++;
    }
    memset(dst, 0, cap);
    memcpy(dst, src, n);
}

/* 1 if cand is the name of a table entry or of one of the first n_objs objects built so far. */
static int name_taken(const char *cand, const wfs_scene_name_t *names, uint32_t n_names,
                      const wfs_object_t *objs, uint32_t n_objs) {
    for (uint32_t i = 0; names != NULL && i < n_names; i++) {
        if (strncmp(names[i].name, cand, WFS_NAME_LEN) == 0) {
            return 1;
        }
    }
    for (uint32_t i = 0; i < n_objs; i++) {
        if (strcmp(objs[i].name, cand) == 0) {
            return 1;
        }
    }
    return 0;
}

/* FS-11: an object the name table has not named yet appears as unknown.N. N is the object's id,
 * so the name holds still from frame to frame while the others come and go. If that name is
 * taken (by a table entry, or by a placeholder built before this one) N counts up until it is
 * free, which ends: only n_names + n_objs names can be taken. A placeholder is therefore never
 * a second name for an existing one, and no object becomes unreachable behind another. */
static void placeholder_name(char out[WFS_NAME_LEN], uint32_t id, const wfs_scene_name_t *names,
                             uint32_t n_names, const wfs_object_t *objs, uint32_t n_objs) {
    for (uint32_t n = id;; n++) {
        memset(out, 0, WFS_NAME_LEN);   /* a shorter try after a longer one leaves no tail */
        snprintf(out, WFS_NAME_LEN, "unknown.%u", (unsigned)n);
        if (!name_taken(out, names, n_names, objs, n_objs)) {
            return;
        }
    }
}

static void fill_object(wfs_object_t *o, const wfs_track_t *t, const wfs_scene_name_t *nm,
                        const wfs_class_table_t *classes, const wfs_scene_params_t *p) {
    wfs_class_row_t row;
    mass_lookup_class(classes, t->cls, &row);

    memset(o, 0, sizeof *o);
    o->id = t->id;
    copy_text(o->cls, sizeof o->cls, t->cls);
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
    o->fragile = t->fragile_user != 0 ? t->fragile_user == 2 : row.fragile;
    o->container = row.container;
    o->state = t->state;
    o->uid = nm != NULL ? nm->uid : p->default_uid;
    o->gid = nm != NULL ? nm->gid : p->default_gid;
    o->mode = nm != NULL ? nm->mode : p->default_mode;
    o->t_first_ns = t->t_first_ns;
    o->t_seen_ns = t->t_seen_ns;
    o->t_moved_ns = t->t_moved_ns;
}

/* The names the tree must never serve as a place: FS-5 keeps these four at the top level. The
 * first two match the FS-6 pattern, so the pattern alone would let them through. */
static int reserved_place_name(const char *name) {
    return sanitize_is_reserved(name) || strncmp(name, "lost+found", WFS_NAME_LEN) == 0
           || strncmp(name, ".wfs", WFS_NAME_LEN) == 0;
}

/* Writes a sentence for the first fault to err. Only names that already passed the FS-6 pattern
 * are ever echoed: a hostile name must not reach a log line. */
static int place_fault(char *err, size_t err_sz, uint32_t i, const wfs_place_t *pl,
                       const char *what, const char *name) {
    if (err != NULL && err_sz > 0) {
        if (name != NULL) {
            snprintf(err, err_sz, "place %u (id %u): \"%s\" %s", (unsigned)i, (unsigned)pl->id,
                     name, what);
        } else {
            snprintf(err, err_sz, "place %u (id %u): %s", (unsigned)i, (unsigned)pl->id, what);
        }
    }
    return -1;
}

int scene_model_check_places(const wfs_place_t *places, uint32_t n_places, char *err,
                             size_t err_sz) {
    if (err != NULL && err_sz > 0) {
        err[0] = '\0';
    }
    if (n_places > WFS_MAX_PLACES) {
        if (err != NULL && err_sz > 0) {
            snprintf(err, err_sz, "%u places given, at most %d fit the scene block",
                     (unsigned)n_places, WFS_MAX_PLACES);
        }
        return -1;
    }
    if (n_places > 0 && places == NULL) {
        if (err != NULL && err_sz > 0) {
            snprintf(err, err_sz, "%u places announced, none given", (unsigned)n_places);
        }
        return -1;
    }
    for (uint32_t i = 0; i < n_places; i++) {
        const wfs_place_t *pl = &places[i];
        if (reserved_place_name(pl->name)) {
            return place_fault(err, err_sz, i, pl, "is a reserved name (FS-5)", pl->name);
        }
        if (!sanitize_name_ok(pl->name, WFS_NAME_LEN - 1)) {
            return place_fault(err, err_sz, i, pl, "name does not match the FS-6 pattern", NULL);
        }
        for (uint32_t j = 0; j < i; j++) {
            if (places[j].parent_id == pl->parent_id
                && strncmp(places[j].name, pl->name, WFS_NAME_LEN) == 0) {
                return place_fault(err, err_sz, i, pl, "is used twice in one parent", pl->name);
            }
        }
    }
    return 0;
}

/* A bad list publishes no place at all: with nowhere to put anything the referee refuses every
 * move, which is the safe side. The caller is expected to have run scene_model_check_places()
 * at start-up and refused to start; this keeps a missed check from reaching the tree. */
static uint32_t copy_places(wfs_scene_t *out, const wfs_place_t *places, uint32_t n_places) {
    if (scene_model_check_places(places, n_places, NULL, 0) != 0) {
        return 0;
    }
    for (uint32_t i = 0; i < n_places; i++) {
        out->places[i] = places[i];
        copy_text(out->places[i].name, sizeof out->places[i].name, places[i].name);
    }
    return n_places;
}

int scene_model_build(wfs_scene_t *out, const wfs_tracker_t *tr,
                      const wfs_place_t *places, uint32_t n_places,
                      const wfs_scene_name_t *names, uint32_t n_names,
                      const wfs_class_table_t *classes, const wfs_scene_params_t *params) {
    uint8_t slot[WFS_MAX_OBJECTS];

    memset(out, 0, sizeof *out);
    out->version = WFS_SCENE_VERSION;
    out->t_frame_ns = params->t_frame_ns;

    out->n_places = copy_places(out, places, n_places);

    out->n_objects = sorted_slots(tr, slot);
    for (uint32_t i = 0; i < out->n_objects; i++) {
        wfs_object_t *o = &out->objects[i];
        const wfs_track_t *t = &tr->tracks[slot[i]];
        const wfs_scene_name_t *nm = find_name(names, n_names, t->id);
        fill_object(o, t, nm, classes, params);
        if (nm != NULL && nm->name[0] != '\0') {
            copy_text(o->name, sizeof o->name, nm->name);
        } else {
            placeholder_name(o->name, o->id, names, n_names, out->objects, i);
        }
    }
    relations_assign_parents(out->objects, out->n_objects, out->places, out->n_places);
    return n_places > 0 && out->n_places == 0 ? -1 : 0;
}
