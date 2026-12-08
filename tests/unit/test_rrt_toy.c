// SOURCES: qnx/plan/path.c qnx/plan/rrt.c
/* RRT-Connect in a toy world: boxes blocked in (q0, q1) space, every other joint free.
 * Collision checking and the clock are fakes, so every run is deterministic. */
#include <stdint.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/rrt.h"

#define MAX_BOXES 4

typedef struct {
    int    n;
    double box[MAX_BOXES][4];            /* lo0, hi0, lo1, hi1 */
    long   calls;
} toy_t;

static int toy_free(const double q[WFS_ARM_NJOINTS], void *ctx) {
    toy_t *t = ctx;
    t->calls++;
    for (int i = 0; i < t->n; i++) {
        const double *b = t->box[i];
        if (q[0] >= b[0] && q[0] <= b[1] && q[1] >= b[2] && q[1] <= b[3]) {
            return 0;
        }
    }
    return 1;
}

/* A clock that moves forward a fixed amount at every read. */
typedef struct { double t, step_ms; long reads; } clock_t_fake;

static double fake_now(void *ctx) {
    clock_t_fake *c = ctx;
    double v = c->t;
    c->t += c->step_ms;
    c->reads++;
    return v;
}

static wfs_rrt_node_t g_pool_a[WFS_RRT_MAX_NODES], g_pool_b[WFS_RRT_MAX_NODES];
static double g_path[WFS_RRT_MAX_PATH][WFS_ARM_NJOINTS];

static wfs_rrt_ctx_t make_ctx(toy_t *toy, clock_t_fake *clk, uint32_t seed) {
    wfs_rrt_ctx_t c = {toy_free, toy, fake_now, clk, seed, g_pool_a, g_pool_b};
    return c;
}

/* One box in the way, centred on the straight line: blocked for |q0| < 0.5 and |q1| < 0.6.
 * (Called a wall below; it can be passed above, below, or either side in the other joints'
 * free directions only by leaving the box's q1 range.) */
static toy_t wall_world(void) {
    toy_t t = {1, {{-0.5, 0.5, -0.6, 0.6}}, 0};
    return t;
}

static const double START[7] = {-1.5, 0.0, 0.0, -1.5, 0.0, 1.5, 0.5};
static const double GOAL[7]  = { 1.5, 0.0, 0.0, -1.5, 0.0, 1.5, 0.5};

static double path_len(int n) {
    double len = 0.0;
    for (int i = 1; i < n; i++) {
        double s = 0.0;
        for (int j = 0; j < 7; j++) {
            s += (g_path[i][j] - g_path[i - 1][j]) * (g_path[i][j] - g_path[i - 1][j]);
        }
        len += sqrt(s);
    }
    return len;
}

/* Everything the contract promises about a returned path. */
static int path_ok(int n, toy_t *toy, const double s[7], const double g[7]) {
    int bad = 0;
    if (n < 2 || memcmp(g_path[0], s, sizeof g_path[0]) != 0 ||
        memcmp(g_path[n - 1], g, sizeof g_path[0]) != 0) {
        return 1;
    }
    for (int i = 0; i < n; i++) {
        if (!toy_free(g_path[i], toy)) bad++;
        for (int j = 0; j < 7; j++) {
            if (g_path[i][j] < WFS_ARM_Q_MIN[j] || g_path[i][j] > WFS_ARM_Q_MAX[j]) bad++;
        }
        if (i > 0 && !path_check_segment(g_path[i - 1], g_path[i], toy_free, toy)) bad++;
    }
    return bad;
}

static void test_straight_line(void) {
    toy_t w = {1, {{5, 6, 5, 6}}, 0};                  /* a box nowhere near */
    clock_t_fake clk = {0, 0.001, 0};
    wfs_rrt_ctx_t c = make_ctx(&w, &clk, 1);
    int n = rrt_plan(&c, START, GOAL, g_path, WFS_RRT_MAX_PATH);
    CHECK_EQ_INT(n, 2);
    CHECK_EQ_INT(path_ok(n, &w, START, GOAL), 0);
    CHECK_EQ_INT(clk.reads, 0);                        /* the search never started */
}

