// SOURCES: qnx/scene/weigh_feed.c qnx/plan/kin.c qnx/common/math3d.c
/* tests/unit/test_scene_weigh_feed.c -- the carry that feeds weigh_estimate() (P1-10; weigh_feed.h).
 *
 * The torques come from kin_compute_gravity() with the payload at the tool point, the model
 * weigh.c inverts, so what is checked here is the feed: which samples are kept, when a mass is
 * handed back and when it is not. The estimate itself is test_plan_weigh.c; the model against
 * MuJoCo is tests/py/test_weigh_mujoco.py. */
#include <math.h>
#include <string.h>

#include "../../qnx/scene/weigh_feed.h"
#include "../../qnx/plan/kin.h"
#include "ut.h"

#define NJ WFS_ARM_NJOINTS
#define GRASP(id)   (WFS_HOLD_HELD_BIT | (id))
#define RELEASE(id) (id)

static const double POSE[5][NJ] = {
    {0.0, 0.5, 0.0, -1.5, 0.0, 1.5, 0.0},
    {0.3, 0.8, 0.0, -1.0, 0.1, 1.8, 0.2},
    {-0.4, 0.3, 0.2, -2.0, 0.0, 1.6, -0.3},
    {0.1, -0.5, 0.0, -2.0, 0.0, 1.5, 0.0},
    {0.0, 0.0, 0.0, -1.57079, 0.0, 1.57079, -0.7853},
};

static weigh_feed_t F;

static double tool_z(const double q[NJ]) {
    wfs_pose_t t;
    kin_compute_tool(q, &t);
    return t.p[2];
}

static double lowest_z(void) {
    double z = tool_z(POSE[0]);
    for (int i = 1; i < 5; i++) {
        z = fmin(z, tool_z(POSE[i]));
    }
    return z;
}

/* The k-th sample: pose k % 5, joint speed qd_rad_s on every joint, the payload m_kg. */
static weigh_sample_t sample(int k, double m_kg, double qd_rad_s) {
    weigh_sample_t s;
    double tau[NJ];
    kin_compute_gravity(POSE[k % 5], m_kg, NULL, tau);
    for (int i = 0; i < NJ; i++) {
        s.q[i] = POSE[k % 5][i];
        s.qd[i] = qd_rad_s;
        s.tau[i] = tau[i];
    }
    return s;
}

/* A carry of n samples of an m_kg object that started LIFT_M or more below every pose. */
static void carry(uint32_t id, int n, double m_kg, double qd_rad_s) {
    weigh_feed_init(&F);
    double z0 = lowest_z() - 0.10;
    CHECK_EQ_INT(weigh_feed_hold(&F, GRASP(id), &z0, NULL, NULL), 0);
    for (int k = 0; k < n; k++) {
        weigh_sample_t s = sample(k, m_kg, qd_rad_s);
        CHECK_EQ_INT(weigh_feed_add(&F, &s, tool_z(s.q)), k < WFS_WEIGH_FEED_MAX);
    }
}

static void test_a_carry_is_weighed(void) {
    uint32_t id = 0;
    double kg = -1.0;
    carry(7, 10, 1.25, 0.0);
    CHECK_EQ_INT((long long)F.n, 10);
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(7), NULL, &id, &kg), 1);
    CHECK_EQ_INT(id, 7);
    CHECK_NEAR(kg, 1.25, 1e-9);
    CHECK_EQ_INT((long long)F.n, 0);                   /* the carry is over */
    CHECK_EQ_INT(F.obj_id, 0);
    /* The same feed answers again for the next object: nothing is left over. */
    carry(9, 8, 0.4, 0.001);
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(9), NULL, &id, &kg), 1);
    CHECK_EQ_INT(id, 9);
    CHECK_NEAR(kg, 0.4, 1e-9);
}

