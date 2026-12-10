// SOURCES: qnx/plan/grasp.c qnx/plan/grasp_score.c
/* The grasp-quality scorer (P1-21). The golden probabilities come from the Python reference
 * (host/coproc/grasp_fit.py features() and the weights of grasp_model.gen.h), computed on the
 * same inputs, so the C scorer and the trainer cannot drift apart. tests/py/test_grasp_learn.py
 * repeats the comparison on 200 held-out rollouts. */
#include "ut.h"
#include "../../qnx/plan/grasp_score.h"
#include "math3d.h"

#define PI 3.14159265358979323846

static wfs_graspq_in_t in_of(uint32_t shape, double s0, double s2, double mass, double fill,
                             double force, double sd, double width, double margin, double depth,
                             double skew) {
    wfs_graspq_in_t in = {0};
    in.shape = shape;
    in.size[0] = s0;
    in.size[1] = s0;
    in.size[2] = s2;
    in.mass_kg = mass;
    in.fill = fill;
    in.force_n = force;
    in.pos_sd_m = sd;
    in.width_m = width;
    in.margin_m = margin;
    in.depth_m = depth;
    in.skew = skew;
    return in;
}

static void test_features(void) {
    /* A solid cylinder r 0.03, h 0.04 holding 0.31 kg at 20 N, pinched at mid height. Each number
     * is worked by hand: width 0.06 / 0.08, margin 0.015 / 0.04 (min(0.055, 0.02) is the
     * planner's; here it is given), depth 0.02 / 0.04, the pad (+-8.5 mm) lies wholly on the
     * object, load 0.31 g / (2 x 20) = 0.0760275, ln(1 + load) = 0.0732760. */
    wfs_graspq_in_t in = in_of(SHAPE_CYLINDER, 0.030, 0.040, 0.31, 1.0, 20.0, 0.004, 0.060, 0.020,
                               0.020, 0.0);
    double f[WFS_GRASPQ_NFEAT];
    CHECK_EQ_INT(graspq_features(&in, f), 0);
    CHECK_NEAR(f[0], 1.0, 0);
    CHECK_NEAR(f[1], 0.0, 0);                 /* is_box */
    CHECK_NEAR(f[2], 1.0, 0);                 /* is_cylinder */
    CHECK_NEAR(f[3], 0.75, 1e-12);            /* width / grip max */
    CHECK_NEAR(f[4], 0.5, 1e-12);             /* margin / 0.04 */
    CHECK_NEAR(f[5], 0.5, 1e-12);             /* depth / height */
    CHECK_NEAR(f[6], 0.0, 1e-12);             /* off the middle, squared */
    CHECK_NEAR(f[7], 1.0, 1e-12);             /* pad overlap */
    CHECK_NEAR(f[8], log1p(0.31 * 9.81 / 40.0), 1e-12);
    CHECK_NEAR(f[9], 1.0, 0);                 /* fill */
    CHECK_NEAR(f[10], 0.0, 1e-12);            /* hollow x width */
    CHECK_NEAR(f[11], 0.040 / 0.060 / 6.0, 1e-12);
    CHECK_NEAR(f[13], 0.4, 1e-12);            /* position sd / 10 mm */
    CHECK_NEAR(f[15], 1.0, 1e-12);            /* force / 20 N */
}

static void test_pad_overlap(void) {
    double f[WFS_GRASPQ_NFEAT];
    /* A 0.02 m tall box pinched at 0.004 m below its top: the pad reaches 0.0085 above the top
     * and 0.0085 below the pinch point, so 0.004 + 0.0085 = 0.0125 of its 0.017 is on the object. */
    wfs_graspq_in_t in = in_of(SHAPE_BOX, 0.03, 0.02, 0.1, 1.0, 20.0, 0.0, 0.05, 0.03, 0.004, 0.0);
    CHECK_EQ_INT(graspq_features(&in, f), 0);
    CHECK_NEAR(f[7], 0.0125 / 0.017, 1e-12);
    /* A deeper pinch of the same box: 0.017 on the object at depth 0.01 (0.0015 .. 0.0185). */
    in.depth_m = 0.010;
    CHECK_EQ_INT(graspq_features(&in, f), 0);
    CHECK_NEAR(f[7], 1.0, 1e-12);
    /* A sphere is as tall as it is wide: r 0.02 gives h 0.04, so depth 0.02 is its middle. */
    in = in_of(SHAPE_SPHERE, 0.02, 0.02, 0.1, 1.0, 20.0, 0.0, 0.04, 0.035, 0.02, 0.0);
    CHECK_EQ_INT(graspq_features(&in, f), 0);
    CHECK_NEAR(f[5], 0.5, 1e-12);
    CHECK_NEAR(f[16], 0.5, 1e-12);            /* the sphere-only depth term */
}

