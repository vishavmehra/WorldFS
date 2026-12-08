"""Scene definitions (YAML) to MJCF, and the loader that turns either into a MuJoCo model.

Frames: the world frame is the bench frame is the arm-base frame. x points away from the arm
toward the shelf, y to the left, z up, origin on the bench top under the arm base. Metres.

A scene YAML (tests/scenes/demo.yaml) lists `places` (surface, container, zone) and `objects`.
Object classes are the CLASSES table below: primitives only, true masses set in the geoms
(assets.md 4.2). The arm is a third-party model that is not in git; it is pulled in with
<model>/<attach> so its own meshdir keeps working. If it is missing, loading fails with a
message naming `make models`.

CLI: python host/plant/scene.py <scene.yaml> <out.xml>
"""
import math
import os
import re
import sys
import textwrap
from pathlib import Path

import mujoco
import yaml

import cfg

ARM_XML = "host/plant/models/menagerie/franka_emika_panda/panda.xml"
ENV_ARM_DIR = "WFS_ARM_MODEL_DIR"       # folder holding the arm's panda.xml; overrides the default
ARM_PREFIX = "arm_"                      # every arm body, joint and actuator carries this prefix

FLOOR_T = 0.01          # container floor and wall thickness, m
BENCH_T = 0.04          # bench slab thickness, m
DROP_GAP = 0.0005       # objects start this far above their support and settle in a few ticks
FRICTION = "0.9 0.005 0.0001"   # assets.md 13b
CAM = {"pos": (0.32, 0.0, 1.1), "fovy": 45.0}   # overhead, 1.1 m (demo.md 1.1)

# shape: box (dx, dy, dz) | cylinder (r, h) | sphere (r,), full sizes, metres. The body origin is
# the centre of the bounding box. parts: (type, half size, pos, euler_rad, mass, rgba, collides);
# masses of the parts add up to `mass`. Values follow assets.md 4.2; sizes the docs do not give
# (bracket, sensor-box, oil-bottle, ball-bearing) are chosen here and recorded in decisions.
CLASSES = {
    "gear": dict(shape="cylinder", size=(0.030, 0.020), mass=0.310, rgba=(0.55, 0.57, 0.60, 1)),
    "bracket": dict(shape="box", size=(0.04, 0.06, 0.05), mass=0.090, parts=[
        ("box", (0.02, 0.03, 0.005), (0, 0, -0.02), None, 0.040, (0.75, 0.77, 0.80, 1), True),
        ("box", (0.005, 0.03, 0.02), (-0.015, 0, 0.005), None, 0.050, (0.75, 0.77, 0.80, 1), True),
    ]),
    "sensor-box": dict(shape="box", size=(0.05, 0.07, 0.04), mass=0.120,
                       rgba=(0.15, 0.55, 0.35, 1)),
    "oil-bottle": dict(shape="cylinder", size=(0.030, 0.100), mass=0.230,
                       rgba=(0.90, 0.80, 0.30, 1)),
    "vial": dict(shape="cylinder", size=(0.0125, 0.060), mass=0.018, rgba=(0.30, 0.55, 0.95, 1)),
    "solvent": dict(shape="cylinder", size=(0.035, 0.120), mass=0.480, parts=[
        ("cylinder", (0.035, 0.060), (0, 0, 0), None, 0.479999, (0.90, 0.60, 0.10, 1), True),
        ("cylinder", (0.0352, 0.015), (0, 0, 0.005), None, 0.000001, (0.95, 0.95, 0.95, 1), False),
    ]),
    "motor": dict(shape="box", size=(0.10, 0.08, 0.08), mass=3.1, parts=[
        ("box", (0.03, 0.04, 0.04), (-0.02, 0, 0), None, 2.0, (0.10, 0.10, 0.10, 1), True),
        ("cylinder", (0.04, 0.02), (0.03, 0, 0), (0, math.pi / 2, 0), 1.1,
         (0.25, 0.25, 0.28, 1), True),
    ]),
    "ball-bearing": dict(shape="sphere", size=(0.0165,), mass=0.142, rgba=(0.30, 0.31, 0.33, 1)),
    "apple": dict(shape="sphere", size=(0.0375,), mass=0.180, rgba=(0.80, 0.10, 0.10, 1)),
}

PLACE_RGBA = {"surface": (0.62, 0.62, 0.60, 1), "container": (0.20, 0.35, 0.75, 1)}
BENCH_RGBA = (0.80, 0.78, 0.72, 1)


class ArmModelMissing(RuntimeError):
    pass


def arm_xml():
    """Path of the arm model's xml: $WFS_ARM_MODEL_DIR/panda.xml, else the in-repo default."""
    env = os.environ.get(ENV_ARM_DIR)
    return Path(env) / "panda.xml" if env else cfg.REPO / ARM_XML


