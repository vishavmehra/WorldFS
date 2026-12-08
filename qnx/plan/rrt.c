/* qnx/plan/rrt.c -- see rrt.h. Pure: standard C and our own headers only. */
#include <math.h>
#include <string.h>

#include "rrt.h"

typedef struct {
    wfs_rrt_node_t *nodes;
    int             n;
} tree_t;

typedef enum { TRAPPED, ADVANCED, REACHED, FULL } extend_e;

/* xorshift64*: small, deterministic on every target, good enough for sampling. */
static uint64_t rng_next(uint64_t *s) {
    *s ^= *s >> 12;
    *s ^= *s << 25;
    *s ^= *s >> 27;
    return *s * 0x2545F4914F6CDD1Dull;
}

static double rng_unit(uint64_t *s) {
    return (double)(rng_next(s) >> 11) / 9007199254740992.0;      /* [0, 1) */
}

static int in_limits(const double q[WFS_ARM_NJOINTS]) {
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        if (!(q[j] >= WFS_ARM_Q_MIN[j] && q[j] <= WFS_ARM_Q_MAX[j])) {
            return 0;
        }
    }
    return 1;
}

static double dist_sq(const double a[WFS_ARM_NJOINTS], const double b[WFS_ARM_NJOINTS]) {
    double s = 0.0;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        s += (a[j] - b[j]) * (a[j] - b[j]);
    }
    return s;
}

