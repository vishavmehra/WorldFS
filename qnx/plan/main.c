/* qnx/plan/main.c -- wfs-plan: receive loop and the trajectory buffer. Links with qcc, not run
 * on QNX yet.
 *
 * Start-up order step 6 (technical-doc 7.3): wfs-ctrl already created /wfs_traj; this process maps
 * it for writing, sets its version, and answers PLAN_REQ. It never commands the arm (I-4): it
 * writes samples, wfs-ctrl reads them.
 *
 * One request: snapshot the scene, build the obstacle boxes (obstacles.c), plan the whole move
 * (segments_plan_move: pick, carry, place, retreat) into a scratch slot, then copy it into the
 * shared slot that is not the one written last. A dry run (WFS_REQ_F_DRY_RUN) writes no slot.
 * The slot's handle is stored LAST, after the samples, so wfs-ctrl never matches a half-written
 * slot (ctrl/main.c find_slot needs handle and n_samples).
 *
 * Usage: wfs-plan
 */
#include <errno.h>
#include <stdatomic.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prio.h"
#include "errmap.h"
#include "config.h"
#include "arm_model.gen.h"
#include "obstacles.h"
#include "segments.h"
#include "../referee/why.h"
#include "scene_reader.h"
#include "srv_glue.h"

/* CONFIG-REQUEST: config.h section 7. PLACEHOLDER, not measured here: the 0.855 m that the arm's
 * maker publishes. It only goes into the sentence of a failed reach (why_format_reach); no check
 * uses it. */
#ifndef WFS_PLAN_REACH_M
#define WFS_PLAN_REACH_M    0.855
#endif

typedef union {
    wfs_srv_head_t head;
    wfs_msg_plan_req_t plan;
} plan_msg_t;

static wfs_traj_buf_t *traj;                    /* shared; this process is its only writer */
static wfs_scene_t snap;                        /* 22 KB */
static wfs_traj_slot_t scratch_slot;            /* 3.5 MB of BSS: plan here, then copy */
static wfs_seg_scratch_t seg_scratch;           /* the RRT pools and waypoints */
static wfs_obb_t obstacles[WFS_SEG_MAX_OBSTACLES];
static wfs_scene_reader_t reader;
static double q_now[WFS_ARM_NJOINTS];           /* where the arm will be when the last real plan
                                                 * has run; starts at the park pose. PLACEHOLDER:
                                                 * no doc says where the planner learns the arm's
                                                 * pose (I-4 keeps the arm driver away from it), so a
                                                 * plan that is never executed leaves it wrong */
static uint32_t next_handle = 1;                /* 0 means "no slot" */
static uint32_t last_slot;

static double mono_ms(void *ctx) {
    (void)ctx;
    return (double)wfs_mono_ns() / 1.0e6;
}

/* Copy a finished trajectory into the shared slot, handle last. */
static void publish_slot(uint32_t slot, uint32_t handle) {
    wfs_traj_slot_t *dst = &traj->slot[slot];
    volatile uint32_t *hp = &dst->handle;
    *hp = 0u;                                   /* retire the old trajectory first */
    atomic_thread_fence(memory_order_seq_cst);
    dst->n_samples = 0;
    memcpy(dst->s, scratch_slot.s, (size_t)scratch_slot.n_samples * sizeof dst->s[0]);
    dst->object_id = scratch_slot.object_id;
    dst->duration_s = scratch_slot.duration_s;
    dst->n_samples = scratch_slot.n_samples;
    atomic_thread_fence(memory_order_seq_cst);  /* samples visible before the handle is */
    *hp = handle;
}

static const wfs_object_t *find_object(uint32_t id) {
    for (uint32_t i = 0; i < snap.n_objects && i < WFS_MAX_OBJECTS; i++) {
        if (snap.objects[i].id == id) return &snap.objects[i];
    }
    return NULL;
}

