#!/usr/bin/env python3
"""gen_capsules.py -- fit one capsule per arm link to its collision geometry.

Writes qnx/plan/arm_capsules.gen.h. Run from the repository root:

    python tests/gen_capsules.py --model <arm model xml> [--out qnx/plan/arm_capsules.gen.h]

For every link body (and the hand and each finger) it gathers the vertices of the body's
collision geoms (group 3: meshes and boxes), then fits a capsule that encloses all of them:

  1. axis = principal axis of the vertex cloud (PCA, largest eigenvalue);
  2. radius r = largest perpendicular distance of any vertex to that axis line;
  3. the segment is the vertex span along the axis, shrunk at each end by the largest amount
     that still leaves every vertex inside the capsule (the hemispherical caps fill the ends).

Endpoints are written in the body frame of the kinematic frame that carries the capsule, the
same frames as kin.h: frames[0] = base ... frames[7] = link 7. The hand and both fingers are
rigid with link 7, so they are written in frame 7. Fingers are fitted fully open, the widest
the gripper gets, so the capsule never under-covers them.

The enclosure is verified before writing: the script exits non-zero if any vertex lies outside
its capsule by more than 1e-9 m.

It also writes the self-collision table WFS_ARM_SELF_CHECK: entry [i][j] is 1 when capsules i
and j must be checked against each other. A pair is left out (0) when
  * the two ride on the same or neighbouring frames (rigid or joined by one joint);
  * the model excludes the bodies from contact (<contact><exclude>);
  * the capsules are already within WFS_COLLISION_MARGIN_M of each other (or overlap) in the
    model's "home" keyframe, or at mid-range if there is no keyframe. The check itself uses the
    margin, so a pair that fails it in a pose the arm is known to take would block every plan.
"""
import argparse
import os
import re
import sys

import mujoco
import numpy as np

DEFAULT_MODEL = "host/plant/models/menagerie/franka_emika_panda/panda.xml"
DEFAULT_OUT = "qnx/plan/arm_capsules.gen.h"
COLLISION_GROUP = 3
# (body name, kinematic frame index that carries it)
BODIES = [("link%d" % i, i) for i in range(8)] + [
    ("hand", 7), ("left_finger", 7), ("right_finger", 7)]
NAMES = ["link%d" % i for i in range(8)] + ["hand", "left_finger", "right_finger"]
FINGER_OPEN_M = 0.04
assert NAMES[-3:] == ["hand", "left_finger", "right_finger"]   # the generated indices rely on it


def body_vertices_world(model, data, body_id):
    """All collision-geom vertices of one body in the world frame (arm at q = 0)."""
    pts = []
    for g in range(model.ngeom):
        if model.geom_bodyid[g] != body_id or model.geom_group[g] != COLLISION_GROUP:
            continue
        rot = data.geom_xmat[g].reshape(3, 3)
        pos = data.geom_xpos[g]
        if model.geom_type[g] == mujoco.mjtGeom.mjGEOM_MESH:
            m = model.geom_dataid[g]
            adr, num = model.mesh_vertadr[m], model.mesh_vertnum[m]
            local = model.mesh_vert[adr:adr + num].astype(float)
        elif model.geom_type[g] == mujoco.mjtGeom.mjGEOM_BOX:
            h = model.geom_size[g]
            local = np.array([[sx * h[0], sy * h[1], sz * h[2]]
                              for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)])
        else:
            raise SystemExit("unsupported collision geom type %d" % model.geom_type[g])
        pts.append(local @ rot.T + pos)
    if not pts:
        raise SystemExit("no collision geoms on body %d" % body_id)
    return np.vstack(pts)


def fit_capsule(pts):
    """Return (a, b, r): the capsule segment endpoints and radius that enclose pts."""
    c = pts.mean(axis=0)
    w, v = np.linalg.eigh(np.cov((pts - c).T))
    axis = v[:, int(np.argmax(w))]
    t = (pts - c) @ axis
    perp = np.linalg.norm((pts - c) - np.outer(t, axis), axis=1)
    r = float(perp.max())
    t0, t1 = float(t.min()), float(t.max())
    reach = np.sqrt(np.maximum(r * r - perp * perp, 0.0))
    s_lo = float(np.min(t - t0 + reach))     # most the low end can move in
    s_hi = float(np.min(t1 - t + reach))     # most the high end can move in
    if s_lo + s_hi > t1 - t0:                # segment would invert: collapse to its middle
        mid = 0.5 * (t0 + t1)
        t0 = t1 = mid
    else:
        t0, t1 = t0 + s_lo, t1 - s_hi
    return c + axis * t0, c + axis * t1, r


