"""Imagination (P1-5), the host half: a forward physics rollout before a risky placement.

qnx/imagine/imagine.c decides when a placement is worth a rollout and writes the request (a
wfs_msg_imagine_req_t); this module reads it, runs it in MuJoCo and returns the reply (a
wfs_msg_imagine_reply_t). The reply carries measurements, never a verdict: the thresholds that turn
them into a refusal live in qnx/imagine/imagine.h, so this side has none of its own.

The run, in two phases:
  1. The neighbours (bodies 1..n-1) are set where the scene has them and left to settle for
     WFS_IMAGINE_SETTLE_S. Something measured a little into its support would otherwise count as
     moved by a placement that never touched it.
  2. Everything is rebuilt with the neighbours as they settled, the object (body 0) is put at the
     pose the referee chose, and the world runs for the request's sim_s. Each body is measured
     against where it started phase 2.

The world is the request and nothing else: static boxes, free bodies, and a catch plane
WFS_IMAGINE_CATCH_M below the lowest support so that a body that falls off has somewhere to land.
It has no arm: the arm has let go by the time the object is judged.

Wire layout (little-endian, no padding beyond what imagine.h writes out) is the struct format
strings below; tests/unit/test_imagine_request.c pins the C side and
tests/py/test_imagine_rollout.py the Python side, and runs the two against each other.

Numbers this file prints or returns are HOST numbers (MuJoCo on the laptop); they say nothing about
timing on QNX.
"""
import errno
import math
import struct
from pathlib import Path

import mujoco
import numpy as np

import cfg
import scene

_REPO = Path(__file__).resolve().parents[2]
_H = cfg.load(_REPO / "qnx" / "imagine" / "imagine.h")
_IPC = cfg.load(_REPO / "qnx" / "common" / "ipc.h")

MAX_STATIC = _H["WFS_IMAGINE_MAX_STATIC"]
MAX_BODIES = _H["WFS_IMAGINE_MAX_BODIES"]
SETTLE_S = _H["WFS_IMAGINE_SETTLE_S"]
SIM_MAX_S = _H["WFS_IMAGINE_SIM_MAX_S"]
CATCH_M = _H["WFS_IMAGINE_CATCH_M"]
PORT = _H["WFS_IMAGINE_PORT"]            # the service's UDP port (imagine_link.py)
IPC_VERSION = _IPC["WFS_IPC_VERSION"]
MSG_BASE = 0x0400                       # ipc.h: written as 0x0400u, which cfg does not read
MSG_REQ = MSG_BASE + 0x42
MSG_REPLY = MSG_BASE + 0x43

SHAPE_BOX, SHAPE_CYLINDER, SHAPE_SPHERE = 0, 1, 2

# imagine.h gives these as one string each; they are built from the same two limits.
REQ_FMT = "<HHIIIIIdd" + f"{10 * MAX_STATIC}d" + "II11d" * MAX_BODIES
REPLY_FMT = "<HHIiId" + f"{4 * MAX_BODIES}d"
REQ_SIZE = struct.calcsize(REQ_FMT)
REPLY_SIZE = struct.calcsize(REPLY_FMT)

TIMESTEP_S = 0.002                      # the plant's own is finer; a body at rest does not need it
MAX_COORD_M = 10.0                      # a request outside a ten metre cube is not a placement
MAX_MASS_KG = 100.0
MAX_FRICTION = 5.0
_ROLL_FRICTION = scene.FRICTION.split()[2]
_TORSION_FRICTION = scene.FRICTION.split()[1]


class BadRequest(ValueError):
    """The request cannot be read or is not a placement; the reply says EINVAL."""


# ---- Reading the request ---------------------------------------------------------------------

def _finite(*xs):
    return all(math.isfinite(x) for x in xs)


def _unit(q):
    n = math.sqrt(sum(c * c for c in q))
    if not math.isfinite(n) or n < 1e-6:
        raise BadRequest("attitude is not a quaternion")
    return tuple(c / n for c in q)


def _check_pose(p, q):
    if not _finite(*p) or any(abs(c) > MAX_COORD_M for c in p):
        raise BadRequest("position out of range")
    return list(p), _unit(q)