static void test_clamps_and_refusals(void) {
    double f[WFS_GRASPQ_NFEAT];
    /* Inputs beyond the labels are cut to their edge: a 100 kg load, a 1 m position error and a
     * fill of 0 give the same features as the edge values. */
    wfs_graspq_in_t a = in_of(SHAPE_BOX, 0.03, 0.05, 100.0, 0.0, 20.0, 1.0, 0.05, 0.03, 0.02, 0.0);
    wfs_graspq_in_t b = in_of(SHAPE_BOX, 0.03, 0.05, 20.0, WFS_GRASPQ_FILL_MIN, 20.0,
                              WFS_GRASPQ_SIGMA_MAX_M, 0.05, 0.03, 0.02, 0.0);
    double fb[WFS_GRASPQ_NFEAT];
    CHECK_EQ_INT(graspq_features(&a, f), 0);
    CHECK_EQ_INT(graspq_features(&b, fb), 0);
    CHECK_NEAR(f[8], log1p(WFS_GRASPQ_LOAD_MAX), 1e-12);
    CHECK_NEAR(f[9], WFS_GRASPQ_FILL_MIN, 1e-12);
    CHECK_NEAR(f[13], 1.0, 1e-12);
    CHECK_NEAR(graspq_prob_in(&a), graspq_prob_in(&b), 1e-12);   /* so the answers are equal too */
    /* Refused: each of these is -1 and NAN. */
    wfs_graspq_in_t bad[8];
    for (int i = 0; i < 8; i++) {
        bad[i] = b;
    }
    bad[0].shape = 3;
    bad[1].size[0] = 0.0;
    bad[2].width_m = -0.01;
    bad[3].depth_m = NAN;
    bad[4].force_n = 0.0;
    bad[5].mass_kg = INFINITY;
    bad[6].fill = NAN;
    bad[7].skew = NAN;
    for (int i = 0; i < 8; i++) {
        CHECK_EQ_INT(graspq_features(&bad[i], f), -1);
        CHECK(isnan(graspq_prob_in(&bad[i])));
    }
    CHECK_EQ_INT(graspq_features(NULL, f), -1);
    CHECK_EQ_INT(graspq_features(&b, NULL), -1);
    CHECK(isnan(graspq_prob_in(NULL)));
}

static void test_golden(void) {
    /* Probabilities from the Python reference for the same inputs, every field as given there. */
    struct { wfs_graspq_in_t in; double p; } c[] = {
        {in_of(SHAPE_CYLINDER, 0.030, 0.040, 0.31, 1.0, 20, 0.004, 0.060, 0.020, 0.020, 0.0),
         0.974664455461126},
        {in_of(SHAPE_CYLINDER, 0.030, 0.040, 3.0, 1.0, 8, 0.004, 0.060, 0.020, 0.020, 0.0),
         0.768450569718438},
        {in_of(SHAPE_BOX, 0.050, 0.060, 0.2, 1.0, 20, 0.004, 0.050, 0.015, 0.030, 0.0),
         0.975052966133444},
        {in_of(SHAPE_BOX, 0.050, 0.060, 0.2, 1.0, 20, 0.004, 0.050, 0.015, 0.030, 1.0),
         0.299122293905393},
        {in_of(SHAPE_CYLINDER, 0.030, 0.080, 0.2, 0.45, 20, 0.005, 0.060, 0.020, 0.015, 0.0),
         0.0310985114723974},
        {in_of(SHAPE_CYLINDER, 0.030, 0.080, 0.2, 0.45, 20, 0.005, 0.060, 0.020, 0.065, 0.0),
         0.218857590838207},
        {in_of(SHAPE_SPHERE, 0.020, 0.020, 0.1, 1.0, 20, 0.004, 0.040, 0.0375, 0.020, 0.0),
         0.962112872518993},
    };
    for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
        CHECK_NEAR(graspq_prob_in(&c[i].in), c[i].p, 1e-9);
    }
}

