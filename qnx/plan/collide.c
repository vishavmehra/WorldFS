/* qnx/plan/collide.c -- see collide.h. Pure: standard C and our own headers only. */
#include <math.h>
#include <stddef.h>

#include "collide.h"
#include "math3d.h"
#include "arm_capsules.gen.h"
#include "arm_model.gen.h"

/* Numerical floors, not tunables. Squared lengths below this count as zero-length (1 nm). */
#define DEGENERATE_SQ   1.0e-18
/* sin^2 of the angle below which two segments count as parallel. */
#define PARALLEL_SIN_SQ 1.0e-12
/* Golden-section stops when the bracket (a fraction of the segment) is this small. */
#define SEARCH_BRACKET  1.0e-9
#define SEARCH_MAX_ITER 100
#define GOLDEN          0.6180339887498949
#define FAR_M           1.0e9

static double clamp01(double x) {
    return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x);
}

double collide_dist_point_seg(const double p[3], const double a[3], const double b[3],
                              double *t_out) {
    double ab[3], ap[3], q[3];
    math3d_sub_v3(b, a, ab);
    math3d_sub_v3(p, a, ap);
    double len_sq = math3d_dot_v3(ab, ab);
    double t = len_sq > DEGENERATE_SQ ? clamp01(math3d_dot_v3(ap, ab) / len_sq) : 0.0;
    math3d_axpy_v3(a, t, ab, q);
    if (t_out) {
        *t_out = t;
    }
    return math3d_dist_v3(p, q);
}

/* Closest points of two segments, after the classic clamp-and-recompute scheme: solve the
 * unconstrained 2x2 system for the infinite lines, clamp s into 0..1, recompute t, clamp t,
 * recompute s. Parallel lines make the system singular; then s = 0 is a valid start and the
 * clamp steps move to the true closest endpoint pair. */
double collide_dist_seg_seg(const double a0[3], const double a1[3],
                            const double b0[3], const double b1[3]) {
    double d1[3], d2[3], r[3];
    math3d_sub_v3(a1, a0, d1);
    math3d_sub_v3(b1, b0, d2);
    math3d_sub_v3(a0, b0, r);
    double a = math3d_dot_v3(d1, d1);
    double e = math3d_dot_v3(d2, d2);
    double f = math3d_dot_v3(d2, r);
    double s = 0.0, t = 0.0;

    if (a <= DEGENERATE_SQ && e <= DEGENERATE_SQ) {
        /* both are points */
    } else if (a <= DEGENERATE_SQ) {
        t = clamp01(f / e);
    } else {
        double c = math3d_dot_v3(d1, r);
        if (e <= DEGENERATE_SQ) {
            s = clamp01(-c / a);
        } else {
            double b = math3d_dot_v3(d1, d2);
            double denom = a * e - b * b;
            if (denom > PARALLEL_SIN_SQ * a * e) {
                s = clamp01((b * f - c * e) / denom);
            }
            t = (b * s + f) / e;
            if (t < 0.0) {
                t = 0.0;
                s = clamp01(-c / a);
            } else if (t > 1.0) {
                t = 1.0;
                s = clamp01((b - c) / a);
            }
        }
    }
    double pa[3], pb[3];
    math3d_axpy_v3(a0, s, d1, pa);
    math3d_axpy_v3(b0, t, d2, pb);
    return math3d_dist_v3(pa, pb);
}

/* Distance from p, given in the box's own axes, to the axis-aligned box of half extents h. */
static double aabb_dist(const double p[3], const double h[3]) {
    double sum = 0.0;
    for (int i = 0; i < 3; i++) {
        double e = fabs(p[i]) - h[i];
        if (e > 0.0) {
            sum += e * e;
        }
    }
    return sqrt(sum);
}

/* p into the box frame: R^T (p - centre). */
static void to_box_frame(const wfs_obb_t *box, const double p[3], double o[3]) {
    double d[3], qc[4];
    math3d_sub_v3(p, box->pose.p, d);
    math3d_conj_quat(box->pose.q, qc);
    math3d_rotate_v3(qc, d, o);
}

double collide_dist_point_box(const double p[3], const wfs_obb_t *box) {
    double l[3];
    to_box_frame(box, p, l);
    return aabb_dist(l, box->half);
}

