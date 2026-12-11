"""Render the frames for the detector evaluation, each with its truth boxes. No camera, no network.

Twenty frames from the plant's own renderer (host/plant/camera.py), all synthetic:

  2  the warehouse scene (tests/scenes/warehouse.yaml, look: realistic, so visual meshes): the plant's
     overhead camera, and one from the front
  6  scenes of the 50-scene set (tests/scenes/scene_NN.xml, plain shapes), overhead camera
 12  desk layouts: 3 to 6 loose objects on the warehouse bench top with the same realistic look, one
     FIXED oblique camera with the arm hidden, like a webcam on a desk. Because the camera never moves, one calibration file
     (desk_cal.json, the format of calibrate.py) is true for all twelve, so realcam.py can replay
     them as a folder source and the recorded detections answer them offline.

Truth: every free object's drawn shape (its visual meshes where the scene has them, else its
primitives) is projected through the frame's K and pose (evalkit shape_points and box_of_points),
so a truth box is the full extent of the object, not what is visible. An object is flagged "ignore" (not scored, and a detection on it is not a false
positive) when fewer than MIN_VISIBLE_PX of its pixels show in the segmentation, when a side of
its box is under MIN_SIDE_PX, or when the visible pixels cover under half of the box (hidden
behind something, or mostly outside the image). Furniture (benches, shelves, totes, the arm) is
listed so that a detection on it counts as neither a hit nor a false positive.

  python host/camera/eval_frames.py --out data/camera/eval
"""
import argparse
import copy
import datetime
import hashlib
import io
import json
import math
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path.insert(0, str(REPO / "host" / "plant"))
sys.path.insert(0, str(HERE))

import evalkit as ek  # noqa: E402

SEED = 20261209
SCENE_PICKS = (3, 11, 19, 27, 36, 44)         # scene_NN.xml of the 50-scene set
DESK_FRAMES = 12
DESK_CAM = {"pos": (0.95, 0.0, 0.50), "target": (0.42, 0.0, 0.0), "fovy": 50.0}
FRONT_CAM = {"pos": (1.15, 0.0, 0.85), "target": (0.45, 0.0, 0.06), "fovy": 55.0}
DESK_REGION = ((0.24, 0.62), (-0.26, 0.26))   # bench x and y where desk objects are placed
DESK_CLEARANCE_M = 0.02
MIN_VISIBLE_PX = 60
MIN_SIDE_PX = 8
MIN_VISIBLE_FRACTION = 0.5
# The warehouse bench (tests/scenes/warehouse.yaml), so the desk frames get the same meshes and light.
BENCH = {"name": "bench", "kind": "surface", "origin": [0.31, 0.0, 0.0], "size": [1.02, 1.4],
         "visual": "bench"}


# ---- layouts and cameras (pure) -----------------------------------------------------------------

def footprint_radius(cls):
    """Radius of the circle that holds an object's footprint, metres."""
    size = cls["size"]
    return 0.5 * math.hypot(size[0], size[1]) if cls["shape"] == "box" else size[0]


def desk_layout(seed, classes):
    """3 to 6 objects on the bench, positions apart by DESK_CLEARANCE_M, no more than two of a
    class. classes is scene.CLASSES. Returns [{model, name, at, pos, yaw}], a pure function of
    the seed."""
    rng = np.random.default_rng(seed)
    names = sorted(classes)
    chosen = []
    while len(chosen) < int(rng.integers(3, 7)):
        model = names[int(rng.integers(len(names)))]
        if sum(c["model"] == model for c in chosen) >= 2:
            continue
        r = footprint_radius(classes[model])
        for _ in range(300):
            x = float(rng.uniform(DESK_REGION[0][0] + r, DESK_REGION[0][1] - r))
            y = float(rng.uniform(DESK_REGION[1][0] + r, DESK_REGION[1][1] - r))
            if all(math.hypot(x - c["pos"][0], y - c["pos"][1]) >=
                   r + footprint_radius(classes[c["model"]]) + DESK_CLEARANCE_M for c in chosen):
                n = sum(c["model"] == model for c in chosen)
                chosen.append({"model": model, "name": model if n == 0 else f"{model}.{n + 1}",
                               "at": "bench", "pos": [round(x, 4), round(y, 4)],
                               "yaw": round(float(rng.uniform(0, 360)), 1)})
                break
        else:
            break                              # no room left: keep what fits
    return chosen


