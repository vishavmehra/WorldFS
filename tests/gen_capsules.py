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
"""
import argparse
import os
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

    lines = [
        "/* qnx/plan/arm_capsules.gen.h",
        " *",
        " * GENERATED by tests/gen_capsules.py from the arm model. Do not edit by hand.",
        " * One capsule per link, plus the hand and both fingers. Endpoints a and b are in the",
        " * body frame of kinematic frame `frame` (kin.h: frames[0] = base ... frames[7] = link 7;",
        " * the hand and fingers ride on frame 7, fingers fitted fully open). Units: metres.",
        " * Each capsule encloses every vertex of its collision geometry (checked by the generator).",
        " */",
        "#ifndef WFS_ARM_CAPSULES_GEN_H",
        "#define WFS_ARM_CAPSULES_GEN_H",
        "",
        "#define WFS_ARM_NCAPSULES %d" % len(rows),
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
    lines += ["};", "", "#endif /* WFS_ARM_CAPSULES_GEN_H */", ""]
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w", newline="\n") as f:
        f.write("\n".join(lines))
    print("wrote", args.out)


if __name__ == "__main__":
    main()
