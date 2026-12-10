#!/usr/bin/env python3
"""Score wfs-eyes' geometry against the 50-scene set (docs/testing.md section 6), on the host.

  python tests/scoring/score_scenes.py [--out results/tests] [--scenes 1-50] [--seed N]

For each scene tests/scenes/scene_NN.xml the plant is loaded (arm at its home pose, objects settled
on their supports), the plant's own depth camera renders one frame, and the repository's
frame_find_objects() (qnx/eyes, the call wfs-eyes makes) turns that frame into detections. Ground
truth is read back from the plant: the centre of each free object after it has settled; class,
shape, size and mass come from tests/scenes/scene_NN.truth.json.

Scored here (testing.md section 6 table): detection, false objects, position error (median and
95th percentile), size error per dimension, shape. NOT scored here, because they need parts that
are not in this chain: Name (the coprocessor's label), Mass (from the label's class table) and
Parent (the scene's place table in the running wfs-scene). Those rows say NOT RUN.

Matching rule, fixed before the run and not tuned: a detection belongs to a truth object when its
centre lies within 30 mm plus the object's largest half-extent of the truth centre; pairs are
taken nearest first, one detection per object. A detection no object claims is a false object
(this includes furniture the frame picks up: nothing is filtered out to look better).

Writes OUT/scenes.csv (one row per truth object per scene, and one row per false detection),
OUT/scenes_summary.json, and prints the summary. Needs mujoco, numpy and Pillow (the repository's
host venv) and gcc. Host measurement: not QNX, not QEMU.
"""
import argparse
import csv
import ctypes
import hashlib
import json
import math
import os
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SHIM_SOURCES = ["tests/scoring/scene_shim.c", "qnx/eyes/frame.c", "qnx/eyes/backproject.c",
                "qnx/eyes/armmask.c", "qnx/eyes/plane.c", "qnx/eyes/cluster.c", "qnx/eyes/fit.c",
                "qnx/eyes/color.c", "qnx/eyes/crop.c", "qnx/plan/kin.c"]
EV_COLS = 8
SHAPES = {"box": 0, "cylinder": 1, "sphere": 2}
SHAPE_NAMES = {v: k for k, v in SHAPES.items()}
MATCH_BASE_M = 0.03
DEFAULT_SEED = 1
TARGETS = {"detection": 0.98, "false": 0.02, "pos_median_mm": 5.0, "pos_p95_mm": 12.0,
           "size_median_mm": 4.0, "shape": 0.90}


# ---- pure scoring (no simulator, no C): the part tests/py/test_score_scenes.py checks ------------

def largest_half_extent(shape, size):
    """Half of the object's largest dimension, with the size conventions of shm.h:
    box w, d, h; cylinder r, r, h; sphere r, r, r."""
    if shape == "box":
        return max(size) / 2.0
    if shape == "cylinder":
        return max(size[0], size[2] / 2.0)
    return size[0]


def match(truth, dets):
    """truth: list of dicts with centre and radius (metres). dets: list of centres. Returns
    {truth index: detection index}, nearest pairs first, one detection per truth object."""
    pairs = []
    for ti, t in enumerate(truth):
        for di, d in enumerate(dets):
            dist = math.dist(t["centre"], d)
            if dist <= MATCH_BASE_M + t["radius"]:
                pairs.append((dist, ti, di))
    pairs.sort()
    out, used = {}, set()
    for _dist, ti, di in pairs:
        if ti not in out and di not in used:
            out[ti] = di
            used.add(di)
    return out


def nearest_rank(values, p):
    """The value at rank ceil(n * p), 1-based: the rule qnx/ctrl/timing.c uses for its percentiles."""
    if not values:
        return None
    s = sorted(values)
    return s[max(1, math.ceil(len(s) * p)) - 1]


def size_errors_mm(shape, truth_size, det_size):
    """Per-dimension absolute size error in mm. A box compares its two footprint sides largest
    first (the fit and the generator both order w >= d, but a swap must not count as 100 mm)."""
    if shape == "box":
        t = sorted(truth_size[:2], reverse=True) + [truth_size[2]]
        d = sorted(det_size[:2], reverse=True) + [det_size[2]]
    else:
        t, d = list(truth_size), list(det_size)
    return [abs(a - b) * 1000.0 for a, b in zip(t, d)]


def _f(v):
    return None if v is None else float(v)