static wfs_object_t cyl(double r, double h, double mass, double yaw_unused) {
    wfs_object_t o = {0};
    (void)yaw_unused;
    o.shape = SHAPE_CYLINDER;
    o.size[0] = o.size[1] = r;
    o.size[2] = h;
    o.pose.q[0] = 1.0;
    o.pose.p[2] = 0.5 * h;
    o.mass_kg = mass;
    o.pos_var = 1.6e-5;                    /* 4 mm */
    return o;
}

static wfs_grasp_t pinch(double width, double margin, double depth, double yaw) {
    wfs_grasp_t g = {0};
    g.width_m = width;
    g.margin_m = margin;
    g.depth_m = depth;
    g.yaw_rad = yaw;
    return g;
}

static void test_directions(void) {
    /* What the labels teach, as inequalities rather than numbers: a pinch on the diagonal of a
     * box is worse than along its axis; a hollow shape is worse pinched high than low; more load
     * on less force is worse. */
    wfs_graspq_in_t axis = in_of(SHAPE_BOX, 0.05, 0.06, 0.2, 1.0, 20, 0.004, 0.05, 0.015, 0.03, 0.0);
    wfs_graspq_in_t diag = axis;
    diag.skew = 1.0;
    CHECK(graspq_prob_in(&axis) > graspq_prob_in(&diag) + 0.3);
    wfs_graspq_in_t high = in_of(SHAPE_CYLINDER, 0.03, 0.08, 0.2, 0.45, 20, 0.005, 0.06, 0.015, 0.015, 0);
    wfs_graspq_in_t low = high;
    low.depth_m = 0.065;
    CHECK(graspq_prob_in(&low) > graspq_prob_in(&high));
    wfs_graspq_in_t light = in_of(SHAPE_CYLINDER, 0.03, 0.04, 0.31, 1.0, 8, 0.004, 0.06, 0.015, 0.02, 0);
    wfs_graspq_in_t heavy = light;
    heavy.mass_kg = 4.0;
    CHECK(graspq_prob_in(&light) > graspq_prob_in(&heavy));
}

static void test_rank(void) {
    wfs_object_t o = cyl(0.03, 0.08, 0.2, 0.0);
    /* Three pinches of the same cylinder, listed worst first: high, middle, low. The unscored
     * order puts the high one first, as a margin-first list can. */
    wfs_grasp_t g[3] = {pinch(0.06, 0.015, 0.012, 0.0), pinch(0.06, 0.015, 0.040, 0.0),
                        pinch(0.06, 0.015, 0.068, 0.0)};
    double p[3];
    wfs_grasp_t before[3] = {g[0], g[1], g[2]};
    int likely = graspq_rank(&o, 1.0, 20.0, g, 3, p);
    CHECK(likely >= 1 && likely <= 3);
    CHECK(p[0] >= p[1] && p[1] >= p[2]);
    for (int i = 0; i < 3; i++) {
        CHECK_NEAR(p[i], graspq_prob(&o, 1.0, 20.0, &g[i]), 1e-15);
    }
    /* The result is a permutation of the input. */
    int seen[3] = {0, 0, 0};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            seen[j] += (g[i].depth_m == before[j].depth_m);
        }
    }
    CHECK(seen[0] == 1 && seen[1] == 1 && seen[2] == 1);
    /* Equal scores keep their order (stable): two identical pinches stay as they were. */
    wfs_grasp_t same[2] = {pinch(0.06, 0.015, 0.04, 0.0), pinch(0.06, 0.015, 0.04, 0.0)};
    same[0].yaw_rad = 0.0;
    same[1].yaw_rad = PI;                  /* a cylinder does not care about yaw */
    graspq_rank(&o, 1.0, 20.0, same, 2, NULL);
    CHECK_NEAR(same[0].yaw_rad, 0.0, 0);
    CHECK_NEAR(same[1].yaw_rad, PI, 0);
}