static void test_samples_on_the_table_do_not_count(void) {
    uint32_t id = 0;
    double kg = -1.0;
    weigh_feed_init(&F);
    double z0 = lowest_z();                            /* grasped at the height of the poses */
    CHECK_EQ_INT(weigh_feed_hold(&F, GRASP(3), &z0, NULL, NULL), 0);
    for (int k = 0; k < 10; k++) {
        weigh_sample_t s = sample(k, 0.0, 0.0);        /* the table carries it: no weight in tau */
        CHECK_EQ_INT(weigh_feed_add(&F, &s, tool_z(s.q)), tool_z(s.q) >= z0 + WFS_WEIGH_FEED_LIFT_M);
    }
    /* Whatever was kept (the higher poses), a release with too few or weak samples hands back
     * nothing wrong: the object was empty-handed in these, so no mass above zero is accepted. */
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(3), NULL, &id, &kg), 0);
    CHECK_NEAR(kg, -1.0, 0.0);                         /* untouched */
}

static void test_just_the_lift_height(void) {
    weigh_sample_t s = sample(0, 1.0, 0.0);
    double z = tool_z(s.q);
    weigh_feed_init(&F);
    double z0 = z - WFS_WEIGH_FEED_LIFT_M;
    CHECK_EQ_INT(weigh_feed_hold(&F, GRASP(1), &z0, NULL, NULL), 0);
    CHECK_EQ_INT(weigh_feed_add(&F, &s, z - 1e-6), 0);                 /* a hair too low */
    CHECK_EQ_INT(weigh_feed_add(&F, &s, z + 1e-6), 1);
    CHECK_EQ_INT(weigh_feed_add(&F, &s, NAN), 0);
    CHECK_EQ_INT(weigh_feed_add(&F, &s, INFINITY), 0);
}

static void test_moving_samples_are_left_to_the_estimate(void) {
    uint32_t id = 0;
    double kg = -1.0;
    carry(5, 12, 0.8, 0.5);                            /* all moving: kept, then skipped by weigh.c */
    CHECK_EQ_INT((long long)F.n, 12);
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(5), NULL, &id, &kg), 0);
    CHECK_NEAR(kg, -1.0, 0.0);
    /* Four still samples among many moving ones is still too few (WFS_WEIGH_MIN_SAMPLES is 5). */
    weigh_feed_init(&F);
    double z0 = lowest_z() - 0.1;
    CHECK_EQ_INT(weigh_feed_hold(&F, GRASP(5), &z0, NULL, NULL), 0);
    for (int k = 0; k < 20; k++) {
        weigh_sample_t s = sample(k, 0.8, k < 4 ? 0.0 : 0.5);
        weigh_feed_add(&F, &s, tool_z(s.q));
    }
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(5), NULL, &id, &kg), 0);
    /* Five still ones are enough. */
    weigh_feed_init(&F);
    CHECK_EQ_INT(weigh_feed_hold(&F, GRASP(5), &z0, NULL, NULL), 0);
    for (int k = 0; k < 20; k++) {
        weigh_sample_t s = sample(k, 0.8, k < 5 ? 0.0 : 0.5);
        weigh_feed_add(&F, &s, tool_z(s.q));
    }
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(5), NULL, &id, &kg), 1);
    CHECK_NEAR(kg, 0.8, 1e-9);
}

static void test_too_few_or_too_noisy_is_not_a_measurement(void) {
    uint32_t id = 0;
    double kg = -1.0;
    carry(2, WFS_WEIGH_MIN_SAMPLES - 1, 1.0, 0.0);
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(2), NULL, &id, &kg), 0);
    carry(2, 12, 1.0, 0.0);                            /* now a scatter far above the limit */
    for (size_t k = 0; k < F.n; k++) {
        F.s[k].tau[1] += (k % 2) ? 6.0 : -6.0;
        F.s[k].tau[3] += (k % 3) ? 4.0 : -8.0;
    }
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(2), NULL, &id, &kg), 0);
    CHECK_NEAR(kg, -1.0, 0.0);
    carry(2, 12, 0.0, 0.0);                            /* an empty hand is not a measurement */
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(2), NULL, &id, &kg), 0);
}

