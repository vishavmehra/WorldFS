"""Hand and body detection (P1-19), measured on MuJoCo renders of the project's own scenes.

qnx/eyes/person.c is pure C. This module is what shows it works on what the simulator really
renders (not only on the analytic test renderer): it takes a generated scene, renders its depth
image with the overhead camera, optionally with a person added (a forearm and a hand, two hands,
a chest leaning over the edge of the bench, a chest and a hand), runs the C code through
tests/py/person_shim.c, and counts.

  * false alarms: the scene without a person, once with every object tracked (what the system
    normally knows) and once with its biggest object left out of the tracked list (a thing that
    nobody has named yet, which is exactly what the old "unnamed blob" rule fires on);
  * hits: the scene with a person, a hit being a hand or body component whose centre lies within
    HIT_RADIUS_M of the person's footprint.

The old rule (the blob heuristic of config-thresholds.md, WFS_SAFE_INTRUDER_MIN_PTS) is measured
on the same frames for comparison: it fires when a component has that many points. Both read the
same raster and the same tracked-object cut-out, so the difference is the shape test alone.

The person is made of static geoms with no contact (contype 0), so the scene settles exactly as
it does without. Skin colour is irrelevant to depth. The numbers are HOST numbers: MuJoCo on the
laptop and the C code compiled by gcc. Nothing here ran on QNX.

    python host/coproc/person_eval.py --scenes 50 --out data/person_eval.json
"""
import argparse
import json
import math
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
SCENES = ROOT / "tests" / "scenes"
SHIM_SRC = ROOT / "tests" / "py" / "person_shim.c"
C_SOURCES = ["qnx/eyes/person.c", "qnx/eyes/frame.c", "qnx/eyes/backproject.c", "qnx/eyes/plane.c",
             "qnx/eyes/cluster.c", "qnx/eyes/fit.c", "qnx/eyes/armmask.c", "qnx/eyes/color.c",
             "qnx/eyes/crop.c", "qnx/plan/kin.c"]

KIND_NONE, KIND_HAND, KIND_BODY = 0, 1, 2
HIT_RADIUS_M = 0.35        # a component this near the person's footprint is that person
SCENARIOS = ("hand", "two_hands", "body", "body_hand")
FOV_TAN = math.tan(math.radians(27.5))      # half the vertical field of view of the camera
CAM_Z = 1.1
SKIN = "0.85 0.62 0.50 1"
SHAPE_CODE = {"box": 0, "cylinder": 1, "sphere": 2}


def modules():
    """The plant's modules (host/plant is not a package: its folder goes on the path)."""
    sys.path.insert(0, str(ROOT / "host" / "plant"))
    import camera
    import cfg
    import plant
    import scene
    return camera, cfg, plant, scene


# ---- the person -------------------------------------------------------------------------------

def half_x(z):
    """Half the picture's extent along x at height z over the bench, metres."""
    return (CAM_Z - z) * FOV_TAN


def half_y(z):
    return half_x(z) * 640.0 / 480.0


_RECTS = []


def raised_places():
    """(x0, x1, y0, y1, top) of every place of the layout that stands above the bench: the shelves
    and the totes. The bench itself and the zone are not in it."""
    if not _RECTS:
        _, _, _, scene = modules()
        for pl in scene.load_yaml(SCENES / "warehouse.yaml")["places"]:
            if pl["kind"] == "zone" or pl["name"] == "bench":
                continue
            x, y, z = pl["origin"]
            top = z + pl["size"][2] if pl["kind"] == "container" else z
            _RECTS.append((x - pl["size"][0] / 2, x + pl["size"][0] / 2,
                           y - pl["size"][1] / 2, y + pl["size"][1] / 2, top))
    return _RECTS