def dist_to_segment(pts, a, b):
    ab = b - a
    den = float(ab @ ab)
    u = np.zeros(len(pts)) if den == 0.0 else np.clip((pts - a) @ ab / den, 0.0, 1.0)
    return np.linalg.norm(pts - (a + np.outer(u, ab)), axis=1)


def seg_dist(p1, q1, p2, q2):
    """Distance between segments p1q1 and p2q2 (clamp and recompute, as in collide.c)."""
    d1, d2, r = q1 - p1, q2 - p2, p1 - p2
    a, e, f = float(d1 @ d1), float(d2 @ d2), float(d2 @ r)
    s = t = 0.0
    if a > 1e-18 and e > 1e-18:
        c, b = float(d1 @ r), float(d1 @ d2)
        den = a * e - b * b
        if den > 1e-12 * a * e:
            s = min(max((b * f - c * e) / den, 0.0), 1.0)
        t = (b * s + f) / e
        if t < 0.0:
            t, s = 0.0, min(max(-c / a, 0.0), 1.0)
        elif t > 1.0:
            t, s = 1.0, min(max((b - c) / a, 0.0), 1.0)
    elif a > 1e-18:
        s = min(max(-float(d1 @ r) / a, 0.0), 1.0)
    elif e > 1e-18:
        t = min(max(f / e, 0.0), 1.0)
    return float(np.linalg.norm((p1 + s * d1) - (p2 + t * d2)))


def read_margin(path):
    """WFS_COLLISION_MARGIN_M from config.h, so the table and the check cannot disagree."""
    text = open(path).read()
    m = re.search(r"#define\s+WFS_COLLISION_MARGIN_M\s+([0-9.eE+-]+)", text)
    if not m:
        sys.exit("WFS_COLLISION_MARGIN_M not found in " + path)
    return float(m.group(1))


def home_pose(model, data):
    """Put the arm in the model's home keyframe (else mid-range). Returns the label used."""
    mujoco.mj_resetData(model, data)
    names = [model.key(k).name for k in range(model.nkey)]
    if model.nkey > 0:
        k = names.index("home") if "home" in names else 0
        data.qpos[:] = model.key_qpos[k]
        label = "keyframe " + names[k]
    else:
        for j in range(model.njnt):
            lo, hi = model.jnt_range[j]
            data.qpos[model.jnt_qposadr[j]] = 0.5 * (lo + hi)
        label = "mid-range"
    mujoco.mj_kinematics(model, data)
    return label