static void test_path_around_wall(void) {
    toy_t w = wall_world();
    clock_t_fake clk = {0, 0.01, 0};
    wfs_rrt_ctx_t c = make_ctx(&w, &clk, 12345);
    CHECK_EQ_INT(path_check_segment(START, GOAL, toy_free, &w), 0);   /* straight is blocked */
    int n = rrt_plan(&c, START, GOAL, g_path, WFS_RRT_MAX_PATH);
    CHECK(n >= 3);
    CHECK_EQ_INT(path_ok(n, &w, START, GOAL), 0);
    double top = -1e9, bottom = 1e9;
    for (int i = 0; i < n; i++) {
        top = fmax(top, g_path[i][1]);
        bottom = fmin(bottom, g_path[i][1]);
    }
    CHECK(top > 0.6 || bottom < -0.6);                 /* it really went round the box */
    /* A raw RRT-Connect path here has 45 to 76 vertices (measured over seeds 1 to 6 while
     * writing this test). Shortcut smoothing must leave a handful. */
    CHECK(n <= 12);
    fprintf(stderr, "note: box path has %d waypoints, %.3f rad, %ld collision checks\n",
            n, path_len(n), w.calls);
}

static void test_deterministic_seed(void) {
    static double first[WFS_RRT_MAX_PATH][WFS_ARM_NJOINTS];
    int n1, n2, n3;
    {
        toy_t w = wall_world();
        clock_t_fake clk = {0, 0.01, 0};
        wfs_rrt_ctx_t c = make_ctx(&w, &clk, 777);
        n1 = rrt_plan(&c, START, GOAL, g_path, WFS_RRT_MAX_PATH);
        memcpy(first, g_path, sizeof first);
    }
    {
        toy_t w = wall_world();
        clock_t_fake clk = {0, 0.01, 0};
        wfs_rrt_ctx_t c = make_ctx(&w, &clk, 777);
        n2 = rrt_plan(&c, START, GOAL, g_path, WFS_RRT_MAX_PATH);
    }
    CHECK(n1 >= 3);
    CHECK_EQ_INT(n1, n2);
    CHECK(memcmp(first, g_path, (size_t)n1 * sizeof g_path[0]) == 0);   /* same seed, same path */
    /* other seeds also succeed (and may differ) */
    for (uint32_t seed = 1; seed <= 8; seed++) {
        toy_t w = wall_world();
        clock_t_fake clk = {0, 0.01, 0};
        wfs_rrt_ctx_t c = make_ctx(&w, &clk, seed);
        n3 = rrt_plan(&c, START, GOAL, g_path, WFS_RRT_MAX_PATH);
        CHECK(n3 >= 3);
        CHECK_EQ_INT(path_ok(n3, &w, START, GOAL), 0);
    }
}

/* The goal sits inside a closed ring in (q0, q1): nothing the other joints do can help. The
 * search must give up when the clock passes the budget, not run forever, and say why. */
static toy_t sealed_world(void) {
    toy_t t = {4, {{1.0, 2.0, 0.5, 0.8}, {1.0, 2.0, -0.8, -0.5},
                   {1.0, 1.3, -0.8, 0.8}, {1.7, 2.0, -0.8, 0.8}}, 0};
    return t;
}

static void test_sealed_goal_times_out(void) {
    toy_t w = sealed_world();
    clock_t_fake clk = {0, 1.0, 0};                    /* 1 ms per read: 300 iterations */
    wfs_rrt_ctx_t c = make_ctx(&w, &clk, 99);
    CHECK_EQ_INT(rrt_plan(&c, START, GOAL, g_path, WFS_RRT_MAX_PATH), WFS_RRT_ERR_BUDGET);
    CHECK(clk.reads >= WFS_RRT_BUDGET_MS);             /* it ran until the clock said stop */
    CHECK(clk.reads <= WFS_RRT_BUDGET_MS + 2);         /* and no longer */
}

