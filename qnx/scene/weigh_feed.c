/* qnx/scene/weigh_feed.c -- see weigh_feed.h. */
#include "weigh_feed.h"

#include <math.h>
#include <string.h>

#include "ipc.h"

/* BUILD-REQUEST: wfs-scene links every .c in qnx/scene and EXTRA_scene (Makefile), and weigh.c is in neither.
 * Until EXTRA_scene names qnx/plan/weigh.c, this file takes it in as one translation unit, so
 * `make` is whole without a Makefile change. When the Makefile line is added, delete this include
 * (a second copy of weigh.c would define its functions twice). */
#include "../plan/weigh.c"

void weigh_feed_init(weigh_feed_t *f) {
    if (f != NULL) {
        memset(f, 0, sizeof *f);
    }
}

int weigh_feed_hold(weigh_feed_t *f, uint32_t v, const double *tool_z_m, uint32_t *obj_id,
                    double *mass_kg) {
    weigh_result_t r;
    wfs_object_t held;
    uint32_t id = v & WFS_HOLD_ID_MASK;
    int accepted = 0;
    if (f == NULL) {
        return 0;
    }
    if (v & WFS_HOLD_HELD_BIT) {
        weigh_feed_init(f);                      /* a new carry forgets an unfinished one */
        f->obj_id = id;
        if (tool_z_m != NULL && isfinite(*tool_z_m)) {
            f->z0_m = *tool_z_m;
            f->have_z0 = 1;
        }
        return 0;
    }
    if (f->obj_id == id && f->obj_id != 0 && f->have_z0 && obj_id != NULL && mass_kg != NULL) {
        memset(&held, 0, sizeof held);
        (void)weigh_estimate(f->s, f->n, NULL, &r);   /* the object is at the tool point */
        accepted = weigh_accept(&r, &held);           /* writes mass_kg and MASS_MEASURED, or not */
        if (accepted) {
            *obj_id = id;
            *mass_kg = held.mass_kg;
        }
    }
    weigh_feed_init(f);
    return accepted;
}

int weigh_feed_add(weigh_feed_t *f, const weigh_sample_t *s, double tool_z_m) {
    if (f == NULL || s == NULL || f->obj_id == 0 || !f->have_z0 || f->n >= WFS_WEIGH_FEED_MAX ||
        !isfinite(tool_z_m) || tool_z_m < f->z0_m + WFS_WEIGH_FEED_LIFT_M) {
        return 0;
    }
    f->s[f->n++] = *s;
    return 1;
}

int weigh_feed_read(const wfs_safety_status_t *mirror, uint64_t now_ns, weigh_sample_t *out) {
#ifdef WFS_SAFETY_STATUS_HAS_DYN
    uint64_t t_ns = 0;
    if (mirror == NULL || out == NULL ||
        wfs_safety_dyn_load(mirror, out->q, out->qd, out->tau, &t_ns) != 0 ||
        now_ns > t_ns + WFS_WEIGH_FEED_AGE_NS) {
        return -1;
    }
    return 0;
#else
    (void)mirror;
    (void)now_ns;
    (void)out;
    return -1;                       /* the mirror carries no torque yet */
#endif
}
