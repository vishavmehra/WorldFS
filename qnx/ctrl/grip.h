/* qnx/ctrl/grip.h -- which closing force the gripper uses for the object it holds (pure).
 *
 * The trajectory carries no force. The controller glue chooses one per move from the held
 * object's fragile flag in the scene and gives it to law_compute as grip_force_n:
 *
 *   fragile object     WFS_ARM_GRIP_FORCE_FRAGILE_N
 *   any other object   WFS_ARM_GRIP_FORCE_N
 *
 * The glue calls grip_force_for_object() ONCE, when the move starts (exec_begin), on a
 * consistent copy of the scene (wfs_seqlock read), and keeps the answer for the whole move. It
 * must not ask again on every tick: a torn or missing scene read in the middle of a carry would
 * otherwise change the squeeze while the object is in the gripper. No QNX header, no OS call,
 * no allocation, no lock, no clock.
 */
#ifndef WFS_CTRL_GRIP_H
#define WFS_CTRL_GRIP_H

#include <stdint.h>

#include "config.h"
#include "shm.h"

/* The force for object_id, newtons. The fragile force when the scene says the object is
 * fragile (any non-zero flag), the normal force when it says it is not.
 *
 * When the scene cannot say, the answer is the fragile force: a thing nobody can describe is
 * treated as fragile, the same rule as the class table's unknown row (WFS_MASS_UNKNOWN_FRAGILE).
 * That is: scene NULL, a scene of another version, a count above WFS_MAX_OBJECTS, object_id 0,
 * or no object with that id among the first n_objects. Entries past n_objects are never read.
 * The result is always WFS_ARM_GRIP_FORCE_FRAGILE_N or WFS_ARM_GRIP_FORCE_N. */
double grip_force_for_object(const wfs_scene_t *scene, uint32_t object_id);

#endif /* WFS_CTRL_GRIP_H */