/* Distance from the point a + t (b - a) to the box, as a function of t in 0..1. The distance
 * to a convex set is convex, and composing it with an affine map keeps it convex, so a
 * golden-section search finds the minimum. Any plateau (the segment inside the box reads 0)
 * is also convex and harmless: either bracket choice keeps a minimiser. */
static double seg_box_at(const double la[3], const double ld[3], const double h[3], double t) {
    double p[3];
    math3d_axpy_v3(la, t, ld, p);
    return aabb_dist(p, h);
}

double collide_dist_seg_box(const double a[3], const double b[3], const wfs_obb_t *box) {
    double la[3], lb[3], ld[3];
    to_box_frame(box, a, la);
    to_box_frame(box, b, lb);
    math3d_sub_v3(lb, la, ld);

    double lo = 0.0, hi = 1.0;
    double c = hi - GOLDEN * (hi - lo), d = lo + GOLDEN * (hi - lo);
    double fc = seg_box_at(la, ld, box->half, c), fd = seg_box_at(la, ld, box->half, d);
    for (int i = 0; i < SEARCH_MAX_ITER && hi - lo > SEARCH_BRACKET; i++) {
        if (fc < fd) {
            hi = d; d = c; fd = fc;
            c = hi - GOLDEN * (hi - lo);
            fc = seg_box_at(la, ld, box->half, c);
        } else {
            lo = c; c = d; fc = fd;
            d = lo + GOLDEN * (hi - lo);
            fd = seg_box_at(la, ld, box->half, d);
        }
    }
    /* The ends are exact answers when the minimum sits at an end of the segment. */
    double best = fc < fd ? fc : fd;
    double f0 = aabb_dist(la, box->half), f1 = aabb_dist(lb, box->half);
    if (f0 < best) {
        best = f0;
    }
    if (f1 < best) {
        best = f1;
    }
    return best;
}

double collide_clear_capsule_capsule(const wfs_capsule_t *c1, const wfs_capsule_t *c2) {
    return collide_dist_seg_seg(c1->a, c1->b, c2->a, c2->b) - c1->r - c2->r;
}

double collide_clear_capsule_sphere(const wfs_capsule_t *c, const wfs_sphere_t *s) {
    return collide_dist_point_seg(s->c, c->a, c->b, NULL) - c->r - s->r;
}

double collide_clear_sphere_box(const wfs_sphere_t *s, const wfs_obb_t *box) {
    return collide_dist_point_box(s->c, box) - s->r;
}

double collide_clear_capsule_box(const wfs_capsule_t *c, const wfs_obb_t *box) {
    return collide_dist_seg_box(c->a, c->b, box) - c->r;
}

/* Axes shorter than this are taken as parallel pairs (their cross product is no axis). */
#define SAT_AXIS_MIN   1.0e-6

/* Gap along axis L (any length) between boxes whose axes are in ax, bx (as rows). */
static double gap_along(const double L0[3], const double ax[3][3], const double ha[3],
                        const double bx[3][3], const double hb[3], const double t[3]) {
    double L[3];
    math3d_copy_v3(L0, L);
    if (math3d_norm_v3(L) < SAT_AXIS_MIN) {
        return -FAR_M;
    }
    math3d_normalize_v3(L);
    double ra = 0.0, rb = 0.0;
    for (int k = 0; k < 3; k++) {
        ra += ha[k] * fabs(math3d_dot_v3(ax[k], L));
        rb += hb[k] * fabs(math3d_dot_v3(bx[k], L));
    }
    return fabs(math3d_dot_v3(t, L)) - ra - rb;
}

double collide_gap_obb_obb(const wfs_obb_t *a, const wfs_obb_t *b) {
    double Ra[3][3], Rb[3][3], ax[3][3], bx[3][3], t[3];
    math3d_mat3_from_quat(a->pose.q, Ra);
    math3d_mat3_from_quat(b->pose.q, Rb);
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++) {
            ax[i][k] = Ra[k][i];             /* axis i of the box, as a row */
            bx[i][k] = Rb[k][i];
        }
    }
    math3d_sub_v3(b->pose.p, a->pose.p, t);
    double best = -FAR_M, L[3];
    for (int i = 0; i < 3; i++) {
        best = fmax(best, gap_along(ax[i], ax, a->half, bx, b->half, t));
        best = fmax(best, gap_along(bx[i], ax, a->half, bx, b->half, t));
        for (int j = 0; j < 3; j++) {
            math3d_cross_v3(ax[i], bx[j], L);
            best = fmax(best, gap_along(L, ax, a->half, bx, b->half, t));
        }
    }
    return best;
}