def clear_height(z, a, b, radius=0.035, margin=0.015):
    """z raised, if need be, so that a forearm of this radius that runs from a to b at height z
    passes over every shelf and tote it crosses, not through its wall: a person cannot reach
    through a tote, and the tote's own wall is not something the detector is asked to see past."""
    for x0, x1, y0, y1, top in raised_places():
        for i in range(41):
            t = i / 40.0
            x, y = a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1])
            if x0 - 0.06 <= x <= x1 + 0.06 and y0 - 0.06 <= y <= y1 + 0.06:
                z = max(z, top + radius + margin)
                break
    return z


def _hand(side, rng):
    """A forearm and a hand coming in over the edge of the picture from side: left (+y),
    right (-y) or far (+x). Returns (geoms, footprint polyline)."""
    z = rng.uniform(0.06, 0.14) if side != "far" else rng.uniform(0.16, 0.24)
    inward = {"left": (0.0, -1.0), "right": (0.0, 1.0), "far": (-1.0, 0.0)}[side]
    wobble = math.radians(rng.uniform(-15.0, 15.0))
    d = (inward[0] * math.cos(wobble) - inward[1] * math.sin(wobble),
         inward[0] * math.sin(wobble) + inward[1] * math.cos(wobble))
    reach = rng.uniform(0.20, 0.45)
    if side == "far":
        border = (0.32 + half_x(z), rng.uniform(-0.40, 0.40))
    else:
        border = (rng.uniform(0.05, 0.60), (1.0 if side == "left" else -1.0) * half_y(z))
    tip = (border[0] + d[0] * reach, border[1] + d[1] * reach)
    start = (tip[0] - d[0] * (reach + 0.55), tip[1] - d[1] * (reach + 0.55))
    z = clear_height(z, start, tip)
    yaw = math.degrees(math.atan2(d[1], d[0]))
    geoms = [{"type": "capsule", "from": (*start, z), "to": (*tip, z), "size": (0.035,)},
             {"type": "box", "pos": (tip[0] + d[0] * 0.05, tip[1] + d[1] * 0.05, z),
              "size": (0.045, 0.045, 0.015), "yaw": yaw}]
    return geoms, [start, tip]


def _body(side, rng):
    """A chest over the edge of the bench, left (+y) or right (-y): 0.34 m wide along x, 0.35 m
    deep, from 0.15 m (above every rim and shelf) up to a top between 0.30 and 0.45 m."""
    top = rng.uniform(0.30, 0.45)
    inner = half_y(top) - rng.uniform(0.16, 0.30)
    sign = 1.0 if side == "left" else -1.0
    x = rng.uniform(0.15, 0.55)
    cy = sign * (inner + 0.175)
    box = {"type": "box", "pos": (x, cy, 0.15 + 0.5 * (top - 0.15)),
           "size": (0.17, 0.175, 0.5 * (top - 0.15)), "yaw": 0.0}
    return [box], [(x, sign * inner), (x, cy)]


def person(scenario, seed):
    """The geoms of a person and the polyline of their footprint, from a scenario name and a seed.
    The same arguments give the same person."""
    rng = np.random.default_rng(seed)
    sides = ["left", "right", "far"]
    if scenario == "hand":
        return _hand(sides[int(rng.integers(0, 3))], rng)
    if scenario == "two_hands":
        a, pa = _hand("left", rng)
        b, pb = _hand("right", rng)
        return a + b, pa + pb
    side = "left" if rng.integers(0, 2) == 0 else "right"
    geoms, poly = _body(side, rng)
    if scenario == "body":
        return geoms, poly
    other = _hand("right" if side == "left" else "left", rng)
    return geoms + other[0], poly + other[1]


