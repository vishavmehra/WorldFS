/* qnx/scene/relations.h -- support relations: which place or object carries which object.
 *
 * technical-doc 5.6. Pure geometry, no OS calls, no allocation. The result is wfs_object_t
 * .parent_id, which decides the directory an object appears in.
 *
 *   "in": the object's centre lies inside a container's opening volume.
 *   "on": the object's bottom is within WFS_ON_TOL_M of a support's top, and the object's
 *         footprint overlaps the support's by at least WFS_ON_OVERLAP_FRAC of its own area.
 *
 * "in" wins over "on". A place's pose is the centre of its top surface (shm.h); for a container
 * place that is the rim plane, so the opening volume runs from the rim down by opening[2].
 * A container object (the container flag) has no opening fields: its opening is its own
 * footprint over its own height. Footprints are axis-aligned in the base frame: detections carry
 * no yaw, so a rotated shelf or tote is approximated by its bounding rectangle.
 *
 * parent_id is 0 when nothing supports the object, and for a held object (the gripper carries
 * it, no place does). Object ids and place ids are both inode numbers and must not collide.
 */
#ifndef WFS_RELATIONS_H
#define WFS_RELATIONS_H

#include <stdint.h>

#include "shm.h"

/* Sets parent_id of objs[0..n_objs) from the geometry of objs and places. Every entry of objs
 * is treated as live: the caller leaves lost and tentative tracks out. Deterministic: ties are
 * broken by larger overlap, smaller gap, a place before an object, then the lower id. */
void relations_assign_parents(wfs_object_t *objs, uint32_t n_objs,
                              const wfs_place_t *places, uint32_t n_places);

#endif /* WFS_RELATIONS_H */
