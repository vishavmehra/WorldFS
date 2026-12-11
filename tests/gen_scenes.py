#!/usr/bin/env python3
"""Generate the scene set (testing.md 6): scene_NN.xml and scene_NN.truth.json.

    python tests/gen_scenes.py --seed 20261208

Every scene uses the places of the warehouse layout (tests/scenes/warehouse.yaml) and holds 4 to 12
objects of random classes, each on a random place at a random yaw. Objects are placed so that
their footprints do not overlap at spawn (up to TRIES tries each; an object with no slot is
skipped and counted in the truth file). The scene is then loaded in the plant and settled with
the arm at its ready pose, and the truth is READ BACK from the plant, so it holds where things
really ended up, including objects that fell: their parent is "floor" and they are kept
(testing.md 6.1: counted, not curated).

Randomness: numpy.random.default_rng(seed) only, one stream consumed in a fixed order, so the
output is a pure function of (seed, count) and scene N does not depend on how many follow it.
Freeze the seed once results are recorded; if the generator changes, bump SET_VERSION.
"""
import argparse
import json
import math
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "host" / "plant"))
import plant  # noqa: E402
import scene  # noqa: E402

SEED = 20261208
SET_VERSION = 1
COUNT = 50
MIN_OBJECTS, MAX_OBJECTS = 4, 12
TRIES = 50              # placement attempts per object
SETTLE_S = 2.0          # simulated seconds the plant settles before truth is read
CLEARANCE_M = 0.001     # footprints must be at least this far apart at spawn
ARM_KEEPOUT_M = 0.14    # bench radius around the arm base where nothing is placed
BENCH_EDGE_M = 0.01     # bench objects keep this far from other places
FLOOR_Z = -1.0          # the plane geom in scene.py
WAREHOUSE = REPO / "tests" / "scenes" / "warehouse.yaml"
DECIMALS = 6            # truth is rounded to a micrometre, so files do not churn on last-bit noise


# ---- footprints: convex polygons in the bench plane, separating-axis test -------------------

def circle_poly(cx, cy, r, n=16):
    t = np.linspace(0, 2 * math.pi, n, endpoint=False)
    return np.stack([cx + r * np.cos(t), cy + r * np.sin(t)], axis=1)


def rect_poly(cx, cy, hx, hy, yaw=0.0):
    c, s = math.cos(yaw), math.sin(yaw)
    pts = np.array([[-hx, -hy], [hx, -hy], [hx, hy], [-hx, hy]])
    return pts @ np.array([[c, s], [-s, c]]) + [cx, cy]


def footprint(model, x, y, yaw_deg):
    cls = scene.CLASSES[model]
    if cls["shape"] == "box":
        return rect_poly(x, y, cls["size"][0] / 2, cls["size"][1] / 2, math.radians(yaw_deg))
    return circle_poly(x, y, cls["size"][0])


def separation(a, b):
    """Gap between two convex polygons along their best separating edge normal; negative when
    they overlap. A lower bound on the true distance, so it is safe for a clearance test."""
    best = -math.inf
    for poly in (a, b):
        edge = np.roll(poly, -1, axis=0) - poly
        normal = np.stack([-edge[:, 1], edge[:, 0]], axis=1)
        normal /= np.linalg.norm(normal, axis=1, keepdims=True)
        pa, pb = a @ normal.T, b @ normal.T
        gap = np.maximum(pb.min(axis=0) - pa.max(axis=0), pa.min(axis=0) - pb.max(axis=0))
        best = max(best, float(gap.max()))
    return best


def inside(poly, cx, cy, hx, hy, margin):
    return bool((np.abs(poly[:, 0] - cx) <= hx - margin).all()
                and (np.abs(poly[:, 1] - cy) <= hy - margin).all())


# ---- placement ------------------------------------------------------------------------------

def regions(places):
    """Where objects may rest: the usable (inner) rectangle of every place that has geometry."""
    out = []
    for p in places:
        if p["kind"] == "zone":
            continue
        t = scene.FLOOR_T if p["kind"] == "container" else 0.0
        dx, dy = p["size"][:2]
        out.append({"name": p["name"], "c": p["origin"][:2], "h": (dx / 2 - t, dy / 2 - t),
                    "outer": (dx / 2, dy / 2), "bench": p["name"] == "bench"})
    return out


def free_on_bench(poly, regs, keepout):
    """The bench slab lies under every other place, so keep clear of them and of the arm."""
    if separation(poly, keepout) < CLEARANCE_M:
        return False
    return all(separation(poly, rect_poly(*r["c"], *r["outer"])) >= BENCH_EDGE_M
               for r in regs if not r["bench"])


