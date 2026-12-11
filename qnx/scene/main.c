/* qnx/scene/main.c -- wfs-scene: the world model and the only writer of the scene block.
 * Process glue: files, shared memory, the message loop. Built with qcc, not run.
 *
 * Start-up order step 4 (technical-doc 7.3): after armdrv, safety and ctrl; before eyes, referee,
 * plan and tree. It creates /wfs_scene, publishes an empty scene at once (t_frame_ns = 0, which
 * readers treat as stale), then waits for frames.
 *
 * Everything that decides something is in world.c (pure, host-tested): the tracker, the snapshot,
 * the verifier and the name table. This file moves bytes between them and the OS.
 *
 * Usage: wfs-scene [--places <file>] [--names <file>] [--classes <file>]
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prio.h"
#include "scene.h"
#include "scene_hand.h"
#include "srv_glue.h"
#include "weigh_feed.h"
#include "../plan/kin.h"
#include "../safety/status.h"
#include "../tree/places.c"   /* pure; included, not linked: qcc names qnx/scene/places.c and
                                  * qnx/tree/places.c both places.o, and the link then sees one twice */

typedef union {
    wfs_srv_head_t head;
    wfs_msg_verify_req_t verify;
    wfs_msg_rename_req_t rename;
    wfs_msg_setattr_req_t setattr;
    wfs_msg_propset_req_t propset;
    wfs_msg_zone_create_req_t zone_create;
    wfs_msg_zone_remove_req_t zone_remove;
} scene_msg_t;

/* All state is static, file scope, and in this file only (CLAUDE.md 4.1). */
static scene_world_t world;
static wfs_scene_t *scene_shm;                    /* created and written by this process only */
static const wfs_safety_status_t *safety;         /* read-only: the arm's joint angles */
static wfs_cluster_block_t *clusters;             /* written by wfs-eyes; mapped when it exists */
static wfs_cluster_block_t snap;                  /* a consistent copy, static on purpose */
static const char *names_path = WFS_SCENE_NAMES_PATH;
static const char *places_path = WFS_SCENE_PLACES_PATH;
static const char *classes_path = WFS_SCENE_CLASSES_PATH;
static uint64_t last_save_ns;
static scene_hand_t hand;                         /* the hand-present flag (scene_hand.h) */
static const wfs_hand_block_t *hand_blk;          /* written by wfs-eyes; mapped when it exists */
static weigh_feed_t weigh_feed;                   /* torque samples of the carry in progress (P1-10) */

/* ---- the arm ---------------------------------------------------------------------------- */

/* The gripper pose in the base frame from the safety monitor's copy of the joint angles. 0, or
 * -1 when it is unknown or stale (the tracker then follows the camera alone). */
static int tool_pose(wfs_pose_t *tool) {
    double q[WFS_ARM_NJOINTS];
    uint64_t t_pose = 0;
    /* Mapped on first use, not waited for here: this is the receive loop and wfs-safety is up
     * before this process starts (technical-doc 7.3). */
    if (safety == NULL) {
        safety = wfs_shm_map(WFS_SAFETY_SHM_NAME, sizeof(wfs_safety_status_t), 0, 0);
    }
    if (safety == NULL || wfs_safety_pose_load(safety, q, &t_pose) != 0 ||
        wfs_mono_ns() > t_pose + WFS_SCENE_POSE_MAX_AGE_NS) {
        return -1;
    }
    kin_compute_tool(q, tool);
    return 0;
}

/* ---- publishing and names ---------------------------------------------------------------- */

/* wfs-eyes' latest hand verdict, debounced into the flag the next publish carries. */
static void hand_poll(void) {
    wfs_hand_block_t b;
    if (hand_blk == NULL) hand_blk = wfs_shm_map(WFS_HAND_SHM_NAME, sizeof *hand_blk, 0, 0);
    int ok = hand_blk != NULL && wfs_hand_read(hand_blk, &b) == 0;
    (void)scene_hand_step(&hand, ok ? &b : NULL, wfs_mono_ns());
}

static void publish(void) {
    /* -1: the place list was refused. set_places checked it, so this is not expected; the image
     * then has no places and every move is refused, which is the safe state, so it is published
     * as it is. Said once, not once per frame. */
    if (scene_world_build(&world) != 0 && !world.place_refused_said) {
        world.place_refused_said = 1;
        fprintf(stderr, "wfs-scene: the place list was refused at build time, publishing a "
                        "scene without places\n");
    }
    scene_hand_apply(&world.image, &hand);
    // VERIFY IN QNX 8.0: stores to a shm mapping are visible to other processes in order; the
    // sequence lock relies on the release/acquire fences in seqlock.h
    wfs_seqlock_write_scene(scene_shm, &world.image);
}