def _fmt(*xs):
    return " ".join(f"{x:.6g}" for x in xs)


def load_yaml(path):
    scene = yaml.safe_load(Path(path).read_text())
    if scene.get("version") != 1:
        raise ValueError(f"{path}: scene version must be 1")
    return scene


def place_top(place):
    """Height of the surface an object rests on, metres."""
    z = place["origin"][2]
    return z + FLOOR_T if place["kind"] == "container" else z


def arm_ref(xml_dir):
    """The arm model's path as an xml in xml_dir should state it: relative, forward slashes."""
    return os.path.relpath(cfg.REPO / ARM_XML, xml_dir).replace("\\", "/")


def shm_size(model):
    """Bounding size in the convention of wfs_object_t.size: box w,d,h; cylinder r,r,h;
    sphere r,r,r."""
    cls = CLASSES[model]
    s = cls["size"]
    if cls["shape"] == "box":
        return list(s)
    return [s[0], s[0], s[1]] if cls["shape"] == "cylinder" else [s[0]] * 3


def _half_sizes(cls):
    """MuJoCo geom size of the class's bounding shape; the last entry is the half height."""
    size = cls["size"]
    if cls["shape"] == "box":
        return tuple(s / 2 for s in size)
    if cls["shape"] == "cylinder":
        return size[0], size[1] / 2
    return (size[0],)   # sphere: the radius is also the half height


def resolve_objects(scene):
    """One dict per object: name, cls, pos (x, y, z of the bounding-box centre), yaw_deg."""
    places = {p["name"]: p for p in scene["places"]}
    out = []
    for o in scene["objects"]:
        cls = CLASSES[o["model"]]
        top = place_top(places[o["at"]])
        half_h = _half_sizes(cls)[-1]
        x, y = o["pos"]
        out.append({"name": o.get("name", o["model"]), "cls": o["model"], "at": o["at"],
                    "pos": (x, y, top + half_h + DROP_GAP), "yaw_deg": o.get("yaw", 0.0)})
    return out


def _geom(name, kind, half, pos, rgba, mass=None, euler=None, collide=True):
    attrs = [f'name="{name}"', f'type="{kind}"', f'size="{_fmt(*half)}"', f'pos="{_fmt(*pos)}"',
             f'rgba="{_fmt(*rgba)}"']
    if euler:
        attrs.append(f'euler="{_fmt(*euler)}"')
    if mass is not None:
        attrs.append(f'mass="{mass:.6g}"')
    attrs.append(f'friction="{FRICTION}"' if collide else 'contype="0" conaffinity="0"')
    return "<geom " + " ".join(attrs) + "/>"


def _object_xml(o):
    cls = CLASSES[o["cls"]]
    name = o["name"]
    parts = cls.get("parts") or [
        (cls["shape"], _half_sizes(cls), (0, 0, 0), None, cls["mass"], cls["rgba"], True)]
    yaw = math.radians(o["yaw_deg"])
    quat = _fmt(math.cos(yaw / 2), 0, 0, math.sin(yaw / 2))
    lines = [f'<body name="{name}" pos="{_fmt(*o["pos"])}" quat="{quat}">',
             f'  <freejoint name="{name}_free"/>']
    for i, (kind, h, pos, euler, mass, rgba, collide) in enumerate(parts):
        lines.append("  " + _geom(f"{name}_g{i}", kind, h, pos, rgba, mass, euler, collide))
    lines.append("</body>")
    return "\n".join(lines)


def _place_xml(p):
    kind, name = p["kind"], p["name"]
    if kind == "zone":
        return ""   # a rule region, no geometry
    ox, oy, oz = p["origin"]
    dx, dy = p["size"][0], p["size"][1]
    rgba = tuple(p.get("rgba", BENCH_RGBA if name == "bench" else PLACE_RGBA[kind]))
    tag = "place_" + name.replace("/", "_")
    boxes = []
    if kind == "surface":
        # the bench is a slab under z=0; a raised surface is a solid block from the bench up to it
        lo, hi = (-BENCH_T, 0.0) if oz <= 0 else (0.0, oz)
        boxes.append(("top", (dx / 2, dy / 2, (hi - lo) / 2), (ox, oy, (hi + lo) / 2)))
    else:
        h, t = p["size"][2], FLOOR_T
        boxes.append(("floor", (dx / 2, dy / 2, t / 2), (ox, oy, oz + t / 2)))
        zc = oz + t + (h - t) / 2
        wall_h = (h - t) / 2
        boxes += [("wall_xp", (t / 2, dy / 2, wall_h), (ox + dx / 2 - t / 2, oy, zc)),
                  ("wall_xm", (t / 2, dy / 2, wall_h), (ox - dx / 2 + t / 2, oy, zc)),
                  ("wall_yp", (dx / 2 - t, t / 2, wall_h), (ox, oy + dy / 2 - t / 2, zc)),
                  ("wall_ym", (dx / 2 - t, t / 2, wall_h), (ox, oy - dy / 2 + t / 2, zc))]
    geoms = [_geom(f"{tag}_{n}", "box", h, c, rgba) for n, h, c in boxes]
    return f'<body name="{tag}">\n  ' + "\n  ".join(geoms) + "\n</body>"


