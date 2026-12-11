"""Closed-loop host check of the control core: the real law.c, exec.c, limits.c and kin.c drive
the MuJoCo plant in torque mode at 1 kHz along one quintic trajectory from traj.c.

What runs: tests/py/ctrl_shim.c does the body of one loop iteration (exec_step, law_compute, then
armdrv_limits_check as the driver would) in a shared library built here from the repository's own
sources. host/plant/plant.py is the world, stepped directly one command and one mj_step per tick
(the same thing lockstep does without the UDP socket). In torque mode the plant switches the
model's position servos off (gain and bias zero) and applies the commanded torque as a joint
force clipped to the actuator force range, so the stock arm model is used as it is: no scratch
copy with motor actuators is needed. Gains, limits and the tracking threshold come from config.h
through the C code; this file types none of them.

The numbers it prints are HOST numbers (MuJoCo on this laptop, ideal 1 ms ticks). They say the
control law and its tuning are sound; they say nothing about timing on QNX.
"""
import ctypes
import hashlib
import math
import os
import shutil
import subprocess
import tempfile
from ctypes import POINTER, Structure, byref, c_double, c_int, c_uint32, c_void_p, sizeof
from pathlib import Path

import numpy as np
import pytest

import bridges
import cfg
import plant as plant_mod

ROOT = cfg.REPO
SCENE = ROOT / "data" / "warehouse_scene.xml"
NJ = 7
MAX_SAMPLES = 40000

SOURCES = ["tests/py/ctrl_shim.c", "qnx/ctrl/law.c", "qnx/ctrl/exec.c", "qnx/armdrv/limits.c",
           "qnx/plan/kin.c", "qnx/plan/traj.c", "qnx/common/math3d.c"]
# No -Iqnx/armdrv: its limits.h would shadow the system <limits.h>.
INCLUDES = ["qnx/common", "qnx/ctrl", "qnx/plan"]

pytestmark = pytest.mark.skipif(shutil.which("gcc") is None, reason="needs gcc")


# ---- ctypes mirrors of the C structs (sizes are checked against the library) -----------------

class Hdr(Structure):
    _fields_ = [("type", ctypes.c_uint16), ("version", ctypes.c_uint16), ("req_id", c_uint32)]


class State(Structure):
    _fields_ = [("hdr", Hdr), ("tick", c_uint32), ("flags", c_uint32), ("q", c_double * NJ),
                ("qd", c_double * NJ), ("tau", c_double * NJ), ("grip_m", c_double)]


class Cmd(Structure):
    _fields_ = [("hdr", Hdr), ("tick", c_uint32), ("mode", c_uint32), ("val", c_double * NJ),
                ("grip_target_m", c_double), ("grip_force_n", c_double)]


class Sample(Structure):
    _fields_ = [("q", c_double * NJ), ("qd", c_double * NJ), ("qdd", c_double * NJ),
                ("grip_m", c_double)]


class Slot(Structure):
    _fields_ = [("handle", c_uint32), ("n_samples", c_uint32), ("object_id", c_uint32),
                ("_pad0", c_uint32), ("duration_s", c_double), ("s", Sample * MAX_SAMPLES)]


class Event(Structure):
    _fields_ = [("finished", c_int), ("result", c_uint32), ("object_id", c_uint32),
                ("hold_changed", c_int), ("hold_value", c_uint32)]


class Payload(Structure):
    _fields_ = [("mass_kg", c_double), ("com_tool", c_double * 3)]


class Waypoint(Structure):
    _fields_ = [("q", c_double * NJ), ("grip_m", c_double)]


def _digest():
    h = hashlib.sha256()
    for d in INCLUDES + ["qnx/armdrv", "tests/py"]:
        for f in sorted((ROOT / d).glob("*.[ch]")):
            h.update(f.name.encode())
            h.update(f.read_bytes())
    return h.hexdigest()[:16]


