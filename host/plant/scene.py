"""Scene definitions (YAML) to MJCF, and the loader that turns either into a MuJoCo model.

Frames: the world frame is the bench frame is the arm-base frame. x points away from the arm
toward the shelf, y to the left, z up, origin on the bench top under the arm base. Metres.

A scene YAML (tests/scenes/warehouse.yaml) lists `places` (surface, container, zone) and `objects`.
Object classes are the CLASSES table below: primitives only, true masses set in the geoms
(assets.md 4.2). The arm is a third-party model that is not in git; it is pulled in with
<model>/<attach> so its own meshdir keeps working. If it is missing, loading fails with a
message naming `make models`.

Looks (the visual layer): a scene with `look: realistic` also gets meshes, materials, lights,
shadows and a sky. Meshes (host/plant/assets, made by assets/make_assets.py) are visual only:
no collision, no mass, group 2. The collision primitives stay exactly as they are and move to
group 3, which no camera draws. A scene without `look` is byte for byte what it always was, which
is why the fifty generated test scenes do not change.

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
# Rolling friction of a piece of fruit. MuJoCo's third friction number is a length in metres (the
# resisting torque is it times the normal force) and acts only when the geom's condim is 6: at the
# default 3 it is ignored, so the 0.0001 above never did anything. A real apple is not a perfect
# sphere and its skin is soft, so it dents what it rolls on. An engineering estimate for a soft
# ball is a rolling resistance coefficient of 0.02 to 0.05 times the radius (0.0375 m), which is
# 0.75e-3 to 1.9e-3. Measured on the walkthrough script (tests/dry, in sequence): at condim 6, 0.0001 and
# 0.0002 leave the apple that scene 6 put in the bin rolling 85 mm and 25 mm during the move that
# follows (the others-still check allows 5 mm); 0.0005 and above stop it (0.1 mm). 0.001 is twice
# the smallest value that stops it.
FRUIT_ROLLING_M = 0.001
FRUIT_CONDIM = 6
# How stiff a held object's contacts are. MuJoCo's contacts are soft: a friction force is only
# reached while the surfaces creep past each other, and the default softness (impedance 0.9 to
# 0.95) let a gripped 310 g gear creep out of a 20 N pinch within 4 seconds. 0.99 to 0.999 and
# impratio 10 (the option in the generated XML) made friction hold without raising the friction coefficient itself.
# Measured on L16's moves in tests/dry (see the lane report); the arm's finger pads get the same
# value in plant.py.
SOLIMP = "0.99 0.999 0.001 0.5 2"
IMPRATIO = 10
# Overhead, 1.1 m (walkthrough.md 1.1). The view is 55 degrees, not 45 (D-67 said 45): the warehouse layout is wide
# enough for the hand (totes 0.34 m, shelves at x 0.59 to 0.73) and at 45 degrees the shelf
# row falls half outside the picture and the bench corners fall off it.
CAM = {"pos": (0.32, 0.0, 1.1), "fovy": 55.0}

# shape: box (dx, dy, dz) | cylinder (r, h) | sphere (r,), full sizes, metres. The body origin is
# the centre of the bounding box. parts: (type, half size, pos, euler_rad, mass, rgba, collides);
# masses of the parts add up to `mass`. Values follow assets.md 4.2; sizes the docs do not give
# (bracket, sensor-box, oil-bottle, ball-bearing) are chosen here and recorded in decisions.
CLASSES = {
    "gear": dict(shape="cylinder", size=(0.030, 0.020), mass=0.310, rgba=(0.55, 0.57, 0.60, 1)),
    # The mesh is a U channel; it collides as its convex hull, one box. The planner grips the
    # bounding box centred on the origin, so the pads must meet a solid face on each side. A hollow
    # collision shape let a pad slip into the channel and jam with thousands of newtons.
    "bracket": dict(shape="box", size=(0.04, 0.06, 0.05), mass=0.090, rgba=(0.75, 0.77, 0.80, 1)),
    "sensor-box": dict(shape="box", size=(0.05, 0.07, 0.04), mass=0.120,
                       rgba=(0.15, 0.55, 0.35, 1)),
    "oil-bottle": dict(shape="cylinder", size=(0.030, 0.100), mass=0.230,
                       rgba=(0.90, 0.80, 0.30, 1)),
    "vial": dict(shape="cylinder", size=(0.0125, 0.060), mass=0.018, rgba=(0.30, 0.55, 0.95, 1)),
    "solvent": dict(shape="cylinder", size=(0.035, 0.100), mass=0.480, parts=[
        ("cylinder", (0.035, 0.050), (0, 0, 0), None, 0.479999, (0.90, 0.60, 0.10, 1), True),
        ("cylinder", (0.0352, 0.015), (0, 0, 0.005), None, 0.000001, (0.95, 0.95, 0.95, 1), False),
    ]),
    "motor": dict(shape="box", size=(0.10, 0.08, 0.08), mass=3.1, parts=[
        ("box", (0.03, 0.04, 0.04), (-0.02, 0, 0), None, 2.0, (0.10, 0.10, 0.10, 1), True),
        ("cylinder", (0.04, 0.02), (0.03, 0, 0), (0, math.pi / 2, 0), 1.1,
         (0.25, 0.25, 0.28, 1), True),
    ]),
    "ball-bearing": dict(shape="sphere", size=(0.0165,), mass=0.142, rgba=(0.30, 0.31, 0.33, 1)),
    "apple": dict(shape="sphere", size=(0.0375,), mass=0.180, rgba=(0.80, 0.10, 0.10, 1),
                  rolling=FRUIT_ROLLING_M),
}

ASSET_DIR = cfg.REPO / "host" / "plant" / "assets"
COLLISION_GROUP = 3     # hidden from every camera when a scene has a look
VISUAL_GROUP = 2        # what the arm model's own visual meshes use

# name: rgba, specular, shininess, texture file (in ASSET_DIR). Plastic is broad and soft, metal
# is tight and bright, glass is see-through.
MATERIALS = {
    "steel": dict(rgba=(0.60, 0.62, 0.65, 1), specular=0.9, shininess=0.7),
    "steel_dark": dict(rgba=(0.20, 0.21, 0.23, 1), specular=0.6, shininess=0.5),
    "zinc": dict(rgba=(0.76, 0.78, 0.80, 1), specular=0.7, shininess=0.55),
    "chrome": dict(rgba=(0.80, 0.81, 0.83, 1), specular=1.0, shininess=1.0),
    "aluminium": dict(rgba=(0.56, 0.57, 0.60, 1), specular=0.7, shininess=0.55),
    "motor_paint": dict(rgba=(0.12, 0.13, 0.15, 1), specular=0.35, shininess=0.35),
    "plastic_green": dict(rgba=(0.12, 0.50, 0.32, 1), specular=0.4, shininess=0.4),
    "plastic_charcoal": dict(rgba=(0.10, 0.11, 0.12, 1), specular=0.4, shininess=0.4),
    "plastic_yellow": dict(rgba=(0.92, 0.76, 0.16, 1), specular=0.5, shininess=0.55),
    "plastic_black": dict(rgba=(0.05, 0.05, 0.055, 1), specular=0.3, shininess=0.3),
    "label": dict(rgba=(0.90, 0.89, 0.84, 1), specular=0.1, shininess=0.1),
    "can_orange": dict(rgba=(0.88, 0.45, 0.07, 1), specular=0.6, shininess=0.5),
    "glass": dict(rgba=(0.80, 0.90, 0.95, 0.30), specular=0.9, shininess=0.9),
    "liquid_blue": dict(rgba=(0.20, 0.50, 0.90, 0.85), specular=0.5, shininess=0.7),
    "cap_blue": dict(rgba=(0.18, 0.40, 0.80, 1), specular=0.7, shininess=0.6),
    "stem": dict(rgba=(0.30, 0.20, 0.10, 1), specular=0.1, shininess=0.1),
    "apple": dict(rgba=(1, 1, 1, 1), specular=0.45, shininess=0.55, texture="apple.png"),
    "wood": dict(rgba=(1, 1, 1, 1), specular=0.15, shininess=0.25, texture="wood.png"),
}
# class -> [(mesh file stem in ASSET_DIR, material)]; the mesh frame is the class's body frame
VISUALS = {
    "gear": [("gear", "steel")],
    "bracket": [("bracket", "zinc")],
    "sensor-box": [("sensor_base", "plastic_green"), ("sensor_lid", "plastic_charcoal")],
    "oil-bottle": [("oil_body", "plastic_yellow"), ("oil_label", "label"),
                   ("oil_cap", "plastic_black")],
    "vial": [("vial_glass", "glass"), ("vial_liquid", "liquid_blue"), ("vial_cap", "cap_blue")],
    "solvent": [("solvent_body", "can_orange"), ("solvent_label", "label"),
                ("solvent_cap", "plastic_black")],
    "motor": [("motor_body", "motor_paint"), ("motor_flange", "aluminium"),
              ("motor_shaft", "steel")],
    "ball-bearing": [("bearing", "chrome")],
    "apple": [("apple", "apple"), ("apple_stem", "stem")],
}
# Scanned meshes (Google Scanned Objects, CC BY 4.0; made by assets/make_gso.py, credits in
# assets/CREDITS-gso.md). A scene lists the classes that take one in `scanned:`; geometry only, so
# the look still comes from our own materials. A place with `visual: tray` always uses one.
SCANNED_VISUALS = {"gear": [("gso_gear", "steel")]}
# place `visual:` family -> [(file stem suffix, material)]; None means the place's own colour
FAMILIES = {"tote": [("", None)], "tray": [("", None)],
            "shelf": [("_top", "wood"), ("_frame", "steel_dark")],
            "bench": [("_top", "wood"), ("_frame", "steel_dark")]}
TEXTURES = {"floor": "floor.png"}
# Free cameras for stills and the viewer: mujoco.MjvCamera fields.
PRESETS = {
    "wide": dict(lookat=(0.34, 0.0, 0.10), distance=1.75, azimuth=62.0, elevation=-30.0),
    "shoulder": dict(lookat=(0.42, 0.0, 0.10), distance=1.00, azimuth=14.0, elevation=-24.0),
    "top": dict(lookat=(0.36, 0.0, 0.0), distance=1.80, azimuth=0.0, elevation=-89.0),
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


def asset_ref(xml_dir):
    """The asset folder as an xml in xml_dir should state it: relative, forward slashes."""
    return os.path.relpath(ASSET_DIR, xml_dir).replace("\\", "/")


def shm_size(model):
    """Bounding size in the convention of wfs_object_t.size: box w,d,h; cylinder r,r,h;
    sphere r,r,r."""
    cls = CLASSES[model]
    s = cls["size"]
    if cls["shape"] == "box":
        return list(s)
    return [s[0], s[0], s[1]] if cls["shape"] == "cylinder" else [s[0]] * 3


def _rot_xyz(e):
    """Rotation matrix for MuJoCo's default intrinsic xyz euler angles, radians."""
    import numpy as np
    (cx, cy, cz), (sx, sy, sz) = np.cos(e), np.sin(e)
    rx = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
    ry = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    rz = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
    return rx @ ry @ rz