static int nearest(const tree_t *t, const double q[WFS_ARM_NJOINTS]) {
    int best = 0;
    double bd = dist_sq(t->nodes[0].q, q);
    for (int i = 1; i < t->n; i++) {
        double d = dist_sq(t->nodes[i].q, q);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

/* Grow t one step from its nearest node toward q. *idx gets the node that now stands for the
 * new position. REACHED means that node sits exactly on q. */
static extend_e extend(tree_t *t, const double q[WFS_ARM_NJOINTS], const wfs_rrt_ctx_t *c,
                       int *idx) {
    int near = nearest(t, q);
    double d = sqrt(dist_sq(t->nodes[near].q, q));
    double qn[WFS_ARM_NJOINTS];
    int reached = d <= WFS_RRT_STEP_RAD;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        double from = t->nodes[near].q[j];
        qn[j] = reached ? q[j] : from + (q[j] - from) * (WFS_RRT_STEP_RAD / d);
    }
    if (reached && d == 0.0) {
        *idx = near;
        return REACHED;
    }
    if (!path_check_segment(t->nodes[near].q, qn, c->is_free, c->free_ctx)) {
        return TRAPPED;
    }
    if (t->n >= WFS_RRT_MAX_NODES) {
        return FULL;
    }
    memcpy(t->nodes[t->n].q, qn, sizeof qn);
    t->nodes[t->n].parent = near;
    *idx = t->n++;
    return reached ? REACHED : ADVANCED;
}

/* Walks parents from node i to the root; returns the number of nodes on the way. */
static int depth_of(const tree_t *t, int i) {
    int n = 0;
    for (; i >= 0; i = t->nodes[i].parent) {
        n++;
    }
    return n;
}

/* Raw path: start root ... meeting node, then the goal tree from just after the meeting node
 * (its twin, at the same q) to the goal root. */
static int extract(const tree_t *ts, int is, const tree_t *tg, int ig,
                   double path[][WFS_ARM_NJOINTS], int cap) {
    int ns = depth_of(ts, is), ng = depth_of(tg, ig) - 1;
    if (ns + ng > cap) {
        return WFS_RRT_ERR_PATH_CAP;
    }
    int k = ns - 1;
    for (int i = is; i >= 0; i = ts->nodes[i].parent) {
        memcpy(path[k--], ts->nodes[i].q, sizeof path[0]);
    }
    k = ns;
    for (int i = tg->nodes[ig].parent; i >= 0; i = tg->nodes[i].parent) {
        memcpy(path[k++], tg->nodes[i].q, sizeof path[0]);
    }
    return ns + ng;
}

/* Random shortcuts: replace the stretch between two vertices by a straight segment when that
 * segment is free. */
static int smooth(double path[][WFS_ARM_NJOINTS], int n, const wfs_rrt_ctx_t *c, uint64_t *rng,
                  double t0) {
    for (int it = 0; it < WFS_RRT_SMOOTH_ITERS && n >= 3; it++) {
        if (c->now_ms(c->clock_ctx) - t0 > WFS_RRT_BUDGET_MS) {
            break;                                   /* the path is valid; just stop improving */
        }
        int i = (int)(rng_unit(rng) * (n - 2));      /* 0 .. n-3 */
        int j = i + 2 + (int)(rng_unit(rng) * (n - i - 2));      /* i+2 .. n-1 */
        if (path_check_segment(path[i], path[j], c->is_free, c->free_ctx)) {
            memmove(path[i + 1], path[j], (size_t)(n - j) * sizeof path[0]);
            n -= j - i - 1;
        }
    }
    return n;
}

int rrt_plan(const wfs_rrt_ctx_t *c, const double q_start[WFS_ARM_NJOINTS],
             const double q_goal[WFS_ARM_NJOINTS], double path[][WFS_ARM_NJOINTS],
             int path_cap) {
    if (!c || !c->is_free || !c->now_ms || !c->pool_start || !c->pool_goal || !path ||
        path_cap < 2) {
        return WFS_RRT_ERR_ARGS;
    }
    if (!in_limits(q_start) || !in_limits(q_goal) || !c->is_free(q_start, c->free_ctx) ||
        !c->is_free(q_goal, c->free_ctx)) {
        return WFS_RRT_ERR_ENDPOINT;
    }
    memcpy(path[0], q_start, sizeof path[0]);
    memcpy(path[1], q_goal, sizeof path[0]);
    if (path_check_segment(q_start, q_goal, c->is_free, c->free_ctx)) {
        return 2;
    }

    double t0 = c->now_ms(c->clock_ctx);
    uint64_t rng = 0x9E3779B97F4A7C15ull ^ ((uint64_t)c->seed * 0xD1B54A32D192ED03ull);
    if (rng == 0) {
        rng = 1;
    }
    tree_t ta = {c->pool_start, 1}, tb = {c->pool_goal, 1};
    memcpy(ta.nodes[0].q, q_start, sizeof ta.nodes[0].q);
    ta.nodes[0].parent = -1;
    memcpy(tb.nodes[0].q, q_goal, sizeof tb.nodes[0].q);
    tb.nodes[0].parent = -1;
    int a_is_start = 1;

    for (;;) {
        if (c->now_ms(c->clock_ctx) - t0 > WFS_RRT_BUDGET_MS) {
            return WFS_RRT_ERR_BUDGET;
        }
        double qr[WFS_ARM_NJOINTS];
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            qr[j] = WFS_ARM_Q_MIN[j] + rng_unit(&rng) * (WFS_ARM_Q_MAX[j] - WFS_ARM_Q_MIN[j]);
        }
        int ia = 0, ib = 0;
        extend_e r = extend(&ta, qr, c, &ia);
        if (r == FULL) {
            return WFS_RRT_ERR_NODES;
        }
        if (r != TRAPPED) {
            double qn[WFS_ARM_NJOINTS];
            memcpy(qn, ta.nodes[ia].q, sizeof qn);
            do {
                r = extend(&tb, qn, c, &ib);
            } while (r == ADVANCED);
            if (r == FULL) {
                return WFS_RRT_ERR_NODES;
            }
            if (r == REACHED) {
                int n = a_is_start ? extract(&ta, ia, &tb, ib, path, path_cap)
                                   : extract(&tb, ib, &ta, ia, path, path_cap);
                return n < 0 ? n : smooth(path, n, c, &rng, t0);
            }
        }
        tree_t tmp = ta;                              /* grow the other tree next */
        ta = tb;
        tb = tmp;
        a_is_start = !a_is_start;
    }
}
