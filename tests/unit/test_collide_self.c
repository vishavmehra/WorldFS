// SOURCES: qnx/plan/collide.c qnx/plan/kin.c qnx/common/math3d.c
/* Self-collision with real frames from kin_compute_frames: the home pose and sampled ordinary
 * poses are clear, hand-built folded poses are not, and the generated pair table agrees with
 * the margin rule it was built from. */
#include <stdint.h>
#include <stdlib.h>

#include "ut.h"
#include "../../qnx/plan/collide.h"
#include "../../qnx/plan/arm_capsules.gen.h"
#include "math3d.h"

static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};

static uint64_t rng_state = 0x6A09E667F3BCC908ull;
static double rnd(double lo, double hi) {
    rng_state ^= rng_state >> 12; rng_state ^= rng_state << 25; rng_state ^= rng_state >> 27;
    uint64_t x = rng_state * 0x2545F4914F6CDD1Dull;
    return lo + (hi - lo) * ((double)(x >> 11) / 9007199254740992.0);
}

static void place_all(const wfs_pose_t f[WFS_KIN_NFRAMES], wfs_capsule_t c[WFS_ARM_NCAPSULES]) {
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        math3d_apply_pose(&f[WFS_ARM_CAPSULES[i].frame], WFS_ARM_CAPSULES[i].a, c[i].a);
        math3d_apply_pose(&f[WFS_ARM_CAPSULES[i].frame], WFS_ARM_CAPSULES[i].b, c[i].b);
        c[i].r = WFS_ARM_CAPSULES[i].r;
    }
}

static int capsule_index(int frame, int nth) {          /* nth capsule on a frame */
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        if (WFS_ARM_CAPSULES[i].frame == frame && nth-- == 0) {
            return i;
        }
    }
    return -1;
}

static void test_home(void) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(HOME, f);
    double d = 0.0;
    CHECK_EQ_INT(collide_check_self(f, &d), 0);
    CHECK(d > WFS_COLLISION_MARGIN_M);
    CHECK_EQ_INT(collide_check_arm(f, NULL, 0, &d), 0);
    CHECK(d > 1e8);                                    /* no obstacles: nothing to measure */
}

/* 20 poses from the central half of every joint's range, 20 within 0.6 rad of home. */
static void test_ordinary_poses_are_free(void) {
    int bad = 0;
    for (int k = 0; k < 40; k++) {
        double q[7];
        for (int j = 0; j < 7; j++) {
            double mid = 0.5 * (WFS_ARM_Q_MIN[j] + WFS_ARM_Q_MAX[j]);
            double half = 0.5 * (WFS_ARM_Q_MAX[j] - WFS_ARM_Q_MIN[j]);
            q[j] = k < 20 ? mid + 0.5 * half * rnd(-1, 1) : HOME[j] + rnd(-0.6, 0.6);
            q[j] = fmin(fmax(q[j], WFS_ARM_Q_MIN[j]), WFS_ARM_Q_MAX[j]);
        }
        wfs_pose_t f[WFS_KIN_NFRAMES];
        kin_compute_frames(q, f);
        if (collide_check_self(f, NULL) != 0 || collide_check_arm(f, NULL, 0, NULL) != 0) {
            bad++;
        }
    }
    CHECK_EQ_INT(bad, 0);
}

/* Elbow folded back and the shoulder leaning forward: the hand ends up beside link 1 and the
 * forearm lies across the base. Found by hand, listed here with the clearances it gives. */
static void test_folded_hand_is_blocked(void) {
    const double q[7] = {0, 1.7, 0, -3.0, 0, 1.0, 0};
    wfs_pose_t f[WFS_KIN_NFRAMES];
    wfs_capsule_t c[WFS_ARM_NCAPSULES];
    kin_compute_frames(q, f);
    place_all(f, c);
    double d = 0.0;
    CHECK_EQ_INT(collide_check_self(f, &d), -1);
    CHECK(d < 0.0);
    int hand = capsule_index(7, 1), link5 = capsule_index(5, 0), link1 = capsule_index(1, 0);
    int base = capsule_index(0, 0);
    CHECK(WFS_ARM_SELF_CHECK[hand][link1] == 1);
    CHECK(WFS_ARM_SELF_CHECK[base][link5] == 1);
    CHECK(collide_clear_capsule_capsule(&c[hand], &c[link1]) < 0.0);     /* hand into link 1 */
    CHECK(collide_clear_capsule_capsule(&c[base], &c[link5]) < 0.0);     /* forearm into base */
    /* collide_check_arm reports it as a self-collision, whatever obstacles are far away */
    wfs_obb_t far_box = {{{5, 5, 5}, {1, 0, 0, 0}}, {0.1, 0.1, 0.1}};
    CHECK_EQ_INT(collide_check_arm(f, NULL, 0, NULL), COLLIDE_SELF);
    CHECK_EQ_INT(collide_check_arm(f, &far_box, 1, &d), COLLIDE_SELF);
    CHECK(d > 1.0);                                    /* the obstacle distance is still exact */
    /* an obstacle in the margin takes precedence */
    wfs_obb_t on_link = {{{0, 0, 0}, {1, 0, 0, 0}}, {0.5, 0.5, 2.0}};
    on_link.pose.p[0] = c[hand].a[0];
    on_link.pose.p[1] = c[hand].a[1];
    on_link.pose.p[2] = c[hand].a[2];
    CHECK_EQ_INT(collide_check_arm(f, &on_link, 1, NULL), COLLIDE_BLOCKED);

    /* hand swung down below the base plane towards the base: link 0 against the hand */
    const double q2[7] = {0, 0.8, 0, -3.0, 0, 3.5, 0};
    kin_compute_frames(q2, f);
    place_all(f, c);
    CHECK_EQ_INT(collide_check_self(f, NULL), -1);
    CHECK(collide_clear_capsule_capsule(&c[base], &c[hand]) < 0.0);
    CHECK(f[WFS_ARM_NJOINTS + 1].p[2] < 0.0);          /* the tool is under the bench plane */
}

/* The generated table follows its stated rules, checked against kin_compute_frames at home. */
static void test_table_matches_its_rules(void) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    wfs_capsule_t c[WFS_ARM_NCAPSULES];
    kin_compute_frames(HOME, f);
    place_all(f, c);
    int checked = 0;
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        CHECK_EQ_INT(WFS_ARM_SELF_CHECK[i][i], 0);
        for (int j = 0; j < WFS_ARM_NCAPSULES; j++) {
            CHECK_EQ_INT(WFS_ARM_SELF_CHECK[i][j], WFS_ARM_SELF_CHECK[j][i]);
            if (i >= j) {
                continue;
            }
            int apart = abs(WFS_ARM_CAPSULES[i].frame - WFS_ARM_CAPSULES[j].frame) > 1;
            double gap = collide_clear_capsule_capsule(&c[i], &c[j]);
            if (WFS_ARM_SELF_CHECK[i][j]) {
                checked++;
                CHECK(apart);                          /* never neighbours */
                CHECK(gap > WFS_COLLISION_MARGIN_M);   /* clear at home */
            } else if (apart) {
                CHECK(gap <= WFS_COLLISION_MARGIN_M);  /* the only reason left to skip a pair */
            }
        }
    }
    CHECK(checked > 20);
}

int main(void) {
    test_home();
    test_ordinary_poses_are_free();
    test_folded_hand_is_blocked();
    test_table_matches_its_rules();
    return UT_DONE();
}
