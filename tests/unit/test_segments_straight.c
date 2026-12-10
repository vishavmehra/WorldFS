// SOURCES: qnx/plan/kin.c qnx/plan/collide.c qnx/plan/path.c qnx/common/matn.c qnx/common/math3d.c
/* The slack of the straight stages (segments.h, WFS_SEG_STRAIGHT_STEP_M; seg_world.h,
 * seg_check_straight). A straight stage is no longer checked with a fixed 3 mm of inflation but
 * with half of the largest move any point of the arm or the held object makes between two
 * neighbouring samples. This tests the claim behind that: when the check says a line is free,
 * every point of it, sampled much finer than the check was, is more than the margin from the
 * obstacle. Random lines near the park pose, a random box near the arm somewhere on each, with
 * and without an object in the hand. */
#include <stdint.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/arm_model.gen.h"
#include "../../qnx/plan/seg_world.h"

#define TRIALS   200
#define DENSE    12        /* how much finer the dense sampling is than the promised step */

static uint64_t g_rng = 0x2545F4914F6CDD1DULL;

static double rnd(double lo, double hi) {         /* xorshift64*, fixed seed: the same every run */
    g_rng ^= g_rng >> 12;
    g_rng ^= g_rng << 25;
    g_rng ^= g_rng >> 27;
    double u = (double)((g_rng * 0x2545F4914F6CDD1DULL) >> 11) / 9007199254740992.0;
    return lo + (hi - lo) * u;
}

static void test_bound_basics(void) {
    seg_world_t w;
    memset(&w, 0, sizeof w);
    wfs_pose_t f0[WFS_KIN_NFRAMES], f1[WFS_KIN_NFRAMES];
    double q1[WFS_ARM_NJOINTS];
    memcpy(q1, WFS_ARM_PARK_Q, sizeof q1);
    kin_compute_frames(WFS_ARM_PARK_Q, f0);
    CHECK_EQ_INT(seg_motion_bound(f0, f0, &w) == 0.0, 1);
    q1[0] += 0.01;
    kin_compute_frames(q1, f1);
    double b = seg_motion_bound(f0, f1, &w);
    CHECK(b > 0.0);
    CHECK_NEAR(b, seg_motion_bound(f1, f0, &w), 1e-12);
    /* The tool is among the points moved: it is at least as far from joint 0's axis as the
     * radius of the base circle, so the bound is no less than that point's own move. */
    wfs_pose_t t0, t1;
    kin_compute_tool(WFS_ARM_PARK_Q, &t0);
    kin_compute_tool(q1, &t1);
    CHECK(b >= math3d_dist_v3(t0.p, t1.p) - 1e-12);
    /* An object in the hand adds points at the end of a longer lever: the bound cannot shrink. */
    wfs_capsule_t held = {{0, 0, 0.0}, {0, 0, 0.30}, 0.03};
    w.held = &held;
    CHECK(seg_motion_bound(f0, f1, &w) >= b - 1e-12);
    wfs_held_box_t hb = {{{{0, 0, 0.0}, {1, 0, 0, 0}}, {0.05, 0.05, 0.25}}, 0};
    w.held = NULL;
    w.held_box = &hb;
    CHECK(seg_motion_bound(f0, f1, &w) >= b - 1e-12);
}

/* A line near the park pose: every joint moved by up to 0.12 rad, inside the joint limits. */
static void random_line(double q0[WFS_ARM_NJOINTS], double q1[WFS_ARM_NJOINTS]) {
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        q0[j] = WFS_ARM_PARK_Q[j];
        q1[j] = WFS_ARM_PARK_Q[j] + rnd(-0.12, 0.12);
        q1[j] = fmin(fmax(q1[j], WFS_ARM_Q_MIN[j]), WFS_ARM_Q_MAX[j]);
    }
}

/* A box near the line at sample fraction t: its centre a little beside the end of one capsule
 * axis, so the arm passes within a few centimetres of it, now closer, now further. */
static void box_near(const double q0[WFS_ARM_NJOINTS], const double q1[WFS_ARM_NJOINTS],
                     wfs_obb_t *box) {
    double q[WFS_ARM_NJOINTS];
    wfs_pose_t f[WFS_KIN_NFRAMES];
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        q[j] = q0[j] + rnd(0.0, 1.0) * (q1[j] - q0[j]);
    }
    kin_compute_frames(q, f);
    const wfs_arm_capsule_def_t *d = &WFS_ARM_CAPSULES[(int)rnd(3.0, WFS_ARM_NCAPSULES - 0.001)];
    double c[3], off[3];
    math3d_apply_pose(&f[d->frame], rnd(0, 1) < 0.5 ? d->a : d->b, c);
    for (int k = 0; k < 3; k++) {
        off[k] = rnd(-1.0, 1.0);
        box->half[k] = rnd(0.02, 0.06);
    }
    double len = math3d_norm_v3(off);
    /* from a little inside the margin to a hand's breadth and more beyond it */
    double reach = d->r + math3d_norm_v3(box->half) + WFS_COLLISION_MARGIN_M + rnd(-0.02, 0.16);
    for (int k = 0; k < 3; k++) {
        box->pose.p[k] = c[k] + off[k] / len * reach;
    }
    math3d_identity_quat(box->pose.q);
}