static void test_expired_clock(void) {
    toy_t w = wall_world();
    clock_t_fake clk = {0, 1000.0, 0};                 /* each read is a second later */
    wfs_rrt_ctx_t c = make_ctx(&w, &clk, 5);
    long before = w.calls;
    CHECK_EQ_INT(rrt_plan(&c, START, GOAL, g_path, WFS_RRT_MAX_PATH), WFS_RRT_ERR_BUDGET);
    CHECK(w.calls - before < 200);                     /* only the endpoint and line checks */
    CHECK_EQ_INT(clk.reads, 2);                        /* t0 and the first loop test */
}

static void test_tree_fills(void) {
    toy_t w = sealed_world();
    clock_t_fake clk = {0, 0.0, 0};                    /* a clock that never moves */
    wfs_rrt_ctx_t c = make_ctx(&w, &clk, 99);
    CHECK_EQ_INT(rrt_plan(&c, START, GOAL, g_path, WFS_RRT_MAX_PATH), WFS_RRT_ERR_NODES);
}

static void test_bad_inputs(void) {
    toy_t w = wall_world();
    clock_t_fake clk = {0, 0.01, 0};
    wfs_rrt_ctx_t c = make_ctx(&w, &clk, 1);
    double blocked[7] = {0.0, 0.0, 0.0, -1.5, 0.0, 1.5, 0.5};        /* inside the wall */
    double outside[7] = {9.0, 0.0, 0.0, -1.5, 0.0, 1.5, 0.5};        /* beyond joint 1's limit */
    double nan_q[7] = {NAN, 0.0, 0.0, -1.5, 0.0, 1.5, 0.5};
    CHECK_EQ_INT(rrt_plan(&c, blocked, GOAL, g_path, WFS_RRT_MAX_PATH), WFS_RRT_ERR_ENDPOINT);
    CHECK_EQ_INT(rrt_plan(&c, START, blocked, g_path, WFS_RRT_MAX_PATH), WFS_RRT_ERR_ENDPOINT);
    CHECK_EQ_INT(rrt_plan(&c, START, outside, g_path, WFS_RRT_MAX_PATH), WFS_RRT_ERR_ENDPOINT);
    CHECK_EQ_INT(rrt_plan(&c, nan_q, GOAL, g_path, WFS_RRT_MAX_PATH), WFS_RRT_ERR_ENDPOINT);
    CHECK_EQ_INT(rrt_plan(&c, START, GOAL, g_path, 1), WFS_RRT_ERR_ARGS);
    CHECK_EQ_INT(rrt_plan(&c, START, GOAL, NULL, WFS_RRT_MAX_PATH), WFS_RRT_ERR_ARGS);
    CHECK_EQ_INT(rrt_plan(NULL, START, GOAL, g_path, WFS_RRT_MAX_PATH), WFS_RRT_ERR_ARGS);
    wfs_rrt_ctx_t no_pool = c;
    no_pool.pool_goal = NULL;
    CHECK_EQ_INT(rrt_plan(&no_pool, START, GOAL, g_path, WFS_RRT_MAX_PATH), WFS_RRT_ERR_ARGS);
    /* a path that cannot fit a 2-slot array (the wall needs a detour) */
    CHECK_EQ_INT(rrt_plan(&c, START, GOAL, g_path, 2), WFS_RRT_ERR_PATH_CAP);
}

int main(void) {
    test_straight_line();
    test_path_around_wall();
    test_deterministic_seed();
    test_sealed_goal_times_out();
    test_expired_clock();
    test_tree_fills();
    test_bad_inputs();
    return UT_DONE();
}
