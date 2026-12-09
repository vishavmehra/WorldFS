"""Extra simulated worlds (P1-6, P1-7, P1-8, P1-14, P1-29): MJCF text, written from code.

  kitchen   the second scene: one arm on a counter with a cabinet whose door has a hinge and a joint
            limit, a lamp that switches, a mixer whose turntable spins, and three kitchen objects.
  workcell  two arms a metre apart facing each other, a shelf, a hand-off pad between them, a tote.
  rooms     a planar mobile base that carries one arm and a tray, and two rooms with tables.

Everything is made of primitives written here (boxes, cylinders, spheres): no mesh, no texture, no
download, so no licence to carry. The arm is the same attached model scene.py uses, found the same
way, with the same prefix for the first arm (`arm_`); a second arm gets `armb_`.

Frames follow scene.py: x away from the first arm, y to the left, z up, origin on the counter top
under the first arm's base. Metres, radians, kilograms, seconds. A generated file starts with a
GENERATED line; `python host/plant/worlds.py --check` fails if the files in data/ are stale.

CLI: python host/plant/worlds.py [--check]       write (or check) data/{kitchen,workcell,rooms}_scene.xml
"""
import math
import sys
from pathlib import Path

import cfg
import scene

ARM_B_PREFIX = "armb_"
FRICTION = scene.FRICTION
DT = cfg.get("WFS_CTRL_PERIOD_US") * 1e-6
ROOMS_FILE = cfg.REPO / "data" / "rooms.site"
ROOMS_H = cfg.REPO / "qnx" / "plan" / "rooms.h"


def rooms_const(name):
    """A WFS_ROOMS_* number: from config.h once the request is taken in, else from rooms.h."""
    return cfg.CONFIG[name] if name in cfg.CONFIG else cfg.load(ROOMS_H)[name]


# ---- numbers of the doors and switches (the plant reports state from these) ---------------------
DOOR_LIMIT_RAD = 1.75      # the joint range is 0 .. DOOR_LIMIT_RAD; contact with the stop is soft
DOOR_OPEN_CMD_RAD = 1.5    # where an `open` command sends the door
DOOR_CLOSED_RAD = 0.03     # at or below this angle the door reads closed
DOOR_OPEN_RAD = 1.2        # at or above this angle the door reads open
SPIN_CMD_RAD_S = 6.0       # the mixer's turntable speed when on
SPIN_ON_FRAC = 0.5         # reads `on` once it turns at this fraction of the commanded speed

# ---- the shared geometry ------------------------------------------------------------------------
DECK = dict(x=(-0.15, 0.60), half_y=0.13, thick=0.04)       # the base's deck, top at z = 0
TRAY_XY = (rooms_const("WFS_ROOMS_TRAY_X_M"), rooms_const("WFS_ROOMS_TRAY_Y_M"))   # arm frame
TRAY_HALF = rooms_const("WFS_ROOMS_TRAY_HALF_M")
TRAY_TOP = rooms_const("WFS_ROOMS_TRAY_TOP_M")
FLOOR_Z = -0.50                                             # the rooms' floor
# room-local boxes (x, y, half_x, half_y, top): kitchen counter, kitchen table, store table
ROOM_BOXES = {"kitchen": [("counter", 0.40, -0.28, 0.12, 0.14, 0.12),
                          ("table", 0.40, 0.30, 0.12, 0.14, 0.12)],
              "store": [("table", 0.45, 0.30, 0.12, 0.14, 0.10)]}

# kitchen and workcell objects: shape, full size (box w,d,h | cylinder r,h), mass, colour
CLASSES = {
    "mug": ("cylinder", (0.035, 0.090), 0.30, (0.85, 0.85, 0.80, 1)),
    "jar": ("cylinder", (0.030, 0.060), 0.25, (0.30, 0.60, 0.35, 1)),
    "tea-box": ("box", (0.060, 0.040, 0.080), 0.10, (0.75, 0.30, 0.25, 1)),
}


def f(*xs):
    return " ".join(f"{x:.6g}" for x in xs)