def geoms_xml(geoms):
    """MJCF lines for the geoms: static, no contact, so the scene settles as it did without."""
    out = []
    for i, g in enumerate(geoms):
        base = f'name="person_{i}" contype="0" conaffinity="0" rgba="{SKIN}"'
        if g["type"] == "capsule":
            fromto = " ".join(f"{v:.5f}" for v in (*g["from"], *g["to"]))
            out.append(f'<geom {base} type="capsule" fromto="{fromto}" size="{g["size"][0]:.5f}"/>')
        else:
            pos = " ".join(f"{v:.5f}" for v in g["pos"])
            size = " ".join(f"{v:.5f}" for v in g["size"])
            out.append(f'<geom {base} type="box" pos="{pos}" size="{size}" '
                       f'euler="0 0 {math.radians(g["yaw"]):.6f}"/>')
    return "\n    ".join(out)


# ---- render and shim --------------------------------------------------------------------------

def render(scene_path, geoms=None):
    """(depth uint16 mm HxW, arm joint angles, camera pose, intrinsics) of a scene's settled
    state, with the person's geoms added when given."""
    camera, _, plant, scene = modules()
    text = scene.mjcf_text(scene_path)
    if geoms:
        if "</worldbody>" not in text:
            raise ValueError(f"{scene_path}: no worldbody to add a person to")
        text = text.replace("</worldbody>", "    " + geoms_xml(geoms) + "\n  </worldbody>", 1)
    with tempfile.TemporaryDirectory() as td:
        xml = Path(td) / "person_scene.xml"
        xml.write_text(text, newline="\n")
        p = plant.Plant(xml)
        cam = camera.Camera(p.model)
        try:
            _, depth, pose = cam.render(p.data)
            return depth, np.array(p.data.qpos[p.qadr], dtype=float), pose, cam.intrinsics
        finally:
            cam.close()


def scene_ids():
    """The numbers of the generated scenes that exist (tests/scenes/scene_NN.xml), in order."""
    return sorted(int(p.stem.split("_")[1]) for p in SCENES.glob("scene_*.xml"))


def place_lines():
    """The site's place table as the shim reads it, from the warehouse layout every scene uses."""
    _, _, _, scene = modules()
    lines = []
    for pl in scene.load_yaml(SCENES / "warehouse.yaml")["places"]:
        x, y, z = pl["origin"]
        size = pl["size"]
        cont = pl["kind"] == "container"
        top = z + size[2] if cont else z
        lines.append(f"place {x} {y} {top} {size[0]} {size[1]} {int(cont)} {int(pl['kind'] == 'zone')}")
    return lines


def truth_objects(scene_path):
    return json.loads(Path(scene_path).with_suffix(".truth.json").read_text())["objects"]


def footprint(o):
    s = o["size_m"]
    return s[0] * s[1] if o["shape"] == "box" else math.pi * s[0] ** 2


def object_lines(objects):
    out = []
    for o in objects:
        s, p = o["size_m"], o["pose"]["p"]
        out.append(f"obj {SHAPE_CODE[o['shape']]} {s[0]} {s[1]} {s[2]} {p[0]} {p[1]} {p[2]} 0")
    return out


def spec_text(pose, k, arm_q, places, objects):
    p, q = pose
    lines = [f"cam {p[0]} {p[1]} {p[2]} {q[0]} {q[1]} {q[2]} {q[3]}",
             f"k {k[0]} {k[1]} {k[2]} {k[3]}", "seed 5", *places, *objects]
    if arm_q is not None:
        lines.append("arm " + " ".join(f"{v:.9f}" for v in arm_q))
    return "\n".join(lines) + "\n"


def build_shim(out_dir):
    """Compiles the shim with the real C sources; returns its path. Needs gcc."""
    gcc = shutil.which("gcc")
    if gcc is None:
        raise RuntimeError("person_eval needs gcc to build tests/py/person_shim.c")
    exe = Path(out_dir) / ("person_shim.exe" if sys.platform == "win32" else "person_shim")
    cmd = [gcc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-Iqnx/common",
           *C_SOURCES, str(SHIM_SRC.relative_to(ROOT)), "-lm", "-o", str(exe)]
    done = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if done.returncode != 0:
        raise RuntimeError("person_shim did not build:\n" + done.stdout + done.stderr)
    return exe