static void save_names(void) {
    int rc = names_save(&world.names, names_path);
    if (rc != NAMES_OK) {
        fprintf(stderr, "wfs-scene: cannot write the name table %s (%d)\n", names_path, rc);
    } else {
        world.names_dirty = 0;
    }
    last_save_ns = wfs_mono_ns();
}

/* ---- parked VERIFY requests -------------------------------------------------------------- */

/* After a frame or a tick: answer every parked request the verifier has decided. */
static void settle_pending(uint64_t now_ns) {
    scene_settled_t done[WFS_SCENE_PENDING_MAX];
    int n = scene_world_settle(&world, now_ns, done, WFS_SCENE_PENDING_MAX);
    for (int i = 0; i < n; i++) {
        if (done[i].failed) {
            /* The reply has no field for the reason; wfs-tree gets only "no" (ipc.h). */
            fprintf(stderr, "wfs-scene: object %u not confirmed: %s, %.3f m from the goal\n",
                    done[i].obj_id, scene_verify_why_name(done[i].why), done[i].dist_m);
        }
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreply.html): MsgReply() to a client parked since MsgReceive; exactly once (I-10)
        MsgReply(done[i].rcvid, EOK, &done[i].reply, sizeof done[i].reply);
    }
}

/* ---- the requests ------------------------------------------------------------------------ */

/* "No" in the shape of a verify reply (scene_verify_reply_no says why not a status reply). */
static void reply_verify_no(int rcvid, uint32_t req_id) {
    wfs_msg_verify_reply_t no;
    scene_verify_reply_no(&no, req_id);
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreply.html): MsgReply() exactly once (I-10)
    MsgReply(rcvid, EOK, &no, sizeof no);
}

static void on_verify(int rcvid, const wfs_msg_verify_req_t *req) {
    if (scene_world_verify(&world, rcvid, req, wfs_mono_ns()) != 0) {
        reply_verify_no(rcvid, req->hdr.req_id);
    }
}

/* A change to the name table is published and written at once. */
static void after_names_change(int err) {
    if (err != 0) return;
    publish();
    save_names();
}

static void on_rename(int rcvid, const wfs_msg_rename_req_t *req) {
    int err = scene_world_rename(&world, req);
    after_names_change(err);
    wfs_srv_reply_status(rcvid, WFS_MSG_RENAME_REQ, req->hdr.req_id, err);
}

static void on_setattr(int rcvid, const wfs_msg_setattr_req_t *req) {
    int err = scene_world_setattr(&world, req);
    after_names_change(err);
    wfs_srv_reply_status(rcvid, WFS_MSG_SETATTR_REQ, req->hdr.req_id, err);
}

static void on_propset(int rcvid, const wfs_msg_propset_req_t *req) {
    int err = scene_world_propset(&world, req);
    after_names_change(err);          /* the new value is published at once; the table is saved */
    wfs_srv_reply_status(rcvid, WFS_MSG_PROPSET_REQ, req->hdr.req_id, err);
}

static void on_zone_create(int rcvid, const wfs_msg_zone_create_req_t *req) {
    wfs_msg_zone_reply_t rep;
    uint32_t id = 0;
    int err = scene_world_zone_create(&world, req, &id);
    if (err == 0) publish();                          /* the tree sees the zone on its next look */
    memset(&rep, 0, sizeof rep);
    wfs_hdr_init(&rep.hdr, (uint16_t)(WFS_MSG_ZONE_CREATE | WFS_MSG_REPLY_BIT), req->hdr.req_id);
    rep.err = err;
    rep.id = id;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreply.html): MsgReply() exactly once (I-10)
    MsgReply(rcvid, EOK, &rep, sizeof rep);
}

static void on_zone_remove(int rcvid, const wfs_msg_zone_remove_req_t *req) {
    int err = scene_world_zone_remove(&world, req);
    if (err == 0) publish();
    wfs_srv_reply_status(rcvid, WFS_MSG_ZONE_REMOVE, req->hdr.req_id, err);
}

/* ---- pulses ------------------------------------------------------------------------------ */

