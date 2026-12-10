"""Grasp labels by MuJoCo rollout (P1-21, learned grasping).

A hand with two force-driven fingers closes on one object, lifts it and carries it. A candidate is
labelled 1 when the object is still in the hand at the end. The hand follows the plant's gripper
law (plant.GRIP_KP, GRIP_KD, GRIP_V_MAX, per-finger force limit) and the pad boxes of the arm's
hand; the contact settings are the plant's (scene.FRICTION, SOLIMP, IMPRATIO, plant.PAD_CONDIM).

Objects: the three primitives the scene knows (box, cylinder, sphere) and four odd shapes that the
camera still sees as one of those three (a tapered bottle, a stepped cylinder, an L block, an egg).
The target knows only the fitted primitive, the mass and the class's fill factor (the fraction of
the fitted volume that is solid), so the odd shapes are what the fill factor has to explain.

Frames: world z up, the bench top at z = 0. The hand's closing axis is horizontal at heading yaw.

CLI: python host/coproc/grasp_sim.py [--objects N] [--seed S] [--out data/grasp_labels.csv]
"""
import argparse
import csv
import math
import sys
from dataclasses import dataclass, field
from pathlib import Path

import mujoco
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host" / "plant"))
import cfg  # noqa: E402  (numbers come from qnx/common/config.h)

G = 9.81
DT = cfg.get("WFS_CTRL_PERIOD_US") * 1e-6
GRIP_MAX_M = cfg.get("WFS_ARM_GRIP_MAX_M")
GRIP_MIN_M = cfg.get("WFS_ARM_GRIP_MIN_M")
FORCE_N = cfg.get("WFS_ARM_GRIP_FORCE_N")
FORCE_FRAGILE_N = cfg.get("WFS_ARM_GRIP_FORCE_FRAGILE_N")
SQUEEZE_M = cfg.get("WFS_SEG_GRIP_SQUEEZE_M")
DWELL_S = cfg.get("WFS_TRAJ_GRIP_DWELL_MS") / 1000.0
MIN_DEPTH_M = 0.004          # qnx/plan/grasp.h WFS_GRASP_MIN_DEPTH_M
FINGER_BELOW_M = 0.009358    # qnx/plan/arm_model.gen.h: the fingertip is this far below the tool
FINGER_CLEAR_M = 0.003       # qnx/plan/grasp.h WFS_GRASP_FINGER_CLEAR_M
IK_SLACK_M = 0.0014          # IK position tolerance and the finger lever times the angle tolerance
# The same numbers as plant.py; read from there would pull in the whole plant, so they are repeated
# and tests/py/test_grasp_learn.py checks them against it.
GRIP_KP, GRIP_KD, GRIP_V_MAX = 5000.0, 20.0, 0.10
PAD_CONDIM = 4
FRICTION = "0.9 0.005 0.0001"
PAD_FRICTION = "1.0 0.005 0.0001"      # the arm's own pad default; MuJoCo takes the larger
SOLIMP = "0.99 0.999 0.001 0.5 2"
IMPRATIO = 10
PAD_HALF_Z_M = 0.0085        # half height of the finger pad: the patch that touches the object

LIFT_M, LIFT_S = 0.12, 0.6   # the carry the label is taken after: up, then across
CARRY_M, CARRY_S = 0.20, 0.8
SETTLE_S = 0.3
SLIP_MAX_M = 0.012           # the object may move this far relative to the hand and still be held
RISE_FRAC = 0.9              # and it must have risen with the hand

FAMILIES = ("box", "cylinder", "sphere", "taper", "stepped", "ell", "egg")
SHAPE_CODE = {"box": 0, "cylinder": 1, "sphere": 2}   # wfs_shape_e of qnx/common/shm.h


@dataclass
class Obj:
    family: str
    shape: str                    # the fitted primitive: box, cylinder or sphere
    size: tuple                   # as shm.h: box w,d,h; cylinder r,r,h; sphere r,r,r
    mass: float
    fill: float
    geoms: list = field(repr=False, default_factory=list)   # (type, size, pos, extra, volume)
    mesh: tuple = None
    sigma: float = 0.004          # std of the position error of the tool over the object, m


# ---- the objects --------------------------------------------------------------------------------

def _density(rng):
    heavy = rng.random() < 0.15
    return float(rng.uniform(2500, 7800)) if heavy else float(rng.uniform(500, 2700))