def geom(name, kind, half, pos, rgba, mass=None, collide=True, extra=""):
    a = [f'name="{name}"', f'type="{kind}"', f'size="{f(*half)}"', f'pos="{f(*pos)}"',
         f'rgba="{f(*rgba)}"']
    if mass is not None:
        a.append(f'mass="{mass:.6g}"')
    a.append(f'friction="{FRICTION}"' if collide else 'contype="0" conaffinity="0"')
    return "<geom " + " ".join(a) + (" " + extra if extra else "") + "/>"


def static_box(body, half, pos, rgba=(0.62, 0.62, 0.60, 1)):
    return f'<body name="{body}">\n  {geom(body + "_g", "box", half, pos, rgba)}\n</body>'


def slab(x0, x1, y):
    """A counter top: the box below z = 0, like the bench of scene.py."""
    return static_box("place_bench", ((x1 - x0) / 2, y, 0.02), ((x0 + x1) / 2, 0, -0.02),
                      scene.BENCH_RGBA)


def obj_xml(name, cls, pos, yaw=0.0):
    shape, size, mass, rgba = CLASSES[cls]
    half = (size[0] / 2, size[1] / 2, size[2] / 2) if shape == "box" else (size[0], size[1] / 2)
    q = f(math.cos(yaw / 2), 0, 0, math.sin(yaw / 2))
    return (f'<body name="{name}" pos="{f(*pos)}" quat="{q}">\n  <freejoint name="{name}_free"/>\n'
            f'  {geom(name + "_g0", shape, half, (0, 0, 0), rgba, mass, extra=f'solimp="{scene.SOLIMP}"')}\n</body>')


def rest_z(top, cls):
    """Centre height of an object of this class standing on a surface at `top`."""
    shape, size, _, _ = CLASSES[cls]
    return top + (size[2] if shape == "box" else size[1]) / 2 + scene.DROP_GAP


def arm_xml(prefix, pos=(0, 0, 0), yaw=0.0):
    q = f(math.cos(yaw / 2), 0, 0, math.sin(yaw / 2))
    return (f'<body name="{prefix}mount" pos="{f(*pos)}" quat="{q}">'
            f'<attach model="arm" body="link0" prefix="{prefix}"/></body>')


def document(name, arm_file, world, contact="", actuator=""):
    w, h = cfg.get("WFS_CAM_W"), cfg.get("WFS_CAM_H")
    cx, cy, cz = scene.CAM["pos"]
    return f"""<mujoco model="{name}">
  <!-- GENERATED by host/plant/worlds.py. Do not edit; edit the generator. -->
  <compiler angle="radian" autolimits="true"/>
  <option timestep="{DT:.6g}" integrator="implicitfast" gravity="0 0 -9.81" impratio="{scene.IMPRATIO}"/>
  <statistic extent="1.5" center="0.32 0 0.4"/>
  <visual>
    <global offwidth="{w}" offheight="{h}"/>
    <headlight ambient="0.4 0.4 0.4" diffuse="0.2 0.2 0.2" specular="0 0 0"/>
  </visual>
  <asset>
    <model name="arm" file="{arm_file}"/>
  </asset>
  <worldbody>
    <light pos="0.32 0 2.5" dir="0 0 -1" directional="true" castshadow="false" diffuse="0.5 0.5 0.5" specular="0 0 0"/>
    <camera name="overhead" pos="{f(cx, cy, cz)}" xyaxes="0 -1 0 1 0 0" fovy="{scene.CAM['fovy']:g}"/>
{world}
  </worldbody>
{contact}{actuator}</mujoco>
"""



# ---- kitchen -------------------------------------------------------------------------------------