def class_aabb(model):
    """(lo, hi) of what a class collides with, in its body frame. A visual mesh for the class is
    modelled to this envelope, so depth seen by a camera matches what the physics sees."""
    import numpy as np
    cls = CLASSES[model]
    parts = cls.get("parts") or [(cls["shape"], _half_sizes(cls), (0, 0, 0), None, 0, None, True)]
    lo, hi = np.full(3, np.inf), np.full(3, -np.inf)
    for kind, half, pos, euler, _mass, _rgba, collide in parts:
        if not collide:
            continue
        rot = _rot_xyz(np.asarray(euler, float)) if euler else np.eye(3)
        if kind == "box":
            ext = np.abs(rot) @ np.asarray(half)
        elif kind == "sphere":
            ext = np.full(3, half[0])
        else:   # a cylinder runs along its own z axis
            axis = rot[:, 2]
            ext = half[0] * np.sqrt(1 - axis ** 2) + half[1] * np.abs(axis)
        lo, hi = np.minimum(lo, np.asarray(pos) - ext), np.maximum(hi, np.asarray(pos) + ext)
    return lo.tolist(), hi.tolist()


def fixture_stem(place):
    """Mesh file stem for a place that names a visual family, from the sizes the plant uses."""
    cm = lambda v: f"{v * 100:g}"   # noqa: E731
    fam, size = place["visual"], place["size"]
    if fam in ("tote", "tray"):
        stem = "tote" if fam == "tote" else "gso_tray"
        return f"{stem}_{cm(size[0])}x{cm(size[1])}x{cm(size[2])}"
    if fam == "shelf":
        return f"shelf_{cm(size[0])}x{cm(size[1])}x{cm(place['origin'][2])}"
    return f"bench_{cm(size[0])}x{cm(size[1])}"


