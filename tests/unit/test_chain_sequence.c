// SOURCES: qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/sanitize.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/names.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c tests/synth/synth.c qnx/eyes/color.c
/* Chain test 2: the truth pose jumps with nothing held (somebody moved it by hand). This pins
 * what the tracker and the scene model do today, as qnx/scene/tracker.h and FS-7/FS-14 state it.
 * Not tested: identity across a COMMANDED move (held-object attach, lane L4's next task).
 *
 * Three objects on the open bench: a gear that never moves, an apple that jumps 5 cm (inside
 * WFS_TRACK_GATE_M, 8 cm) and a ball-bearing that jumps 25 cm (outside it, as far as shelf to
 * tote). 5 cm is five times WFS_MOVE_THRESH_M, so the Kalman filter must cross the threshold
 * within three frames; that count is the only tolerance not taken from config.h.
 *   inside the gate: same track. Same id, same name; the state is MOVING within three frames and
 *     RESTING again 2 s later, t_moved_ns has advanced, the position has converged.
 *   outside the gate: the old track is not matched, so it is OCCLUDED at the old place (the arm is
 *     parked, view not blocked) until WFS_TRACK_LOST_S, then LOST and gone from the scene and the
 *     tree; a new track is confirmed after WFS_TRACK_CONFIRM_HITS frames with a NEW id (never a
 *     reused one, FS-14) and, the old name being taken at that time, the name "ball-bearing.2". */
/* Test-side choices (not from a spec): the flat world (shelf and totes left out:
 * test_chain_warehouse.c shows why), the bracket and motor as their bounding boxes (the renderer
 * draws primitives, not meshes), the stub labeller (the truth object within WFS_VERIFY_TOL_M of a
 * blob names it; no model runs), the arm parked at CH_PARK (not the plant's HOME_Q:
 * chain_common.h says why), the position gate WFS_VERIFY_TOL_M and the size gate
 * WFS_CLEARANCE_M (the margin the referee keeps).
 * This test: jumps of 5 cm and 25 cm; "MOVING within 3 frames"; "RESTING again 2 s later";
 * the old track checked as OCCLUDED up to 5 frames before WFS_TRACK_LOST_S, gone 5 after. */
#include <errno.h>

#include "chain_common.h"

#define GEAR 0
#define BALL 8
#define APPLE 9
#define LOST_FRAMES ((int)(WFS_TRACK_LOST_S * WFS_CAM_FPS))   /* 75: unseen this long, then LOST */
#define AFTER (LOST_FRAMES + 25)

static ch_t C;
static ch_run_t RUN;

static const wfs_object_t *by_id(uint32_t id) {
    for (uint32_t k = 0; k < C.scene.n_objects; k++) {
        if (C.scene.objects[k].id == id) {
            return &C.scene.objects[k];
        }
    }
    return NULL;
}

int main(void) {
    ch_init(&C, CH_FLAT);
    for (int i = 0; i < C.nobj; i++) {
        C.obj[i].present = i == GEAR || i == BALL || i == APPLE;
    }
    for (int f = 0; f < 10; f++) {
        ch_step(&C, 0.0, 0.0);
        ch_note(&C, &RUN);
    }
    CHECK_EQ_INT((int)C.scene.n_objects, 3);
    const uint32_t gear_id = RUN.r[GEAR].id, apple_id = RUN.r[APPLE].id, ball_id = RUN.r[BALL].id;
    char ball_name[WFS_NAME_LEN], apple_name[WFS_NAME_LEN];
    memcpy(ball_name, RUN.r[BALL].name, sizeof ball_name);
    memcpy(apple_name, RUN.r[APPLE].name, sizeof apple_name);
    const uint64_t apple_moved0 = RUN.r[APPLE].t_moved_ns;
    CHECK(!ch_blocked(&C, C.obj[BALL].prim.c));      /* so the 5 s limit applies, not the 120 s */

    C.obj[APPLE].prim.c[1] += 0.05;
    C.obj[BALL].prim.c[1] -= 0.25;
    int apple_gone = 0, apple_renamed = 0, saw_moving = 0, old_not_occluded = 0, new_renamed = 0;
    uint32_t new_id = 0;
    char new_name[WFS_NAME_LEN] = "";
    for (int f = 1; f <= AFTER; f++) {
        ch_step(&C, 0.0, 0.0);
        ch_note(&C, &RUN);
        const wfs_object_t *a = by_id(apple_id), *old = by_id(ball_id), *nw;
        double d;
        apple_gone += a == NULL;
        apple_renamed += a != NULL && strcmp(a->name, apple_name) != 0;
        saw_moving += f <= 3 && a != NULL && a->state == ST_MOVING;
        old_not_occluded += f <= LOST_FRAMES - 5 && (old == NULL || old->state != ST_OCCLUDED);
        nw = ch_scene_nearest(&C, BALL, &d);
        if (f == WFS_TRACK_CONFIRM_HITS - 1) {
            CHECK(d > WFS_TRACK_GATE_M);                     /* nothing yet at the new place */
        }
        if (f == WFS_TRACK_CONFIRM_HITS) {
            CHECK(d <= WFS_VERIFY_TOL_M && nw->id != ball_id);
            new_id = nw->id;
            memcpy(new_name, nw->name, sizeof new_name);
        }
        if (f > WFS_TRACK_CONFIRM_HITS) {
            new_renamed += nw->id != new_id || strcmp(nw->name, new_name) != 0;
        }
        if (f == LOST_FRAMES - 5) {                          /* still expected to be there */
            CHECK_EQ_INT((int)C.scene.n_objects, 4);
        }
    }
    /* inside the gate */
    const wfs_object_t *a = by_id(apple_id);
    CHECK_EQ_INT(apple_gone, 0);
    CHECK_EQ_INT(apple_renamed, 0);
    CHECK(saw_moving >= 1);
    CHECK(a != NULL && a->state == ST_RESTING && a->t_moved_ns > apple_moved0);
    CHECK(a != NULL && math3d_dist_v3(a->pose.p, C.obj[APPLE].prim.c) <= WFS_VERIFY_TOL_M);
    CHECK(ch_path_ok(&C, CH_BENCH, apple_name, apple_id));
    /* outside the gate */
    wfs_resolved_t r;
    CHECK_EQ_INT(old_not_occluded, 0);
    CHECK(by_id(ball_id) == NULL);  /* LOST: not in the scene, nor the tree */
    CHECK(resolve_path(&C.scene, "/world/bench/ball-bearing", NULL, &r) == ENOENT);
    CHECK(tracker_find_track(&C.tr, ball_id) != NULL);       /* the tracker keeps the LOST track */
    CHECK(tracker_find_track(&C.tr, ball_id)->state == ST_LOST);
    CHECK(new_id > gear_id && new_id > apple_id && new_id > ball_id);
    CHECK_STR_EQ(new_name, "ball-bearing.2");
    CHECK_EQ_INT(new_renamed, 0);
    CHECK(ch_path_ok(&C, CH_BENCH, new_name, new_id));
    CHECK_EQ_INT((int)C.scene.n_objects, 3);
    ch_check_rec(&C, &RUN, GEAR);                            /* the bystander noticed nothing */
    return UT_DONE();
}
