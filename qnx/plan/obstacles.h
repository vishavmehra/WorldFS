/* qnx/plan/obstacles.h -- the boxes wfs-plan hands to segments_plan_move (pure; UNVERIFIED
 * DRAFT of the part no lane owned: technical-doc 5.12 says "objects and places are oriented
 * boxes" and config.h sizes the list "64 objects + 32 places, room for a five-box tote", but no
 * file builds the list from a scene).
 *
 * What goes in, all in the bench frame the scene is in:
 *   every object but the one being moved, as a box: its pose, half the size (a cylinder or a
 *   sphere by its bounding box);
 *   every place that is not a zone, as a slab under its top surface, WFS_PLAN_SLAB_THICK_M thick;
 *   a container place instead as a floor under its opening plus four walls from the floor to the
 *   rim, each as thick as the rim is wide between the opening and the outside (extent minus
 *   opening); a zone is not a thing the arm can hit, so it is left out;
 *   a box over every place whose bit is set in keepout_places (FS-45), WFS_PLAN_KEEPOUT_H_M tall.
 * The slab or floor of the place an object stands on, and of the destination, is reported as the
 * support index segments_plan_move wants (-1 when it is not in the list).
 */
#ifndef WFS_PLAN_OBSTACLES_H
#define WFS_PLAN_OBSTACLES_H

#include <stdint.h>

#include "collide.h"
#include "shm.h"

/* CONFIG-REQUEST: both into config.h section 7. PLACEHOLDERS, not measured: the scene gives a
 * place's top surface and its footprint, not its thickness, and no document says how high the
 * space over a keep-out place reaches. */
#ifndef WFS_PLAN_SLAB_THICK_M
#define WFS_PLAN_SLAB_THICK_M   0.03    /* a bench, shelf or tote floor under its top surface */
#endif
#ifndef WFS_PLAN_KEEPOUT_H_M
#define WFS_PLAN_KEEPOUT_H_M    0.40    /* the volume over a place the caller may not enter   */
#endif

#define PLAN_OBS_OK      0
#define PLAN_OBS_ARGS   (-1)            /* a NULL pointer, or cap < 1                         */
#define PLAN_OBS_FULL   (-2)            /* more boxes than cap: nothing is returned half-built */

/* Fills out[0..n-1] and returns n (0 or more), or a PLAN_OBS_* code. moved_id is the object that
 * will be moved (left out); dest_id is the destination place (or object). pick_support and
 * place_support (either may be NULL) get the index of the box the object stands on and of the
 * destination's floor, else -1. */
int plan_obstacles_build(const wfs_scene_t *sc, uint32_t moved_id, uint32_t dest_id,
                         uint32_t keepout_places, wfs_obb_t *out, int cap, int *pick_support,
                         int *place_support);

#endif /* WFS_PLAN_OBSTACLES_H */