def look_at_xyaxes(pos, target):
    """MuJoCo camera xyaxes (image right, image up) for a camera at pos looking at target with
    world +z up. The OpenCV axes of the pose are right, down = -up and forward."""
    f = np.asarray(target, float) - np.asarray(pos, float)
    f /= np.linalg.norm(f)
    right = np.cross(f, [0.0, 0.0, 1.0])
    right /= np.linalg.norm(right)
    up = np.cross(right, f)
    return [*map(float, right), *map(float, up)]


def aim_camera(mjcf, cam):
    """The MJCF text with its camera moved to cam {pos, target, fovy}."""
    xy = " ".join(f"{v:.6g}" for v in look_at_xyaxes(cam["pos"], cam["target"]))
    pos = " ".join(f"{v:.6g}" for v in cam["pos"])
    new, n = re.subn(r'<camera name="overhead"[^>]*/>',
                     f'<camera name="overhead" pos="{pos}" xyaxes="{xy}" fovy="{cam["fovy"]:g}"/>',
                     mjcf, count=1)
    if n != 1:
        raise ValueError("the scene has no overhead camera to move")
    return new


# ---- the simulator side -------------------------------------------------------------------------

def ensure_arm_model():
    """A lane worktree has no arm model (it is third party and not in git): point
    WFS_ARM_MODEL_DIR at the one in the main checkout, as tests/py/conftest.py does."""
    arm = Path("host/plant/models/menagerie/franka_emika_panda")
    if os.environ.get("WFS_ARM_MODEL_DIR") or (REPO / arm / "panda.xml").is_file():
        return
    try:
        out = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"],
                             cwd=REPO, capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return
    main = Path(out).parent
    if (main / arm / "panda.xml").is_file():
        os.environ["WFS_ARM_MODEL_DIR"] = str(main / arm)