/* The arm capsule `def`, placed in the bench frame by its kinematic frame. */
static void place_capsule(const wfs_pose_t *frame, const wfs_arm_capsule_def_t *def,
                          wfs_capsule_t *out) {
    math3d_apply_pose(frame, def->a, out->a);
    math3d_apply_pose(frame, def->b, out->b);
    out->r = def->r;
}

/* Smallest clearance of capsule `cap` to any obstacle, or `best` if nothing beats it. */
static double min_clear_obstacles(const wfs_capsule_t *cap, const wfs_obb_t *obstacles, int n,
                                  double best) {
    double mid[3], half_len = 0.5 * math3d_dist_v3(cap->a, cap->b);
    math3d_add_v3(cap->a, cap->b, mid);
    math3d_scale_v3(mid, 0.5, mid);
    for (int k = 0; k < n; k++) {
        /* Exact pruning: a lower bound from bounding spheres. A pair that cannot beat the
         * best so far cannot change the minimum. */
        double lower = math3d_dist_v3(mid, obstacles[k].pose.p)
                       - (half_len + cap->r) - math3d_norm_v3(obstacles[k].half);
        if (lower >= best) {
            continue;
        }
        double clear = collide_clear_capsule_box(cap, &obstacles[k]);
        if (clear < best) {
            best = clear;
        }
    }
    return best;
}

static void place_all(const wfs_pose_t frames[WFS_KIN_NFRAMES],
                      wfs_capsule_t caps[WFS_ARM_NCAPSULES]) {
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        place_capsule(&frames[WFS_ARM_CAPSULES[i].frame], &WFS_ARM_CAPSULES[i], &caps[i]);
    }
}

int collide_check_self(const wfs_pose_t frames[WFS_KIN_NFRAMES], double *min_dist_m) {
    wfs_capsule_t caps[WFS_ARM_NCAPSULES];
    place_all(frames, caps);
    double best = FAR_M;
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        for (int j = i + 1; j < WFS_ARM_NCAPSULES; j++) {
            if (WFS_ARM_SELF_CHECK[i][j]) {
                double clear = collide_clear_capsule_capsule(&caps[i], &caps[j]);
                if (clear < best) {
                    best = clear;
                }
            }
        }
    }
    if (min_dist_m) {
        *min_dist_m = best;
    }
    return best > WFS_COLLISION_MARGIN_M ? 0 : -1;
}

/* The held box in the bench frame, for the tool pose `tool`. */
void collide_place_held_box(const wfs_pose_t *tool, const wfs_held_box_t *h, wfs_obb_t *out) {
    math3d_apply_pose(tool, h->box.pose.p, out->pose.p);
    if (h->upright) {
        math3d_identity_quat(out->pose.q);
    } else {
        math3d_mul_quat(tool->q, h->box.pose.q, out->pose.q);
    }
    math3d_copy_v3(h->box.half, out->half);
}

/* Smallest gap of box `hb` to any obstacle, or `best` if nothing beats it. */
static double min_gap_obstacles(const wfs_obb_t *hb, const wfs_obb_t *obstacles, int n,
                                double best) {
    double reach = math3d_norm_v3(hb->half);
    for (int k = 0; k < n; k++) {
        /* Bounding spheres bound the true distance from below: a box that far away is clear by
         * at least `best`, whatever its (never larger) separating-axis gap says. */
        double lower = math3d_dist_v3(hb->pose.p, obstacles[k].pose.p) - reach -
                       math3d_norm_v3(obstacles[k].half);
        if (lower >= best) {
            continue;
        }
        best = fmin(best, collide_gap_obb_obb(hb, &obstacles[k]));
    }
    return best;
}

