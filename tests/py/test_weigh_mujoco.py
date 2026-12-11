"""Weigh by lifting (P1-10), against MuJoCo.

qnx/plan/weigh.c turns joint torques into a payload mass using the C gravity model in kin.c. This
file checks that model and the estimator against the simulator's own dynamics, which share no
code with it: the plant holds the arm still at a pose, a payload is added to the hand body in
MuJoCo (its mass and centre of mass, so MuJoCo works out every link's gravity torque itself), and
the torques the plant reports are fed to weigh_estimate(), built here from the repository's own
sources. HOST numbers only (MuJoCo on this laptop); they say nothing about QNX.

What is simulated and what is not: the payload is a point mass at the tool point added to the
hand body, not a grasped object with contact forces; joint friction is not modelled by the plant.
"""
import ctypes
import os
import shutil
import subprocess
import tempfile
from ctypes import POINTER, Structure, byref, c_double, c_int, c_size_t
from pathlib import Path

import mujoco
import numpy as np
import pytest

import bridges
import cfg
import plant as plant_mod
import scene

ROOT = cfg.REPO
XML = ROOT / "data" / "warehouse_scene.xml"
NJ = 7
SOURCES = ["qnx/plan/weigh.c", "qnx/plan/kin.c", "qnx/common/math3d.c"]
INCLUDES = ["qnx/common", "qnx/plan"]
QD_STILL = 0.02   # WFS_WEIGH_QD_MAX_RAD_S, repeated below from the header and checked against it

pytestmark = pytest.mark.skipif(shutil.which("gcc") is None, reason="needs gcc")


class Sample(Structure):
    _fields_ = [("q", c_double * NJ), ("qd", c_double * NJ), ("tau", c_double * NJ)]


class Result(Structure):
    _fields_ = [("status", c_int), ("mass_kg", c_double), ("raw_kg", c_double),
                ("sigma_kg", c_double), ("rms_nm", c_double), ("n_used", c_int),
                ("n_skipped", c_int)]


@pytest.fixture(scope="module")
def lib(tmp_path_factory):
    ext = ".dll" if os.name == "nt" else ".so"
    out = tmp_path_factory.mktemp("weigh") / f"weigh{ext}"
    cmd = ["gcc", "-shared", "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror"]
    if os.name == "nt":
        cmd.append("-static-libgcc")
    cmd += [f"-I{ROOT / d}" for d in INCLUDES] + ["-o", str(out)] + [str(ROOT / s) for s in SOURCES]
    r = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
    assert r.returncode == 0, r.stderr[-3000:]
    dll = ctypes.CDLL(str(out))
    dll.weigh_estimate.argtypes = [POINTER(Sample), c_size_t, POINTER(c_double), POINTER(Result)]
    dll.weigh_estimate.restype = c_int
    dll.kin_compute_tool.argtypes = [POINTER(c_double * NJ), POINTER(c_double * 7)]
    return dll


def weigh(lib, samples):
    arr = (Sample * len(samples))()
    for i, (q, qd, tau) in enumerate(samples):
        arr[i].q[:] = q
        arr[i].qd[:] = qd
        arr[i].tau[:] = tau
    res = Result()
    lib.weigh_estimate(arr, len(samples), None, byref(res))
    return res


def tool_pose(lib, q):
    """(position, quaternion w x y z) of the tool point by the C kinematics."""
    pose = (c_double * 7)()
    lib.kin_compute_tool((c_double * NJ)(*q), pose)
    return np.array(pose[:3]), np.array(pose[3:])


class Rig:
    """The plant with the arm held at a pose and a payload added to the hand body."""

    def __init__(self, lib):
        self.lib = lib
        self.p = plant_mod.Plant(XML)
        m = self.p.model
        self.hand = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_BODY, scene.ARM_PREFIX + "hand")
        assert self.hand >= 0
        self.mass0 = float(m.body_mass[self.hand])
        self.ipos0 = m.body_ipos[self.hand].copy()
        self.tool_in_hand = None

    def tool_in_hand_frame(self, q):
        """Where the C tool point sits in the hand body, from MuJoCo's own hand frame at q."""
        p, d = self.p, self.p.data
        d.qpos[p.qadr] = q
        mujoco.mj_kinematics(p.model, d)
        pos, _ = tool_pose(self.lib, q)
        rot = d.xmat[self.hand].reshape(3, 3)
        return rot.T @ (pos - d.xpos[self.hand])

    def load(self, m_kg):
        m = self.p.model
        if self.tool_in_hand is None:
            self.tool_in_hand = self.tool_in_hand_frame(plant_mod.HOME_Q)
        tot = self.mass0 + m_kg
        m.body_mass[self.hand] = tot
        m.body_ipos[self.hand] = (self.mass0 * self.ipos0 + m_kg * self.tool_in_hand) / tot

    def hold(self, q, ticks=1500):
        """Position-servo the arm to q and let it settle; returns the plant's state."""
        p = self.p
        # A pose against a joint stop adds the stop's force to the torque: not a weighing pose.
        lo = p.model.jnt_range[p.model.dof_jntid[p.dadr]][:, 0]
        hi = p.model.jnt_range[p.model.dof_jntid[p.dadr]][:, 1]
        assert np.all(q > lo + 0.05) and np.all(q < hi - 0.05), (q, lo, hi)
        p.data.qpos[p.qadr] = q
        p.data.qvel[:] = 0.0
        p.apply_cmd(bridges.ArmCmd(mode=bridges.MODE_POSITION, val=tuple(q),
                                   grip_target_m=cfg.get("WFS_ARM_GRIP_MAX_M"),
                                   grip_force_n=0.0))
        p.step(ticks)
        return p.state()


