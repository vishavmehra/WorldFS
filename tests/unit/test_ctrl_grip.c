// SOURCES: qnx/ctrl/grip.c qnx/ctrl/law.c qnx/plan/kin.c qnx/common/math3d.c qnx/armdrv/limits.c
/* tests/unit/test_ctrl_grip.c -- what wfs-ctrl takes from the scene about the held object.
 * Force: the fragile force for a fragile object and for anything the scene cannot describe, the
 * normal force otherwise; the whole route scene flag -> grip_force_for_object -> law_compute ->
 * armdrv_limits_check, for both forces, in both modes.
 * Payload: mass and centre of mass in the tool frame of the grasp, and a refusal (never a guess)
 * for anything unknown, with the boundary of each refusal tried on both sides. */
#include <errno.h>
#include <string.h>

#include "../../qnx/armdrv/limits.h"
#include "../../qnx/ctrl/grip.h"
#include "../../qnx/ctrl/law.h"
#include "../../qnx/plan/kin.h"
#include "math3d.h"
#include "ut.h"

#define PI 3.14159265358979323846   /* c11 has no M_PI */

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

/* ---- payload ------------------------------------------------------------------------------ */

/* Tool pose of a top-down grasp: z points down (a half turn about x), then yawed about z. */
static wfs_pose_t tool_pose(double x, double y, double z, double yaw) {
    wfs_pose_t t;
    double ax[3] = {1, 0, 0}, az[3] = {0, 0, 1}, qx[4], qz[4];
    math3d_make_quat(ax, PI, qx);
    math3d_make_quat(az, yaw, qz);
    math3d_mul_quat(qz, qx, t.q);
    math3d_set_v3(t.p, x, y, z);
    return t;
}

static void fresh_payload_scene(void) {
    fresh_scene();
    for (uint32_t i = 0; i < 3; i++) {
        scene.objects[i].mass_kg = 0.5 * (i + 1);                  /* 0.5, 1.0, 1.5 kg */
        scene.objects[i].pose.q[0] = 1.0;
        math3d_set_v3(scene.objects[i].pose.p, 0.40 + 0.02, 0.10 - 0.01, 0.30 - 0.03);
    }
}

static void test_payload_mass_and_centre(void) {
    law_payload_t p;
    fresh_payload_scene();
    /* No yaw: tool x is bench x, tool y and z are bench -y and -z (a half turn about x). The
     * object's centre is d = (0.02, -0.01, -0.03) from the tool point in the bench frame. */
    wfs_pose_t g = tool_pose(0.40, 0.10, 0.30, 0.0);
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &g, &p), 0);
    CHECK_NEAR(p.mass_kg, 1.0, 0.0);
    CHECK_NEAR(p.com_tool[0], 0.02, 1e-12);
    CHECK_NEAR(p.com_tool[1], 0.01, 1e-12);
    CHECK_NEAR(p.com_tool[2], 0.03, 1e-12);
    CHECK_EQ_INT(grip_payload_for_object(&scene, 10, &g, &p), 0);   /* the mass is the object's */
    CHECK_NEAR(p.mass_kg, 0.5, 0.0);
    CHECK_EQ_INT(grip_payload_for_object(&scene, 12, &g, &p), 0);
    CHECK_NEAR(p.mass_kg, 1.5, 0.0);

    /* Yawed a quarter turn: tool x = bench y, tool y = bench x, tool z = bench -z, so the same
     * bench offset reads (d_y, d_x, -d_z) = (-0.01, 0.02, 0.03) in the tool frame. */
    g = tool_pose(0.40, 0.10, 0.30, 0.5 * PI);
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &g, &p), 0);
    CHECK_NEAR(p.com_tool[0], -0.01, 1e-12);
    CHECK_NEAR(p.com_tool[1], 0.02, 1e-12);
    CHECK_NEAR(p.com_tool[2], 0.03, 1e-12);

    /* The tool point at the object's centre: no offset. */
    g = tool_pose(0.42, 0.09, 0.27, 0.3);
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &g, &p), 0);
    for (int i = 0; i < 3; i++) CHECK_NEAR(p.com_tool[i], 0.0, 1e-12);

    /* The body of the offset: the torque the controller feeds forward is the model's gravity
     * torque for exactly this mass at exactly this point. */
    g = tool_pose(0.40, 0.10, 0.30, 0.0);
    CHECK_EQ_INT(grip_payload_for_object(&scene, 12, &g, &p), 0);
    wfs_arm_state_t st;
    wfs_traj_sample_t t;
    memset(&st, 0, sizeof st);
    memset(&t, 0, sizeof t);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        st.q[i] = t.q[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
    }
    t.grip_m = 0.04;
    wfs_arm_cmd_t c;
    double want[WFS_ARM_NJOINTS];
    CHECK_EQ_INT(law_compute(&st, &t, WFS_ARM_MODE_TORQUE, 1, NULL, &p, WFS_ARM_GRIP_FORCE_N, &c),
                 0);
    kin_compute_gravity(st.q, 1.5, p.com_tool, want);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) CHECK_NEAR(c.val[i], want[i], 1e-12);
}