static void on_frame(void) {
    static int logged_bad_version;
    static int logged_naming;
    if (clusters == NULL) {
        /* No wait here: this is the receive loop. A missing or odd-sized block is retried on
         * the next frame. */
        clusters = wfs_shm_map(WFS_CLUSTER_SHM_NAME, sizeof *clusters, 0, 0);
        if (clusters == NULL) return;
    }
    int r = wfs_cluster_read(clusters, &snap);
    if (r == -1 && !logged_bad_version) {
        logged_bad_version = 1;                /* once, like the scene gate (technical-doc 3.4) */
        fprintf(stderr, "wfs-scene: cluster block has another version, frames are ignored\n");
    }
    if (r != 0) return;
    logged_bad_version = 0;
    hand_poll();
    wfs_pose_t tool;
    int named = scene_world_frame(&world, &snap, tool_pose(&tool) == 0 ? &tool : NULL,
                                  wfs_mono_ns());
    if (named < 0 && !logged_naming) {
        logged_naming = 1;                     /* once: a table full of live and user names */
        fprintf(stderr, "wfs-scene: naming the objects stopped (%d)\n", named);
    }
    publish();
    settle_pending(wfs_mono_ns());
}

/* wfs-ctrl closed or opened the gripper on an object (value = WFS_HOLD_*). */
static void on_hold(uint32_t v) {
    wfs_pose_t tool;
    int have_tool = tool_pose(&tool) == 0;
    uint32_t weighed_id = 0;
    double weighed_kg = 0.0;
    /* P1-10: a release makes the estimate; an accepted one becomes the object's measured mass. */
    int weighed = weigh_feed_hold(&weigh_feed, v, have_tool ? &tool.p[2] : NULL, &weighed_id,
                                  &weighed_kg);
    if (scene_world_hold(&world, v, have_tool ? &tool : NULL, wfs_mono_ns()) == 0) {
        if (weighed) (void)tracker_set_mass(&world.tracker, weighed_id, weighed_kg, MASS_MEASURED);
        publish();
    }
}

/* One torque sample per tick while an object is carried, when the safety mirror has torque. */
static void weigh_sample(uint64_t now) {
    weigh_sample_t s;
    wfs_pose_t tool;
    if (safety != NULL && weigh_feed_read(safety, now, &s) == 0) {
        kin_compute_tool(s.q, &tool);
        (void)weigh_feed_add(&weigh_feed, &s, tool.p[2]);
    }
}

static void on_tick(void) {
    uint64_t now = wfs_mono_ns();
    weigh_sample(now);
    settle_pending(now);
    if (scene_world_save_due(&world, now, last_save_ns)) save_names();
}

static void on_pulse(const struct _pulse *p) {
    if (p->code == WFS_PULSE_FRAME) {
        on_frame();
    } else if (p->code == WFS_PULSE_HOLD) {
        on_hold((uint32_t)p->value.sival_int);
    } else if (p->code == WFS_SCENE_PULSE_TICK) {
        on_tick();
    }
}

/* ---- set-up and the receive loop -------------------------------------------------------- */

/* 0 when the table is loaded or the file is missing (every object then gets the unknown row, said
 * once); -1 when the file was read but is not a valid table: a half-trusted table is worse than
 * none, so wfs-scene does not start (mass_parse_table says its -1 is fatal). */
static int load_classes(void) {
    static char text[WFS_SCENE_CLASSES_MAX];
    int n = scene_read_text_file(classes_path, text, sizeof text);
    if (n < 0) {
        fprintf(stderr, "wfs-scene: no class table %s, every object gets the unknown row\n",
                classes_path);
        return 0;
    }
    if (scene_world_set_classes(&world, text, (size_t)n) != 0) {
        /* Line number only: nothing from the file goes into the log. */
        fprintf(stderr, "wfs-scene: class table %s refused (%u bad lines, first at line %u)\n",
                classes_path, (unsigned)world.classes.n_bad,
                (unsigned)world.classes.first_bad_line);
        return -1;
    }
    return 0;
}

static int init_model(void) {
    static char text[WFS_SCENE_PLACES_MAX_BYTES];
    static wfs_place_t read_places[WFS_MAX_PLACES + 1];
    int err_line = 0;
    int tn = scene_read_text_file(places_path, text, sizeof text);
    if (tn < 0) {
        fprintf(stderr, "wfs-scene: cannot read the places file %s\n", places_path);
        return -1;
    }
    /* The site file is the one qnx/tree/places.h defines (data/worldfs.places). scene_places_parse
     * reads an older one-line layout that no file in the repository uses, so every place was
     * dropped and /world held only lost+found (measured in QEMU on the laptop). A place whose line
     * sets no owner gets root, the operator group and WFS_SCENE_PLACE_MODE. */
    const places_defaults_t def = { 0, WFS_GID_OPERATOR, WFS_SCENE_PLACE_MODE };
    char perr[128];
    int np = places_parse(text, (size_t)tn, &def, read_places, WFS_MAX_PLACES + 1, perr,
                          sizeof perr);
    if (np < 0) {
        fprintf(stderr, "wfs-scene: places file %s refused: %s\n", places_path, perr);
        return -1;
    }
    char why[128];
    if (scene_world_set_places(&world, read_places, (uint32_t)np, why, sizeof why) != 0) {
        fprintf(stderr, "wfs-scene: places file %s refused: %s\n", places_path, why);
        return -1;
    }
    if (names_load(&world.names, names_path, &err_line) < 0) {
        fprintf(stderr, "wfs-scene: name table %s is unreadable (line %d), starting without "
                        "names\n", names_path, err_line);
        names_init(&world.names);
    }
    if (load_classes() != 0) return -1;
    scene_world_start(&world);
    return 0;
}

