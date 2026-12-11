/* qnx/scene/weigh_feed.h -- feeds joint torques to weigh_estimate() while the arm carries an
 * object, and writes the result into the object's track (P1-10, pure except one read).
 *
 * wfs-scene is told when the gripper closes and opens on an object (WFS_PULSE_HOLD, ipc.h). Between
 * the two it takes one sample per housekeeping tick from the safety monitor's read-only mirror of
 * the arm (q, qd and tau; the arm has one door, /dev/arm0, and wfs-safety is one of the two
 * processes that read it, I-4). A sample counts only while the tool is at least
 * WFS_WEIGH_FEED_LIFT_M above where it closed on the object: on the table the surface carries part
 * of the weight, and a torque taken then would weigh the object too light, which is the unsafe way
 * to be wrong for the payload check. weigh_estimate() skips samples that are moving, and refuses
 * too few samples or a pose that barely feels the payload; weigh_accept() refuses a noisy result.
 * Any refusal leaves the mass as it was (the class table's estimate), so a weak result is never
 * written. When the gripper opens the estimate is made once and, if accepted, the caller stores it
 * with tracker_set_mass(MASS_MEASURED).
 *
 * The torque is only in the mirror once wfs-safety writes it: that is PROTECTED-weigh-mirror.patch
 * (qnx/safety is a protected module). Until then weigh_feed_read() answers -1 and the feed collects
 * nothing, so wfs-scene builds and runs unchanged and no mass is ever "measured". The patch defines
 * WFS_SAFETY_STATUS_HAS_DYN, which turns the read on.
 *
 * No allocation. The state is one struct owned by the caller (static in main.c).
 */
#ifndef WFS_WEIGH_FEED_H
#define WFS_WEIGH_FEED_H

#include <stddef.h>
#include <stdint.h>

#include "ipc.h"                      /* WFS_HOLD_* */
#include "../plan/weigh.h"
#include "../safety/status.h"

/* CONFIG-REQUEST: move to config.h. Samples kept for one carry. At the 100 ms scene tick that is
 * six seconds of still samples; later ones are dropped (the first still ones are as good). */
#define WFS_WEIGH_FEED_MAX      64
/* CONFIG-REQUEST: move to config.h. How far above the grasp height the tool must be for a sample
 * to count, metres. PLACEHOLDER, not measured on QNX. */
#define WFS_WEIGH_FEED_LIFT_M   0.03
/* CONFIG-REQUEST: move to config.h. A mirror older than this is not read, nanoseconds. */
#define WFS_WEIGH_FEED_AGE_NS   500000000ULL

typedef struct {
    weigh_sample_t s[WFS_WEIGH_FEED_MAX];
    size_t   n;              /* samples kept                                           */
    uint32_t obj_id;         /* the object in the gripper, 0 = none                    */
    double   z0_m;           /* tool height when the gripper closed, base frame        */
    int      have_z0;        /* 0: the arm pose was unknown at the grasp: no weighing  */
} weigh_feed_t;

void weigh_feed_init(weigh_feed_t *f);

/* The gripper closed (grasp = 1) or opened (grasp = 0) on object id; v is the pulse value of
 * ipc.h (WFS_HOLD_*) and tool_z_m the tool height now, NULL if the arm pose is unknown.
 * On a grasp it starts a carry and returns 0. On a release it estimates what was collected and
 * returns 1 with *obj_id and *mass_kg set when the result was accepted by weigh_accept(), else 0;
 * the carry is over either way. */
int weigh_feed_hold(weigh_feed_t *f, uint32_t v, const double *tool_z_m, uint32_t *obj_id,
                    double *mass_kg);

/* One sample, with the tool height it was taken at. Kept only during a carry, only once the tool
 * is WFS_WEIGH_FEED_LIFT_M above the grasp height, and only while there is room. Returns 1 when
 * it was kept. */
int weigh_feed_add(weigh_feed_t *f, const weigh_sample_t *s, double tool_z_m);

/* One consistent sample from the safety mirror. 0, or -1 when the mirror has no torque (the build
 * of wfs-safety does not write it: WFS_SAFETY_STATUS_HAS_DYN is not defined), was never written,
 * is older than WFS_WEIGH_FEED_AGE_NS at now_ns, or kept being torn. */
int weigh_feed_read(const wfs_safety_status_t *mirror, uint64_t now_ns, weigh_sample_t *out);

#endif /* WFS_WEIGH_FEED_H */
