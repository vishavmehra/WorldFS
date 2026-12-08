/* qnx/ctrl/grip.h -- what wfs-ctrl needs to know about the object the gripper holds (pure):
 * the closing force and the payload for the gravity feed-forward. Both come from the scene.
 *
 * FORCE. The trajectory carries no force. The controller glue chooses one per move from the held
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
#include "law.h"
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

/* PAYLOAD. The point mass the arm carries, for law_compute's held argument (so that g(q) in
 * the control law includes the object's weight). mass_kg is the scene's mass of the object;
 * com_tool is its centre (the scene pose, taken as the centre of mass of a uniform solid) in the
 * tool frame of the grasp: grasp_tool is the tool pose in the bench frame that the planner chose
 * for the grasp (wfs_grasp_t.tool), and the object does not move relative to the tool once held.
 *
 * Here an unknown thing is REFUSED, not guessed: a made-up mass feeds a wrong torque into every
 * joint for the whole carry. The glue calls this once at exec_begin, on the same consistent scene
 * copy as grip_force_for_object, and does not start the move on a non-zero result.
 *   0       out is the payload.
 *   ENOENT  the scene cannot say: NULL scene, another version, a count above WFS_MAX_OBJECTS,
 *           object_id 0, or no object with that id among the first n_objects.
 *   EINVAL  the data is not usable: grasp_tool or out NULL, a pose with a NaN or an infinity or a
 *           quaternion that is not a unit one, a mass that is not finite or is zero or negative or
 *           above WFS_ARM_PAYLOAD_KG (the referee never approves that: a stale scene), or a
 *           centre farther than WFS_OBJ_MAX_M from the tool point (the grasp and the scene
 *           disagree about where the object is).
 * On a non-zero result *out is zero (no payload): do not use it. */
int grip_payload_for_object(const wfs_scene_t *scene, uint32_t object_id,
                            const wfs_pose_t *grasp_tool, law_payload_t *out);

#endif /* WFS_CTRL_GRIP_H */