def self_check_table(model, data, rows, margin):
    """Matrix of capsule pairs to check against each other, plus why the others are left out."""
    n = len(rows)
    label = home_pose(model, data)
    world = []
    for lab, frame, a, b, r, _ in rows:
        body = model.body("link%d" % frame).id
        pos, rot = data.xpos[body], data.xmat[body].reshape(3, 3)
        world.append((pos + rot @ a, pos + rot @ b, r))
    excluded = set()
    for sig in model.exclude_signature:
        b1, b2 = int(sig) >> 16, int(sig) & 0xFFFF
        n1, n2 = model.body(b1).name, model.body(b2).name
        for i, ri in enumerate(rows):
            for j, rj in enumerate(rows):
                if ri[0] == n1 and rj[0] == n2:
                    excluded.add((min(i, j), max(i, j)))
    table = [[0] * n for _ in range(n)]
    why = {"adjacent": 0, "excluded": 0, "within margin at home": []}
    for i in range(n):
        for j in range(i + 1, n):
            if abs(rows[i][1] - rows[j][1]) <= 1:
                why["adjacent"] += 1
                continue
            if (i, j) in excluded:
                why["excluded"] += 1
                continue
            gap = seg_dist(world[i][0], world[i][1], world[j][0], world[j][1]) \
                - world[i][2] - world[j][2]
            if gap <= margin:
                why["within margin at home"].append((rows[i][0], rows[j][0], gap))
                continue
            table[i][j] = table[j][i] = 1
    return table, why, label


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--model", default=DEFAULT_MODEL)
    ap.add_argument("--out", default=DEFAULT_OUT)
    args = ap.parse_args()

    model = mujoco.MjModel.from_xml_path(args.model)
    data = mujoco.MjData(model)
    for j in range(model.njnt):                      # fingers open; arm joints stay at 0
        if model.joint(j).name.startswith("finger_joint"):
            data.qpos[model.jnt_qposadr[j]] = FINGER_OPEN_M
    mujoco.mj_kinematics(model, data)

    rows = []
    for (name, frame), label in zip(BODIES, NAMES):
        body = model.body(name).id
        frame_body = model.body("link%d" % frame).id
        world = body_vertices_world(model, data, body)
        origin = data.xpos[frame_body]
        rot = data.xmat[frame_body].reshape(3, 3)
        local = (world - origin) @ rot                # R^T (p - o), row-vector form
        a, b, r = fit_capsule(local)
        worst = float((dist_to_segment(local, a, b) - r).max())
        if worst > 1e-9:
            sys.exit("capsule for %s leaves a vertex outside by %g m" % (label, worst))
        rows.append((label, frame, a, b, r, len(local)))
        print("%-12s frame %d  r=%.4f  len=%.4f  verts=%d"
              % (label, frame, r, float(np.linalg.norm(b - a)), len(local)))

    margin = read_margin(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..",
                                      "qnx", "common", "config.h"))
    table, why, label = self_check_table(model, data, rows, margin)
    n_checked = sum(map(sum, table)) // 2
    print("self-collision: %d pairs checked; left out: %d adjacent, %d excluded, %d within %.3f m "
          "at %s" % (n_checked, why["adjacent"], why["excluded"],
                     len(why["within margin at home"]), margin, label))
    for a_name, b_name, gap in why["within margin at home"]:
        print("  left out (home gap %.4f m): %s - %s" % (gap, a_name, b_name))

    lines = [
        "/* qnx/plan/arm_capsules.gen.h",
        " *",
        " * GENERATED by tests/gen_capsules.py from the arm model. Do not edit by hand.",
        " * One capsule per link, plus the hand and both fingers. Endpoints a and b are in the",
        " * body frame of kinematic frame `frame` (kin.h: frames[0] = base ... frames[7] = link 7;",
        " * the hand and fingers ride on frame 7, fingers fitted fully open). Units: metres.",
        " * Each capsule encloses every vertex of its collision geometry (checked by the generator).",
        " *",
        " * WFS_ARM_SELF_CHECK[i][j] = 1: capsules i and j are checked against each other for",
        " * self-collision. Left out: neighbours in the chain (and anything on the same frame), pairs",
        " * the model excludes from contact, and pairs within the collision margin (%.3f m) in the" % margin,
        " * %s, so that pose is always free. Left out for that last reason:" % label,
    ]
    for a_name, b_name, gap in why["within margin at home"]:
        lines.append(" *   %s - %s (gap %.4f m)" % (a_name, b_name, gap))
    lines += [
        " */",
        "#ifndef WFS_ARM_CAPSULES_GEN_H",
        "#define WFS_ARM_CAPSULES_GEN_H",
        "",
        "#define WFS_ARM_NCAPSULES %d" % len(rows),
        "/* Capsules from FIRST_HAND on are the hand and the fingers; from FIRST_FINGER on, the",
        " * fingers only (contact stages: collide.h). */",
        "#define WFS_ARM_FIRST_HAND_CAPSULE   %d" % NAMES.index("hand"),
        "#define WFS_ARM_FIRST_FINGER_CAPSULE %d" % NAMES.index("left_finger"),
        "",
        "typedef struct {",
        "    int    frame;      /* index into the frames[] array of kin_compute_frames */",
        "    double a[3];       /* segment end, in that frame's body coordinates       */",
        "    double b[3];       /* segment end                                         */",
        "    double r;          /* radius                                              */",
        "} wfs_arm_capsule_def_t;",
        "",
        "static const wfs_arm_capsule_def_t WFS_ARM_CAPSULES[WFS_ARM_NCAPSULES] = {",
    ]
    for label, frame, a, b, r, _ in rows:
        lines.append("    {%d, {%.9f, %.9f, %.9f}, {%.9f, %.9f, %.9f}, %.9f},   /* %s */"
                     % (frame, *a, *b, r, label))
    lines += ["};", "",
              "/* Row i, column j: 1 when capsule i is checked against capsule j (symmetric). */",
              "static const unsigned char WFS_ARM_SELF_CHECK[WFS_ARM_NCAPSULES][WFS_ARM_NCAPSULES] = {"]
    for (lab, *_), row in zip(rows, table):
        lines.append("    {%s},   /* %s */" % (",".join(str(v) for v in row), lab))
    lines += ["};", "", "#endif /* WFS_ARM_CAPSULES_GEN_H */", ""]
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w", newline="\n") as f:
        f.write("\n".join(lines))
    print("wrote", args.out)


if __name__ == "__main__":
    main()