def parse_request(buf):
    """The request as a dict: statics (list of dicts p, q, half), bodies (list of dicts shape, id,
    size, p, q, mass), friction, sim_s, req_id, dst_id. Raises BadRequest."""
    if len(buf) != REQ_SIZE:
        raise BadRequest(f"a request is {REQ_SIZE} bytes, not {len(buf)}")
    f = struct.unpack(REQ_FMT, bytes(buf))
    type_, version, req_id, n_static, n_bodies, dst_id = f[0], f[1], f[2], f[3], f[4], f[5]
    friction, sim_s = f[7], f[8]
    if type_ != MSG_REQ or version != IPC_VERSION:
        raise BadRequest("not a request of this version")
    if n_static > MAX_STATIC or not 1 <= n_bodies <= MAX_BODIES:
        raise BadRequest("too many or too few bodies")
    if not (_finite(friction, sim_s) and 0.0 < friction <= MAX_FRICTION
            and 0.0 < sim_s <= SIM_MAX_S):
        raise BadRequest("friction or run length out of range")
    statics, bodies = [], []
    at = 9
    for i in range(MAX_STATIC):
        v = f[at + 10 * i: at + 10 * i + 10]
        if i >= n_static:
            continue
        p, q = _check_pose(v[0:3], v[3:7])
        half = list(v[7:10])
        if not _finite(*half) or any(not 0.0 < h <= MAX_COORD_M for h in half):
            raise BadRequest("static box has no size")
        statics.append({"p": p, "q": q, "half": half})
    at += 10 * MAX_STATIC
    for i in range(MAX_BODIES):
        v = f[at + 13 * i: at + 13 * i + 13]
        if i >= n_bodies:
            continue
        shape, bid, size = v[0], v[1], list(v[2:5])
        p, q = _check_pose(v[5:8], v[8:12])
        mass = v[12]
        if shape not in (SHAPE_BOX, SHAPE_CYLINDER, SHAPE_SPHERE):
            raise BadRequest("unknown shape")
        if not _finite(*size, mass) or any(not 0.0 < s <= MAX_COORD_M for s in size):
            raise BadRequest("body has no size")
        if not 0.0 < mass <= MAX_MASS_KG:
            raise BadRequest("body has no mass")
        bodies.append({"shape": shape, "id": bid, "size": size, "p": p, "q": q, "mass": mass})
    return {"req_id": req_id, "dst_id": dst_id, "friction": friction, "sim_s": sim_s,
            "statics": statics, "bodies": bodies}


# ---- The world -------------------------------------------------------------------------------

def _fmt(*xs):
    return " ".join(f"{x:.9g}" for x in xs)


def _geom(b, friction):
    mu = f'friction="{friction:.6g} {_TORSION_FRICTION} {_ROLL_FRICTION}"'
    s = b["size"]
    if b["shape"] == SHAPE_BOX:
        shape = f'type="box" size="{_fmt(s[0] / 2, s[1] / 2, s[2] / 2)}"'
    elif b["shape"] == SHAPE_CYLINDER:
        shape = f'type="cylinder" size="{_fmt(s[0], s[2] / 2)}"'
    else:
        shape = f'type="sphere" size="{_fmt(s[0])}"'
    return f'<geom {shape} mass="{b["mass"]:.6g}" {mu} solimp="{scene.SOLIMP}"/>'


def _xml(statics, bodies, friction):
    """The MJCF of a run. bodies carry the pose each starts from. The catch plane is under the
    lowest static box's lowest corner, whatever its attitude."""
    low = min((st["p"][2] - sum(abs(r) * h for r, h in zip(_row_z(st["q"]), st["half"]))
               for st in statics), default=min((b["p"][2] for b in bodies), default=0.0))
    lines = ['<mujoco model="imagine">',
             f'  <option timestep="{TIMESTEP_S}" integrator="implicitfast" gravity="0 0 -9.81" '
             f'impratio="{scene.IMPRATIO}"/>',
             "  <worldbody>",
             f'    <geom type="plane" pos="0 0 {low - CATCH_M:.9g}" size="5 5 0.1" '
             f'friction="{friction:.6g} {_TORSION_FRICTION} {_ROLL_FRICTION}"/>']
    for st in statics:
        h = st["half"]
        lines.append(f'    <geom type="box" pos="{_fmt(*st["p"])}" quat="{_fmt(*st["q"])}" '
                     f'size="{_fmt(*h)}" friction="{friction:.6g} {_TORSION_FRICTION} '
                     f'{_ROLL_FRICTION}" solimp="{scene.SOLIMP}"/>')
    for i, b in enumerate(bodies):
        lines += [f'    <body name="b{i}" pos="{_fmt(*b["p"])}" quat="{_fmt(*b["q"])}">',
                  "      <freejoint/>", "      " + _geom(b, friction), "    </body>"]
    lines += ["  </worldbody>", "</mujoco>"]
    return "\n".join(lines)