class World:
    """One loaded scene: the plant, its camera, and the truth read back from the simulator."""

    def __init__(self, scene_file, classes_by_name, supports=None, cam=None, hide_arm=False):
        import camera as plant_camera
        import mujoco
        import plant
        import scene
        self.mj, self.scene = mujoco, scene
        path = Path(scene_file)
        if cam is not None:                    # a different camera: write the scene out aimed
            sc = scene.load_yaml(path) if path.suffix in (".yaml", ".yml") else None
            text = aim_camera(scene.build_mjcf(sc, "ARM"), cam)
            self._tmp = tempfile.TemporaryDirectory()
            path = Path(self._tmp.name) / "scene.xml"
            path.write_text(text)
        self.plant = plant.Plant(path)
        self.model, self.data = self.plant.model, self.plant.data
        if hide_arm:                           # geometry group 5 is not drawn, collisions stay
            for g in range(self.model.ngeom):
                name = mujoco.mj_id2name(self.model, mujoco.mjtObj.mjOBJ_BODY,
                                         self.model.geom_bodyid[g])
                if name and name.startswith(scene.ARM_PREFIX):
                    self.model.geom_group[g] = 5
        self.cam = plant_camera.Camera(self.model)
        self.classes = classes_by_name
        self.supports = supports or {}

    def close(self):
        self.cam.close()

    def _body_geoms(self, prefix=None, name=None):
        mj, m = self.mj, self.model
        out = {}
        for g in range(m.ngeom):
            b = mj.mj_id2name(m, mj.mjtObj.mjOBJ_BODY, m.geom_bodyid[g]) or ""
            if (name is not None and b == name) or (prefix is not None and b.startswith(prefix)):
                out.setdefault(b, []).append(g)
        return out

    def _visible(self, geoms):
        """The geoms a camera can draw: a scene with a look hides its collision primitives (group
        3) behind visual meshes, and the truth box must follow what is drawn."""
        shown = [g for g in geoms if self.model.geom_group[g] != self.scene.COLLISION_GROUP]
        return shown or list(geoms)

    def _points(self, snap, geoms):
        kinds = {self.mj.mjtGeom.mjGEOM_BOX: "box", self.mj.mjtGeom.mjGEOM_CYLINDER: "cylinder",
                 self.mj.mjtGeom.mjGEOM_SPHERE: "sphere"}
        pts = []
        for g in geoms:
            if self.model.geom_type[g] == self.mj.mjtGeom.mjGEOM_MESH:
                m = self.model.geom_dataid[g]       # vertices are in the geom's own frame
                adr, n = self.model.mesh_vertadr[m], self.model.mesh_vertnum[m]
                verts = self.model.mesh_vert[adr:adr + n].astype(float)
                pts.append(snap.geom_xpos[g] + verts @ snap.geom_xmat[g].reshape(3, 3).T)
                continue
            kind = kinds[self.model.geom_type[g]]
            s = self.model.geom_size[g]
            half = {"box": s[:3], "cylinder": s[:2], "sphere": s[:1]}[kind]
            pts.append(ek.shape_points(kind, half, snap.geom_xpos[g],
                                       snap.geom_xmat[g].reshape(3, 3)))
        return np.vstack(pts)

    def render(self):
        """(jpeg bytes, truth record without file fields)."""
        rgb, _depth, pose = self.cam.render(self.data)
        snap = self.cam._snapshot(self.data)
        seg = self.cam.geom_ids(self.data)
        intr = self.cam.intrinsics
        buf = io.BytesIO()
        Image.fromarray(rgb).save(buf, "JPEG", quality=85)       # the plant's own JPEG_QUALITY
        objects = []
        for name in sorted(self.plant.objects):
            geoms = self._body_geoms(name=name).get(name)
            if not geoms or name not in self.classes:
                continue
            objects.append(self._object(name, geoms, snap, seg, intr, pose))
        furniture = self._furniture(seg)
        return buf.getvalue(), {"K": [round(v, 4) for v in intr],
                                "pose": {"p": [round(v, 6) for v in pose[0]],
                                         "q": [round(v, 8) for v in pose[1]]},
                                "desk_z": 0.0, "objects": objects, "furniture": furniture}

    def _object(self, name, geoms, snap, seg, intr, pose):
        full = ek.box_of_points(intr, pose, self._points(snap, self._visible(geoms)))
        rec = {"name": name, "class": self.classes[name],
               "on_desk": self.supports.get(name) == "bench",
               "center": [round(float(v), 4) for v in self.plant.object_pose(name)[0][:2]],
               "box": None, "visible_px": 0, "ignore": True, "why_ignored": "outside the image"}
        mask = np.isin(seg, geoms)
        rec["visible_px"] = int(mask.sum())
        if full is None:
            return rec
        clip = full[0]
        rec["box"] = [round(v, 2) for v in clip]
        rec["box_unclipped"] = [round(v, 2) for v in full[1]]
        why = None
        if rec["visible_px"] < MIN_VISIBLE_PX:
            why = f"under {MIN_VISIBLE_PX} visible pixels"
        elif min(clip[2] - clip[0], clip[3] - clip[1]) < MIN_SIDE_PX:
            why = f"a side under {MIN_SIDE_PX} px"
        else:
            ys, xs = np.nonzero(mask)
            vbox = (xs.min() - 0.5, ys.min() - 0.5, xs.max() + 0.5, ys.max() + 0.5)
            area = (clip[2] - clip[0]) * (clip[3] - clip[1])
            if ek.box_iou(vbox, clip) < MIN_VISIBLE_FRACTION or rec["visible_px"] < 0.3 * area:
                why = "mostly hidden"
        rec["ignore"], rec["why_ignored"] = why is not None, why
        return rec

    def _furniture(self, seg):
        """Boxes of the visible pixels of each place and of the arm."""
        groups = {n: g for n, g in self._body_geoms(prefix="place_").items()}
        groups["arm"] = [g for gs in self._body_geoms(prefix=self.scene.ARM_PREFIX).values()
                         for g in gs]
        out = []
        for name, geoms in sorted(groups.items()):
            ys, xs = np.nonzero(np.isin(seg, geoms))
            if len(xs) >= MIN_VISIBLE_PX:
                out.append({"name": name, "box": [round(float(v), 2) for v in (
                    xs.min() - 0.5, ys.min() - 0.5, xs.max() + 0.5, ys.max() + 0.5)]})
        return out


# ---- the twenty frames --------------------------------------------------------------------------

def _scene_classes(yaml_path):
    import scene
    sc = scene.load_yaml(yaml_path)
    return ({o["name"]: o["model"] for o in sc["objects"]},
            {o["name"]: o["at"] for o in sc["objects"]})