def place_object(rng, model, regs, placed, keepout):
    """Return (place name, (x, y), yaw_deg, footprint) or None after TRIES failures."""
    for _ in range(TRIES):
        reg = regs[int(rng.integers(len(regs)))]
        yaw = float(rng.uniform(0.0, 360.0))
        x = float(rng.uniform(reg["c"][0] - reg["h"][0], reg["c"][0] + reg["h"][0]))
        y = float(rng.uniform(reg["c"][1] - reg["h"][1], reg["c"][1] + reg["h"][1]))
        poly = footprint(model, x, y, yaw)
        if not inside(poly, *reg["c"], *reg["h"], CLEARANCE_M):
            continue
        if reg["bench"] and not free_on_bench(poly, regs, keepout):
            continue
        if any(separation(poly, q) < CLEARANCE_M for q in placed):
            continue
        return reg["name"], (x, y), yaw, poly
    return None


def parent_of(places, p):
    """The place an object ended on: the highest top surface below its centre and under its
    centre in plan. "floor" if it fell past everything."""
    best = None
    for pl in places:
        if pl["kind"] == "zone":
            continue
        dx, dy = pl["size"][:2]
        if abs(p[0] - pl["origin"][0]) > dx / 2 or abs(p[1] - pl["origin"][1]) > dy / 2:
            continue
        top = scene.place_top(pl)
        if top <= p[2] and (best is None or top > best[0]):
            best = (top, pl["name"])
    return best[1] if best else "floor"


# ---- one scene ------------------------------------------------------------------------------

def r6(values):
    return [round(float(v), DECIMALS) for v in values]


def make_scene(rng, index, places, out, seed, settle_s):
    name = f"scene_{index:02d}"
    classes = list(scene.CLASSES)
    regs = regions(places)
    keepout = circle_poly(0.0, 0.0, ARM_KEEPOUT_M)
    n = int(rng.integers(MIN_OBJECTS, MAX_OBJECTS + 1))
    placed, objects, count, skipped = [], [], {}, 0
    for _ in range(n):
        model = classes[int(rng.integers(len(classes)))]
        slot = place_object(rng, model, regs, placed, keepout)
        if slot is None:
            skipped += 1
            continue
        at, xy, yaw, poly = slot
        count[model] = count.get(model, 0) + 1
        label = model if count[model] == 1 else f"{model}.{count[model]}"
        placed.append(poly)
        objects.append({"model": model, "name": label, "at": at, "pos": list(xy), "yaw": yaw})

    # The xml always states the arm path as seen from tests/scenes, wherever --out is, so the
    # same seed gives the same bytes; scene.load_model falls back to the default location.
    spec = {"version": 1, "seed": seed, "places": places, "objects": objects}
    xml = out / f"{name}.xml"
    xml.write_bytes(scene.build_mjcf(spec, scene.arm_ref(REPO / "tests" / "scenes"),
                                     name=name).encode())
    world = plant.Plant(xml, settle_s=settle_s)
    truth_objects = []
    for o in objects:
        p, q = world.object_pose(o["name"])
        cls = scene.CLASSES[o["model"]]
        truth_objects.append({
            "name": o["name"], "class": o["model"], "shape": cls["shape"],
            "size_m": r6(scene.shm_size(o["model"])), "pose": {"p": r6(p), "q": r6(q)},
            "mass_kg": cls["mass"], "parent": parent_of(places, p)})
    truth = {"v": 1, "set_version": SET_VERSION, "seed": seed, "scene": name,
             "skipped": skipped, "objects": truth_objects}
    (out / f"{name}.truth.json").write_bytes((json.dumps(truth, indent=1) + "\n").encode())
    return truth


def build_parser():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--seed", type=int, default=SEED)
    ap.add_argument("--out", type=Path, default=REPO / "tests" / "scenes")
    ap.add_argument("--count", type=int, default=COUNT)
    ap.add_argument("--settle-s", type=float, default=SETTLE_S,
                    help="simulated seconds to settle before reading truth")
    return ap


def main(argv=None):
    a = build_parser().parse_args(argv)
    places = scene.load_yaml(WAREHOUSE)["places"]
    a.out.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(a.seed)
    total = fell = skipped = 0
    try:
        for i in range(1, a.count + 1):
            t = make_scene(rng, i, places, a.out, a.seed, a.settle_s)
            total += len(t["objects"])
            skipped += t["skipped"]
            on_floor = sum(o["parent"] == "floor" for o in t["objects"])
            fell += on_floor
            print(f"{t['scene']}: {len(t['objects'])} objects, {t['skipped']} skipped, "
                  f"{on_floor} on the floor")
    except scene.ArmModelMissing as e:
        print(f"gen_scenes: {e}", file=sys.stderr)
        return 1
    print(f"gen_scenes: {a.count} scenes, {total} objects, {skipped} skipped, {fell} fell, "
          f"seed {a.seed}, set version {SET_VERSION}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
