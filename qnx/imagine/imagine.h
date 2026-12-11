/* qnx/imagine/imagine.h -- imagination (P1-5): a forward physics rollout before a risky placement
 * (pure logic; the rollout itself runs on the host, host/plant/imagine.py).
 *
 * The referee's stability rule (technical-doc 5.9) is geometric: the centre of mass must fall
 * inside the contact footprint, shrunk by a margin. It is conservative and explainable, and it
 * says nothing about a tall thin object that is inside the margin and still topples at the first
 * touch, or a cylinder that rolls, or a neighbour the arm's release nudges. This module asks a
 * physics engine for those. The geometric rule stays first and stays the authority: a rollout only
 * ever turns an approved placement into a refusal, never a refusal into an approval.
 *
 * Flow, for the process that hosts it (the referee, or the tree after the referee):
 *     1. the referee approves the move and chooses the resting pose;
 *     2. imagine_risk() says whether this placement is worth a rollout, and why. Most are not:
 *        an ordinary part set down on a wide bench costs nothing;
 *     3. imagine_build() writes the request: the support as static boxes, the object at its
 *        resting pose, and up to WFS_IMAGINE_MAX_BODIES - 1 neighbours, with the friction and the
 *        length of the run;
 *     4. the request goes to the host, which answers with wfs_msg_imagine_reply_t;
 *     5. imagine_judge() turns the answer into IMAGINE_OK, or a refusal (ENOSPC, check
 *        "stability", one sentence), or IMAGINE_NO_ANSWER when there is nothing usable. No answer
 *        keeps the geometric verdict (fail open: the rollout is an improvement, not a gate).
 *
 * The reply carries measurements, not a verdict; the thresholds that turn them into one are the
 * WFS_IMAGINE_* constants below, so the host service needs no tuning of its own.
 *
 * Wire rules are ipc.h's: fixed-width types, no pointers, padding written out, little-endian,
 * every size pinned. IPC-REQUEST: the two messages below are not in ipc.h yet; the type codes are
 * proposed there. */
#ifndef WFS_IMAGINE_H
#define WFS_IMAGINE_H

#include <stddef.h>
#include <stdint.h>

#include "errmap.h"
#include "ipc.h"
#include "shm.h"

/* ---- Limits and thresholds. CONFIG-REQUEST: all of these move to config.h. ----------------- */

#define WFS_IMAGINE_MAX_STATIC   6      /* static boxes: a tote's floor and four walls, one over */
#define WFS_IMAGINE_MAX_BODIES   9      /* the object and up to eight neighbours */
#define WFS_IMAGINE_RADIUS_M     0.30   /* neighbours farther than this from the object are left
                                         * out of the run: the release cannot reach them */
#define WFS_IMAGINE_SIM_S        1.5    /* seconds simulated after the object is set down */
#define WFS_IMAGINE_FRICTION     0.9    /* sliding friction; the plant's own (scene.py FRICTION) */
#define WFS_IMAGINE_SLAB_M       0.02   /* thickness of the slab a surface's top stands for */
#define WFS_IMAGINE_FLOOR_M      0.01   /* a tote's floor, as the plant builds it (scene.py) */
#define WFS_IMAGINE_WALL_M       0.01   /* and its walls */
/* Host side only (host/plant/imagine.py reads them from this file): */
#define WFS_IMAGINE_SETTLE_S     0.3    /* neighbours rest this long first */
#define WFS_IMAGINE_SIM_MAX_S    5.0    /* the longest run a request may ask for */
#define WFS_IMAGINE_CATCH_M      0.30   /* a catch plane this far under the lowest support, so a
                                         * body that falls off ends its fall there */
/* The service (host/plant/imagine_link.py reads the port from this file; a conf key or the
 * environment, WFS_IMAGINE_PORT, overrides it on either side). */
#define WFS_IMAGINE_PORT         47006  /* UDP; 47005 is the plant actuator port (L27) */
#define WFS_IMAGINE_WAIT_MS      2000   /* the asker waits this long, then approves as it was. A
                                         * target: on the host a typical request takes about 20 ms
                                         * and the biggest legal one 1.2 s; nothing measured on
                                         * QNX or through the emulator's network */
