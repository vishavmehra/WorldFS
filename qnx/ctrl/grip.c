/* qnx/ctrl/grip.c -- closing force for the held object (pure). See grip.h. */
#include "grip.h"

#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

#include "math3d.h"

/* pure numeric guard, not a tunable: how far from 1 the length of a unit quaternion may be */
#define GRIP_QUAT_TOL 1e-6

/* The object with this id among the first n_objects, or NULL when the scene cannot say. */
static const wfs_object_t *find_object(const wfs_scene_t *scene, uint32_t object_id) {
    if (scene == NULL || scene->version != WFS_SCENE_VERSION || object_id == 0 ||
        scene->n_objects > WFS_MAX_OBJECTS) {
        return NULL;
    }
    for (uint32_t i = 0; i < scene->n_objects; i++) {
        if (scene->objects[i].id == object_id) return &scene->objects[i];
    }
    return NULL;
}

double grip_force_for_object(const wfs_scene_t *scene, uint32_t object_id) {
    const wfs_object_t *o = find_object(scene, object_id);
    if (o == NULL) return WFS_ARM_GRIP_FORCE_FRAGILE_N;
    return o->fragile != 0 ? WFS_ARM_GRIP_FORCE_FRAGILE_N : WFS_ARM_GRIP_FORCE_N;
}

static int finite_n(const double *v, int n) {
    for (int i = 0; i < n; i++) {
        if (!isfinite(v[i])) return 0;
    }
    return 1;
}

int grip_payload_for_object(const wfs_scene_t *scene, uint32_t object_id,
                            const wfs_pose_t *grasp_tool, law_payload_t *out) {
    if (out == NULL) return EINVAL;
    memset(out, 0, sizeof *out);
    const wfs_object_t *o = find_object(scene, object_id);
    if (o == NULL) return ENOENT;
    if (grasp_tool == NULL || !finite_n(grasp_tool->p, 3) || !finite_n(grasp_tool->q, 4) ||
        fabs(sqrt(math3d_dot_v3(grasp_tool->q, grasp_tool->q)) - 1.0) > GRIP_QUAT_TOL) {
        return EINVAL;
    }
    /* NaN fails "> 0" and +inf passes the cap test, so no separate isfinite is needed. */
    if (!(o->mass_kg > 0.0) || o->mass_kg > WFS_ARM_PAYLOAD_KG) return EINVAL;
    wfs_pose_t inv;
    double com[3];
    math3d_invert_pose(grasp_tool, &inv);
    math3d_apply_pose(&inv, o->pose.p, com);
    /* A NaN or inf object pose gives a non-finite centre, so this also rejects it. */
    if (!finite_n(com, 3) || math3d_norm_v3(com) > WFS_OBJ_MAX_M) return EINVAL;
    out->mass_kg = o->mass_kg;
    math3d_copy_v3(com, out->com_tool);
    return 0;
}