int collide_check_arm_with(const wfs_pose_t frames[WFS_KIN_NFRAMES], const wfs_capsule_t *held_tool,
                           const wfs_held_box_t *held_box, const wfs_obb_t *obstacles, int n,
                           const wfs_obb_t *support, double margin_m, double *min_dist_m) {
    wfs_capsule_t caps[WFS_ARM_NCAPSULES];
    place_all(frames, caps);
    double best = FAR_M;
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        if (WFS_ARM_CAPSULES[i].frame != 0) {          /* the base never moves */
            best = min_clear_obstacles(&caps[i], obstacles, n, best);
            if (support && i < WFS_ARM_FIRST_HAND_CAPSULE) {
                best = min_clear_obstacles(&caps[i], support, 1, best);
            }
        }
    }
    const wfs_pose_t *tool = &frames[WFS_KIN_NFRAMES - 1];
    if (held_tool) {
        wfs_capsule_t held;
        math3d_apply_pose(tool, held_tool->a, held.a);
        math3d_apply_pose(tool, held_tool->b, held.b);
        held.r = held_tool->r;
        best = min_clear_obstacles(&held, obstacles, n, best);
    }
    if (held_box) {
        wfs_obb_t hb;
        collide_place_held_box(tool, held_box, &hb);
        best = min_gap_obstacles(&hb, obstacles, n, best);
    }
    if (min_dist_m) {
        *min_dist_m = best;
    }
    if (best <= margin_m) {
        return COLLIDE_BLOCKED;
    }
    return collide_check_self(frames, NULL) == 0 ? 0 : COLLIDE_SELF;
}

int collide_check_arm(const wfs_pose_t frames[WFS_KIN_NFRAMES], const wfs_obb_t *obstacles,
                      int n, double *min_dist_m) {
    return collide_check_arm_with(frames, NULL, NULL, obstacles, n, NULL, WFS_COLLISION_MARGIN_M,
                                  min_dist_m);
}

int collide_check_arm_held(const wfs_pose_t frames[WFS_KIN_NFRAMES],
                           const wfs_capsule_t *held_tool, const wfs_obb_t *obstacles, int n,
                           double *min_dist_m) {
    return collide_check_arm_with(frames, held_tool, NULL, obstacles, n, NULL,
                                  WFS_COLLISION_MARGIN_M, min_dist_m);
}

int collide_check_arm_contact(const wfs_pose_t frames[WFS_KIN_NFRAMES],
                              const wfs_capsule_t *held_tool, const wfs_obb_t *obstacles, int n,
                              const wfs_obb_t *support, double *min_dist_m) {
    return collide_check_arm_with(frames, held_tool, NULL, obstacles, n, support,
                                  WFS_COLLISION_MARGIN_M, min_dist_m);
}

/* How far a finger capsule's far end (the larger z on link 7, the fingertip's end) reaches past
 * the real fingertip, the lowest point of the finger's mesh, which is
 * WFS_ARM_FINGERTIP_BELOW_TOOL_M past the tool point. The capsule is fitted round the whole
 * finger, so its end is a sphere of the finger's width and reaches some millimetres past the
 * flat tip. */
static double finger_end_overreach_m(const wfs_arm_capsule_def_t *c) {
    double end_z = fmax(c->a[2], c->b[2]) + c->r;
    return fmax(0.0, end_z - (WFS_ARM_TOOL_POS[2] + WFS_ARM_FINGERTIP_BELOW_TOOL_M));
}

double collide_lowest_finger_z(const wfs_pose_t frames[WFS_KIN_NFRAMES]) {
    double lowest = FAR_M;
    for (int i = WFS_ARM_FIRST_FINGER_CAPSULE; i < WFS_ARM_NCAPSULES; i++) {
        const wfs_arm_capsule_def_t *d = &WFS_ARM_CAPSULES[i];
        wfs_capsule_t c;
        place_capsule(&frames[d->frame], d, &c);
        double relief = finger_end_overreach_m(d);
        double far_a = d->a[2] > d->b[2] ? relief : 0.0;      /* the tip end's sphere is smaller */
        double far_b = d->a[2] > d->b[2] ? 0.0 : relief;
        lowest = fmin(lowest, fmin(c.a[2] - c.r + far_a, c.b[2] - c.r + far_b));
    }
    return lowest;
}