def run_shim(exe, depth, spec):
    """Runs the shim on one frame. Returns {"n": int, "ms": float, "comps": [dict]}."""
    with tempfile.TemporaryDirectory() as td:
        d, s = Path(td) / "depth.bin", Path(td) / "spec.txt"
        d.write_bytes(np.ascontiguousarray(depth, dtype="<u2").tobytes())
        s.write_text(spec, newline="\n")
        done = subprocess.run([str(exe), str(d), str(s)], capture_output=True, text=True)
    if done.returncode != 0:
        raise RuntimeError(f"person_shim failed ({done.returncode}): {done.stderr.strip()}")
    out = {"n": 0, "ms": 0.0, "comps": []}
    for line in done.stdout.splitlines():
        f = line.split()
        if f[0] == "n":
            out["n"] = int(f[1])
        elif f[0] == "ms":
            out["ms"] = float(f[1])
        elif f[0] == "comp":
            keys = ("kind", "at_edge", "cx", "cy", "length", "width", "top", "area", "pts", "ax", "ay")
            out["comps"].append({k: float(v) if k not in ("kind", "at_edge", "pts") else int(v)
                                 for k, v in zip(keys, f[1:])})
    return out


# ---- the verdicts -----------------------------------------------------------------------------

def person_fires(comps):
    return any(c["kind"] in (KIND_HAND, KIND_BODY) for c in comps)


def baseline_fires(comps, min_pts):
    """The old rule on the same frame: some blob has min_pts points or more."""
    return any(c["pts"] >= min_pts for c in comps)


def _dist_to_polyline(pt, poly):
    best = math.inf
    for a, b in zip(poly, poly[1:]):
        ax, ay, bx, by = a[0], a[1], b[0], b[1]
        dx, dy = bx - ax, by - ay
        t = 0.0 if dx == dy == 0 else max(0.0, min(1.0, ((pt[0] - ax) * dx + (pt[1] - ay) * dy)
                                                   / (dx * dx + dy * dy)))
        best = min(best, math.hypot(pt[0] - (ax + t * dx), pt[1] - (ay + t * dy)))
    return best


def is_hit(comps, poly, min_pts=None):
    """A person component (or, with min_pts, a big blob) near the person's footprint."""
    for c in comps:
        near = _dist_to_polyline((c["cx"], c["cy"]), poly) <= HIT_RADIUS_M
        if near and (c["kind"] in (KIND_HAND, KIND_BODY) if min_pts is None else c["pts"] >= min_pts):
            return True
    return False


def kind_right(scenario, comps, poly):
    """Did the components near the person have the kind the scenario calls for: a hand scenario
    gives a hand (and no body), a body scenario a body, two hands two hands."""
    near = [c for c in comps if _dist_to_polyline((c["cx"], c["cy"]), poly) <= HIT_RADIUS_M
            and c["kind"] != KIND_NONE]
    hands = sum(c["kind"] == KIND_HAND for c in near)
    bodies = sum(c["kind"] == KIND_BODY for c in near)
    want = {"hand": (1, 0), "two_hands": (2, 0), "body": (0, 1), "body_hand": (1, 1)}[scenario]
    return (hands, bodies) == want