def cabinet_xml():
    """A carcass open at the front (x = 0.40, facing the arm) and a door hinged on its outer edge.
    The door is a child body with one hinge about +z: a positive angle swings the free edge toward
    the arm. The hinge is limited to 0 .. DOOR_LIMIT_RAD and has a position servo (cabinet_door_act)."""
    x0, x1, y0, y1, h, t = 0.40, 0.70, -0.47, -0.13, 0.30, 0.01
    grey = (0.80, 0.78, 0.72, 1)
    walls = [("floor", ((x1 - x0) / 2, (y1 - y0) / 2, t / 2), ((x0 + x1) / 2, (y0 + y1) / 2, t / 2)),
             ("top", ((x1 - x0) / 2, (y1 - y0) / 2, t / 2), ((x0 + x1) / 2, (y0 + y1) / 2, h - t / 2)),
             ("back", (t / 2, (y1 - y0) / 2, h / 2), (x1 - t / 2, (y0 + y1) / 2, h / 2)),
             ("left", ((x1 - x0) / 2, t / 2, h / 2), ((x0 + x1) / 2, y1 - t / 2, h / 2)),
             ("right", ((x1 - x0) / 2, t / 2, h / 2), ((x0 + x1) / 2, y0 + t / 2, h / 2))]
    g = [geom(f"place_cabinet_{n}", "box", hh, c, grey) for n, hh, c in walls]
    w = y1 - y0
    door = [geom("cabinet_door_panel", "box", (0.0075, w / 2, h / 2 - 0.002), (-0.0085, w / 2, h / 2 + 0.001),
                 (0.55, 0.40, 0.25, 1), mass=0.5),
            geom("cabinet_door_handle", "box", (0.01, 0.012, 0.035), (-0.025, w - 0.04, h / 2),
                 (0.25, 0.25, 0.27, 1), mass=0.05)]
    return (f'<body name="place_cabinet">\n  ' + "\n  ".join(g) +
            f'\n  <body name="cabinet_door" pos="{f(x0, y0, 0)}">\n'
            f'    <joint name="cabinet_door_joint" type="hinge" axis="0 0 1" range="0 {DOOR_LIMIT_RAD}" '
            f'limited="true" solreflimit="0.005 1" damping="1.5" armature="0.01"/>\n    ' + "\n    ".join(door) +
            "\n  </body>\n</body>")


def lamp_xml(x, y):
    return (f'<body name="place_lamp" pos="{f(x, y, 0)}">\n'
            f'  {geom("lamp_stand", "cylinder", (0.03, 0.12), (0, 0, 0.12), (0.2, 0.2, 0.22, 1))}\n'
            f'  {geom("lamp_shade", "sphere", (0.07,), (0, 0, 0.30), (0.9, 0.85, 0.6, 1), collide=False)}\n'
            f'  {geom("lamp_bulb", "sphere", (0.025,), (0, 0, 0.27), (0.35, 0.35, 0.30, 1), collide=False)}\n'
            f'  <light name="lamp_light" pos="0 0 0.27" dir="0 0 -1" cutoff="80" diffuse="1 0.95 0.8" '
            f'specular="0.2 0.2 0.2" active="false" castshadow="false"/>\n</body>')


def mixer_xml(x, y):
    return (f'<body name="place_mixer" pos="{f(x, y, 0)}">\n'
            f'  {geom("mixer_base", "box", (0.08, 0.08, 0.05), (0, 0, 0.05), (0.7, 0.7, 0.72, 1))}\n'
            f'  <body name="mixer_plate" pos="0 0 0.106">\n'
            f'    <joint name="mixer_spin" type="hinge" axis="0 0 1" damping="0.02" armature="0.002"/>\n'
            f'    {geom("mixer_plate_g", "cylinder", (0.06, 0.005), (0, 0, 0), (0.30, 0.30, 0.33, 1), mass=0.2)}\n'
            f'    {geom("mixer_mark", "box", (0.05, 0.004, 0.003), (0, 0, 0.007), (0.9, 0.2, 0.1, 1), collide=False)}\n'
            f'  </body>\n</body>')


def kitchen(arm_file):
    objs = [("mug", "mug", (0.30, 0.12), 0.0), ("jar", "jar", (0.30, -0.10), 0.0),
            ("tea-box", "tea-box", (0.50, 0.40), 0.4)]
    body = [slab(-0.30, 1.00, 0.60), cabinet_xml(), lamp_xml(0.20, 0.45), mixer_xml(0.75, 0.15),
            arm_xml(scene.ARM_PREFIX)]
    body += [obj_xml(n, c, (p[0], p[1], rest_z(0.0, c)), yaw) for n, c, p, yaw in objs]
    contact = (f'  <contact>\n    <exclude body1="place_bench" body2="{scene.ARM_PREFIX}link0"/>\n'
               '    <exclude body1="place_cabinet" body2="cabinet_door"/>\n  </contact>\n')
    act = (f'  <actuator>\n    <position name="cabinet_door_act" joint="cabinet_door_joint" kp="60" kv="6" '
           f'ctrlrange="0 {DOOR_LIMIT_RAD}"/>\n    <velocity name="mixer_spin_act" joint="mixer_spin" kv="0.05" '
           f'ctrlrange="-{SPIN_CMD_RAD_S * 2:g} {SPIN_CMD_RAD_S * 2:g}"/>\n  </actuator>\n')
    return document("kitchen", arm_file, geom_floor(-1.0) + "\n" + "\n".join(body), contact, act)