double collide_box_top_z(const wfs_obb_t *box) {
    double R[3][3], top = box->pose.p[2];
    math3d_mat3_from_quat(box->pose.q, R);
    for (int i = 0; i < 3; i++) {
        top += fabs(R[2][i]) * box->half[i];
    }
    return top;
}

/* How many equal steps of the capsule's cylinder length are tried when fitting a held object. */
#define HELD_FIT_STEPS 16

int collide_make_held_capsule(const wfs_object_t *obj, const wfs_pose_t *tool_at_grasp,
                              wfs_capsule_t *out) {
    if (!obj || !tool_at_grasp || !out || obj->shape > SHAPE_SPHERE) {
        return -1;
    }
    for (int i = 0; i < 3; i++) {
        if (!(obj->size[i] > 0.0)) {
            return -1;
        }
    }
    /* The capsule is a segment along one object axis (unit vector `axis`, half length `a`
     * away from the centre) plus a radius. Cross-section radius `rho` is the distance of the
     * object's farthest points from that axis. */
    double axis[3] = {0.0, 0.0, 1.0}, a, rho;
    if (obj->shape == SHAPE_BOX) {
        int longest = 0;
        for (int i = 1; i < 3; i++) {
            if (obj->size[i] > obj->size[longest]) {
                longest = i;
            }
        }
        double h0 = 0.5 * obj->size[longest], hb, hc;
        hb = 0.5 * obj->size[(longest + 1) % 3];
        hc = 0.5 * obj->size[(longest + 2) % 3];
        axis[2] = 0.0;
        axis[longest] = 1.0;
        a = h0;
        rho = sqrt(hb * hb + hc * hc);
    } else if (obj->shape == SHAPE_CYLINDER) {
        a = 0.5 * obj->size[2];
        rho = obj->size[0];
    } else {
        a = 0.0;
        rho = obj->size[0];
    }
    /* A shorter segment needs a bigger radius, R(L)^2 = rho^2 + (a - L)^2, to still cover the
     * ends. Take the step with the least volume. */
    double best_l = 0.0, best_r = sqrt(rho * rho + a * a), best_v = -1.0;
    for (int k = 0; k <= HELD_FIT_STEPS; k++) {
        double L = a * k / HELD_FIT_STEPS, r = sqrt(rho * rho + (a - L) * (a - L));
        double v = 2.0 * L * r * r + (4.0 / 3.0) * r * r * r;
        if (best_v < 0.0 || v < best_v) {
            best_v = v;
            best_l = L;
            best_r = r;
        }
    }
    wfs_pose_t inv, in_tool;
    math3d_invert_pose(tool_at_grasp, &inv);
    math3d_compose_pose(&inv, &obj->pose, &in_tool);
    double dir[3];
    math3d_rotate_v3(in_tool.q, axis, dir);
    math3d_axpy_v3(in_tool.p, -best_l, dir, out->a);
    math3d_axpy_v3(in_tool.p, best_l, dir, out->b);
    out->r = best_r;
    return 0;
}

int collide_make_held_box(const wfs_object_t *obj, const wfs_pose_t *tool_at_grasp,
                          wfs_held_box_t *out) {
    if (!obj || !tool_at_grasp || !out || obj->shape > SHAPE_SPHERE) {
        return -1;
    }
    for (int i = 0; i < 3; i++) {
        if (!(obj->size[i] > 0.0)) {
            return -1;
        }
    }
    double *h = out->box.half;
    if (obj->shape == SHAPE_BOX) {
        for (int i = 0; i < 3; i++) {
            h[i] = 0.5 * obj->size[i];
        }
    } else {
        math3d_set_v3(h, obj->size[0], obj->size[0],
                      obj->shape == SHAPE_SPHERE ? obj->size[0] : 0.5 * obj->size[2]);
    }
    out->upright = obj->shape != SHAPE_BOX;
    wfs_pose_t inv;
    math3d_invert_pose(tool_at_grasp, &inv);
    math3d_compose_pose(&inv, &obj->pose, &out->box.pose);
    return 0;
}
