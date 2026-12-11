// SOURCES: qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/sanitize.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/names.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c tests/synth/synth.c qnx/eyes/color.c
/* Chain test 3: the arm hides an object for N frames, N below and then above the tracker's lost
 * limit WFS_TRACK_LOST_S (5 s = 75 frames at WFS_CAM_FPS). The lost rules (tracker.h): an
 * unmatched confirmed track is OCCLUDED, "expected to still be there", until WFS_TRACK_LOST_S if
 * nothing explains the miss, or until WFS_TRACK_OCCL_MAX_S (120 s) if the view of it is blocked;
 * then LOST, which leaves the scene and the tree for good, and a thing that returns is a new
 * object with a new id.
 *
 * Two objects on the bench: gear.4, which the arm hides, and an apple, which is taken away and
 * brought back with nothing near it (not blocked). The arm is placed by lane L1's ik_solve_pose
 * with the tool 30 cm up on the sight line from the camera to the gear, pointing down; the setup
 * is checked in the picture (not one pixel of the gear changes the frame; the apple's do). The
 * arm appears and leaves in one frame: the tracker does not care how it got there.
 *   N = 60 (4 s): both are re-acquired with the same id and name.
 *   N = 90 (6 s): the hidden gear is still OCCLUDED and comes back with the same id; the apple went
 *     LOST after WFS_TRACK_LOST_S and comes back as a new object with a larger id. */
/* Test-side choices (not from a spec): the flat world (shelf and totes left out:
 * test_chain_warehouse.c shows why), the bracket and motor as their bounding boxes (the renderer
 * draws primitives, not meshes), the stub labeller (the truth object within WFS_VERIFY_TOL_M of a
 * blob names it; no model runs), the arm parked at CH_PARK (not the plant's HOME_Q:
 * chain_common.h says why), the position gate WFS_VERIFY_TOL_M and the size gate
 * WFS_CLEARANCE_M (the margin the referee keeps).
 * This test: the tool 30 cm up on the camera sight line; N = 60 and 90 frames, either side
 * of WFS_TRACK_LOST_S (5 s at 15 fps); a margin of 5 frames either side of the LOST edge. */
#include "../../qnx/plan/ik.h"
#include "chain_common.h"

#define GEAR4 11
#define APPLE 9
#define LOST_FRAMES ((int)(WFS_TRACK_LOST_S * WFS_CAM_FPS))   /* 75 */

static ch_t C;
static uint16_t KEEP[CH_NPIX];

static const wfs_object_t *by_id(uint32_t id) {
    for (uint32_t k = 0; k < C.scene.n_objects; k++) {
        if (C.scene.objects[k].id == id) {
            return &C.scene.objects[k];
        }
    }
    return NULL;
}

/* Pixels in which object idx changes the frame, with the arm where it is now. */
static int visible(int idx) {
    int was = C.obj[idx].present, n = 0;
    C.obj[idx].present = 1;
    ch_render(&C, 0.0, 0.0, 1);
    memcpy(KEEP, C.cur, sizeof KEEP);
    C.obj[idx].present = 0;
    ch_render(&C, 0.0, 0.0, 1);
    for (size_t i = 0; i < CH_NPIX; i++) {
        n += KEEP[i] != C.cur[i];
    }
    C.obj[idx].present = was;
    return n;
}

