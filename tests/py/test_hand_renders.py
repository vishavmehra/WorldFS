"""wfs-eyes' hand detector (qnx/eyes/hand.c) on rendered depth of the plant, with and without a
person's forearm in the work area. The detector is the real C code, built into a shared library by
tests/py/hand_shim.c; the arm it leaves out is the real capsule table of frame.c.

The sweep is one continuous run, as the detector is used: it learns the empty bench, then sees the
arm in many poses and objects put down and carried (none of which is a hand), then a forearm comes
in from each side at four arm poses and leaves again. Every frame is one trial. The counts are
printed (pytest -s) and held to: every forearm frame is a hit, no other frame is an alarm.
Numbers are from the host's software renderer, not from QNX."""
import ctypes
import hashlib
import os
import shutil
import subprocess
import tempfile
from ctypes import POINTER, c_double, c_uint16, c_uint32
from pathlib import Path

import mujoco
import numpy as np
import pytest

import camera
import cfg
import plant
import scene

ROOT = Path(__file__).resolve().parents[2]
YAML = cfg.REPO / "tests" / "scenes" / "demo.yaml"
SOURCES = ["tests/py/hand_shim.c", "qnx/eyes/hand.c", "qnx/eyes/armmask.c", "qnx/eyes/frame.c",
           "qnx/eyes/backproject.c", "qnx/eyes/plane.c", "qnx/eyes/cluster.c", "qnx/eyes/fit.c",
           "qnx/eyes/color.c", "qnx/eyes/crop.c", "qnx/plan/kin.c"]
INCLUDES = ["qnx/common", "qnx/eyes", "qnx/plan", "qnx/scene"]

pytestmark = pytest.mark.skipif(shutil.which("gcc") is None, reason="needs gcc")

# A person: a forearm (capsule, 60 cm) ending in a fist, on a mocap body that sits under the floor
# until a case moves it. No collisions: it is only for the camera to see.
PERSON = """    <body name="person" mocap="true" pos="0 0 -5">
      <geom type="capsule" fromto="0 0 0 0.6 0 0" size="0.04" contype="0" conaffinity="0"
            rgba="0.8 0.6 0.5 1"/>
      <geom type="sphere" pos="0.62 0 0" size="0.05" contype="0" conaffinity="0"
            rgba="0.8 0.6 0.5 1"/>
    </body>
  </worldbody>"""

# (name, fist position, direction the forearm points in: yaw about z, radians). The forearm starts
# 62 cm behind the fist, outside the bench, and reaches in. (Not from straight behind the arm: at
# its park pose the arm stands over the bench's near edge and hides what is behind it.)
HANDS = [("from the near left corner", (0.12, 0.45, 0.18), -np.pi / 4),
         ("from the left side", (0.40, 0.25, 0.15), -np.pi / 2),
         ("from the far side", (0.55, -0.20, 0.30), np.pi),
         ("low from the right", (0.20, -0.45, 0.08), np.pi / 2)]


def _digest():
    h = hashlib.sha256()
    for d in INCLUDES:
        for f in sorted((ROOT / d).glob("*.[ch]")):
            h.update(f.name.encode())
            h.update(f.read_bytes())
    for s in SOURCES:
        h.update((ROOT / s).read_bytes())
    return h.hexdigest()[:16]


@pytest.fixture(scope="module")
def lib():
    ext = ".dll" if os.name == "nt" else ".so"
    out = Path(tempfile.gettempdir()) / f"worldfs_hand_{_digest()}"
    path = out / f"hand{ext}"
    if not path.is_file():
        out.mkdir(parents=True, exist_ok=True)
        tmp = out / f"build_{os.getpid()}{ext}"
        cmd = ["gcc", "-shared", "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror"]
        if os.name == "nt":
            cmd.append("-static-libgcc")
        cmd += [f"-I{ROOT / d}" for d in INCLUDES] + ["-I" + str(ROOT / "tests/unit")]
        cmd += ["-o", str(tmp)] + [str(ROOT / s) for s in SOURCES] + ["-lm"]
        r = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
        assert r.returncode == 0, r.stderr[-3000:]
        os.replace(tmp, path)
    dll = ctypes.CDLL(str(path))
    dll.hand_shim_observe.restype = ctypes.c_int
    dll.hand_shim_observe.argtypes = [POINTER(c_uint16), POINTER(c_double), POINTER(c_double),
                                      POINTER(c_double), POINTER(c_uint32)]
    return dll


@pytest.fixture(scope="module")
def world(tmp_path_factory):
    spec = scene.load_yaml(YAML)
    spec.pop("look", None)
    xml = scene.build_mjcf(spec, "ARM", name="hand_primitives").replace("  </worldbody>", PERSON, 1)
    path = tmp_path_factory.mktemp("hand") / "hand_primitives.xml"
    path.write_text(xml, newline="\n")
    p = plant.Plant(path)
    return p, camera.Camera(p.model)


def _quat_yaw(a):
    return (np.cos(a / 2), 0.0, 0.0, np.sin(a / 2))