/* The name of a place or object by id, "?" when the scene has no such id. */
static const char *name_of(uint32_t id) {
    for (uint32_t i = 0; i < snap.n_places && i < WFS_MAX_PLACES; i++) {
        if (snap.places[i].id == id) return snap.places[i].name;
    }
    const wfs_object_t *o = find_object(id);
    return o != NULL ? o->name : "?";
}

static double dist3(const double p[3]) {
    return sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
}

/* A WFS_SEG_ERR_* code as an errno value (errmap.h) and the sentence of why.c. The failed stage
 * is not reported by segments.h, so a failed reach names the object or the destination, whichever
 * is further from the arm's base (the arm's base is the origin). PLACEHOLDER: the sentences for
 * WFS_SEG_ERR_ARGS, _TRAJ and _SUPPORT are proposed rows of content.md 4.2.1. */
static int seg_error(int code, const wfs_object_t *obj, uint32_t dst_id, const wfs_pose_t *dest,
                     char *why, size_t why_len) {
    switch (code) {
    case WFS_SEG_ERR_GRASP:
        why_format_no_grasp(why, why_len, obj->name, WFS_GRASP_CANDIDATES);
        return ERANGE;
    case WFS_SEG_ERR_IK: {
        int far_is_dest = dist3(dest->p) > dist3(obj->pose.p);
        why_format_reach(why, why_len, far_is_dest ? name_of(dst_id) : obj->name, far_is_dest,
                         far_is_dest ? dest->p : obj->pose.p, WFS_PLAN_REACH_M);
        return ERANGE;
    }
    case WFS_SEG_ERR_BLOCKED:
    case WFS_SEG_ERR_NO_PATH:
        why_format_path(why, why_len, obj->name, name_of(dst_id), WFS_RRT_BUDGET_MS / 1000.0);
        return EHOSTUNREACH;
    case WFS_SEG_ERR_TRAJ:
        why_format_plan_long(why, why_len, obj->name, WFS_TRAJ_MAX_SAMPLES / 1000.0);
        return EFBIG;
    case WFS_SEG_ERR_SUPPORT:
        why_format_height_unknown(why, why_len, name_of(dst_id), WHY_HU_STACK_ON);
        return ENOSPC;
    case WFS_SEG_ERR_ARGS:
        why_format_plan_args(why, why_len, obj->name);
        return EINVAL;
    default:
        return EINVAL;
    }
}

/* Plans into scratch_slot. 0, or an errno value with rep->why filled. */
static int plan_move(const wfs_msg_plan_req_t *req, wfs_msg_plan_reply_t *rep) {
    const wfs_object_t *obj = find_object(req->object_id);
    if (obj == NULL) {
        return ENOENT;
    }
    int pick_support = -1, place_support = -1;
    int n_obs = plan_obstacles_build(&snap, req->object_id, req->dst_id, req->keepout_places,
                                     obstacles, WFS_SEG_MAX_OBSTACLES, &pick_support,
                                     &place_support);
    if (n_obs < 0) {
        if (n_obs == PLAN_OBS_FULL) {
            why_format_obstacles(rep->why, sizeof rep->why);
            return ENOSPC;
        }
        return EINVAL;
    }
    wfs_move_req_t mr;
    memset(&mr, 0, sizeof mr);
    mr.req_id = req->hdr.req_id;
    mr.dest_id = req->dst_id;
    mr.obj = obj;
    mr.dest = req->placement;                   /* the object's centre pose when it has arrived */
    mr.obstacles = obstacles;
    mr.n_obstacles = n_obs;
    mr.pick_support = pick_support;
    mr.place_support = place_support;
    memcpy(mr.q_start, q_now, sizeof mr.q_start);
    mr.speed_frac = req->speed_frac;
    mr.now_ms = mono_ms;
    mr.clock_ctx = NULL;
    wfs_move_plan_t mp;
    int n = segments_plan_move(&mr, &seg_scratch, scratch_slot.s, WFS_TRAJ_MAX_SAMPLES, &mp);
    if (n <= 0) {
        return seg_error(n, obj, req->dst_id, &req->placement, rep->why, sizeof rep->why);
    }
    scratch_slot.n_samples = (uint32_t)n;
    scratch_slot.object_id = req->object_id;
    scratch_slot.duration_s = (double)(n - 1) * (double)WFS_CTRL_PERIOD_US * 1.0e-6;
    return 0;
}