def visuals_for(scene, model):
    """[(mesh stem, material)] a class is drawn with in this scene."""
    return SCANNED_VISUALS[model] if model in scene.get("scanned", ()) else VISUALS[model]


def scanned_spec(scene):
    """What make_gso.py must build for a scene: the scanned classes and the tray fixtures."""
    classes = [c for c in dict.fromkeys(o["model"] for o in scene["objects"])
               if c in scene.get("scanned", ())]
    fixtures = {}
    for p in scene["places"]:
        if p.get("visual") == "tray":
            fixtures[fixture_stem(p)] = {"stem": fixture_stem(p), "dx": p["size"][0],
                                         "dy": p["size"][1], "h": p["size"][2]}
    return {"classes": classes, "fixtures": list(fixtures.values())}


def asset_spec(scene):
    """What Blender must model for a scene: the class envelopes and one entry per fixture.
    Scanned classes and trays come from make_gso.py instead."""
    classes = {}
    for o in scene["objects"]:
        if (o["model"] in VISUALS and o["model"] not in classes
                and o["model"] not in scene.get("scanned", ())):
            lo, hi = class_aabb(o["model"])
            classes[o["model"]] = {"shape": CLASSES[o["model"]]["shape"],
                                   "size": list(CLASSES[o["model"]]["size"]), "lo": lo, "hi": hi}
    fixtures = {}
    for p in scene["places"]:
        if p.get("visual") and p["visual"] != "tray":
            stem = fixture_stem(p)
            size = p["size"]
            fixtures[stem] = {"family": p["visual"], "stem": stem, "dx": size[0], "dy": size[1],
                              "h": size[2] if len(size) > 2 else p["origin"][2]}
    return {"classes": classes, "fixtures": list(fixtures.values())}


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