def summarise(rows):
    """rows: dicts as written to scenes.csv. Returns the figures of testing.md section 6."""
    truth_rows = [r for r in rows if r["status"] in ("matched", "missed")]
    false_rows = [r for r in rows if r["status"] == "false"]
    matched = [r for r in truth_rows if r["status"] == "matched"]
    n_dets = len(matched) + len(false_rows)
    pos = [r["pos_err_mm"] for r in matched]
    dims = {i: [r["size_err_mm"][i] for r in matched] for i in range(3)}
    alld = [v for i in range(3) for v in dims[i]]
    shape_ok = sum(1 for r in matched if r["shape_ok"])
    return {
        "scenes": len({r["scene"] for r in rows}),
        "truth_objects": len(truth_rows),
        "matched": len(matched),
        "detection_rate": len(matched) / len(truth_rows) if truth_rows else None,
        "detections": n_dets,
        "false_objects": len(false_rows),
        "false_rate": len(false_rows) / n_dets if n_dets else None,
        "pos_median_mm": _f(nearest_rank(pos, 0.5)),
        "pos_p95_mm": _f(nearest_rank(pos, 0.95)),
        "size_median_mm_all_dims": _f(nearest_rank(alld, 0.5)),
        "size_median_mm_by_dim": [_f(nearest_rank(dims[i], 0.5)) for i in range(3)],
        "shape_rate": shape_ok / len(matched) if matched else None,
    }


def verdict(summary):
    t = TARGETS
    s = summary
    return {k: bool(v) for k, v in {
        "detection": s["detection_rate"] is not None and s["detection_rate"] >= t["detection"],
        "false": s["false_rate"] is not None and s["false_rate"] < t["false"],
        "pos_median": s["pos_median_mm"] is not None and s["pos_median_mm"] <= t["pos_median_mm"],
        "pos_p95": s["pos_p95_mm"] is not None and s["pos_p95_mm"] <= t["pos_p95_mm"],
        "size_median": (s["size_median_mm_all_dims"] is not None
                        and s["size_median_mm_all_dims"] <= t["size_median_mm"]),
        "shape": s["shape_rate"] is not None and s["shape_rate"] >= t["shape"],
    }.items()}


# ---- the native library -------------------------------------------------------------------------

def build_shim():
    """Build the library from the repository's sources into a temp folder keyed by their text."""
    h = hashlib.sha256()
    for s in SHIM_SOURCES:
        h.update((REPO / s).read_bytes())
    ext = ".dll" if os.name == "nt" else ".so"
    out = Path(tempfile.gettempdir()) / "wfs_scene_score" / (h.hexdigest()[:16] + ext)
    if not out.exists():
        out.parent.mkdir(parents=True, exist_ok=True)
        cmd = ["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC",
               "-Iqnx/common", "-o", str(out)] + SHIM_SOURCES + ["-lm"]
        r = subprocess.run(cmd, cwd=REPO, capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit("score_scenes: the eyes library did not build:\n" + r.stdout + r.stderr)
    lib = ctypes.CDLL(str(out))
    lib.ev_frame.restype = ctypes.c_int
    lib.ev_frame.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p,
                             ctypes.c_uint64, ctypes.c_void_p, ctypes.c_int]
    return lib


def ensure_arm_model():
    """A lane worktree has no arm model (third party, not in git): use the main checkout's."""
    arm = Path("host/plant/models/menagerie/franka_emika_panda")
    if os.environ.get("WFS_ARM_MODEL_DIR") or (REPO / arm / "panda.xml").is_file():
        return
    out = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"],
                         cwd=REPO, capture_output=True, text=True).stdout.strip()
    main = Path(out).parent
    if (main / arm / "panda.xml").is_file():
        os.environ["WFS_ARM_MODEL_DIR"] = str(main / arm)


# ---- one scene ----------------------------------------------------------------------------------