def _row_z(q):
    """The z row of the rotation matrix of q = (w, x, y, z): how far each local axis reaches up."""
    w, x, y, z = q
    return (2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y))


def _run(statics, bodies, friction, seconds):
    """Runs the world and returns, per body, (pos, quat, linear velocity)."""
    model = mujoco.MjModel.from_xml_string(_xml(statics, bodies, friction))
    data = mujoco.MjData(model)
    for _ in range(round(seconds / TIMESTEP_S)):
        mujoco.mj_step(model, data)
    out = []
    for i in range(len(bodies)):
        bid = mujoco.mj_name2id(model, mujoco.mjtObj.mjOBJ_BODY, f"b{i}")
        adr = model.jnt_qposadr[model.body_jntadr[bid]]
        dof = model.jnt_dofadr[model.body_jntadr[bid]]
        out.append((np.array(data.qpos[adr:adr + 3]), np.array(data.qpos[adr + 3:adr + 7]),
                    np.array(data.qvel[dof:dof + 3])))
    return out


def _up(q, shape):
    """Where a body's own z axis points, in the world: the third column of its rotation."""
    w, x, y, z = q / np.linalg.norm(q)
    return np.array([2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)])


def _measure(shape, p0, q0, p1, q1, v1):
    """(moved_m, tilt_rad, drop_m, speed_mps): the four numbers of wfs_imagine_result_t."""
    moved = float(np.hypot(p1[0] - p0[0], p1[1] - p0[1]))
    drop = float(p0[2] - p1[2])
    if shape == SHAPE_SPHERE:
        tilt = 0.0                      # a sphere has no up axis; rolling is moved and speed
    else:
        c = float(np.clip(np.dot(_up(q0, shape), _up(q1, shape)), -1.0, 1.0))
        tilt = math.acos(c)
    return moved, tilt, drop, float(np.linalg.norm(v1))


def rollout(req):
    """The four measurements of every body of a parsed request, object first. Raises
    mujoco.FatalError or ValueError if the engine cannot take the world."""
    statics, bodies, mu = req["statics"], req["bodies"], req["friction"]
    start = [dict(b) for b in bodies]
    if len(bodies) > 1:                 # phase 1: let the neighbours come to rest
        rest = _run(statics, bodies[1:], mu, SETTLE_S)
        for b, (p, q, _) in zip(start[1:], rest):
            b["p"], b["q"] = [float(c) for c in p], tuple(float(c) for c in q)
    end = _run(statics, start, mu, req["sim_s"])
    return [_measure(b["shape"], np.array(b["p"]), np.array(b["q"]), *e)
            for b, e in zip(start, end)]


# ---- The reply -------------------------------------------------------------------------------

def make_reply(req_id, err, results=(), t_sim_s=0.0):
    flat = [0.0] * (4 * MAX_BODIES)
    for i, r in enumerate(results):
        flat[4 * i: 4 * i + 4] = r
    return struct.pack(REPLY_FMT, MSG_REPLY, IPC_VERSION, req_id, err, len(results), t_sim_s,
                       *flat)


def parse_reply(buf):
    """(req_id, err, t_sim_s, results) of a reply; raises ValueError when it is not one."""
    if len(buf) != REPLY_SIZE:
        raise ValueError(f"a reply is {REPLY_SIZE} bytes, not {len(buf)}")
    f = struct.unpack(REPLY_FMT, bytes(buf))
    if f[0] != MSG_REPLY or f[1] != IPC_VERSION:
        raise ValueError("not a reply of this version")
    n = f[4]
    if n > MAX_BODIES:
        raise ValueError("too many results")
    return f[2], f[3], f[5], [tuple(f[6 + 4 * i: 10 + 4 * i]) for i in range(n)]


def answer(buf):
    """The reply to one request, whatever it holds: EINVAL for bytes that are not a placement, EIO
    for a run the engine could not finish or that came out non-finite. Never raises."""
    req_id = struct.unpack_from("<HHI", buf, 0)[2] if len(buf) >= 8 else 0
    try:
        req = parse_request(buf)
    except BadRequest:
        return make_reply(req_id, errno.EINVAL)
    try:
        res = rollout(req)
    except (mujoco.FatalError, ValueError, np.linalg.LinAlgError):
        return make_reply(req_id, errno.EIO)
    if not all(_finite(*r) for r in res):
        return make_reply(req_id, errno.EIO)
    return make_reply(req_id, 0, res, req["sim_s"])