HOME = np.array(plant_mod.HOME_Q)
POSES = [HOME,
         HOME + np.array([0.55, 0.30, -0.45, 0.35, 0.40, -0.30, 0.50]),
         HOME + np.array([0.15, 0.55, -0.15, 0.25, -0.30, 0.25, -0.40]),
         HOME + np.array([-0.40, 0.20, 0.10, 0.30, 0.20, 0.10, 0.30])]


def samples_at(rig, q, n=10, noise=0.0, rng=None):
    out = []
    for _ in range(n):
        rig.p.step(1)
        s = rig.p.state()
        tau = np.array(s.tau)
        if noise:
            tau = tau + rng.normal(0.0, noise, NJ)
        out.append((s.q, s.qd, tuple(tau)))
    return out


def test_header_still_limit_matches_the_test():
    text = (ROOT / "qnx" / "plan" / "weigh.h").read_text()
    assert f"WFS_WEIGH_QD_MAX_RAD_S   {QD_STILL}" in text


def test_the_tool_point_is_fixed_in_the_hand(lib):
    """The C tool point must be one rigid point in MuJoCo's hand frame at every pose; if kin.c's
    chain were off, it would move about in the hand and the payload torque would be wrong."""
    rig = Rig(lib)
    pts = np.array([rig.tool_in_hand_frame(q) for q in POSES])
    assert np.ptp(pts, axis=0).max() < 1e-6, pts
    rig.p.reset()


@pytest.mark.parametrize("m_kg", [0.0, 0.05, 0.30, 1.0, 2.0, 3.0])
def test_mass_recovered_from_the_plants_torques(lib, m_kg):
    rig = Rig(lib)
    rig.load(m_kg)
    est = []
    for i, q in enumerate(POSES):
        st = rig.hold(q)
        assert max(abs(v) for v in st.qd) < 1e-3, "arm did not settle"
        res = weigh(lib, samples_at(rig, q))
        assert res.status == 0, (q, res.status)
        est.append(res.mass_kg)
        print(f"payload {m_kg:5.2f} kg  pose {i}: "
              f"estimate {res.mass_kg:7.4f} kg  sigma {res.sigma_kg:.5f}  rms {res.rms_nm:.4f} N*m")
        # one pose alone: within 10 g or 2 percent of the real mass
        assert abs(res.mass_kg - m_kg) <= max(0.01, 0.02 * m_kg)
    assert abs(np.mean(est) - m_kg) <= max(0.005, 0.01 * m_kg)


def test_all_poses_in_one_fit_and_with_torque_noise(lib):
    rig = Rig(lib)
    rig.load(1.2)
    rng = np.random.default_rng(7)
    allsamples = []
    for i, q in enumerate(POSES):
        rig.hold(q)
        allsamples += samples_at(rig, q, n=25, noise=0.05, rng=rng)
    res = weigh(lib, allsamples)
    assert res.status == 0 and res.n_used == len(allsamples)
    print(f"noise 0.05 N*m, {res.n_used} samples: estimate {res.mass_kg:.4f} kg, sigma "
          f"{res.sigma_kg:.5f}, rms {res.rms_nm:.4f} N*m")
    assert abs(res.mass_kg - 1.2) < 4 * res.sigma_kg + 0.005
    assert 0.03 < res.rms_nm < 0.08        # the rms of the residual is the noise that was added


def test_a_moving_arm_is_not_weighed(lib):
    rig = Rig(lib)
    rig.load(1.0)
    rig.hold(POSES[1])
    s = samples_at(rig, POSES[1])
    moving = [(q, tuple(v + 0.5 for v in qd), tau) for q, qd, tau in s]
    res = weigh(lib, moving)
    assert res.status == 2 and res.n_skipped == len(s)    # WEIGH_FEW
