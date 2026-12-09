/* qnx/referee/inputs.c -- see inputs.h. */
#include "inputs.h"

#include <math.h>

#include "config.h"

/* A length, a mass or a limit: a real number that is not below zero. */
static int plain(double x) {
    return isfinite(x) && x >= 0.0;
}

static int pose_ok(const wfs_pose_t *p) {
    for (int i = 0; i < 3; i++) {
        if (!isfinite(p->p[i])) {
            return 0;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (!isfinite(p->q[i])) {
            return 0;
        }
    }
    return 1;
}

static int object_ok(const wfs_object_t *o) {
    return pose_ok(&o->pose) && plain(o->mass_kg) && plain(o->size[0]) && plain(o->size[1]) &&
           plain(o->size[2]);
}

static int place_ok(const wfs_place_t *p) {
    return pose_ok(&p->pose) && plain(p->extent[0]) && plain(p->extent[1]) &&
           plain(p->opening[0]) && plain(p->opening[1]) && plain(p->opening[2]) &&
           plain(p->load_limit_kg);
}

const char *inputs_unsettled(const judge_t *j) {
    const wfs_object_t *ends[2] = {j->obj, j->d.obj};
    for (int i = 0; i < 2; i++) {
        /* NaN fails both comparisons, so "not settled" is the else branch. */
        double var = ends[i] != NULL ? ends[i]->pos_var : 0.0;
        if (!(var >= 0.0 && var <= WFS_POSVAR_MAX_M2)) {
            return ends[i]->name;
        }
    }
    uint32_t n = j->sc->n_objects < WFS_MAX_OBJECTS ? j->sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < n; i++) {
        const wfs_object_t *o = &j->sc->objects[i];
        if ((o->state != ST_LOST || o == j->obj || o == j->d.obj) && !object_ok(o)) {
            return o->name;
        }
    }
    if (j->d.place != NULL && !place_ok(j->d.place)) {
        return j->d.place->name;
    }
    return NULL;
}