def _arm_poses(p):
    """The park pose and fifteen more: the base turned, the shoulder and elbow reaching or raised."""
    lo, hi = p.model.jnt_range[:, 0], p.model.jnt_range[:, 1]
    jid = [mujoco.mj_name2id(p.model, mujoco.mjtObj.mjOBJ_JOINT, f"{scene.ARM_PREFIX}joint{i + 1}")
           for i in range(plant.N)]
    out = [np.array(plant.HOME_Q, dtype=float)]
    for j1 in (-1.3, -0.65, 0.0, 0.65, 1.3):
        for dq2, dq4 in ((0.0, 0.0), (0.5, 0.6), (-0.3, -0.5)):
            q = np.array(plant.HOME_Q, dtype=float)
            q[0], q[1], q[3] = j1, q[1] + dq2, q[3] + dq4
            out.append(np.clip(q, lo[jid], hi[jid]))
    return out


class Rig:
    """Renders the plant and feeds the detector; keeps the counts."""

    def __init__(self, lib, p, cam):
        self.lib, self.p, self.cam = lib, p, cam
        self.hits = self.misses = self.alarms = self.quiet = self.warm = 0
        self.log = []
        lib.hand_shim_reset()

    def put_arm(self, q):
        self.p.data.qpos[self.p.qadr] = q
        mujoco.mj_forward(self.p.model, self.p.data)

    def put_person(self, fist=None, yaw=0.0):
        d = self.p.data
        if fist is None:
            d.mocap_pos[0] = (0, 0, -5)
            return
        q = _quat_yaw(yaw)
        tail = np.array(fist) - 0.62 * np.array([np.cos(yaw), np.sin(yaw), 0.0])
        d.mocap_pos[0], d.mocap_quat[0] = tail, q

    def look(self, q):
        _, depth_mm, (pos, quat) = self.cam.render(self.p.data)
        depth = np.ascontiguousarray(depth_mm, dtype=np.uint16)
        k = np.array(self.cam.intrinsics, dtype=np.float64)
        pose = np.array([*pos, *quat], dtype=np.float64)
        out = (c_uint32 * 3)()
        r = self.lib.hand_shim_observe(depth.ctypes.data_as(POINTER(c_uint16)),
                                       k.ctypes.data_as(POINTER(c_double)),
                                       pose.ctypes.data_as(POINTER(c_double)),
                                       q.ctypes.data_as(POINTER(c_double)), out)
        return r, tuple(out)

    def trial(self, label, q, hand):
        r, (fg, blobs, px) = self.look(np.ascontiguousarray(q, dtype=np.float64))
        if r < 0:
            self.warm += 1
            return
        if hand:
            self.hits, self.misses = self.hits + (r == 1), self.misses + (r != 1)
        else:
            self.alarms, self.quiet = self.alarms + (r == 1), self.quiet + (r != 1)
        if (r == 1) != hand:
            self.log.append(f"{label}: verdict {r}, fg {fg}, blobs {blobs}, px {px}")


def test_forearm_hit_and_false_alarm_counts(lib, world):
    p, cam = world
    rig = Rig(lib, p, cam)
    poses = _arm_poses(p)
    gear = p.objects["gear.2"]
    home_gear = p.data.qpos[gear:gear + 3].copy()

    # 1. the empty bench and the arm everywhere it goes (the first frames only learn)
    rig.put_person(None)
    for i, q in enumerate([poses[0]] * 3 + poses):
        rig.put_arm(q)
        rig.trial(f"empty bench, arm pose {i}", q, False)
    # 2. things put down and carried: a part moved across the shelf, one lifted into the air
    for label, pos in (("part moved on the shelf", home_gear + (0.0, 0.10, 0.0)),
                       ("part carried 30 cm up", np.array([0.30, 0.20, 0.35]))):
        p.data.qpos[gear:gear + 3] = pos
        for i in (0, 3, 7):
            rig.put_arm(poses[i])
            rig.trial(f"{label}, arm pose {i}", poses[i], False)
    p.data.qpos[gear:gear + 3] = home_gear
    # 3. a forearm comes in at each of four arm poses, then leaves
    for name, fist, yaw in HANDS:
        for i in (0, 2, 6, 10):
            rig.put_arm(poses[i])
            rig.put_person(fist, yaw)
            rig.trial(f"forearm {name}, arm pose {i}", poses[i], True)
            rig.put_person(None)
            rig.trial(f"forearm {name} gone, arm pose {i}", poses[i], False)

    n_hand, n_other = rig.hits + rig.misses, rig.alarms + rig.quiet
    print(f"\nhand presence on host renders (software renderer, not QNX): "
          f"{rig.hits}/{n_hand} forearm frames detected, {rig.alarms}/{n_other} other frames "
          f"alarmed, {rig.warm} frames only learned the background")
    for line in rig.log:
        print("  ", line)
    assert n_hand == 16 and n_other > 30
    assert rig.misses == 0 and rig.alarms == 0, "\n".join(rig.log)