def _geom(name, kind, half, pos, rgba, mass=None, euler=None, collide=True, hide=False,
          stiff=False, friction=FRICTION, condim=None):
    attrs = [f'name="{name}"', f'type="{kind}"', f'size="{_fmt(*half)}"', f'pos="{_fmt(*pos)}"',
             f'rgba="{_fmt(*rgba)}"']
    if euler:
        attrs.append(f'euler="{_fmt(*euler)}"')
    if mass is not None:
        attrs.append(f'mass="{mass:.6g}"')
    attrs.append(f'friction="{friction}"' if collide else 'contype="0" conaffinity="0"')
    if condim and collide:
        attrs.append(f'condim="{condim}"')
    if stiff and collide:
        attrs.append(f'solimp="{SOLIMP}"')
    if hide:
        attrs.append(f'group="{COLLISION_GROUP}"')
    return "<geom " + " ".join(attrs) + "/>"


def _mesh_geom(name, mesh, material, pos=(0, 0, 0)):
    """A visual-only mesh: no contacts, no mass, drawn, never collided with."""
    return (f'<geom name="{name}" type="mesh" mesh="{mesh}" material="{material}" '
            f'pos="{_fmt(*pos)}" mass="0" contype="0" conaffinity="0" group="{VISUAL_GROUP}"/>')