static void test_rank_edges(void) {
    wfs_object_t o = cyl(0.03, 0.08, 0.2, 0.0);
    wfs_grasp_t g[2] = {pinch(0.06, 0.015, 0.012, 0.0), pinch(0.06, 0.015, 0.068, 0.0)};
    double p[2];
    CHECK_EQ_INT(graspq_rank(NULL, 1.0, 20.0, g, 2, p), -1);
    CHECK_EQ_INT(graspq_rank(&o, 1.0, 20.0, NULL, 2, p), -1);
    CHECK_EQ_INT(graspq_rank(&o, 1.0, 20.0, g, -1, p), -1);
    CHECK_EQ_INT(graspq_rank(&o, 1.0, 20.0, g, 0, p), 0);
    CHECK_EQ_INT(graspq_rank(&o, 1.0, 20.0, g, 100, p), -1);     /* more than the planner makes */
    /* An object the model cannot judge keeps its order and counts as all likely. */
#if WFS_SCENE_VERSION >= 2
    o.height_unknown = 1;
    wfs_grasp_t h[2] = {pinch(0.06, 0.015, 0.012, 0.0), pinch(0.06, 0.015, 0.068, 0.0)};
    CHECK_EQ_INT(graspq_rank(&o, 1.0, 20.0, h, 2, p), 2);
    CHECK_NEAR(h[0].depth_m, 0.012, 0);
    CHECK(isnan(p[0]) && isnan(p[1]));
    CHECK(isnan(graspq_prob(&o, 1.0, 20.0, &h[0])));
    o.height_unknown = 0;
#endif
    /* A bad force leaves nothing judged, so the order stays. */
    wfs_grasp_t k[2] = {pinch(0.06, 0.015, 0.012, 0.0), pinch(0.06, 0.015, 0.068, 0.0)};
    CHECK_EQ_INT(graspq_rank(&o, 1.0, 0.0, k, 2, NULL), 2);
    CHECK_NEAR(k[0].depth_m, 0.012, 0);
}

static void test_box_skew_from_pose(void) {
    /* A box turned 30 degrees, pinched along the world x axis: 30 degrees off its own axis, so the
     * skew is |sin 60 deg|. A pinch along its own axis has skew 0 and scores higher. */
    wfs_object_t o = {0};
    const double zaxis[3] = {0, 0, 1};
    o.shape = SHAPE_BOX;
    o.size[0] = 0.05; o.size[1] = 0.04; o.size[2] = 0.06;
    o.pose.p[2] = 0.03;
    math3d_make_quat(zaxis, PI / 6.0, o.pose.q);
    o.mass_kg = 0.2;
    wfs_grasp_t along = pinch(0.05, 0.015, 0.03, PI / 6.0);
    wfs_grasp_t off = pinch(0.05, 0.015, 0.03, 0.0);
    double pa = graspq_prob(&o, 1.0, 20.0, &along), pb = graspq_prob(&o, 1.0, 20.0, &off);
    CHECK(isfinite(pa) && isfinite(pb));
    CHECK(pa > pb);
    /* The same skew through the input record. */
    wfs_graspq_in_t in = in_of(SHAPE_BOX, 0.05, 0.06, 0.2, 1.0, 20.0, 0.0, 0.05, 0.015, 0.03,
                               fabs(sin(PI / 3.0)));
    CHECK_NEAR(graspq_prob(&o, 1.0, 20.0, &off), graspq_prob_in(&in), 1e-12);
}

static void test_real_candidates(void) {
    /* The scorer on grasp.c's own output: a 0.06 x 0.04 x 0.05 box gives two pinches, and each
     * gets a probability. */
    wfs_object_t o = {0};
    o.shape = SHAPE_BOX;
    o.size[0] = 0.04; o.size[1] = 0.06; o.size[2] = 0.05;
    o.pose.p[0] = 0.5; o.pose.p[2] = 0.025 + 0.0005;
    o.pose.q[0] = 1.0;
    o.mass_kg = 0.09;
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    int n = grasp_list_candidates(&o, 0.0, g);
    CHECK_EQ_INT(n, 2);
    double p[WFS_GRASP_CANDIDATES];
    int likely = graspq_rank(&o, 1.0, 20.0, g, n, p);
    CHECK(likely >= 1);
    CHECK(p[0] > 0.5 && p[0] < 1.0 && p[0] >= p[1]);
}

int main(void) {
    test_features();
    test_pad_overlap();
    test_clamps_and_refusals();
    test_golden();
    test_directions();
    test_rank();
    test_rank_edges();
    test_box_skew_from_pose();
    test_real_candidates();
    return UT_DONE();
}