static void on_plan(int rcvid, const wfs_msg_plan_req_t *req) {
    wfs_msg_plan_reply_t rep;
    memset(&rep, 0, sizeof rep);
    wfs_hdr_init(&rep.hdr, WFS_MSG_PLAN_REQ | WFS_MSG_REPLY_BIT, req->hdr.req_id);
    if (wfs_scene_reader_snapshot(&reader, &snap) != 0) {
        rep.err = EIO;                          /* unhealthy scene: plan on nothing */
        snprintf(rep.why, sizeof rep.why, "the scene block cannot be read");
    } else {
        memset(&scratch_slot, 0, offsetof(wfs_traj_slot_t, s));
        rep.err = plan_move(req, &rep);
        if (rep.err == 0) {
            rep.n_samples = scratch_slot.n_samples;
            rep.duration_s = scratch_slot.duration_s;
            if (!(req->flags & WFS_REQ_F_DRY_RUN)) {
                uint32_t slot = (last_slot + 1u) % WFS_TRAJ_SLOTS;
                rep.handle = next_handle++;
                if (next_handle == 0) next_handle = 1;      /* wrapped: never hand out 0 */
                publish_slot(slot, rep.handle);
                last_slot = slot;
                memcpy(q_now, scratch_slot.s[scratch_slot.n_samples - 1u].q, sizeof q_now);
            }
        }
    }
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreply.html): MsgReply(rcvid, status, msg, size) replies exactly once (I-10)
    MsgReply(rcvid, EOK, &rep, sizeof rep);
}

static void serve(name_attach_t *att) {
    for (;;) {
        plan_msg_t msg;
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreceive.html): MsgReceive() on the name_attach channel; rcvid 0 means a pulse
        int rcvid = MsgReceive(att->chid, &msg, sizeof msg, NULL);
        if (rcvid == -1) continue;
        if (wfs_srv_common(rcvid, &msg.head)) continue;
        if (rcvid == 0) continue;               /* no pulse is expected here */
        uint16_t type = msg.head.hdr.type;
        if (msg.head.hdr.version != WFS_IPC_VERSION) {
            wfs_srv_reply_status(rcvid, type, msg.head.hdr.req_id, EPROTO);
        } else if (type == WFS_MSG_PLAN_REQ) {
            on_plan(rcvid, &msg.plan);
        } else {
            // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgerror.html): MsgError(rcvid, errno) makes the client's MsgSend fail with it
            MsgError(rcvid, ENOSYS);
        }
    }
}

int main(void) {
    traj = wfs_srv_shm_wait(WFS_TRAJ_SHM_NAME, sizeof *traj, 1, WFS_SRV_CONNECT_TRIES);
    if (traj == NULL) {
        fprintf(stderr, "wfs-plan: trajectory buffer missing or of another size\n");
        return EXIT_FAILURE;
    }
    memcpy(q_now, WFS_ARM_PARK_Q, sizeof q_now);
    if (wfs_scene_reader_open(&reader, "wfs-plan", WFS_SRV_CONNECT_TRIES) != 0) {
        return EXIT_FAILURE;
    }
    traj->version = WFS_TRAJ_VERSION;                   /* ctrl accepts slots from here on */
    name_attach_t *att = wfs_srv_attach(WFS_NAME_PLAN);
    if (att == NULL) {
        fprintf(stderr, "wfs-plan: cannot register %s\n", WFS_NAME_PLAN);
        return EXIT_FAILURE;
    }
    wfs_srv_set_prio(WFS_PRIO_PLAN);
    serve(att);
    return EXIT_FAILURE;
}