static void test_the_carry_belongs_to_one_object(void) {
    uint32_t id = 0;
    double kg = -1.0;
    carry(4, 10, 1.0, 0.0);
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(8), NULL, &id, &kg), 0);   /* another object let go */
    CHECK_EQ_INT(F.obj_id, 0);                                          /* and the carry is dropped */
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(4), NULL, &id, &kg), 0);   /* nothing to estimate now */
    /* A new grasp forgets an unfinished carry. */
    carry(4, 10, 1.0, 0.0);
    double z0 = lowest_z() - 0.1;
    CHECK_EQ_INT(weigh_feed_hold(&F, GRASP(6), &z0, NULL, NULL), 0);
    CHECK_EQ_INT((long long)F.n, 0);
    CHECK_EQ_INT(F.obj_id, 6);
    /* Samples with no carry in progress, or with no known grasp height, go nowhere. */
    weigh_sample_t s = sample(0, 1.0, 0.0);
    weigh_feed_init(&F);
    CHECK_EQ_INT(weigh_feed_add(&F, &s, 5.0), 0);
    CHECK_EQ_INT(weigh_feed_hold(&F, GRASP(6), NULL, NULL, NULL), 0);   /* the arm pose was unknown */
    CHECK_EQ_INT(weigh_feed_add(&F, &s, 5.0), 0);
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(6), NULL, &id, &kg), 0);
    CHECK_EQ_INT(weigh_feed_add(NULL, &s, 5.0), 0);
    CHECK_EQ_INT(weigh_feed_hold(NULL, RELEASE(6), NULL, &id, &kg), 0);
}

static void test_the_sample_buffer_is_bounded(void) {
    uint32_t id = 0;
    double kg = -1.0;
    carry(1, 3 * WFS_WEIGH_FEED_MAX, 0.9, 0.0);        /* carry() checks each add's answer */
    CHECK_EQ_INT((long long)F.n, WFS_WEIGH_FEED_MAX);
    CHECK_EQ_INT(weigh_feed_hold(&F, RELEASE(1), NULL, &id, &kg), 1);
    CHECK_NEAR(kg, 0.9, 1e-9);
}

static void test_the_mirror_read(void) {
    weigh_sample_t s;
    static wfs_safety_status_t mirror;
#ifndef WFS_SAFETY_STATUS_HAS_DYN
    /* The mirror of this build of wfs-safety has no torque: the feed collects nothing, and the
     * scene never writes a measured mass (see PROTECTED-weigh-mirror.patch). */
    CHECK_EQ_INT(weigh_feed_read(&mirror, 1, &s), -1);
    CHECK_EQ_INT(weigh_feed_read(NULL, 1, &s), -1);
#else
    double q[NJ], qd[NJ], tau[NJ];
    for (int i = 0; i < NJ; i++) {
        q[i] = 0.1 * i;
        qd[i] = 0.001 * i;
        tau[i] = 1.5 * i;
    }
    CHECK_EQ_INT(weigh_feed_read(&mirror, 1000, &s), -1);              /* never written */
    wfs_safety_dyn_store(&mirror, q, qd, tau, 900);
    CHECK_EQ_INT(weigh_feed_read(&mirror, 1000, &s), 0);
    for (int i = 0; i < NJ; i++) {
        CHECK_NEAR(s.q[i], q[i], 0.0);
        CHECK_NEAR(s.qd[i], qd[i], 0.0);
        CHECK_NEAR(s.tau[i], tau[i], 0.0);
    }
    CHECK_EQ_INT(weigh_feed_read(&mirror, 900 + WFS_WEIGH_FEED_AGE_NS + 1, &s), -1);   /* stale */
    CHECK_EQ_INT(weigh_feed_read(NULL, 1000, &s), -1);
    CHECK_EQ_INT(weigh_feed_read(&mirror, 1000, NULL), -1);
#endif
}

int main(void) {
    test_a_carry_is_weighed();
    test_samples_on_the_table_do_not_count();
    test_just_the_lift_height();
    test_moving_samples_are_left_to_the_estimate();
    test_too_few_or_too_noisy_is_not_a_measurement();
    test_the_carry_belongs_to_one_object();
    test_the_sample_buffer_is_bounded();
    test_the_mirror_read();
    return UT_DONE();
}