#define POISON(p) memset(&(p), 0x5a, sizeof(p))

/* Everything the scene cannot say is refused with ENOENT and leaves no payload behind. */
static void test_payload_unknown_is_refused(void) {
    law_payload_t p;
    wfs_pose_t g = tool_pose(0.40, 0.10, 0.30, 0.0);
    fresh_payload_scene();
    POISON(p);
    CHECK_EQ_INT(grip_payload_for_object(&scene, 99, &g, &p), ENOENT);        /* no such object */
    CHECK_NEAR(p.mass_kg, 0.0, 0.0);
    for (int i = 0; i < 3; i++) CHECK_NEAR(p.com_tool[i], 0.0, 0.0);
    CHECK_EQ_INT(grip_payload_for_object(&scene, 0, &g, &p), ENOENT);         /* id 0: none */
    CHECK_EQ_INT(grip_payload_for_object(NULL, 10, &g, &p), ENOENT);          /* no scene */
    scene.version = WFS_SCENE_VERSION + 1;
    CHECK_EQ_INT(grip_payload_for_object(&scene, 10, &g, &p), ENOENT);        /* another layout */
    fresh_payload_scene();
    scene.n_objects = 2;                                                       /* past the count */
    CHECK_EQ_INT(grip_payload_for_object(&scene, 12, &g, &p), ENOENT);
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &g, &p), 0);
    scene.n_objects = WFS_MAX_OBJECTS + 1;                                     /* corrupt count */
    CHECK_EQ_INT(grip_payload_for_object(&scene, 10, &g, &p), ENOENT);
    scene.n_objects = 0;
    CHECK_EQ_INT(grip_payload_for_object(&scene, 10, &g, &p), ENOENT);
}

/* Data that is there but cannot be used: EINVAL, boundaries on both sides. */
static void test_payload_bad_data_is_refused(void) {
    law_payload_t p;
    wfs_pose_t g = tool_pose(0.40, 0.10, 0.30, 0.0);
    fresh_payload_scene();
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &g, NULL), EINVAL);      /* no output */
    POISON(p);
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, NULL, &p), EINVAL);      /* no grasp */
    CHECK_NEAR(p.mass_kg, 0.0, 0.0);

    /* the mass: finite, above 0, up to the arm's payload */
    wfs_object_t *o = &scene.objects[1];
    const double bad_mass[] = {NAN, INFINITY, -INFINITY, 0.0, -0.1, -1e-12,
                               WFS_ARM_PAYLOAD_KG * (1.0 + 1e-9), 100.0};
    for (size_t i = 0; i < sizeof bad_mass / sizeof bad_mass[0]; i++) {
        o->mass_kg = bad_mass[i];
        POISON(p);
        CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &g, &p), EINVAL);
        CHECK_NEAR(p.mass_kg, 0.0, 0.0);
    }
    o->mass_kg = WFS_ARM_PAYLOAD_KG;                                   /* the limit itself */
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &g, &p), 0);
    o->mass_kg = 1e-6;                                                         /* very light */
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &g, &p), 0);
    o->mass_kg = 1.0;

    /* the grasp pose: finite numbers and a unit quaternion */
    wfs_pose_t bad = g;
    bad.p[1] = NAN;
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &bad, &p), EINVAL);
    bad = g;
    bad.q[2] = INFINITY;
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &bad, &p), EINVAL);
    bad = g;
    memset(bad.q, 0, sizeof bad.q);                                            /* zero rotation */
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &bad, &p), EINVAL);
    bad = g;
    for (int i = 0; i < 4; i++) bad.q[i] *= 1.001;                             /* not unit */
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &bad, &p), EINVAL);
    for (int i = 0; i < 4; i++) bad.q[i] = g.q[i] * (1.0 + 1e-9);              /* unit to 1e-9 */
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &bad, &p), 0);

    /* the object's pose: finite */
    o->pose.p[2] = NAN;
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &g, &p), EINVAL);
    o->pose.p[2] = 0.27;

    /* the centre is within WFS_OBJ_MAX_M of the tool point, or the grasp and the scene disagree */
    o->pose.p[0] = 0.40 + WFS_OBJ_MAX_M - 1e-6;
    o->pose.p[1] = 0.10;
    o->pose.p[2] = 0.30;
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &g, &p), 0);
    o->pose.p[0] = 0.40 + WFS_OBJ_MAX_M + 1e-6;
    POISON(p);
    CHECK_EQ_INT(grip_payload_for_object(&scene, 11, &g, &p), EINVAL);
    CHECK_NEAR(p.mass_kg, 0.0, 0.0);
    for (int i = 0; i < 3; i++) CHECK_NEAR(p.com_tool[i], 0.0, 0.0);
}

int main(void) {
    test_flag_chooses_the_force();
    test_unknown_is_fragile();
    test_route_to_the_command();
    test_payload_mass_and_centre();
    test_payload_unknown_is_refused();
    test_payload_bad_data_is_refused();
    return UT_DONE();
}
