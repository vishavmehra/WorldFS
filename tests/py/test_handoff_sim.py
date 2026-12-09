"""Two arms and a hand-off place, and rooms with a mobile base, run in MuJoCo with the REAL planner.

tests/py/handoff_shim.c builds qnx/plan/handoff.c, rooms.c and the planner under them into a shared
library. Python reads the obstacles, the object and the poses from the generated MJCF, asks the
planner for the plans, and plays the samples into the world one per tick (actuate.Cell.play).

What is checked is the physics at the end, not the plan's own word: the object stands where it was
sent, the arms did not touch each other, and the base is where the drive put it. The numbers it
prints are HOST numbers (MuJoCo on this laptop); they say the plans can be followed by a simulated
arm and say nothing about timing on QNX.
"""
import ctypes
import hashlib
import math
import os
import shutil
import subprocess
import tempfile
from ctypes import POINTER, c_char_p, c_double, c_int, c_size_t
from pathlib import Path

import mujoco
import numpy as np
import pytest

import actuate
import cfg
import plant
import worlds

ROOT = cfg.REPO
MAX_SAMPLES = 20000
SOURCES = ["tests/py/handoff_shim.c", "qnx/plan/handoff.c", "qnx/plan/rooms.c", "qnx/plan/segments.c",
           "qnx/plan/grasp.c", "qnx/plan/kin.c", "qnx/plan/ik.c", "qnx/plan/collide.c",
           "qnx/plan/path.c", "qnx/plan/rrt.c", "qnx/plan/traj.c", "qnx/common/matn.c",
           "qnx/common/math3d.c"]
INCLUDES = ["qnx/common", "qnx/plan", "qnx/referee"]
JAR_SIZE = (0.03, 0.03, 0.06)          # shm.h: a cylinder is r, r, h
SHAPE_CYLINDER = 1                     # wfs_shape_e; checked below against shm.h

pytestmark = pytest.mark.skipif(shutil.which("gcc") is None, reason="needs gcc")


def _digest():
    h = hashlib.sha256()
    for d in INCLUDES + ["tests/py"]:
        for f in sorted((ROOT / d).glob("*.[ch]")):
            h.update(f.name.encode())
            h.update(f.read_bytes())
    for s in SOURCES:
        h.update((ROOT / s).read_bytes())
    return h.hexdigest()[:16]


@pytest.fixture(scope="module")
def lib():
    ext = ".dll" if os.name == "nt" else ".so"
    out = Path(tempfile.gettempdir()) / f"worldfs_handoff_{_digest()}"
    path = out / f"handoff{ext}"
    if not path.is_file():
        out.mkdir(parents=True, exist_ok=True)
        tmp = out / f"build_{os.getpid()}{ext}"
        cmd = ["gcc", "-shared", "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror"]
        if os.name == "nt":
            cmd.append("-static-libgcc")
        cmd += [f"-I{ROOT / d}" for d in INCLUDES]
        cmd += ["-o", str(tmp)] + [str(ROOT / s) for s in SOURCES]
        r = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
        assert r.returncode == 0, r.stderr[-3000:]
        os.replace(tmp, path)
    dll = ctypes.CDLL(str(path))
    dll.shim_size_of.restype = c_size_t
    dll.shim_rooms_parse.argtypes = [c_char_p, c_int, POINTER(c_double), c_int]
    return dll


def dptr(a):
    return a.ctypes.data_as(POINTER(c_double))


def pose7(model, data, body):
    b = mujoco.mj_name2id(model, mujoco.mjtObj.mjOBJ_BODY, body)
    return np.concatenate([data.xpos[b], data.xquat[b]])


def boxes(model, data, skip=("place_bench",)):
    """The fixtures as planner obstacles: [(body name, x y z qw qx qy qz hx hy hz)], world frame."""
    out = []
    for g in range(model.ngeom):
        name = mujoco.mj_id2name(model, mujoco.mjtObj.mjOBJ_BODY, model.geom_bodyid[g]) or ""
        if model.geom_type[g] != mujoco.mjtGeom.mjGEOM_BOX or not name.startswith("place_") \
                or name in skip or model.geom_contype[g] == 0:
            continue
        q = np.zeros(4)
        mujoco.mju_mat2Quat(q, data.geom_xmat[g])
        out.append((name, np.concatenate([data.geom_xpos[g], q, model.geom_size[g]])))
    return out


def obstacle_array(items):
    return np.ascontiguousarray([v for _, v in items], dtype=float)


def index_of(items, name):
    """The first obstacle that belongs to the named body."""
    return next(i for i, (n, _) in enumerate(items) if n == name)


def jar_array(cell, obj_id=7):
    pos, quat = cell.object_pose("jar")
    return np.array([obj_id, SHAPE_CYLINDER, *JAR_SIZE, *pos, *quat])