def evaluate(scene_ids, seed=7, exe=None, progress=None):
    """Runs every scene without and with a person. Returns the counts and the per-scene rows."""
    _, cfg, _, _ = modules()
    min_pts = int(cfg.get("WFS_SAFE_INTRUDER_MIN_PTS"))
    own = exe is None
    tmp = tempfile.mkdtemp() if own else None
    exe = exe or build_shim(tmp)
    places = place_lines()
    rows = []
    try:
        for n, sid in enumerate(scene_ids):
            path = SCENES / f"scene_{sid:02d}.xml"
            objs = truth_objects(path)
            depth, q, pose, k = render(path)
            all_known = run_shim(exe, depth, spec_text(pose, k, q, places, object_lines(objs)))
            biggest = max(range(len(objs)), key=lambda i: footprint(objs[i]))
            rest = [o for i, o in enumerate(objs) if i != biggest]
            one_unknown = run_shim(exe, depth, spec_text(pose, k, q, places, object_lines(rest)))
            scenario = SCENARIOS[n % len(SCENARIOS)]
            geoms, poly = person(scenario, seed * 1000 + sid)
            pdepth, pq, ppose, pk = render(path, geoms)
            with_p = run_shim(exe, pdepth, spec_text(ppose, pk, pq, places, object_lines(objs)))
            rows.append({
                "scene": sid, "scenario": scenario, "unknown": objs[biggest]["name"],
                "fa_person_known": person_fires(all_known["comps"]),
                "fa_blob_known": baseline_fires(all_known["comps"], min_pts),
                "fa_person_unknown": person_fires(one_unknown["comps"]),
                "fa_blob_unknown": baseline_fires(one_unknown["comps"], min_pts),
                "hit_person": is_hit(with_p["comps"], poly),
                "hit_blob": is_hit(with_p["comps"], poly, min_pts),
                "kind_right": kind_right(scenario, with_p["comps"], poly),
                "ms": [all_known["ms"], one_unknown["ms"], with_p["ms"]],
            })
            if progress:
                progress(n + 1, len(scene_ids), rows[-1])
    finally:
        if tmp:
            shutil.rmtree(tmp, ignore_errors=True)
    return summarise(rows, min_pts)


def summarise(rows, min_pts):
    n = len(rows)
    per = {}
    for s in SCENARIOS:
        sub = [r for r in rows if r["scenario"] == s]
        per[s] = {"scenes": len(sub), "hits": sum(r["hit_person"] for r in sub),
                  "kind_right": sum(r["kind_right"] for r in sub),
                  "blob_hits": sum(r["hit_blob"] for r in sub)}
    ms = [m for r in rows for m in r["ms"]]
    return {
        "v": 1,
        "what": "person_find (qnx/eyes/person.c) on MuJoCo renders of tests/scenes, host numbers",
        "scenes": n,
        "blob_min_pts": min_pts,
        "no_person_all_tracked": {"frames": n, "false_alarms": sum(r["fa_person_known"] for r in rows),
                                  "blob_false_alarms": sum(r["fa_blob_known"] for r in rows)},
        "no_person_biggest_untracked": {"frames": n,
                                        "false_alarms": sum(r["fa_person_unknown"] for r in rows),
                                        "blob_false_alarms": sum(r["fa_blob_unknown"] for r in rows)},
        "with_person": {"frames": n, "hits": sum(r["hit_person"] for r in rows),
                        "kind_right": sum(r["kind_right"] for r in rows),
                        "blob_hits": sum(r["hit_blob"] for r in rows), "by_scenario": per},
        "person_find_ms": {"mean": round(float(np.mean(ms)), 2), "max": round(float(np.max(ms)), 2)},
        "rows": rows,
    }


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--scenes", type=int, default=50, help="how many of tests/scenes, from the first")
    ap.add_argument("--seed", type=int, default=7)
    ap.add_argument("--out", type=Path, help="write the summary and rows as JSON")
    args = ap.parse_args(argv)
    ids = scene_ids()[:args.scenes]

    def show(i, n, r):
        print(f"{i}/{n} scene {r['scene']:3d} {r['scenario']:9s} hit={int(r['hit_person'])} "
              f"fa={int(r['fa_person_known'])}{int(r['fa_person_unknown'])} "
              f"blob hit={int(r['hit_blob'])} fa={int(r['fa_blob_known'])}{int(r['fa_blob_unknown'])}",
              flush=True)
    res = evaluate(ids, seed=args.seed, progress=show)
    brief = {k: v for k, v in res.items() if k != "rows"}
    print(json.dumps(brief, indent=1))
    if args.out:
        args.out.write_text(json.dumps(res, indent=1) + "\n", newline="\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