static void serve(name_attach_t *att) {
    for (;;) {
        scene_msg_t msg;
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreceive.html): MsgReceive() on the name_attach channel; rcvid 0 means a pulse
        int rcvid = MsgReceive(att->chid, &msg, sizeof msg, NULL);
        if (rcvid == -1) continue;
        if (wfs_srv_common(rcvid, &msg.head)) continue;
        if (rcvid == 0) { on_pulse(&msg.head.pulse); continue; }
        uint16_t type = msg.head.hdr.type;
        if (msg.head.hdr.version != WFS_IPC_VERSION) {
            // A peer speaking another layout: refuse it by name, never read its body (4.5).
            if (type == WFS_MSG_VERIFY_REQ) reply_verify_no(rcvid, msg.head.hdr.req_id);
            else wfs_srv_reply_status(rcvid, type, msg.head.hdr.req_id, EPROTO);
        } else if (type == WFS_MSG_VERIFY_REQ) {
            on_verify(rcvid, &msg.verify);
        } else if (type == WFS_MSG_RENAME_REQ) {
            on_rename(rcvid, &msg.rename);
        } else if (type == WFS_MSG_SETATTR_REQ) {
            on_setattr(rcvid, &msg.setattr);
        } else if (type == WFS_MSG_PROPSET_REQ) {
            on_propset(rcvid, &msg.propset);
        } else if (type == WFS_MSG_ZONE_CREATE) {
            on_zone_create(rcvid, &msg.zone_create);
        } else if (type == WFS_MSG_ZONE_REMOVE) {
            on_zone_remove(rcvid, &msg.zone_remove);
        } else {
            // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgerror.html): MsgError(rcvid, errno) makes the client's MsgSend fail with it
            MsgError(rcvid, ENOSYS);
        }
    }
}

int main(int argc, char **argv) {
    for (int i = 1; i + 1 < argc; i += 2) {
        if (strcmp(argv[i], "--places") == 0) places_path = argv[i + 1];
        else if (strcmp(argv[i], "--names") == 0) names_path = argv[i + 1];
        else if (strcmp(argv[i], "--classes") == 0) classes_path = argv[i + 1];
        else {
            fprintf(stderr, "usage: wfs-scene [--places f] [--names f] [--classes f]\n");
            return EXIT_FAILURE;
        }
    }
    scene_world_init(&world);
    if (init_model() != 0) return EXIT_FAILURE;
    scene_shm = wfs_shm_map(WFS_SCENE_SHM_NAME, sizeof *scene_shm, 1, 1);
    if (scene_shm == NULL) {
        fprintf(stderr, "wfs-scene: cannot create %s\n", WFS_SCENE_SHM_NAME);
        return EXIT_FAILURE;
    }
    /* The block outlives this process. If an earlier run was killed inside wfs_seqlock_write_scene
     * the sequence number is odd; the first write would then make it even while it is writing, and
     * every reader would trust a half-written scene from then on. Even before the first write. */
    if (scene_shm->seq & 1u) scene_shm->seq += 1u;
    publish();                                      /* empty scene, t_frame_ns 0 = stale */
    name_attach_t *att = wfs_srv_attach(WFS_NAME_SCENE);
    if (att == NULL) {
        fprintf(stderr, "wfs-scene: cannot register %s\n", WFS_NAME_SCENE);
        return EXIT_FAILURE;
    }
    wfs_srv_set_prio(WFS_PRIO_SCENE);
    if (wfs_srv_timer(att->chid, WFS_PRIO_SCENE, WFS_SCENE_PULSE_TICK, WFS_SCENE_TICK_MS) < 0) {
        fprintf(stderr, "wfs-scene: cannot start the housekeeping timer\n");
        return EXIT_FAILURE;
    }
    serve(att);
    return EXIT_FAILURE;
}