/* Risk. A placement is worth a rollout when any one of these holds. */
#define WFS_IMAGINE_ASPECT       2.0    /* height over the narrower side of the footprint */
#define WFS_IMAGINE_EDGE_FACTOR  3.0    /* the geometric margin is under this times what it needs */
/* Verdict, applied to the rollout's measurements. */
#define WFS_IMAGINE_MOVED_M      0.02   /* the object slid more than this */
#define WFS_IMAGINE_TILT_RAD     0.175  /* it ended tilted more than this (10 degrees) */
#define WFS_IMAGINE_DROP_M       0.03   /* it ended lower than it started by more than this */
#define WFS_IMAGINE_SPEED_MPS    0.05   /* it was still moving at this speed when the run ended */
#define WFS_IMAGINE_NEIGHBOUR_M  0.01   /* a neighbour slid more than this */
#define WFS_IMAGINE_NEIGHBOUR_RAD 0.10  /* or tilted more than this */

/* ---- The messages --------------------------------------------------------------------------- */

/* 0x42 and 0x43 are the actuate messages (actuate_msg.h), so these two start at 0x44. */
#ifndef WFS_MSG_IMAGINE_REQ
#define WFS_MSG_IMAGINE_REQ    (WFS_MSG_BASE + 0x44u)   /* IPC-REQUEST: referee/tree -> plant */
#define WFS_MSG_IMAGINE_REPLY  (WFS_MSG_BASE + 0x45u)   /* IPC-REQUEST: plant -> referee/tree */
#endif

/* The five structs below drop out when ipc.h takes them over: it defines WFS_IPC_IMAGINE_DEFINED
 * after its own copy (and the two type codes above, which the #ifndef already covers). The size
 * pins after them stay, so ipc.h's copy is held to the same numbers. */
#ifndef WFS_IPC_IMAGINE_DEFINED
#define WFS_IPC_IMAGINE_DEFINED

/* A fixed box: the support. Python struct format '<10d'. */
typedef struct {
    double p[3];          /* centre, base frame */
    double q[4];          /* attitude (w, x, y, z) */
    double half[3];       /* half extents along the box's own axes */
} wfs_imagine_box_t;

/* A body that moves: the object being placed, then its neighbours. Python '<II11d'. */
typedef struct {
    uint32_t shape;       /* wfs_shape_e */
    uint32_t id;          /* the object's id, echoed so a reply can be named */
    double   size[3];     /* shm.h: box w, d, h; cylinder r, r, h; sphere r, r, r */
    double   p[3];        /* centre of mass at rest, base frame */
    double   q[4];
    double   mass_kg;
} wfs_imagine_body_t;

/* The request. body[0] is the object, at the pose the referee chose for it. A body at rest in the
 * scene is simulated first and given time to settle, so a neighbour that is measured a little into
 * its support does not count as moved by the placement.
 * Python struct format: '<HHIIIIIdd60dII11dII11dII11dII11dII11dII11dII11dII11dII11d' */
typedef struct {
    wfs_msg_hdr_t      hdr;
    uint32_t           n_static;
    uint32_t           n_bodies;
    uint32_t           dst_id;       /* the place or object it goes onto, for the sentence */
    uint32_t           _pad0;
    double             friction;
    double             sim_s;
    wfs_imagine_box_t  box[WFS_IMAGINE_MAX_STATIC];
    wfs_imagine_body_t body[WFS_IMAGINE_MAX_BODIES];
} wfs_msg_imagine_req_t;

/* What happened to one body, measured against its own start (a neighbour: against where it stood
 * after settling). Python '<4d'. */
typedef struct {
    double moved_m;       /* horizontal distance the centre travelled */
    double tilt_rad;      /* angle between the body's up axis (its z) at the start and at the end:
                           * a spin about it is not a tilt, and a sphere has no up axis (0) */
    double drop_m;        /* how far lower the centre ended than it began; negative: higher */
    double speed_mps;     /* speed of the centre when the run ended */
} wfs_imagine_result_t;

