"""wfs-eyes' hand detector (qnx/eyes/hand.c) on rendered depth of the plant, with and without a
person's forearm in the work area. The detector is the real C code, built into a shared library by
tests/py/hand_shim.c; the arm it leaves out is the real capsule table of frame.c.

The sweep is one continuous run, as the detector is used: it learns the empty bench, then sees
things that are not a person (a part and a tote-sized box nobody has named, the arm in sixteen poses
and moving between them, with and without a part in its gripper), then a forearm and a torso come in
and leave again. Every frame is one trial and falls in one category. The counts per category are
printed (pytest -s) and held to: every person frame is a hit, no other frame is an alarm.
The detector is told nothing about objects, named or not: it only ever sees depth and the arm's
joint angles. Numbers are from the host's software renderer, not from QNX."""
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
YAML = cfg.REPO / "tests" / "scenes" / "warehouse.yaml"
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
    <body name="torso" mocap="true" pos="0 0 -5">
      <geom type="box" size="0.20 0.12 0.40" contype="0" conaffinity="0" rgba="0.2 0.3 0.7 1"/>
    </body>
    <body name="unnamed_box" mocap="true" pos="0 0 -5">
      <geom type="box" size="0.17 0.12 0.06" contype="0" conaffinity="0" rgba="0.6 0.6 0.2 1"/>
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
    """Renders the plant and feeds the detector; keeps the counts per category."""

    def __init__(self, lib, p, cam):
        self.lib, self.p, self.cam = lib, p, cam
        self.n = {}                       # category -> [frames judged a hand, frames judged]
        self.warm = 0
        self.log = []
        self.hand_body = mujoco.mj_name2id(p.model, mujoco.mjtObj.mjOBJ_BODY, "arm_hand")
        lib.hand_shim_reset()

    def put_arm(self, q):
        self.p.data.qpos[self.p.qadr] = q
        mujoco.mj_forward(self.p.model, self.p.data)

    def tip(self):
        """Where a part held between the fingers sits: 10 cm along the hand's z axis."""
        d = self.p.data
        return d.xpos[self.hand_body] + 0.10 * d.xmat[self.hand_body].reshape(3, 3)[:, 2]

    def put_mocap(self, i, pos, yaw=0.0):
        self.p.data.mocap_pos[i] = pos if pos is not None else (0, 0, -5)
        self.p.data.mocap_quat[i] = _quat_yaw(yaw)

    def put_person(self, fist=None, yaw=0.0):
        if fist is None:
            self.put_mocap(0, None)
            return
        tail = np.array(fist) - 0.62 * np.array([np.cos(yaw), np.sin(yaw), 0.0])
        self.put_mocap(0, tail, yaw)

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

    def trial(self, cat, label, q, person):
        """q is the arm pose the detector is told; the scene was rendered at whatever put_arm set."""
        r, (fg, blobs, px) = self.look(np.ascontiguousarray(q, dtype=np.float64))
        if r < 0:
            self.warm += 1
            return
        c = self.n.setdefault(cat, [0, 0])
        c[0] += r == 1
        c[1] += 1
        if (r == 1) != person:
            self.log.append(f"{cat}: {label}: verdict {r}, fg {fg}, blobs {blobs}, px {px}")


LAG = 0.04   # radians: what the arm moves in about 40 ms at 1 rad/s, the age of the pose it reports


def _lagged(q, q_prev):
    """The pose the detector would be told if the joint angles are LAG old: each joint pulled back
    toward where it was, by at most LAG."""
    return q + np.clip(q_prev - q, -LAG, LAG)


def test_hit_and_false_alarm_counts(lib, world):
    p, cam = world
    rig = Rig(lib, p, cam)
    poses = _arm_poses(p)
    gear = p.objects["gear.2"]
    home_gear = p.data.qpos[gear:gear + 3].copy()
    under = np.array([0.0, 0.0, -5.0])

    # 1. no person, nothing unnamed: the empty bench with the arm everywhere it goes. The first
    #    frames only learn. The shelf part is not on the bench yet.
    p.data.qpos[gear:gear + 3] = under
    for i, q in enumerate([poses[0]] * 3 + poses):
        rig.put_arm(q)
        rig.trial("no person, bench at rest", f"arm pose {i}", q, False)
    # 2. something nobody has named appears: the shelf part (it was not there at learning), the
    #    part moved along the shelf, a tote-sized box on the bench.
    p.data.qpos[gear:gear + 3] = home_gear
    for i in (0, 3, 7, 10):
        rig.put_arm(poses[i])
        rig.trial("unnamed part appears on the shelf", f"arm pose {i}", poses[i], False)
    p.data.qpos[gear:gear + 3] = home_gear + (0.0, 0.10, 0.0)
    for i in (0, 3, 7):
        rig.put_arm(poses[i])
        rig.trial("unnamed part moved on the shelf", f"arm pose {i}", poses[i], False)
    p.data.qpos[gear:gear + 3] = home_gear
    rig.put_mocap(2, (0.30, -0.10, 0.06))
    for i in (0, 3, 7, 10):
        rig.put_arm(poses[i])
        rig.trial("unnamed tote-sized box on the bench", f"arm pose {i}", poses[i], False)
    rig.put_mocap(2, None)
    # 3. the arm carries the part between its poses: the pose the detector is told is exact, then
    #    LAG old. The part rides at the fingertips.
    for a, b in zip(poses, poses[1:]):
        for t in (0.25, 0.5, 0.75, 1.0):
            q, q_prev = a + t * (b - a), a + max(t - 0.25, 0.0) * (b - a)
            rig.put_arm(q)
            p.data.qpos[gear:gear + 3] = rig.tip()
            mujoco.mj_forward(p.model, p.data)
            rig.trial("arm moving, part in the gripper, pose exact", f"t {t}", q, False)
            rig.trial("arm moving, part in the gripper, pose 40 ms old", f"t {t}",
                      _lagged(q, q_prev), False)
    p.data.qpos[gear:gear + 3] = home_gear
    # 4. a person: a forearm comes in from each side at four arm poses, a torso leans over the
    #    bench edge at four more; each leaves again and the frame after it is a no-person trial.
    for name, fist, yaw in HANDS:
        for i in (0, 2, 6, 10):
            rig.put_arm(poses[i])
            rig.put_person(fist, yaw)
            rig.trial("forearm in the work area", f"{name}, arm pose {i}", poses[i], True)
            rig.put_person(None)
            rig.trial("no person, bench at rest", f"forearm {name} gone, arm pose {i}", poses[i],
                      False)
    for i in (0, 2, 6, 10):
        rig.put_arm(poses[i])
        rig.put_mocap(1, (0.35, -0.72, 0.40))
        rig.trial("torso in the work area", f"arm pose {i}", poses[i], True)
        rig.put_mocap(1, None)
        rig.trial("no person, bench at rest", f"torso gone, arm pose {i}", poses[i], False)

    print("\nhand presence on host renders (software renderer, not QNX), frames judged a hand / "
          f"frames, {rig.warm} frames only learned the background:")
    for cat, (k, n) in rig.n.items():
        print(f"   {cat}: {k}/{n}")
    for line in rig.log:
        print("  ", line)
    for cat, (k, n) in rig.n.items():
        if "in the work area" in cat:
            assert k == n, "\n".join(rig.log)
        else:
            assert k == 0, "\n".join(rig.log)
    assert rig.n["forearm in the work area"][1] == 16 and rig.n["torso in the work area"][1] == 4