static void scenario(int n_hidden, int expect_lost) {
    double q_hide[WFS_ARM_NJOINTS], k;
    wfs_pose_t tool;
    ch_init(&C, CH_FLAT);
    for (int i = 0; i < C.nobj; i++) {
        C.obj[i].present = i == GEAR4 || i == APPLE;
    }
    for (int f = 0; f < 10; f++) {
        ch_step(&C, 0.0, 0.0);
    }
    CHECK_EQ_INT((int)C.scene.n_objects, 2);
    const wfs_object_t *g0 = ch_scene_nearest(&C, GEAR4, &k), *a0 = ch_scene_nearest(&C, APPLE, &k);
    const uint32_t gear_id = g0->id, apple_id = a0->id;
    char gear_name[WFS_NAME_LEN], apple_name[WFS_NAME_LEN];
    memcpy(gear_name, g0->name, sizeof gear_name);
    memcpy(apple_name, a0->name, sizeof apple_name);

    /* setup: the arm over the gear, on the camera's sight line to it */
    memset(&tool, 0, sizeof tool);
    k = (C.cam.p[2] - 0.30) / (C.cam.p[2] - C.obj[GEAR4].prim.c[2]);
    for (int a = 0; a < 2; a++) {
        tool.p[a] = C.cam.p[a] + k * (C.obj[GEAR4].prim.c[a] - C.cam.p[a]);
    }
    tool.p[2] = 0.30;
    tool.q[1] = 1.0;                                     /* 180 deg about x: the tool points down */
    CHECK_EQ_INT(ik_solve_pose(&tool, CH_PARK, q_hide, NULL), 0);
    CHECK(visible(GEAR4) > 0);                           /* in the open it is seen */
    ch_set_arm(&C, q_hide);
    CHECK_EQ_INT(visible(GEAR4), 0);                     /* under the arm it is not */
    CHECK(visible(APPLE) > 0);
    CHECK(ch_blocked(&C, C.obj[GEAR4].prim.c));
    CHECK(!ch_blocked(&C, C.obj[APPLE].prim.c));

    C.obj[APPLE].present = 0;
    int gear_not_occluded = 0, apple_not_occluded = 0, apple_late = 0;
    for (int f = 1; f <= n_hidden; f++) {
        ch_step(&C, 0.0, 0.0);
        const wfs_object_t *g = by_id(gear_id), *a = by_id(apple_id);
        gear_not_occluded += g == NULL || g->state != ST_OCCLUDED;
        apple_not_occluded += f <= LOST_FRAMES - 5 && (a == NULL || a->state != ST_OCCLUDED);
        apple_late += f >= LOST_FRAMES + 5 && a != NULL;
    }
    CHECK_EQ_INT(gear_not_occluded, 0);                  /* blocked view: 120 s, not 5 s */
    CHECK_EQ_INT(apple_not_occluded, 0);
    CHECK_EQ_INT(apple_late, 0);
    CHECK_EQ_INT((int)C.scene.n_objects, expect_lost ? 1 : 2);
    CHECK_EQ_INT(tracker_find_track(&C.tr, apple_id)->state == ST_LOST, expect_lost);

    ch_set_arm(&C, CH_PARK);
    C.obj[APPLE].present = 1;
    for (int f = 0; f < 10; f++) {
        ch_step(&C, 0.0, 0.0);
    }
    const wfs_object_t *g = by_id(gear_id), *a = ch_scene_nearest(&C, APPLE, &k);
    CHECK_EQ_INT((int)C.scene.n_objects, 2);
    CHECK(g != NULL && strcmp(g->name, gear_name) == 0 && g->state == ST_RESTING);
    CHECK(g != NULL && math3d_dist_v3(g->pose.p, C.obj[GEAR4].prim.c) <= WFS_VERIFY_TOL_M);
    CHECK(ch_path_ok(&C, CH_BENCH, gear_name, gear_id));
    CHECK(k <= WFS_VERIFY_TOL_M && a->state == ST_RESTING);
    if (expect_lost) {
        CHECK(a->id > apple_id && a->id > gear_id);      /* a new object; ids are never reused */
        CHECK(by_id(apple_id) == NULL);
        CHECK(strncmp(a->name, "apple", 5) == 0 && ch_path_ok(&C, CH_BENCH, a->name, a->id));
    } else {
        CHECK(a->id == apple_id && strcmp(a->name, apple_name) == 0);
        CHECK(ch_path_ok(&C, CH_BENCH, apple_name, apple_id));
    }
}

int main(void) {
    scenario(60, 0);
    scenario(90, 1);
    return UT_DONE();
}