/* Python struct format: '<HHIiId36d' */
typedef struct {
    wfs_msg_hdr_t        hdr;
    int32_t              err;        /* 0, or an errno: EINVAL a request the host could not read,
                                      * EIO a run that did not finish */
    uint32_t             n_bodies;   /* results below, equal to the request's when err == 0 */
    double               t_sim_s;    /* simulated seconds */
    wfs_imagine_result_t res[WFS_IMAGINE_MAX_BODIES];
} wfs_msg_imagine_reply_t;

#endif /* WFS_IPC_IMAGINE_DEFINED */

_Static_assert(sizeof(wfs_imagine_box_t) == 80, "wfs_imagine_box_t size");
_Static_assert(sizeof(wfs_imagine_body_t) == 96, "wfs_imagine_body_t size");
_Static_assert(sizeof(wfs_msg_imagine_req_t) == 1384, "wfs_msg_imagine_req_t size");
_Static_assert(sizeof(wfs_imagine_result_t) == 32, "wfs_imagine_result_t size");
_Static_assert(sizeof(wfs_msg_imagine_reply_t) == 312, "wfs_msg_imagine_reply_t size");

/* ---- Is it worth a rollout? ----------------------------------------------------------------- */

#define IMAGINE_RISK_THIN     0x01u   /* taller than WFS_IMAGINE_ASPECT times its narrow side */
#define IMAGINE_RISK_EDGE     0x02u   /* inside the geometric rule, but not by much */
#define IMAGINE_RISK_STACK    0x04u   /* set down on another object */
#define IMAGINE_RISK_FRAGILE  0x08u   /* it would not survive a fall */
#define IMAGINE_RISK_ROLLS    0x10u   /* a sphere on a flat support */

/* Why placing object_id at *placement (the centre of the object, in the base frame) on dst_id
 * is worth a rollout: a bit mask of IMAGINE_RISK_*, 0 when it is not. Also 0 for anything that
 * cannot be judged (a NULL argument, an unknown object or destination): the geometric verdict
 * stands. placement is the referee's verdict.placement. */
unsigned imagine_risk(const wfs_scene_t *sc, uint32_t object_id, uint32_t dst_id,
                      const wfs_pose_t *placement);

/* ---- Request and verdict -------------------------------------------------------------------- */

/* Writes the request for placing object_id at *placement on dst_id (a place or an object).
 * *out is fully written. Returns 0, EINVAL for a NULL argument, or ENOENT for an unknown object or
 * destination. At most WFS_IMAGINE_MAX_BODIES - 1 neighbours are sent: the nearest within
 * WFS_IMAGINE_RADIUS_M, standing on the same destination. */
int imagine_build(const wfs_scene_t *sc, uint32_t object_id, uint32_t dst_id,
                  const wfs_pose_t *placement, uint32_t req_id, wfs_msg_imagine_req_t *out);

#define IMAGINE_OK         0    /* the object stayed where it was put */
#define IMAGINE_REFUSED    1    /* it did not; the verdict is filled in */
#define IMAGINE_NO_ANSWER  (-1) /* the reply cannot be used: keep the geometric verdict */

typedef struct {
    int32_t err;                      /* ENOSPC when refused, else 0 */
    char    check[WFS_CHECK_LEN];     /* "stability" when refused, else "" */
    char    why[WFS_WHY_LEN];         /* one sentence ending in a newline; "" when not refused */
} wfs_imagine_verdict_t;

/* Reads the host's answer to rq. NO_ANSWER when the reply's type, version or req_id is not the
 * request's, its err is not 0 or its body count is not the request's, or an argument is NULL. Else
 * the thresholds above are applied: first to the object (fell, tipped, slid, still rolling, in
 * that order), then to the neighbours. *v is always written. PLACEHOLDER: the sentences are not
 * rows of content.md 4.2. */
int imagine_judge(const wfs_scene_t *sc, const wfs_msg_imagine_req_t *rq,
                  const wfs_msg_imagine_reply_t *rp, wfs_imagine_verdict_t *v);

#endif /* WFS_IMAGINE_H */
