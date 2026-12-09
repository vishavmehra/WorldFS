/* qnx/plan/grasp.c -- see grasp.h. Pure: standard C and our own headers only. */
#include <math.h>

#include "grasp.h"
#include "math3d.h"
#include "arm_capsules.gen.h"
#include "arm_model.gen.h"

#define PI        3.14159265358979323846
/* Margins closer than this are a tie (1 nm: rounding, not a tolerance on the grasp). */
#define TIE_M     1.0e-9
/* How far the lowest point of the fingers is below the tool point when tool z points down:
 * the far end of each finger capsule, plus its radius, minus the tool point's height on link 7. */
static double finger_below_tool_m(void) {
    double below = 0.0;
    for (int i = WFS_ARM_FIRST_FINGER_CAPSULE; i < WFS_ARM_NCAPSULES; i++) {
        const wfs_arm_capsule_def_t *c = &WFS_ARM_CAPSULES[i];
        below = fmax(below, fmax(c->a[2], c->b[2]) + c->r - WFS_ARM_TOOL_POS[2]);
    }
    return below;
}

/* The farthest a fingertip is from the tool point: a turn of the tool about its own point moves
 * the tip by at most this times the angle. The tip is the capsule end lower down the tool z
 * axis (larger z on link 7); the radius covers the round end. */
static double finger_lever_m(void) {
    double lever = 0.0;
    for (int i = WFS_ARM_FIRST_FINGER_CAPSULE; i < WFS_ARM_NCAPSULES; i++) {
        const wfs_arm_capsule_def_t *c = &WFS_ARM_CAPSULES[i];
        const double *tip = c->a[2] > c->b[2] ? c->a : c->b;
        double d[3] = {tip[0] - WFS_ARM_TOOL_POS[0], tip[1] - WFS_ARM_TOOL_POS[1],
                       tip[2] - WFS_ARM_TOOL_POS[2]};
        lever = fmax(lever, math3d_norm_v3(d) + c->r);
    }
    return lever;
}

/* Length of a cylinder (axis a, radius r, height h) along the unit vector u:
 * h |a.u| for the body plus 2 r sin(angle) for the round ends. */
static double cylinder_extent(double r, double h, const double a[3], const double u[3]) {
    double au = fabs(math3d_dot_v3(a, u));
    return h * au + 2.0 * r * sqrt(fmax(0.0, 1.0 - au * au));
}

/* Extent of the object along a unit vector u (support function, so it stays right for a
 * slightly tilted object). R holds the object's axes in its columns. */
static double extent_along(const wfs_object_t *o, double R[3][3], const double u[3]) {
    switch (o->shape) {
    case SHAPE_BOX: {
        double e = 0.0;
        for (int i = 0; i < 3; i++) {
            double axis[3] = {R[0][i], R[1][i], R[2][i]};
            e += o->size[i] * fabs(math3d_dot_v3(axis, u));
        }
        return e;
    }
    case SHAPE_CYLINDER: {
        double axis[3] = {R[0][2], R[1][2], R[2][2]};
        return cylinder_extent(o->size[0], o->size[2], axis, u);
    }
    default:
        return 2.0 * o->size[0];
    }
}

/* yaw + k pi, whichever k puts it nearest to ref. */
static double nearest_half_turn(double yaw, double ref) {
    double d = yaw - ref;
    d -= PI * round(d / PI);
    return ref + d;
}

/* Tool orientation: z down, y along the closing axis at heading yaw. Turning by pi about x
 * flips z (and y) down; turning by yaw + pi/2 about the vertical then puts y at the heading. */
static void tool_quat(double yaw, double q[4]) {
    const double xaxis[3] = {1, 0, 0}, zaxis[3] = {0, 0, 1};
    double flip[4], turn[4];
    math3d_make_quat(xaxis, PI, flip);
    math3d_make_quat(zaxis, yaw + 0.5 * PI, turn);
    math3d_mul_quat(turn, flip, q);
}

static int better(const wfs_grasp_t *a, const wfs_grasp_t *b, double wrist) {
    if (fabs(a->margin_m - b->margin_m) > TIE_M) {
        return a->margin_m > b->margin_m;
    }
    return fabs(a->yaw_rad - wrist) < fabs(b->yaw_rad - wrist);
}