def _finish(o, geoms, density):
    vol = sum(g[4] for g in geoms)
    h = o.size[2]
    bbox = (o.size[0] * o.size[1] * h if o.shape == "box" else
            math.pi * o.size[0] ** 2 * h if o.shape == "cylinder" else
            4 / 3 * math.pi * o.size[0] ** 3)
    o.geoms, o.fill, o.mass = geoms, vol / bbox, vol * density
    return o


def _mesh_frustum(r0, r1, h, n=16):
    """Vertices of a frustum, bottom radius r0 at z = -h/2, top radius r1 at z = +h/2."""
    v = []
    for z, r in ((-h / 2, r0), (h / 2, r1)):
        for k in range(n):
            a = 2 * math.pi * k / n
            v += [r * math.cos(a), r * math.sin(a), z]
    return v


def make_object(rng, family):
    d = _density(rng)
    sigma = float(rng.choice([0.002, 0.005, 0.010]))
    if family == "box":
        w, dd, h = rng.uniform(0.015, 0.075), rng.uniform(0.015, 0.075), rng.uniform(0.02, 0.12)
        o = Obj(family, "box", (w, dd, h), 0, 1, sigma=sigma)
        return _finish(o, [("box", (w / 2, dd / 2, h / 2), (0, 0, 0), None, w * dd * h)], d)
    if family == "cylinder":
        r, h = rng.uniform(0.010, 0.038), rng.uniform(0.02, 0.12)
        o = Obj(family, "cylinder", (r, r, h), 0, 1, sigma=sigma)
        return _finish(o, [("cylinder", (r, h / 2), (0, 0, 0), None, math.pi * r * r * h)], d)
    if family == "sphere":
        r = rng.uniform(0.012, 0.038)
        o = Obj(family, "sphere", (r, r, r), 0, 1, sigma=sigma)
        return _finish(o, [("sphere", (r,), (0, 0, 0), None, 4 / 3 * math.pi * r ** 3)], d)
    if family == "taper":                      # a bottle: one end narrower
        r0, h = rng.uniform(0.020, 0.038), rng.uniform(0.04, 0.12)
        t = rng.uniform(0.35, 0.95)
        r1 = r0 * t
        if rng.random() < 0.5:
            r0, r1 = r1, r0
        rm = max(r0, r1)
        vol = math.pi * h / 3 * (r0 * r0 + r0 * r1 + r1 * r1)
        o = Obj(family, "cylinder", (rm, rm, h), 0, 1, sigma=sigma)
        o.mesh = ("taper", _mesh_frustum(r0, r1, h))
        return _finish(o, [("mesh", ("taper",), (0, 0, 0), None, vol)], d)
    if family == "stepped":                    # two stacked cylinders of different radius
        ra, rb = rng.uniform(0.018, 0.038), rng.uniform(0.010, 0.030)
        ha, hb = rng.uniform(0.02, 0.06), rng.uniform(0.02, 0.06)
        h = ha + hb
        o = Obj(family, "cylinder", (max(ra, rb), max(ra, rb), h), 0, 1, sigma=sigma)
        gs = [("cylinder", (ra, ha / 2), (0, 0, -h / 2 + ha / 2), None, math.pi * ra * ra * ha),
              ("cylinder", (rb, hb / 2), (0, 0, h / 2 - hb / 2), None, math.pi * rb * rb * hb)]
        return _finish(o, gs, d)
    if family == "ell":                        # an L block: a slab and an upright at one end
        w, dd, h = rng.uniform(0.04, 0.075), rng.uniform(0.02, 0.07), rng.uniform(0.04, 0.11)
        hb, wu = rng.uniform(0.012, 0.03), rng.uniform(0.012, 0.03)
        o = Obj(family, "box", (w, dd, h), 0, 1, sigma=sigma)
        gs = [("box", (w / 2, dd / 2, hb / 2), (0, 0, -h / 2 + hb / 2), None, w * dd * hb),
              ("box", (wu / 2, dd / 2, (h - hb) / 2), (-w / 2 + wu / 2, 0, hb / 2), None,
               wu * dd * (h - hb))]
        return _finish(o, gs, d)
    # egg: an ellipsoid
    a, c = rng.uniform(0.015, 0.038), rng.uniform(0.02, 0.06)
    o = Obj(family, "cylinder", (a, a, 2 * c), 0, 1, sigma=sigma)
    return _finish(o, [("ellipsoid", (a, a, c), (0, 0, 0), None, 4 / 3 * math.pi * a * a * c)], d)