def _object_xml(o, look=False, scene=None):
    cls = CLASSES[o["cls"]]
    name = o["name"]
    parts = cls.get("parts") or [
        (cls["shape"], _half_sizes(cls), (0, 0, 0), None, cls["mass"], cls["rgba"], True)]
    yaw = math.radians(o["yaw_deg"])
    quat = _fmt(math.cos(yaw / 2), 0, 0, math.sin(yaw / 2))
    lines = [f'<body name="{name}" pos="{_fmt(*o["pos"])}" quat="{quat}">',
             f'  <freejoint name="{name}_free"/>']
    friction, condim = FRICTION, None
    if "rolling" in cls:
        slide, torsion = FRICTION.split()[:2]
        friction, condim = f"{slide} {torsion} {cls['rolling']:g}", FRUIT_CONDIM
        lines.append(f"  <!-- {o['cls']}: rolling friction {cls['rolling']:g} m at condim "
                     f"{condim}, not the {FRICTION.split()[2]} of a steel ball that condim 3 "
                     f"ignores. A soft, "
                     f"not quite round fruit dents what it rolls on and must come to rest in the "
                     f"warehouse's settle window. See FRUIT_ROLLING_M in host/plant/scene.py. -->")
    for i, (kind, h, pos, euler, mass, rgba, collide) in enumerate(parts):
        lines.append("  " + _geom(f"{name}_g{i}", kind, h, pos, rgba, mass, euler, collide, look,
                                  stiff=True, friction=friction, condim=condim))
    if look:
        for i, (mesh, mat) in enumerate(visuals_for(scene or {}, o["cls"])):
            lines.append("  " + _mesh_geom(f"{name}_v{i}", mesh, mat))
    lines.append("</body>")
    return "\n".join(lines)


def place_material(p):
    """Material name for a place whose visual takes the place's own colour."""
    return "place_" + p["name"].replace("/", "_")


def _place_xml(p, look=False):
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
    geoms = [_geom(f"{tag}_{n}", "box", h, c, rgba, hide=look) for n, h, c in boxes]
    if look and p.get("visual"):
        stem = fixture_stem(p)
        for i, (suffix, mat) in enumerate(FAMILIES[p["visual"]]):
            geoms.append(_mesh_geom(f"{tag}_v{i}", stem + suffix, mat or place_material(p),
                                    (ox, oy, oz)))
    return f'<body name="{tag}">\n  ' + "\n  ".join(geoms) + "\n</body>"


def is_look(scene):
    return scene.get("look") == "realistic"