def run_scene(lib, n, seed):
    import numpy as np
    sys.path.insert(0, str(REPO / "host" / "plant"))
    import camera as plant_camera
    import plant as plant_mod

    xml = REPO / "tests" / "scenes" / f"scene_{n:02d}.xml"
    truth = json.loads(xml.with_suffix(".truth.json").read_text())
    pl = plant_mod.Plant(xml)
    cam = plant_camera.Camera(pl.model)
    try:
        _rgb, depth, pose = cam.render(pl.data)
    finally:
        cam.close()
    depth = np.ascontiguousarray(depth, dtype=np.uint16)
    k4 = np.array(cam.intrinsics, dtype=np.float64)
    pose7 = np.array(list(pose[0]) + list(pose[1]), dtype=np.float64)
    arm_q = np.ascontiguousarray(pl.data.qpos[pl.qadr], dtype=np.float64)
    rows = np.zeros((64, EV_COLS), dtype=np.float64)
    nd = lib.ev_frame(depth.ctypes.data, k4.ctypes.data, pose7.ctypes.data, arm_q.ctypes.data,
                      seed, rows.ctypes.data, 64)
    if nd < 0:
        sys.exit(f"score_scenes: scene {n:02d}: frame_find_objects returned {nd}")
    dets = rows[:nd]
    tobjs = []
    for o in truth["objects"]:
        centre, _q = pl.object_pose(o["name"])
        tobjs.append({"o": o, "centre": [float(v) for v in centre],
                      "radius": largest_half_extent(o["shape"], o["size_m"])})
    pairing = match(tobjs, [list(map(float, d[4:7])) for d in dets])
    out = []
    for ti, t in enumerate(tobjs):
        o = t["o"]
        base = {"scene": f"scene_{n:02d}", "name": o["name"], "class": o["class"],
                "truth_shape": o["shape"], "truth_mass_kg": o["mass_kg"], "truth_parent": o["parent"]}
        if ti not in pairing:
            out.append({**base, "status": "missed"})
            continue
        d = dets[pairing[ti]]
        dshape = SHAPE_NAMES.get(int(d[0]), "?")
        out.append({**base, "status": "matched", "det_shape": dshape,
                    "shape_ok": dshape == o["shape"],
                    "pos_err_mm": math.dist(t["centre"], d[4:7]) * 1000.0,
                    "size_err_mm": size_errors_mm(o["shape"], o["size_m"], list(d[1:4])),
                    "det_npts": int(d[7])})
    claimed = set(pairing.values())
    for di, d in enumerate(dets):
        if di not in claimed:
            out.append({"scene": f"scene_{n:02d}", "name": "", "class": "", "status": "false",
                        "det_shape": SHAPE_NAMES.get(int(d[0]), "?"),
                        "det_x": float(d[4]), "det_y": float(d[5]), "det_z": float(d[6]),
                        "det_npts": int(d[7])})
    return out


def parse_range(text):
    out = []
    for part in text.split(","):
        a, _, b = part.partition("-")
        out.extend(range(int(a), int(b or a) + 1))
    return out


CSV_COLS = ["scene", "name", "class", "status", "truth_shape", "det_shape", "shape_ok",
            "pos_err_mm", "size_err_w_mm", "size_err_d_mm", "size_err_h_mm", "det_npts",
            "truth_mass_kg", "truth_parent", "det_x", "det_y", "det_z"]


def write_csv(path, rows):
    with open(path, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=CSV_COLS, extrasaction="ignore")
        w.writeheader()
        for r in rows:
            r = dict(r)
            if "size_err_mm" in r:
                for i, c in enumerate(("w", "d", "h")):
                    r[f"size_err_{c}_mm"] = f"{r['size_err_mm'][i]:.2f}"
            if "pos_err_mm" in r:
                r["pos_err_mm"] = f"{r['pos_err_mm']:.2f}"
            w.writerow(r)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=str(REPO / "results" / "tests"))
    ap.add_argument("--scenes", default="1-50")
    ap.add_argument("--seed", type=int, default=DEFAULT_SEED)
    args = ap.parse_args(argv)
    ensure_arm_model()
    lib = build_shim()
    rows = []
    for n in parse_range(args.scenes):
        scene_rows = run_scene(lib, n, args.seed)
        rows.extend(scene_rows)
        got = sum(1 for r in scene_rows if r["status"] == "matched")
        tot = sum(1 for r in scene_rows if r["status"] in ("matched", "missed"))
        fal = sum(1 for r in scene_rows if r["status"] == "false")
        print(f"scene_{n:02d}: {got}/{tot} found, {fal} false", flush=True)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    write_csv(out / "scenes.csv", rows)
    summary = summarise(rows)
    summary["targets"] = TARGETS
    summary["meets_target"] = verdict(summary)
    summary["not_run"] = ["name", "mass", "parent"]
    (out / "scenes_summary.json").write_text(json.dumps(summary, indent=1) + "\n")
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