@pytest.fixture(scope="module")
def lib():
    ext = ".dll" if os.name == "nt" else ".so"
    out = Path(tempfile.gettempdir()) / f"worldfs_ctrl_{_digest()}"
    path = out / f"ctrl{ext}"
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
    dll.ctrl_size_of.restype = ctypes.c_size_t
    for what, cls in ((1, State), (2, Cmd), (3, Sample), (4, Slot), (5, Event), (6, Payload),
                      (7, Waypoint)):
        assert dll.ctrl_size_of(what) == sizeof(cls), cls.__name__
    dll.ctrl_sim_begin.argtypes = [c_void_p, POINTER(Slot), c_uint32]
    dll.ctrl_sim_tick.argtypes = [c_void_p, POINTER(State), c_uint32, c_uint32, POINTER(Payload),
                                  POINTER(Cmd), POINTER(Event), POINTER(c_uint32),
                                  POINTER(c_uint32)]
    dll.ctrl_tool_pos.argtypes = [POINTER(c_double * NJ), POINTER(c_double * 3)]
    dll.ctrl_sim_fallbacks.restype = c_uint32
    dll.ctrl_sim_fallbacks.argtypes = [c_void_p]
    dll.traj_build.argtypes = [POINTER(Waypoint), c_int, c_double, POINTER(Sample), c_int]
    return dll


def trajectory(q0):
    """Home, then two joint-space legs of about half a radian each, speed factor 1."""
    # The second leg's joint 4 was -0.25. From the park pose that sweeps the hand into the bin
    # (0.34 m, centred at y -0.45 since D-121), and the contact, not the law, then leaves 23 mrad
    # at the end. With +0.25 no leg touches anything from the old park pose or from either pose
    # that replaces it (host/plant/park_check.py), so a change of WFS_ARM_PARK_Q does not matter.
    legs = [(0.55, 0.30, -0.45, 0.35, 0.40, -0.30, 0.50),
            (0.15, 0.55, -0.15, 0.25, -0.30, 0.25, -0.40)]
    wps = (Waypoint * 3)()
    for i in range(NJ):
        wps[0].q[i] = q0[i]
        wps[1].q[i] = q0[i] + legs[0][i]
        wps[2].q[i] = q0[i] + legs[1][i]
    for w in wps:
        w.grip_m = cfg.get("WFS_ARM_GRIP_MAX_M")
    return wps


def add_payload(p, mass_kg):
    """Add a point mass at the tool point to the hand body of this plant's model."""
    import mujoco
    m = p.model
    hand = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_BODY, "arm_hand")
    assert hand >= 0
    # Tool point: the C library's own constant, read back through the kinematics at q = 0 would
    # be circular; use the hand body's frame instead. Tool = midway between the fingertips, on
    # the hand z axis: the same point kin.c calls the tool point (arm_model.gen.h).
    text = (ROOT / "qnx/plan/arm_model.gen.h").read_text()
    pos = text.split("WFS_ARM_TOOL_POS[3] = {")[1].split("}")[0]
    tool_l7 = np.array([float(x) for x in pos.split(",")])
    rh = np.zeros(9)
    mujoco.mju_quat2Mat(rh, m.body_quat[hand])
    tool_hand = rh.reshape(3, 3).T @ (tool_l7 - m.body_pos[hand])
    m0 = m.body_mass[hand]
    m.body_ipos[hand] = (m0 * m.body_ipos[hand] + mass_kg * tool_hand) / (m0 + mass_kg)
    m.body_mass[hand] = m0 + mass_kg


def tool_error_m(lib, q_have, q_want):
    """Distance, m, between the tool points of two joint vectors."""
    a, b = (c_double * 3)(), (c_double * 3)()
    lib.ctrl_tool_pos(byref((c_double * NJ)(*q_have)), byref(a))
    lib.ctrl_tool_pos(byref((c_double * NJ)(*q_want)), byref(b))
    return math.dist(a, b)


