// SOURCES: qnx/ctrl/grip.c qnx/ctrl/law.c qnx/plan/kin.c qnx/common/math3d.c qnx/armdrv/limits.c
/* tests/unit/test_ctrl_grip.c -- the closing force wfs-ctrl uses for the held object: the fragile
 * force for a fragile object and for anything the scene cannot describe, the normal force
 * otherwise. Also the whole route in pure logic: scene flag -> grip_force_for_object ->
 * law_compute -> armdrv_limits_check, for both forces, in both modes. */
#include <string.h>

#include "../../qnx/armdrv/limits.h"
#include "../../qnx/ctrl/grip.h"
#include "../../qnx/ctrl/law.h"
#include "ut.h"

#define NORMAL   WFS_ARM_GRIP_FORCE_N
#define FRAGILE  WFS_ARM_GRIP_FORCE_FRAGILE_N

static wfs_scene_t scene;               /* 22 KB: static, not on the stack */

static void fresh_scene(void) {
    memset(&scene, 0, sizeof scene);
    scene.version = WFS_SCENE_VERSION;
    scene.n_objects = 3;
    for (uint32_t i = 0; i < 3; i++) scene.objects[i].id = 10 + i;
    scene.objects[0].fragile = 0;       /* id 10: sturdy  */
    scene.objects[1].fragile = 1;       /* id 11: fragile */
    scene.objects[2].fragile = 0;       /* id 12: sturdy  */
}

static void test_flag_chooses_the_force(void) {
    CHECK(FRAGILE < NORMAL);                                    /* the two really differ */
    fresh_scene();
    CHECK_NEAR(grip_force_for_object(&scene, 10), NORMAL, 0.0);
    CHECK_NEAR(grip_force_for_object(&scene, 11), FRAGILE, 0.0);
    CHECK_NEAR(grip_force_for_object(&scene, 12), NORMAL, 0.0);
    scene.objects[1].fragile = 0;                               /* the flag, not the position */
    scene.objects[2].fragile = 1;
    CHECK_NEAR(grip_force_for_object(&scene, 11), NORMAL, 0.0);
    CHECK_NEAR(grip_force_for_object(&scene, 12), FRAGILE, 0.0);
    scene.objects[0].fragile = 2;                               /* any non-zero flag is fragile */
    scene.objects[1].fragile = 255;
    CHECK_NEAR(grip_force_for_object(&scene, 10), FRAGILE, 0.0);
    CHECK_NEAR(grip_force_for_object(&scene, 11), FRAGILE, 0.0);
}

/* A scene that cannot say gets the fragile force, never the normal one. */
static void test_unknown_is_fragile(void) {
    fresh_scene();
    CHECK_NEAR(grip_force_for_object(&scene, 99), FRAGILE, 0.0);        /* no such object */
    CHECK_NEAR(grip_force_for_object(&scene, 0), FRAGILE, 0.0);         /* id 0: none */
    CHECK_NEAR(grip_force_for_object(NULL, 10), FRAGILE, 0.0);          /* no scene */
    scene.n_objects = 4;                         /* an empty slot (id 0) in the count: still none */
    scene.objects[3].id = 0;
    scene.objects[3].fragile = 0;
    CHECK_NEAR(grip_force_for_object(&scene, 0), FRAGILE, 0.0);
    fresh_scene();
    scene.version = WFS_SCENE_VERSION + 1;                              /* another layout */
    CHECK_NEAR(grip_force_for_object(&scene, 10), FRAGILE, 0.0);
    scene.version = 0;
    CHECK_NEAR(grip_force_for_object(&scene, 10), FRAGILE, 0.0);

    fresh_scene();
    scene.n_objects = 0;                                                /* an empty scene */
    CHECK_NEAR(grip_force_for_object(&scene, 10), FRAGILE, 0.0);
    /* Entries past n_objects are stale data and are not read. */
    fresh_scene();
    scene.n_objects = 2;
    CHECK_NEAR(grip_force_for_object(&scene, 12), FRAGILE, 0.0);        /* sturdy, but past n */
    CHECK_NEAR(grip_force_for_object(&scene, 10), NORMAL, 0.0);
    /* A corrupt count does not walk off the array and does not trust the scene. */
    fresh_scene();
    scene.n_objects = WFS_MAX_OBJECTS + 1;
    CHECK_NEAR(grip_force_for_object(&scene, 10), FRAGILE, 0.0);
    scene.n_objects = 0xFFFFFFFFu;
    CHECK_NEAR(grip_force_for_object(&scene, 10), FRAGILE, 0.0);
    /* The last legal slot is read. */
    fresh_scene();
    scene.n_objects = WFS_MAX_OBJECTS;
    scene.objects[WFS_MAX_OBJECTS - 1].id = 777;
    CHECK_NEAR(grip_force_for_object(&scene, 777), NORMAL, 0.0);
    scene.objects[WFS_MAX_OBJECTS - 1].fragile = 1;
    CHECK_NEAR(grip_force_for_object(&scene, 777), FRAGILE, 0.0);
}

static wfs_arm_state_t state_mid(void) {
    wfs_arm_state_t s;
    memset(&s, 0, sizeof s);
    wfs_hdr_init(&s.hdr, WFS_MSG_ARM_STATE, 0);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) s.q[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
    s.grip_m = 0.04;
    return s;
}

/* The route to the motors: the force chosen from the scene is the force in the command that the
 * driver accepts, in both modes, for a fragile and for a sturdy object. */
static void test_route_to_the_command(void) {
    fresh_scene();
    wfs_arm_state_t s = state_mid();
    wfs_traj_sample_t t;
    memset(&t, 0, sizeof t);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) t.q[i] = s.q[i];
    t.grip_m = 0.04;
    const uint32_t ids[2] = {10, 11};
    const double want[2] = {NORMAL, FRAGILE};
    for (uint32_t mode = 0; mode < 2; mode++) {
        for (int k = 0; k < 2; k++) {
            armdrv_limits_t lim;
            wfs_arm_cmd_t c;
            armdrv_limits_init(&lim);
            double force = grip_force_for_object(&scene, ids[k]);
            CHECK_EQ_INT(law_compute(&s, &t, mode, 1, NULL, NULL, force, &c), 0);
            CHECK_NEAR(c.grip_force_n, want[k], 0.0);
            CHECK_EQ_INT(armdrv_limits_check(&lim, &c, &s), ARMDRV_LIM_OK);
        }
    }
}

int main(void) {
    test_flag_chooses_the_force();
    test_unknown_is_fragile();
    test_route_to_the_command();
    return UT_DONE();
}