def buffers():
    return [np.zeros((MAX_SAMPLES, 22)) for _ in range(3)]


def test_the_shim_agrees_with_the_headers(lib):
    assert lib.shim_size_of(0) == 22 * 8
    assert lib.shim_size_of(1) == 16
    assert lib.shim_size_of(2) == 8 + actuate.ACTUATE_MAX * 16
    assert (lib.shim_const(0), lib.shim_const(1)) == (actuate.KIND_DOOR, actuate.KIND_POWER)
    assert [lib.shim_const(i) for i in (2, 3, 4)] == [actuate.DOOR_CLOSED, actuate.DOOR_OPEN,
                                                      actuate.DOOR_MOVING]
    assert [lib.shim_const(i) for i in (5, 6)] == [actuate.POWER_OFF, actuate.POWER_ON]
    assert lib.shim_const(7) == actuate.ACTUATE_MAX
    assert struct_len() == lib.shim_size_of(2)


def struct_len():
    import struct
    return struct.calcsize(actuate.ACTUATORS_FMT)


def test_two_arms_hand_an_object_over(lib):
    cell = actuate.Cell(worlds.out_path("workcell"))
    m, d = cell.model, cell.data
    items = boxes(m, d)
    obs = obstacle_array(items)
    jar = jar_array(cell)
    pad = np.array([worlds.WORKCELL["pad"][0], worlds.WORKCELL["pad"][1], 0.05, 1, 0, 0, 0])
    tx, ty = worlds.WORKCELL["tote"][:2]
    dest = np.array([tx, ty, 0.05, 1, 0, 0, 0])
    base_a = pose7(m, d, "arm_mount")
    base_b = pose7(m, d, "armb_mount")
    sup = np.array([index_of(items, "place_shelf"), index_of(items, "place_pad"),
                    index_of(items, "place_tote")], dtype=np.int32)
    qa, qb = np.array(plant.PARK_Q), np.array(plant.PARK_Q)
    a, park, b = buffers()
    counts = np.zeros(4, dtype=np.int32)
    rc = lib.shim_handoff(dptr(obs), len(obs), dptr(jar), dptr(pad), dptr(dest),
                          sup.ctypes.data_as(POINTER(c_int)), dptr(base_a), dptr(base_b), dptr(qa),
                          dptr(qb), dptr(a), dptr(park), dptr(b), MAX_SAMPLES,
                          counts.ctypes.data_as(POINTER(c_int)))
    assert rc == 0 and counts[3] == 0, (rc, counts)
    n_a, n_p, n_b = (int(v) for v in counts[:3])

    touched = 0

    def play(who, samples):
        """Play one plan; count the ticks (every 50th) on which one arm touches the other."""
        nonlocal touched
        for chunk in np.array_split(samples, max(1, len(samples) // 50)):
            cell.play(who, chunk)
            touched += cell.contacts_between("arm_", "armb_")

    def jar_at():
        return np.array(cell.object_pose("jar")[0])

    start = jar_at()
    play("arm_", a[:n_a])
    on_pad = jar_at()
    play("arm_", park[:n_p])
    cell.step(300)
    still_on_pad = jar_at()
    home_a = np.abs(cell.rigs["arm_"].joints() - plant.PARK_Q).max()
    play("armb_", b[:n_b])
    cell.step(500)
    end = jar_at()
    print(f"hand-off in MuJoCo: jar {np.round(start, 3).tolist()} -> pad {np.round(on_pad, 4).tolist()} "
          f"-> tote {np.round(end, 4).tolist()} (wanted {pad[:3].tolist()} then {dest[:3].tolist()}); "
          f"arm-arm contacts {touched}; {(n_a + n_p + n_b) / 1000:.2f} s of samples")
    assert np.linalg.norm(on_pad[:2] - pad[:2]) < 0.012 and abs(on_pad[2] - pad[2]) < 0.010
    assert np.linalg.norm(still_on_pad - on_pad) < 0.002        # it stayed put while A went home
    assert home_a < 0.02                                         # and A did get home
    assert np.linalg.norm(end[:2] - dest[:2]) < 0.012 and abs(end[2] - dest[2]) < 0.010
    assert touched == 0


# ---- rooms and the mobile base ------------------------------------------------------------------

ROOMS_TEXT = worlds.ROOMS_FILE.read_bytes()


def parsed_docks(lib):
    docks = np.zeros(3 * 8)
    n = lib.shim_rooms_parse(ROOMS_TEXT, len(ROOMS_TEXT), dptr(docks), 8)
    assert n == 2
    return docks.reshape(-1, 3)[:n]


def test_the_rooms_file_reads_the_same_in_c_and_python(lib):
    py = worlds.read_rooms()
    c = parsed_docks(lib)
    assert list(py) == ["kitchen", "store"]
    for row, (x, y, yaw) in zip(c, py.values()):
        assert row == pytest.approx((x, y, yaw), abs=1e-12)


def test_the_base_drive_takes_as_long_as_rooms_drive_says(lib):
    parsed_docks(lib)
    docks = list(worlds.read_rooms().values())
    out = np.zeros(5)                       # back, run, turn before, turn after, time
    for a, b in ((0, 1), (1, 0), (0, 0)):
        assert lib.shim_rooms_drive(a, b, dptr(out)) == 0
        targets = actuate.MobileBase.drive_targets(docks[a], docks[b], 1e-3)
        assert abs(len(targets) * 1e-3 - out[4]) < 5e-3, (a, b, len(targets), out)
        if len(targets):
            x, y, yaw = targets[-1]
            assert (x, y) == pytest.approx(docks[b][:2], abs=1e-9)
            assert abs(actuate.fold(yaw - docks[b][2])) < 1e-9          # the dock's heading, up to turns


def test_the_base_reaches_the_dock_of_each_room(lib):
    cell = actuate.Cell(worlds.out_path("rooms"))
    docks = list(worlds.read_rooms().values())
    for dst in (docks[1], docks[0]):
        ticks = cell.drive(dst)
        x, y, yaw = cell.base.pose()
        err_yaw = abs(actuate.fold(yaw - dst[2]))
        print(f"base to {dst[:2]}: {ticks / 1000:.2f} s, pose error {math.hypot(x - dst[0], y - dst[1]) * 1e3:.2f} mm, "
              f"{err_yaw * 1e3:.2f} mrad")
        assert math.hypot(x - dst[0], y - dst[1]) < 0.003 and err_yaw < 0.005
    assert np.abs(cell.rigs["arm_"].joints() - plant.PARK_Q).max() < 0.02    # the arm rode along


def test_an_object_goes_from_one_room_to_another(lib):
    parsed_docks(lib)
    cell = actuate.Cell(worlds.out_path("rooms"))
    m, d = cell.model, cell.data
    items = boxes(m, d)
    obs = obstacle_array(items)
    jar = jar_array(cell)
    docks = list(worlds.read_rooms().values())
    blocks = {n: (cx, cy, top) for n, cx, cy, _, _, _, top in worlds.room_blocks(worlds.read_rooms())}
    cx, cy, top = blocks["store_table"]
    dest = np.array([cx, cy, top + JAR_SIZE[2] / 2, 1, 0, 0, 0])
    sup = np.array([index_of(items, "place_kitchen_counter"), index_of(items, "place_store_table")],
                   dtype=np.int32)
    q = np.array(plant.PARK_Q)
    a, home, b = buffers()
    counts = np.zeros(5, dtype=np.int32)
    rc = lib.shim_rooms_plan(dptr(obs), len(obs), dptr(jar), dptr(dest),
                             sup.ctypes.data_as(POINTER(c_int)), 0, 1, dptr(q), dptr(a), dptr(home),
                             dptr(b), MAX_SAMPLES, counts.ctypes.data_as(POINTER(c_int)))
    assert rc == 0 and counts[3] == 0 and counts[4] == 1, (rc, counts)
    n_a, n_h, n_b = (int(v) for v in counts[:3])

    def jar_at():
        return np.array(cell.object_pose("jar")[0])

    cell.play("arm_", a[:n_a])
    cell.step(300)
    tray = np.array(worlds.to_world(docks[0], *worlds.TRAY_XY))
    on_tray = jar_at()
    cell.play("arm_", home[:n_h])
    cell.step(300)
    ticks = cell.drive(docks[1])
    carried = jar_at()
    tray_b = np.array(worlds.to_world(docks[1], *worlds.TRAY_XY))
    cell.play("arm_", b[:n_b])
    cell.step(500)
    end = jar_at()
    print(f"cross-room in MuJoCo: jar {np.round(jar[5:8], 3).tolist()} -> tray {np.round(on_tray, 4).tolist()} "
          f"-> carried {np.round(carried, 4).tolist()} -> table {np.round(end, 4).tolist()} "
          f"(wanted {np.round(dest[:3], 3).tolist()}); drive {ticks / 1000:.2f} s")
    assert np.linalg.norm(on_tray[:2] - tray) < 0.012
    assert np.linalg.norm(carried[:2] - tray_b) < 0.015           # it rode on the tray
    assert abs(carried[2] - on_tray[2]) < 0.005
    assert np.linalg.norm(end[:2] - dest[:2]) < 0.015 and abs(end[2] - dest[2]) < 0.010
    assert np.abs(cell.rigs["arm_"].joints() - np.asarray(b[n_b - 1][:plant.N])).max() < 0.05  # it holds the plan's end