def frame_plan(classes):
    """[(tag, group, view, build)] where build() returns a World. Nothing is rendered here."""
    warehouse = REPO / "tests" / "scenes" / "warehouse.yaml"
    plan = []

    def warehouse_world(cam=None):
        cls, at = _scene_classes(warehouse)
        return World(warehouse, cls, at, cam)

    plan.append(("warehouse-top", "overhead", "warehouse scene, overhead camera", lambda: warehouse_world()))
    plan.append(("warehouse-front", "oblique", "warehouse scene, from the front",
                 lambda: warehouse_world(FRONT_CAM)))
    for n in SCENE_PICKS:
        def build(n=n):
            xml = REPO / "tests" / "scenes" / f"scene_{n:02d}.xml"
            truth = json.loads(xml.with_suffix(".truth.json").read_text())
            cls = {o["name"]: o["class"] for o in truth["objects"]}
            at = {o["name"]: o["parent"] for o in truth["objects"]}
            return World(xml, cls, at)
        plan.append((f"scene-{n:02d}", "overhead", f"scene set {n:02d}, overhead camera", build))
    for k in range(DESK_FRAMES):
        def build(k=k):
            import scene
            sc = {"version": 1, "look": "realistic", "places": [BENCH],
                  "objects": desk_layout(SEED + k, classes),
                  "camera": {"pos": DESK_CAM["pos"], "fovy": DESK_CAM["fovy"]}}
            text = aim_camera(scene.build_mjcf(sc, "ARM"), DESK_CAM)
            tmp = Path(tempfile.mkdtemp()) / "desk.xml"
            tmp.write_text(text)
            return World(tmp, {o["name"]: o["model"] for o in sc["objects"]},
                         {o["name"]: "bench" for o in sc["objects"]}, hide_arm=True)
        plan.append((f"desk-{k:02d}", "desk", "desk layout, fixed oblique camera", build))
    return plan


def _commit():
    try:
        r = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=REPO, capture_output=True,
                           text=True, timeout=10, check=False)
        return r.stdout.strip() or "n/a"
    except (OSError, subprocess.SubprocessError):
        return "n/a"


def render_all(out):
    import scene
    ensure_arm_model()
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    frames, desk_k = [], None
    for i, (tag, group, view, build) in enumerate(frame_plan(scene.CLASSES)):
        world = build()
        try:
            jpeg, truth = world.render()
        finally:
            world.close()
        name = f"frame_{i:02d}_{tag}.jpg"
        (out / name).write_bytes(jpeg)
        frames.append({"file": name, "sha256": hashlib.sha256(jpeg).hexdigest(), "group": group,
                       "view": view, "w": ek.CAM_W, "h": ek.CAM_H, **truth})
        if group == "desk" and desk_k is None:
            desk_k = (truth["K"], truth["pose"])
        n_obj = sum(not o["ignore"] for o in truth["objects"])
        print(f"{name}: {len(jpeg) // 1024} KiB, {n_obj} scored objects, "
              f"{sum(o['ignore'] for o in truth['objects'])} ignored")
    doc = {"v": 1, "synthetic": True, "generator": "host/camera/eval_frames.py",
           "created": datetime.date.today().isoformat(), "commit": _commit(), "seed": SEED,
           "image": [ek.CAM_W, ek.CAM_H],
           "rules": {"min_visible_px": MIN_VISIBLE_PX, "min_side_px": MIN_SIDE_PX,
                     "min_visible_fraction": MIN_VISIBLE_FRACTION},
           "frames": frames}
    (out / "truth.json").write_text(json.dumps(doc, indent=1) + "\n")
    k, pose = desk_k
    cal = {"v": 1, "width": ek.CAM_W, "height": ek.CAM_H,
           "K": dict(zip(("fx", "fy", "cx", "cy"), k)), "pose": pose, "desk_z_m": 0.0,
           "rms_px": 0.0}
    (out / "desk_cal.json").write_text(json.dumps(cal, indent=1) + "\n")
    return doc


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", default=str(REPO / "data" / "camera" / "eval"))
    a = ap.parse_args(argv)
    doc = render_all(a.out)
    total = sum((Path(a.out) / f["file"]).stat().st_size for f in doc["frames"])
    print(f"{len(doc['frames'])} frames, {total // 1024} KiB of JPEG, in {a.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