# ---- the candidates -----------------------------------------------------------------------------

@dataclass
class Cand:
    yaw: float          # heading of the closing axis, rad, bench frame
    tool_z: float       # tool point height above the bench, m
    force: float
    dx: float           # the tool point's error along x and y, m (what position noise does)
    dy: float


def height(o):
    """Extent along z: the box and cylinder size[2]; a sphere is as tall as it is wide."""
    return 2 * o.size[0] if o.shape == "sphere" else o.size[2]


def extent(o, yaw):
    """Extent of the fitted primitive along the closing axis at heading yaw (object axes = world)."""
    if o.shape == "box":
        return o.size[0] * abs(math.cos(yaw)) + o.size[1] * abs(math.sin(yaw))
    return 2 * o.size[0]


def candidates(rng, o, n):
    """n candidates the planner could produce: a closing heading, a pinch height, a force."""
    out, h = [], height(o)
    for k in range(n):
        if o.shape == "box" and k < 2:
            yaw = k * math.pi / 2                       # the box's own axes first
        elif o.shape == "box":
            yaw = float(rng.uniform(0, math.pi / 2))    # then a skewed pinch
        else:
            yaw = float(rng.uniform(0, math.pi))
        width = extent(o, yaw)
        if not GRIP_MIN_M <= width <= GRIP_MAX_M:
            continue
        frac = float(rng.uniform(0.15, 0.85)) if k else 0.5
        tool_z = max(h - frac * h, FINGER_BELOW_M + FINGER_CLEAR_M + IK_SLACK_M)
        if h - tool_z < MIN_DEPTH_M:
            continue
        force = FORCE_FRAGILE_N if rng.random() < 0.3 else FORCE_N
        e = np.clip(rng.normal(0, o.sigma, 2), -2.5 * o.sigma, 2.5 * o.sigma)
        out.append(Cand(yaw, tool_z, force, float(e[0]), float(e[1])))
    return out


def derived(o, c):
    """The numbers qnx/plan/grasp.h would hand to the scorer for this candidate."""
    h = height(o)
    width = extent(o, c.yaw)
    depth = h - c.tool_z
    skew = abs(math.sin(2 * c.yaw)) if o.shape == "box" else 0.0
    return dict(width=width, margin=min(width - GRIP_MIN_M, GRIP_MAX_M - width), depth=depth,
                skew=skew)


# ---- the rollout --------------------------------------------------------------------------------

def _geom_xml(g, i, idx):
    kind, size, pos, _extra, vol = g
    p = " ".join(f"{x:.6g}" for x in pos)
    common = f'friction="{FRICTION}" solimp="{SOLIMP}" density="{{rho}}" condim="4"'
    if kind == "mesh":
        return f'<geom type="mesh" mesh="{size[0]}" pos="{p}" {common}/>'
    s = " ".join(f"{x:.6g}" for x in size)
    return f'<geom type="{kind}" size="{s}" pos="{p}" {common}/>'


def _finger_xml(side):
    """One finger at +y (side=1) or -y (side=-1). The finger frame is at the closing plane; the
    pads' inner faces are in it, as in the arm model (small pads proud by 1.5 mm of the big one)."""
    s = side
    pad = f'condim="{PAD_CONDIM}" friction="{PAD_FRICTION}" solimp="{SOLIMP}"'
    boxes = [((0.0055, s * 0.002, -0.0055), (0.003, 0.002, 0.003)),
             ((-0.0055, s * 0.002, -0.0055), (0.003, 0.002, 0.003)),
             ((0.0055, s * 0.002, 0.005), (0.003, 0.002, 0.0035)),
             ((-0.0055, s * 0.002, 0.005), (0.003, 0.002, 0.0035)),
             ((0, s * 0.0055, 0), (0.0085, 0.004, 0.0085)),
             ((0, s * 0.0055, 0.027), (0.0095, 0.004, 0.0185))]
    return "".join('<geom type="box" size="%s" pos="%s" %s/>' % (
        " ".join(f"{x:.6g}" for x in sz), " ".join(f"{x:.6g}" for x in ps), pad)
        for ps, sz in boxes)