/* The smallest clearance of the arm (and the held box) to the box over `n` equal steps of the
 * line, every one of them. */
static double dense_min_clear(const seg_world_t *w, const double q0[WFS_ARM_NJOINTS],
                              const double q1[WFS_ARM_NJOINTS], int n) {
    double best = 1e9, q[WFS_ARM_NJOINTS];
    wfs_pose_t f[WFS_KIN_NFRAMES];
    for (int k = 1; k <= n; k++) {
        path_sample(q0, q1, k, n, q);
        kin_compute_frames(q, f);
        double clear = 1e9;
        collide_check_arm_with(f, w->held, w->held_box, w->obs, w->n, NULL, 0.0, &clear);
        best = fmin(best, clear);
    }
    return best;
}

/* The smallest clearance of the line, found at a sampling DENSE times finer than the step the
 * straight check promises. */
static double line_clear(const seg_world_t *w, const double q0[WFS_ARM_NJOINTS],
                         const double q1[WFS_ARM_NJOINTS]) {
    int n = path_steps(q0, q1);
    if (n < 1) {
        return 1e9;
    }
    double b = seg_chord_bound(w, q0, q1, n);
    const double fine = WFS_SEG_STRAIGHT_STEP_M / DENSE;
    while (b > fine && n < 20 * WFS_SEG_STRAIGHT_MAX_STEPS) {
        n = (int)ceil(n * b / fine) + 1;
        b = seg_chord_bound(w, q0, q1, n);
    }
    return dense_min_clear(w, q0, q1, n);
}

/* One random line with a box near it, and the world to check it in. */
static void random_world(int t, seg_world_t *w, wfs_obb_t *box, wfs_held_box_t *hb,
                         double q0[WFS_ARM_NJOINTS], double q1[WFS_ARM_NJOINTS]) {
    random_line(q0, q1);
    box_near(q0, q1, box);
    memset(w, 0, sizeof *w);
    w->obs = box;
    w->n = 1;
    w->margin_m = WFS_COLLISION_MARGIN_M;
    w->held_box = t % 2 ? hb : NULL;
}

/* The claim the derived slack rests on: raise the margin by half the largest move between
 * neighbouring samples, and a line that passes is clear by the margin at every point. It holds
 * up to the difference between the chord a move is measured by and the arc the arm really takes,
 * which falls with the square of the step: this runs the line cut K times finer than
 * path_check_segment cuts it (the arm moves centimetres between its samples) and counts the lines
 * that pass and are not clear, and by how much. Without the raise some lines pass that are not
 * clear (the control: a check the raise never mattered to would prove nothing). Only the finest
 * cut, where the move is no more than the step the planner uses, is held to zero; the coarser
 * ones are printed. */
static void test_half_the_move_is_enough(void) {
    static const int K[4] = {1, 2, 4, 16};
    int control_unsafe = 0, kept[4] = {0};
    wfs_held_box_t hb = {{{{0.0, 0.0, 0.0}, {1, 0, 0, 0}}, {0.03, 0.04, 0.05}}, 0};
    for (int ik = 0; ik < 4; ik++) {
        int passed = 0, unsafe = 0;
        double worst_mm = 0.0, b_sum = 0.0, b_max = 0.0;
        for (int t = 0; t < 2 * TRIALS; t++) {
            double q0[WFS_ARM_NJOINTS], q1[WFS_ARM_NJOINTS];
            wfs_obb_t box;
            seg_world_t w;
            random_world(t, &w, &box, &hb, q0, q1);
            int n = K[ik] * path_steps(q0, q1);
            if (n < 1) {
                continue;
            }
            double b = seg_chord_bound(&w, q0, q1, n);
            b_sum += b;
            b_max = fmax(b_max, b);
            seg_world_t cw = w;
            cw.margin_m += 0.5 * b;
            int pass_with = path_check_steps(q0, q1, n, seg_is_free, &cw);
            int pass_without = path_check_steps(q0, q1, n, seg_is_free, &w);
            if (!pass_with && !pass_without) {
                continue;
            }
            double clear = line_clear(&w, q0, q1);
            int clear_ok = clear > WFS_COLLISION_MARGIN_M;
            passed += pass_with;
            unsafe += pass_with && !clear_ok;
            if (pass_with && !clear_ok) {
                worst_mm = fmax(worst_mm, 1000.0 * (WFS_COLLISION_MARGIN_M - clear));
            }
            control_unsafe += pass_without && !clear_ok;
        }
        printf("half the move, line cut %2d x finer: move between samples %.2f mm on average, "
               "%.2f mm at most; %3d lines pass with the raise, %d not clear (by %.3f mm at "
               "worst)\n", K[ik], 1000.0 * b_sum / (2 * TRIALS), 1000.0 * b_max, passed, unsafe,
               worst_mm);
        kept[ik] = passed;
        if (ik == 3) {
            CHECK_EQ_INT(unsafe, 0);
        }
    }
    CHECK(kept[3] >= 10);
    CHECK(control_unsafe >= 1);
}