def geom_floor(z):
    return f'<geom name="floor" type="plane" pos="0 0 {z:g}" size="4 4 0.1" rgba="0.35 0.35 0.38 1"/>'


# ---- workcell ------------------------------------------------------------------------------------

WORKCELL = dict(shelf=(0.40, -0.28, 0.12, 0.14, 0.12), pad=(0.52, 0.04, 0.10, 0.10, 0.02),
                tote=(0.64, 0.33, 0.16), arm_b=(1.0, 0.0), jar=(0.40, -0.28))


def tote_xml(name, cx, cy, half, wall=0.005, top=0.10, floor_top=0.02):
    """A square tray: a floor to floor_top and four walls to `top`."""
    rgba = scene.PLACE_RGBA["container"]
    zc, hh = (floor_top + top) / 2, (top - floor_top) / 2
    boxes = [("floor", (half, half, floor_top / 2), (cx, cy, floor_top / 2)),
             ("xp", (wall, half + wall, hh), (cx + half + wall, cy, zc)),
             ("xm", (wall, half + wall, hh), (cx - half - wall, cy, zc)),
             ("yp", (half + wall, wall, hh), (cx, cy + half + wall, zc)),
             ("ym", (half + wall, wall, hh), (cx, cy - half - wall, zc))]
    return f'<body name="{name}">\n  ' + "\n  ".join(
        geom(f"{name}_{n}", "box", h, c, rgba) for n, h, c in boxes) + "\n</body>"


def workcell(arm_file):
    sx, sy, shx, shy, top = WORKCELL["shelf"]
    px, py, phx, phy, ptop = WORKCELL["pad"]
    tx, ty, th = WORKCELL["tote"]
    bx, by = WORKCELL["arm_b"]
    body = [slab(-0.30, 1.30, 0.60),
            static_box("place_shelf", (shx, shy, top / 2), (sx, sy, top / 2)),
            static_box("place_pad", (phx, phy, ptop / 2), (px, py, ptop / 2), (0.85, 0.65, 0.20, 1)),
            tote_xml("place_tote", tx, ty, th),
            arm_xml(scene.ARM_PREFIX), arm_xml(ARM_B_PREFIX, (bx, by, 0.0), math.pi),
            obj_xml("jar", "jar", (*WORKCELL["jar"], rest_z(top, "jar")))]
    contact = ("  <contact>\n" + "".join(
        f'    <exclude body1="place_bench" body2="{p}link0"/>\n'
        for p in (scene.ARM_PREFIX, ARM_B_PREFIX)) + "  </contact>\n")
    return document("workcell", arm_file, geom_floor(-1.0) + "\n" + "\n".join(body), contact)


# ---- rooms ---------------------------------------------------------------------------------------

def read_rooms(path=ROOMS_FILE):
    """{name: (x_m, y_m, yaw_rad)} from the rooms file, in file order. The grammar is the one of
    qnx/plan/rooms.c: `room <name> <x_m> <y_m> <yaw_deg>`, # starts a comment. Raises ValueError on a
    line that is not blank, a comment or a room line."""
    out = {}
    for n, line in enumerate(Path(path).read_text().splitlines(), 1):
        t = line.split("#")[0].split()
        if not t:
            continue
        if len(t) != 5 or t[0] != "room" or t[1] in out:
            raise ValueError(f"{path}:{n}: a room line is: room <name> <x_m> <y_m> <yaw_deg>")
        out[t[1]] = (float(t[2]), float(t[3]), math.radians(float(t[4])))
    return out


def to_world(dock, lx, ly):
    x, y, yaw = dock
    return x + lx * math.cos(yaw) - ly * math.sin(yaw), y + lx * math.sin(yaw) + ly * math.cos(yaw)


def room_blocks(rooms):
    """Tables and counters as (name, cx, cy, yaw, half_x, half_y, top), world frame."""
    out = []
    for room, boxes in ROOM_BOXES.items():
        for name, lx, ly, hx, hy, top in boxes:
            cx, cy = to_world(rooms[room], lx, ly)
            out.append((f"{room}_{name}", cx, cy, rooms[room][2], hx, hy, top))
    return out