def build_xml(o, c):
    """MJCF for one rollout: the object standing on the bench, the hand over it."""
    h = height(o)
    rho = o.mass / sum(g[4] for g in o.geoms)
    geoms = "".join(_geom_xml(g, 0, 0).replace("{rho}", f"{rho:.6g}") for g in o.geoms)
    assets = ""
    if o.mesh:
        assets = f'<asset><mesh name="{o.mesh[0]}" vertex="{" ".join(f"{v:.6g}" for v in o.mesh[1])}"/></asset>'
    x0, y0 = c.dx, c.dy       # the hand starts this far off the object's centre
    yaw = c.yaw - math.pi / 2     # turns the hand's closing axis (its y) to heading c.yaw
    return f"""<mujoco>
  <option timestep="{DT:.6g}" integrator="implicitfast" gravity="0 0 -{G}" impratio="{IMPRATIO}"/>
  {assets}
  <worldbody>
    <geom name="bench" type="plane" size="1 1 0.1" pos="0 0 0" friction="{FRICTION}"/>
    <body name="obj" pos="0 0 {h / 2 + 0.0005:.6g}">
      <freejoint name="objfree"/>
      {geoms}
    </body>
    <body name="carrier" pos="{c.dx:.6g} {c.dy:.6g} {c.tool_z:.6g}" gravcomp="1">
      <joint name="sx" type="slide" axis="1 0 0" armature="1" damping="50"/>
      <joint name="sy" type="slide" axis="0 1 0" armature="1" damping="50"/>
      <joint name="sz" type="slide" axis="0 0 1" armature="1" damping="50"/>
      <inertial pos="0 0 0" mass="1" diaginertia="0.01 0.01 0.01"/>
      <body name="hand" euler="0 0 {math.degrees(yaw):.8g}" gravcomp="1">
        <geom type="box" size="0.03 0.09 0.02" pos="0 0 0.0645" contype="0" conaffinity="1"
              friction="{PAD_FRICTION}"/>
        <body name="lf" gravcomp="1">
          <joint name="fj1" type="slide" axis="0 1 0" range="0 0.04" armature="0.1" damping="1"/>
          <inertial pos="0 0 0" mass="0.015" diaginertia="2.4e-6 2.4e-6 7.5e-7"/>
          {_finger_xml(1)}
        </body>
        <body name="rf" gravcomp="1">
          <joint name="fj2" type="slide" axis="0 -1 0" range="0 0.04" armature="0.1" damping="1"/>
          <inertial pos="0 0 0" mass="0.015" diaginertia="2.4e-6 2.4e-6 7.5e-7"/>
          {_finger_xml(-1)}
        </body>
      </body>
    </body>
  </worldbody>
  <equality><joint joint1="fj1" joint2="fj2" solimp="0.95 0.99 0.001" solref="0.005 1"/></equality>
  <actuator>
    <position name="ax" joint="sx" kp="40000" kv="800"/>
    <position name="ay" joint="sy" kp="40000" kv="800"/>
    <position name="az" joint="sz" kp="40000" kv="800"/>
  </actuator>
</mujoco>"""


def _ease(t):
    return 0.5 * (1 - math.cos(math.pi * min(max(t, 0.0), 1.0)))