def _look_fragments(scene, asset_dir):
    """The parts of the MJCF a realistic look adds: visual settings, assets, lights, floor.
    Meshes and materials are listed only for what the scene uses."""
    places = [p for p in scene["places"] if p["kind"] != "zone"]
    meshes, mats = [], {"floor": None}
    for o in scene["objects"]:
        for mesh, mat in visuals_for(scene, o["model"]):
            meshes.append(mesh)
            mats[mat] = None
    for p in places:
        if p.get("visual"):
            for suffix, mat in FAMILIES[p["visual"]]:
                meshes.append(fixture_stem(p) + suffix)
                mats[mat or place_material(p)] = p
    texs = {}
    lines = ['<texture name="sky" type="skybox" builtin="gradient" rgb1="0.60 0.70 0.82" '
             'rgb2="0.10 0.12 0.16" width="512" height="512"/>']
    for mat, place in mats.items():
        if mat == "floor":
            props = dict(rgba=(1, 1, 1, 1), specular=0.12, shininess=0.15, reflectance=0.06,
                         texture="floor.png", repeat=3)
        elif place is not None and mat.startswith("place_"):
            rgba = tuple(place.get("rgba", BENCH_RGBA if place["name"] == "bench"
                                   else PLACE_RGBA[place["kind"]]))
            props = dict(rgba=rgba, specular=0.45, shininess=0.4)
        else:
            props = dict(MATERIALS[mat])
        tex = props.pop("texture", None)
        repeat = props.pop("repeat", None)
        attrs = [f'name="{mat}"', f'rgba="{_fmt(*props.pop("rgba"))}"']
        attrs += [f'{k}="{v:g}"' for k, v in props.items()]
        if tex:
            texs[tex] = None
            attrs.append(f'texture="{tex.split(".")[0]}_tex"')
            if repeat:
                attrs.append(f'texrepeat="{repeat} {repeat}" texuniform="true"')
        lines.append("<material " + " ".join(attrs) + "/>")
    for tex in texs:
        lines.insert(1, f'<texture name="{tex.split(".")[0]}_tex" type="2d" '
                        f'file="{asset_dir}/{tex}"/>')
    for mesh in dict.fromkeys(meshes):
        lines.append(f'<mesh name="{mesh}" file="{asset_dir}/{mesh}.obj"/>')
    return {"assets": "\n".join("    " + ln for ln in lines) + "\n"}


_LOOK_VISUAL = """    <quality shadowsize="4096" offsamples="4"/>
    <headlight ambient="0.40 0.40 0.42" diffuse="0.10 0.10 0.10" specular="0 0 0"/>
    <map znear="0.02" shadowscale="0.6"/>
"""
_LOOK_LIGHTS = """    <light name="key" pos="-0.45 0.95 2.1" dir="0.55 -0.65 -1.4" directional="true"
           diffuse="0.72 0.69 0.64" specular="0.30 0.30 0.30" castshadow="true"/>
    <light name="fill" pos="1.6 -1.4 1.2" dir="-1.0 0.9 -0.7" directional="true"
           diffuse="0.22 0.25 0.30" specular="0 0 0" castshadow="false"/>
"""
_PLAIN_VISUAL = """    <headlight ambient="0.3 0.3 0.3" diffuse="0.2 0.2 0.2" specular="0 0 0"/>
"""
_PLAIN_LIGHTS = """    <light pos="0.32 0 2.5" dir="0 0 -1" directional="true" castshadow="false"
           diffuse="0.4 0.4 0.4" specular="0 0 0"/>
"""
_PLAIN_FLOOR = 'rgba="0.35 0.35 0.38 1"'
_LOOK_FLOOR = 'material="floor"'