def base_xml():
    """The planar base: slide x, slide y, hinge yaw, each with a position servo; a deck whose top is
    the arm's base plane, a tray in front of the arm, a column to the floor (visual only), and the
    arm. Servo gains are stiff: the base follows its target with a small lag."""
    x0, x1 = DECK["x"]
    th = DECK["thick"]
    tx, ty = TRAY_XY
    return ('<body name="base" pos="0 0 0">\n'
            '  <joint name="base_x" type="slide" axis="1 0 0" damping="5"/>\n'
            '  <joint name="base_y" type="slide" axis="0 1 0" damping="5"/>\n'
            '  <joint name="base_yaw" type="hinge" axis="0 0 1" damping="5"/>\n'
            f'  {geom("base_deck", "box", ((x1 - x0) / 2, DECK["half_y"], th / 2), ((x0 + x1) / 2, 0, -th / 2), (0.30, 0.32, 0.36, 1), mass=15)}\n'
            f'  {geom("base_tray", "box", (TRAY_HALF, TRAY_HALF, TRAY_TOP / 2), (tx, ty, TRAY_TOP / 2), (0.85, 0.65, 0.20, 1), mass=0.5)}\n'
            f'  {geom("base_column", "cylinder", (0.07, (FLOOR_Z * -1 - th) / 2), (0, 0, (FLOOR_Z - th) / 2), (0.25, 0.26, 0.30, 1), collide=False)}\n'
            f'  {arm_xml(scene.ARM_PREFIX)}\n</body>')


def rooms(arm_file):
    docks = read_rooms()
    if docks["kitchen"] != (0.0, 0.0, 0.0):
        # the base starts where its joints read zero, so the first room's dock must be the origin
        raise ValueError("data/rooms.site: the room `kitchen` must be at 0 0 0")
    body = [base_xml()]
    for name, cx, cy, yaw, hx, hy, top in room_blocks(docks):
        h = (top - FLOOR_Z) / 2
        body.append(f'<body name="place_{name}" pos="{f(cx, cy, FLOOR_Z + h)}" quat="{f(math.cos(yaw / 2), 0, 0, math.sin(yaw / 2))}">\n'
                    f'  {geom("place_" + name + "_g", "box", (hx, hy, h), (0, 0, 0), scene.PLACE_RGBA["surface"])}\n</body>')
    k = docks["kitchen"]
    cx, cy = to_world(k, *ROOM_BOXES["kitchen"][0][1:3])
    body.append(obj_xml("jar", "jar", (cx, cy, rest_z(ROOM_BOXES["kitchen"][0][5], "jar")), k[2]))
    contact = (f'  <contact>\n    <exclude body1="base" body2="{scene.ARM_PREFIX}link0"/>\n  </contact>\n')
    act = ('  <actuator>\n'
           '    <position name="base_x_act" joint="base_x" kp="200000" kv="6000" ctrlrange="-60 60"/>\n'
           '    <position name="base_y_act" joint="base_y" kp="200000" kv="6000" ctrlrange="-60 60"/>\n'
           '    <position name="base_yaw_act" joint="base_yaw" kp="20000" kv="400" ctrlrange="-7 7"/>\n'
           '  </actuator>\n')
    return document("rooms", arm_file, geom_floor(FLOOR_Z - 0.001) + "\n" + "\n".join(body), contact, act)


# ---- files ---------------------------------------------------------------------------------------

WORLDS = {"kitchen": kitchen, "workcell": workcell, "rooms": rooms}


def out_path(name):
    return cfg.REPO / "data" / f"{name}_scene.xml"


def text_of(name):
    return WORLDS[name](scene.arm_ref(out_path(name).parent))


def main(argv):
    check = "--check" in argv
    bad = 0
    for name in WORLDS:
        text, path = text_of(name), out_path(name)
        if check:
            same = path.is_file() and path.read_text().replace("\r\n", "\n") == text
            print(f"{path.name}: {'current' if same else 'STALE'}")
            bad += not same
        else:
            path.write_text(text, newline="\n")
            print(f"wrote {path.name} ({len(text)} bytes)")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