def run(lib, payload_kg=0.0, tell_controller=True):
    p = plant_mod.Plant(SCENE)
    if payload_kg:
        add_payload(p, payload_kg)
    st0 = p.state()
    slot = Slot()
    wps = trajectory(st0.q)
    n = lib.traj_build(wps, 3, 1.0, slot.s, MAX_SAMPLES)
    assert n > 0
    slot.n_samples = n
    sim = ctypes.create_string_buffer(int(lib.ctrl_size_of(0)))
    lib.ctrl_sim_init(sim)
    assert lib.ctrl_sim_begin(sim, byref(slot), 1) == 0
    held = Payload(payload_kg, (c_double * 3)(0.0, 0.0, 0.0)) if payload_kg else None

    s, cmd, ev = State(), Cmd(), Event()
    rej, seen = c_uint32(), c_uint32()
    err, terr = [], []
    result = None
    for tick in range(n + 1000):
        a = p.state()
        s.hdr.type, s.hdr.version = 0x0440, 1               # only the driver's header check
        s.tick, s.flags = a.tick, a.flags
        s.q[:], s.qd[:], s.tau[:], s.grip_m = a.q, a.qd, a.tau, a.grip_m
        want = slot.s[min(tick, n - 1)]
        err.append(max(abs(s.q[i] - want.q[i]) for i in range(NJ)))
        terr.append(tool_error_m(lib, s.q, want.q))
        verdict = lib.ctrl_sim_tick(sim, byref(s), bridges.MODE_TORQUE, tick,
                                    byref(held) if (held and tell_controller) else None,
                                    byref(cmd), byref(ev), byref(rej), byref(seen))
        if verdict == 0:                                    # the driver forwards only good ones
            p.apply_cmd(bridges.ArmCmd(tick, bridges.MODE_TORQUE, tuple(cmd.val),
                                       cmd.grip_target_m, cmd.grip_force_n))
        p.step()
        if ev.finished:
            result = ev.result
            break
    err, terr = np.array(err), np.array(terr)
    q_end, q_goal = p.state().q, slot.s[n - 1].q
    final = max(abs(q_end[i] - q_goal[i]) for i in range(NJ))
    return {"ticks": len(err), "samples": n, "result": result, "rejected": rej.value,
            "fallbacks": lib.ctrl_sim_fallbacks(sim), "max": float(err.max()),
            "rms": float(math.sqrt((err ** 2).mean())), "final": float(final),
            "tool_max": float(terr.max()), "tool_final": tool_error_m(lib, q_end, q_goal)}


def show(label, r):
    print(f"\n{label}: {r['samples']} samples ({r['samples'] / 1000:.2f} s), ran {r['ticks']} "
          f"ticks, exec result {r['result']}, driver rejections {r['rejected']}, law fallbacks "
          f"{r['fallbacks']}\n    tracking error: max {r['max'] * 1000:.2f} mrad, rms "
          f"{r['rms'] * 1000:.2f} mrad, at the end {r['final'] * 1000:.2f} mrad "
          f"(abort limit {cfg.get('WFS_CTRL_TRACK_ERR_RAD') * 1000:.0f} mrad)\n    tool point: "
          f"max {r['tool_max'] * 1000:.2f} mm off the trajectory, {r['tool_final'] * 1000:.2f} mm "
          f"at the end  [host, not QNX]")


def test_tracks_the_trajectory_unloaded(lib):
    r = run(lib)
    show("no payload", r)
    assert r["result"] == 0                         # WFS_EXEC_OK: finished, never aborted
    assert r["rejected"] == 0                       # the driver never refused a command
    assert r["fallbacks"] == 0                      # no bad input anywhere
    assert r["max"] < cfg.get("WFS_CTRL_TRACK_ERR_RAD")
    # What is left after the 150 ms settle is the slow pole of the weakest joint (7: Kp 50, Kd 15,
    # armature 0.1, damping 1.0 gives poles at about -3.2 and -157 rad/s, so 62 % of its lag is
    # still there after 150 ms). It is a wrist roll, so the tool point barely notices: measured
    # 5.3 mrad on the joint and 0.3 mm at the tool. Bounds sit about 40 % above the measurement.
    assert r["final"] < 0.0075
    assert r["tool_final"] < 0.0005


def test_payload_is_fed_forward(lib):
    told = run(lib, payload_kg=2.0, tell_controller=True)
    show("2 kg payload, controller told", told)
    blind = run(lib, payload_kg=2.0, tell_controller=False)
    show("2 kg payload, controller NOT told", blind)
    assert told["result"] == 0 and told["rejected"] == 0
    assert told["max"] < cfg.get("WFS_CTRL_TRACK_ERR_RAD")
    assert told["tool_final"] < 0.0005              # told: the payload costs the tool no sag
    # The feed-forward matters: without the payload's weight the arm sags at the end (measured
    # 6.9 mm at the tool), with it there is none. Require a clear gap, not a coin toss.
    assert blind["tool_final"] > 10 * told["tool_final"]
    assert told["final"] < blind["final"]