static void test_free_line_stays_clear(void) {
    int free_n = 0, blocked_n = 0, finer = 0;
    double slack_max = 0.0, step_max = 0.0;
    wfs_held_box_t hb = {{{{0.0, 0.0, 0.0}, {1, 0, 0, 0}}, {0.03, 0.04, 0.05}}, 0};
    for (int t = 0; t < TRIALS; t++) {
        double q0[WFS_ARM_NJOINTS], q1[WFS_ARM_NJOINTS];
        wfs_obb_t box;
        seg_world_t w;
        random_world(t, &w, &box, &hb, q0, q1);
        int n0 = path_steps(q0, q1);
        finer += n0 > 0 && seg_chord_bound(&w, q0, q1, n0) > WFS_SEG_STRAIGHT_STEP_M;
        double slack = -1.0;
        int free = seg_check_straight(&w, q0, q1, &slack);
        CHECK(slack >= 0.0);
        slack_max = fmax(slack_max, slack);
        step_max = fmax(step_max, 2.0 * slack);
        CHECK(2.0 * slack <= WFS_SEG_STRAIGHT_STEP_M + 1e-12);   /* the step it promises */
        if (!free) {
            blocked_n++;
            continue;
        }
        free_n++;
        double clear = line_clear(&w, q0, q1);
        if (!(clear > WFS_COLLISION_MARGIN_M)) {
            printf("trial %d: free by the check, but %.3f mm clear of the box (margin 15 mm, "
                   "slack %.3f mm)\n", t, 1000.0 * clear, 1000.0 * slack);
        }
        CHECK(clear > WFS_COLLISION_MARGIN_M);
    }
    printf("straight check: %d free, %d blocked of %d lines; the slack is at most %.3f mm, the "
           "step at most %.3f mm; %d lines needed a finer sampling than path_check_segment's\n",
           free_n, blocked_n, TRIALS, 1000.0 * slack_max, 1000.0 * step_max, finer);
    CHECK(free_n >= 10);                     /* the test sees both outcomes */
    CHECK(blocked_n >= 10);
    CHECK(finer >= 1);
}

/* path_check_steps with the count path_check_segment would use is path_check_segment. */
static int count_free(const double q[WFS_ARM_NJOINTS], void *ctx) {
    (void)q;
    (*(int *)ctx)++;
    return 1;
}

static void test_path_steps(void) {
    double a[WFS_ARM_NJOINTS] = {0}, b[WFS_ARM_NJOINTS] = {0};
    CHECK_EQ_INT(path_steps(a, b), 0);
    b[2] = 0.1;
    int n = path_steps(a, b);
    CHECK_EQ_INT(n, (int)ceil(0.1 / WFS_PATH_CHECK_RAD));
    int calls = 0;
    CHECK_EQ_INT(path_check_steps(a, b, n, count_free, &calls), 1);
    CHECK_EQ_INT(calls, n);
    calls = 0;
    CHECK_EQ_INT(path_check_steps(a, b, 0, count_free, &calls), 1);
    CHECK_EQ_INT(calls, 0);
    b[2] = NAN;
    CHECK_EQ_INT(path_steps(a, b), -1);
    double q[WFS_ARM_NJOINTS];
    b[2] = 0.1;
    path_sample(a, b, 3, 3, q);
    CHECK_EQ_INT(memcmp(q, b, sizeof q), 0);          /* the last sample is q1 exactly */
    path_sample(a, b, 1, 4, q);
    CHECK_NEAR(q[2], 0.025, 1e-15);
}

int main(void) {
    test_bound_basics();
    test_free_line_stays_clear();
    test_half_the_move_is_enough();
    test_path_steps();
    return UT_DONE();
}