def build_mjcf(scene, arm_file, name="worldfs", asset_dir="ASSETS"):
    """MJCF text for a scene dict. arm_file is written into the <model> asset verbatim; asset_dir
    is the folder of meshes and textures, written verbatim, used only when the scene has a look."""
    look = is_look(scene)
    lf = _look_fragments(scene, asset_dir) if look else {"assets": ""}
    dt = cfg.get("WFS_CTRL_PERIOD_US") * 1e-6   # one mj_step per control tick
    w, h = cfg.get("WFS_CAM_W"), cfg.get("WFS_CAM_H")
    cam = {**CAM, **scene.get("camera", {})}
    cx, cy, cz = cam["pos"]
    places = [p for p in scene["places"] if p["kind"] != "zone"]
    body = "\n".join(s for s in (_place_xml(p, look) for p in places) if s)
    objs = "\n".join(_object_xml(o, look, scene) for o in resolve_objects(scene))
    # The arm base sits flush on the bench top, so the pair must not collide.
    exclude = (f'  <contact>\n    <exclude body1="place_bench" body2="{ARM_PREFIX}link0"/>\n'
               "  </contact>\n") if any(p["name"] == "bench" for p in places) else ""
    # xyaxes: camera x (image right) = world -y, camera y (image up) = world +x, so the shelf is
    # at the top of the image and the arm at the bottom, as in the walkthrough.md layout sketch.
    return f"""<mujoco model="{name}">
  <!-- GENERATED by host/plant/scene.py from the scene YAML. Do not edit; edit the YAML. -->
  <compiler angle="radian" autolimits="true"/>
  <option timestep="{dt:.6g}" integrator="implicitfast" gravity="0 0 -9.81" impratio="{IMPRATIO}"/>
  <statistic extent="1.5" center="0.32 0 0.4"/>
  <visual>
    <global offwidth="{w}" offheight="{h}"/>
{_LOOK_VISUAL if look else _PLAIN_VISUAL}  </visual>
  <asset>
    <model name="arm" file="{arm_file}"/>
{lf["assets"]}  </asset>
  <worldbody>
{_LOOK_LIGHTS if look else _PLAIN_LIGHTS}    <camera name="overhead" pos="{_fmt(cx, cy, cz)}" xyaxes="0 -1 0 1 0 0" fovy="{cam['fovy']:g}"/>
    <geom name="floor" type="plane" pos="0 0 -1" size="3 3 0.1" {_LOOK_FLOOR if look else _PLAIN_FLOOR}/>
{textwrap.indent(body, "    ")}
    <body name="arm_mount"><attach model="arm" body="link0" prefix="{ARM_PREFIX}"/></body>
{textwrap.indent(objs, "    ")}
  </worldbody>
{exclude}</mujoco>
"""


_ARM_ATTR = re.compile(r'(<model\s+name="arm"\s+file=")([^"]+)(")')
_ASSET_ATTR = re.compile(r'(<(?:mesh|texture)\b[^>]*?\bfile=")([^"]+)(")')


def _absolute_asset(base):
    """Rewrite a mesh or texture path to an absolute one: relative to the xml, else the repo's
    asset folder by file name, so an xml moved away from the repo still loads."""
    def fix(m):
        p = (base / m.group(2)).resolve()
        if not p.is_file():
            p = ASSET_DIR / Path(m.group(2)).name
        return m.group(1) + p.as_posix() + m.group(3)
    return fix


def mjcf_text(path):
    """MJCF text for an .xml scene or a .yaml scene, with the arm path made absolute."""
    path = Path(path)
    if path.suffix in (".yaml", ".yml"):
        text = build_mjcf(load_yaml(path), "ARM", name=path.stem,
                          asset_dir=ASSET_DIR.as_posix())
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
    text = _ARM_ATTR.sub(lambda mm: mm.group(1) + arm.as_posix() + mm.group(3), text, count=1)
    return _ASSET_ATTR.sub(_absolute_asset(base), text)


# The arm model's wrist cap carries a maker's emblem: the glyph mesh link6_1 on the disc link6_9.
# No brand mark may appear in anything this project shows, so that one glyph is moved to a group
# no camera draws. It is a visual-only geom, so physics is untouched.
ARM_HIDDEN_MESHES = (ARM_PREFIX + "link6_1",)
HIDDEN_GROUP = 5


def hide_marks(model):
    for g in range(model.ngeom):
        if model.geom_type[g] != mujoco.mjtGeom.mjGEOM_MESH:
            continue
        mesh = mujoco.mj_id2name(model, mujoco.mjtObj.mjOBJ_MESH, model.geom_dataid[g])
        if mesh in ARM_HIDDEN_MESHES:
            model.geom_group[g] = HIDDEN_GROUP
    return model


def load_model(path):
    return hide_marks(mujoco.MjModel.from_xml_string(mjcf_text(path)))


def main(argv):
    if len(argv) != 3:
        print(__doc__.split("CLI: ")[1].strip(), file=sys.stderr)
        return 2
    src, dst = Path(argv[1]), Path(argv[2])
    here = dst.resolve().parent
    dst.write_text(build_mjcf(load_yaml(src), arm_ref(here), name=dst.stem,
                              asset_dir=asset_ref(here)), newline="\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