def build_mjcf(scene, arm_file, name="worldfs"):
    """MJCF text for a scene dict. arm_file is written into the <model> asset verbatim."""
    dt = cfg.get("WFS_CTRL_PERIOD_US") * 1e-6   # one mj_step per control tick
    w, h = cfg.get("WFS_CAM_W"), cfg.get("WFS_CAM_H")
    cam = {**CAM, **scene.get("camera", {})}
    cx, cy, cz = cam["pos"]
    places = [p for p in scene["places"] if p["kind"] != "zone"]
    body = "\n".join(s for s in (_place_xml(p) for p in places) if s)
    objs = "\n".join(_object_xml(o) for o in resolve_objects(scene))
    # The arm base sits flush on the bench top, so the pair must not collide.
    exclude = (f'  <contact>\n    <exclude body1="place_bench" body2="{ARM_PREFIX}link0"/>\n'
               "  </contact>\n") if any(p["name"] == "bench" for p in places) else ""
    # xyaxes: camera x (image right) = world -y, camera y (image up) = world +x, so the shelf is
    # at the top of the image and the arm at the bottom, as in the demo.md layout sketch.
    return f"""<mujoco model="{name}">
  <!-- GENERATED by host/plant/scene.py from the scene YAML. Do not edit; edit the YAML. -->
  <compiler angle="radian" autolimits="true"/>
  <option timestep="{dt:.6g}" integrator="implicitfast" gravity="0 0 -9.81"/>
  <statistic extent="1.5" center="0.32 0 0.4"/>
  <visual>
    <global offwidth="{w}" offheight="{h}"/>
    <headlight ambient="0.3 0.3 0.3" diffuse="0.2 0.2 0.2" specular="0 0 0"/>
  </visual>
  <asset>
    <model name="arm" file="{arm_file}"/>
  </asset>
  <worldbody>
    <light pos="0.32 0 2.5" dir="0 0 -1" directional="true" castshadow="false"
           diffuse="0.4 0.4 0.4" specular="0 0 0"/>
    <camera name="overhead" pos="{_fmt(cx, cy, cz)}" xyaxes="0 -1 0 1 0 0" fovy="{cam['fovy']:g}"/>
    <geom name="floor" type="plane" pos="0 0 -1" size="3 3 0.1" rgba="0.35 0.35 0.38 1"/>
{textwrap.indent(body, "    ")}
    <body name="arm_mount"><attach model="arm" body="link0" prefix="{ARM_PREFIX}"/></body>
{textwrap.indent(objs, "    ")}
  </worldbody>
{exclude}</mujoco>
"""


_ARM_ATTR = re.compile(r'(<model\s+name="arm"\s+file=")([^"]+)(")')


def mjcf_text(path):
    """MJCF text for an .xml scene or a .yaml scene, with the arm path made absolute."""
    path = Path(path)
    if path.suffix in (".yaml", ".yml"):
        text = build_mjcf(load_yaml(path), "ARM", name=path.stem)
        base = path.parent
    else:
        text, base = path.read_text(), path.parent
    m = _ARM_ATTR.search(text)
    arm = (base / m.group(2)).resolve() if m and m.group(2) != "ARM" else None
    if os.environ.get(ENV_ARM_DIR) or arm is None or not arm.is_file():
        arm = arm_xml()   # an xml moved away from the repo still finds the default location
    if not arm.is_file():
        raise ArmModelMissing(f"arm model not found at {arm}. Run `make models` to fetch it, "
                              f"or set {ENV_ARM_DIR} to the folder that holds panda.xml.")
    return _ARM_ATTR.sub(lambda mm: mm.group(1) + arm.as_posix() + mm.group(3), text, count=1)


def load_model(path):
    return mujoco.MjModel.from_xml_string(mjcf_text(path))


def main(argv):
    if len(argv) != 3:
        print(__doc__.split("CLI: ")[1].strip(), file=sys.stderr)
        return 2
    src, dst = Path(argv[1]), Path(argv[2])
    dst.write_text(build_mjcf(load_yaml(src), arm_ref(dst.resolve().parent), name=dst.stem),
                   newline="\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