def rollout(o, c):
    """Runs one candidate. Returns (label, metrics dict)."""
    m = mujoco.MjModel.from_xml_string(build_xml(o, c))
    d = mujoco.MjData(m)
    J, B = mujoco.mjtObj.mjOBJ_JOINT, mujoco.mjtObj.mjOBJ_BODY
    jid = [mujoco.mj_name2id(m, J, n) for n in ("fj1", "fj2")]
    qadr = [m.jnt_qposadr[j] for j in jid]
    dadr = [m.jnt_dofadr[j] for j in jid]
    oid, cid = mujoco.mj_name2id(m, B, "obj"), mujoco.mj_name2id(m, B, "carrier")
    d.qpos[qadr] = GRIP_MAX_M / 2
    width = extent(o, c.yaw)
    target = max(width - SQUEEZE_M, 0.0) / 2
    gset = GRIP_MAX_M / 2
    t_close = (GRIP_MAX_M / 2 - target) / GRIP_V_MAX
    t_go = t_close + DWELL_S
    n = lambda s: int(round(s / DT))   # noqa: E731
    force = max(c.force, 0.0)
    rel0 = None
    for k in range(n(t_go) + n(LIFT_S) + n(CARRY_S) + n(SETTLE_S)):
        t = k * DT
        gset += np.clip(target - gset, -GRIP_V_MAX * DT, GRIP_V_MAX * DT)
        f = GRIP_KP * (gset - d.qpos[qadr]) - GRIP_KD * d.qvel[dadr]
        d.qfrc_applied[dadr] = np.clip(f, -force, force)
        tt = t - t_go
        d.ctrl[:] = [CARRY_M * _ease((tt - LIFT_S) / CARRY_S), 0.0, LIFT_M * _ease(tt / LIFT_S)]
        mujoco.mj_step(m, d)
        if rel0 is None and t >= t_go:
            rel0 = d.xpos[oid] - d.xpos[cid]
    rel = d.xpos[oid] - d.xpos[cid]
    rise = float(d.xpos[oid][2] - (height(o) / 2 + 0.0005))
    slip = float(np.linalg.norm(rel - rel0))
    ok = bool(np.all(np.isfinite(d.qpos))) and rise >= RISE_FRAC * LIFT_M and slip <= SLIP_MAX_M
    return int(ok), dict(rise=rise, slip=slip)


# ---- the data set -------------------------------------------------------------------------------

COLUMNS = ["obj", "family", "shape", "sx", "sy", "sz", "mass", "fill", "sigma", "yaw", "tool_z",
           "force", "dx", "dy", "width", "margin", "depth", "skew", "label", "rise", "slip"]


def _roll(task):
    return rollout(*task)


def build(n_objects, seed, per_object=6, jobs=1, log=None):
    """Rollouts for n_objects objects, seven shape families in turn. The candidates are drawn
    first, in one seeded stream, so the file does not depend on how many jobs run."""
    rng = np.random.default_rng(seed)
    tasks = []
    for i in range(n_objects):
        fam = FAMILIES[i % len(FAMILIES)]
        o = make_object(rng, fam)
        tasks += [(i, o, c) for c in candidates(rng, o, per_object)]
    work = [(o, c) for _i, o, c in tasks]
    if jobs > 1:
        from concurrent.futures import ProcessPoolExecutor
        with ProcessPoolExecutor(jobs) as ex:
            results = list(ex.map(_roll, work, chunksize=8))
    else:
        results = [_roll(w) for w in work]
    rows = []
    for (i, o, c), (label, met) in zip(tasks, results):
        dv = derived(o, c)
        rows.append(dict(obj=i, family=o.family, shape=SHAPE_CODE[o.shape], sx=o.size[0],
                         sy=o.size[1], sz=o.size[2], mass=o.mass, fill=o.fill, sigma=o.sigma,
                         yaw=c.yaw, tool_z=c.tool_z, force=c.force, dx=c.dx, dy=c.dy,
                         width=dv["width"], margin=dv["margin"], depth=dv["depth"],
                         skew=dv["skew"], label=label, rise=met["rise"], slip=met["slip"]))
    if log:
        log(f"{n_objects} objects, {len(rows)} rollouts")
    return rows


def write_csv(rows, path):
    with open(path, "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(COLUMNS)
        for r in rows:
            w.writerow([f"{r[k]:.6g}" if isinstance(r[k], float) else r[k] for k in COLUMNS])


def read_csv(path):
    with open(path, newline="") as f:
        out = []
        for r in csv.DictReader(f):
            out.append({k: (r[k] if k == "family" else float(r[k])) for k in COLUMNS})
    for r in out:
        r["obj"], r["shape"], r["label"] = int(r["obj"]), int(r["shape"]), int(r["label"])
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--objects", type=int, default=560)
    ap.add_argument("--seed", type=int, default=20261210)
    ap.add_argument("--per-object", type=int, default=6)
    ap.add_argument("--jobs", type=int, default=1, help="processes; the result does not depend on it")
    ap.add_argument("--out", type=Path, default=ROOT / "data" / "grasp_labels.csv")
    a = ap.parse_args(argv)
    rows = build(a.objects, a.seed, a.per_object, a.jobs, log=lambda s: print(s, flush=True))
    write_csv(rows, a.out)
    pos = sum(r["label"] for r in rows)
    print(f"wrote {len(rows)} rollouts, {pos} held ({pos / len(rows):.3f}) to {a.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