int grasp_list_candidates(const wfs_object_t *o, double wrist_yaw_rad,
                          wfs_grasp_t out[WFS_GRASP_CANDIDATES]) {
    return grasp_list_candidates_on(o, wrist_yaw_rad, -HUGE_VAL, out);
}

int grasp_list_candidates_on(const wfs_object_t *o, double wrist_yaw_rad, double support_top_z,
                             wfs_grasp_t out[WFS_GRASP_CANDIDATES]) {
    if (!o || !out || o->shape > SHAPE_SPHERE) {
        return -1;
    }
    for (int i = 0; i < 3; i++) {
        if (!(o->size[i] > 0.0)) {
            return -1;
        }
    }
    double R[3][3];
    math3d_mat3_from_quat(o->pose.q, R);
    if (!(fabs(R[2][2]) >= cos(WFS_GRASP_TILT_MAX_RAD)) && o->shape != SHAPE_SPHERE) {
        return -1;
    }

    const double up[3] = {0, 0, 1};
    double height = extent_along(o, R, up);
    double top = o->pose.p[2] + 0.5 * height;
    const int unknown = grasp_height_unknown(o);
    double tool_z = top - WFS_GRASP_DEPTH_FRAC * height;
    if (unknown) {                       /* size[2] is a bound: pinch just above the bottom */
        tool_z = o->pose.p[2] - 0.5 * o->size[2] + 0.5 * WFS_OBJ_MIN_M;
    }
    if (isfinite(support_top_z)) {
        /* Low enough to hold the object, not so low that the fingertips touch the surface it
         * stands on. The tool is only reached to the IK tolerance, so that much more room. */
        double slack = WFS_IK_POS_TOL_M + finger_lever_m() * WFS_IK_ROT_TOL_RAD;
        double least = support_top_z + finger_below_tool_m() + WFS_GRASP_FINGER_CLEAR_M + slack;
        if (unknown && tool_z < least) {
            return 0;                    /* the pinch height does not clear the surface: no grasp */
        }
        tool_z = fmax(tool_z, least);
    }
    double depth = unknown ? 0.5 * WFS_OBJ_MIN_M : top - tool_z;
    if (depth < WFS_GRASP_MIN_DEPTH_M) {
        return 0;                                       /* too flat to hold */
    }

    double yaws[WFS_GRASP_CANDIDATES];
    int n_yaw;
    if (o->shape == SHAPE_BOX) {
        yaws[0] = atan2(R[1][0], R[0][0]);              /* along the box's own x */
        yaws[1] = yaws[0] + 0.5 * PI;                   /* and its own y         */
        n_yaw = 2;
    } else {
        n_yaw = WFS_GRASP_CANDIDATES;
        for (int k = 0; k < n_yaw; k++) {
            yaws[k] = wrist_yaw_rad + PI * k / n_yaw;
        }
    }

    int n = 0;
    for (int k = 0; k < n_yaw; k++) {
        wfs_grasp_t g;
        g.yaw_rad = nearest_half_turn(yaws[k], wrist_yaw_rad);
        const double close[3] = {cos(g.yaw_rad), sin(g.yaw_rad), 0.0};
        g.width_m = extent_along(o, R, close);
        g.margin_m = fmin(g.width_m - WFS_ARM_GRIP_MIN_M, WFS_ARM_GRIP_MAX_M - g.width_m);
        if (g.margin_m < 0.0) {
            continue;
        }
        g.depth_m = depth;
        math3d_set_v3(g.tool.p, o->pose.p[0], o->pose.p[1], tool_z);
        tool_quat(g.yaw_rad, g.tool.q);
        int i = n++;                                    /* insertion sort, best first */
        for (; i > 0 && better(&g, &out[i - 1], wrist_yaw_rad); i--) {
            out[i] = out[i - 1];
        }
        out[i] = g;
    }
    return n;
}

int grasp_raise(const wfs_object_t *o, const wfs_grasp_t *g, wfs_grasp_t *out) {
    if (!o || !g || !out || o->shape == SHAPE_SPHERE || grasp_height_unknown(o)) {
        return 0;
    }
    double lift = fmin(WFS_GRASP_RAISE_M, g->depth_m - 2.0 * WFS_GRASP_MIN_DEPTH_M);
    if (!(lift >= 0.003)) {
        return 0;
    }
    *out = *g;
    out->tool.p[2] += lift;
    out->depth_m -= lift;
    return 1;
}
