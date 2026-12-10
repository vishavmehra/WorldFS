"""Check the QNX plant (plant.c) against the host plant (host/plant/plant.py) on one sequence.

  plantcheck.py cmds [N]                         write the command sequence (default 1000 ticks)
  plantcheck.py pick SCENE_XML [OBJECT]          write one full pick: approach, grasp, lift
  plantcheck.py ref  CMDS SCENE_XML [OBJECT ...] run the HOST plant in-process; print states, then
                                                 the final pose of each OBJECT
  plantcheck.py drive CMDS HOST CMD_PORT STATE_PORT [OBJECT ...]
                                                 send CMDS over UDP to a plant; print states, then
                                                 ask it for the pose of each OBJECT (pose_msg.h)
  plantcheck.py bad HOST CMD_PORT STATE_PORT     five malformed datagrams, then one good command
  plantcheck.py compare A B [WINDOW]             per-field maximum difference of two state files
                                                 (per window of WINDOW ticks if given), and of the
                                                 object poses both files hold

`cmds`, `pick` and `ref` are the only parts that need `mujoco`: run them with the project's venv
python (and WFS_ARM_MODEL_DIR if the arm model is not under host/plant/models).
`drive` and `compare` use the standard library and host/plant/bridges.py (the host's own packing
code, so the bytes on the wire are the ones the host plant's clients send), and run anywhere.

The command sequence is the one tests/py/test_plant_determinism.py uses: 400 ticks of position
targets moving around the park pose while the gripper closes, 300 ticks of torques, 300 ticks of
position hold. It is written to a file once, with 17 significant digits, so both sides read the
same numbers and no maths library's last digit enters the comparison.

State line: "state <tick> <flags> <req_id> q[7] qd[7] tau[7] grip", every number with %.17g.
Read-only: writes only to stdout.
"""
import math
import os
import socket
import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "host" / "plant"))
import bridges  # noqa: E402  (stdlib only)

N = bridges.NJOINTS
# The pose request and reply of ports/mujoco-qnx/plant/pose_msg.h
MSG_POSE_REQ = 0x0400 + 0x44
MSG_REPLY_BIT = 0x8000
POSE_REQ_FMT = "<HHI32s"
POSE_REPLY_FMT = "<HHIiI3d4d"


def fmt(xs):
    return " ".join("%.17g" % x for x in xs)


def state_line(s):
    return "state %d %d %d %s %s %s %s" % (s.tick, s.flags, s.req_id, fmt(s.q), fmt(s.qd),
                                            fmt(s.tau), "%.17g" % s.grip_m)


def read_cmds(path):
    out = []
    for line in Path(path).read_text().splitlines():
        p = line.split()
        if p:
            out.append((int(p[0]), tuple(float(x) for x in p[1:1 + N]), float(p[1 + N]),
                        float(p[2 + N])))
    return out


def make_cmds(n):
    import cfg   # reads qnx/common/config.h
    park = cfg.get_array("WFS_ARM_PARK_Q")
    for i in range(n):
        if i < 400:
            val = [q + 0.2 * math.sin(2 * math.pi * i / 400 + k) for k, q in enumerate(park)]
            row = (bridges.MODE_POSITION, val, 0.02, 20.0)
        elif i < 700:
            row = (bridges.MODE_TORQUE, [3.0 * math.sin(i / 50 + k) for k in range(N)], 0.08, 10.0)
        else:
            row = (bridges.MODE_POSITION, list(park), 0.08, 20.0)
        print("%d %s %.17g %.17g" % (row[0], fmt(row[1]), row[2], row[3]))


def make_pick(scene, obj, open_m=0.08, force_n=20.0):
    """One full pick of `obj` in joint-position commands: park -> above the object -> down to it
    (gripper open) -> close and hold -> straight up. The joint targets come from a damped
    least-squares inverse kinematics on the host model (hand pointing down, fingers closing along
    world y, finger pads at the object's centre height); the plant is only asked to follow them.
    It is a test sequence, not the planner: the arm is moved in joint space, with no collision
    check beyond what the plant's own contacts do."""
    import mujoco
    import numpy as np
    import plant
    p = plant.Plant(scene)
    m, d = p.model, p.data
    hand = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_BODY, "arm_hand")
    pads = [g for g in p._finger_geoms if m.geom_type[g] == mujoco.mjtGeom.mjGEOM_BOX
            and m.geom_size[g][0] > 0.008]          # the two pad boxes (the wide ones)
    pad = np.mean([d.xmat[hand].reshape(3, 3).T @ (d.geom_xpos[g] - d.xpos[hand]) for g in pads],
                  axis=0)                            # pad centre, in the hand frame
    want = np.array([[1.0, 0, 0], [0, -1.0, 0], [0, 0, -1.0]])   # hand axes in the world
    lo, hi = m.jnt_range[m.dof_jntid[p.dadr]].T

    def solve(q, target):
        q = np.array(q, dtype=float)
        for _ in range(500):
            d.qpos[p.qadr] = q
            mujoco.mj_kinematics(m, d)
            mujoco.mj_comPos(m, d)
            r = d.xmat[hand].reshape(3, 3)
            point = d.xpos[hand] + r @ pad
            jp, jr = np.zeros((3, m.nv)), np.zeros((3, m.nv))
            mujoco.mj_jac(m, d, jp, jr, point, hand)
            err = np.concatenate([target - point, 0.5 * sum(np.cross(r[:, k], want[:, k])
                                                           for k in range(3))])
            if np.abs(err[:3]).max() < 1e-5 and np.abs(err[3:]).max() < 1e-4:
                return q
            j = np.vstack([jp[:, p.dadr], jr[:, p.dadr]])
            q = np.clip(q + j.T @ np.linalg.solve(j @ j.T + 0.0025 * np.eye(6), err), lo, hi)
        sys.exit(f"pick: inverse kinematics did not converge for {target}")

    x, y, z = p.object_pose(obj)[0]
    park = np.array(plant.PARK_Q)
    # Seeded from the centred pose, not from the park pose: from the park pose the solver lands on
    # the branch with joint 1 at its limit, which would put a joint limit into the comparison.
    above = solve(np.array(plant.OLD_HOME_Q), np.array([x, y, z + 0.12]))
    # a little high: the finger tips clear the shelf
    down = solve(above, np.array([x, y, z + 0.012]))

    def seg(a, b, n, grip, force):
        for t in range(1, n + 1):
            s = 0.5 - 0.5 * math.cos(math.pi * t / n)
            val = a + s * (b - a)
            print("%d %s %.17g %.17g" % (bridges.MODE_POSITION, fmt(val), grip, force))

    seg(park, above, 1000, open_m, force_n)      # approach
    seg(above, down, 500, open_m, force_n)       # descend, open
    seg(down, down, 100, open_m, force_n)        # let the arm settle
    seg(down, down, 400, 0.0, force_n)           # close on the object
    seg(down, above, 600, 0.0, force_n)          # lift
    seg(above, above, 200, 0.0, force_n)         # hold


def pose_line(name, tick, pos, quat):
    return "pose %s %d %s %s" % (name, tick, fmt(pos), fmt(quat))


def pose_request(name, req_id):
    return struct.pack(POSE_REQ_FMT, MSG_POSE_REQ, bridges.IPC_VERSION, req_id, name.encode())


def pose_unpack(raw, req_id):
    """(err, tick, pos, quat) of a pose reply to request req_id; exits on anything else."""
    if len(raw) != struct.calcsize(POSE_REPLY_FMT):
        sys.exit(f"pose: reply is {len(raw)} bytes, want {struct.calcsize(POSE_REPLY_FMT)}")
    typ, ver, rid, err, tick, *v = struct.unpack(POSE_REPLY_FMT, raw)
    if typ != MSG_POSE_REQ | MSG_REPLY_BIT or ver != bridges.IPC_VERSION or rid != req_id:
        sys.exit(f"pose: reply type {typ:#x} version {ver} req_id {rid}")
    return err, tick, tuple(v[:3]), tuple(v[3:])


def run_ref(path, scene, objs=()):
    import plant   # the host plant (host/plant/plant.py): needs mujoco and numpy
    p = plant.Plant(scene)
    for i, (mode, val, gt, gf) in enumerate(read_cmds(path)):
        p.apply_cmd(bridges.ArmCmd(i, mode, val, gt, gf, i + 1))
        p.step()
        print(state_line(p.state(i + 1)))
    for name in objs:    # where each object ended up
        pos, quat = p.object_pose(name)
        print(pose_line(name, p.tick, pos, quat))


def run_drive(path, host, cmd_port, state_port, objs=()):
    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    rx.bind(("0.0.0.0", state_port))
    rx.settimeout(10.0)
    tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    for i, (mode, val, gt, gf) in enumerate(read_cmds(path)):
        tx.sendto(bridges.ArmCmd(i, mode, val, gt, gf, i + 1).pack(), (host, cmd_port))
        try:
            s = bridges.ArmState.unpack(rx.recvfrom(2048)[0])
        except socket.timeout:
            sys.exit(f"drive: no reply to command {i} (the plant has not advanced past it)")
        if s.req_id != i + 1 or s.tick != i + 1:
            sys.exit(f"drive: command {i}: reply has req_id {s.req_id}, tick {s.tick}")
        print(state_line(s))
    for k, name in enumerate(objs):    # after the last tick: ask where each object is
        tx.sendto(pose_request(name, 1000 + k), (host, cmd_port))
        try:
            err, tick, pos, quat = pose_unpack(rx.recvfrom(2048)[0], 1000 + k)
        except socket.timeout:
            sys.exit(f"drive: no pose reply for {name}")
        if err:
            sys.exit(f"drive: the plant has no free object {name!r} (err {err})")
        print(pose_line(name, tick, pos, quat))


def parse_states(path):
    rows = []
    for line in Path(path).read_text().splitlines():
        p = line.split()
        if p and p[0] == "state":
            rows.append((int(p[1]), int(p[2]), int(p[3]), [float(x) for x in p[4:]]))
    return rows


def parse_poses(path):
    """{name: (tick, pos, quat)} of the "pose" lines of a state file."""
    out = {}
    for line in Path(path).read_text().splitlines():
        p = line.split()
        if p and p[0] == "pose":
            out[p[1]] = (int(p[2]), tuple(float(x) for x in p[3:6]),
                         tuple(float(x) for x in p[6:10]))
    return out


def quat_angle(qa, qb):
    """Rotation, in rad, that takes orientation qb to qa (w, x, y, z). asin of the vector part of
    qa * conj(qb) keeps its precision for the tiny angles compared here."""
    w1, x1, y1, z1 = qa
    w2, x2, y2, z2 = qb[0], -qb[1], -qb[2], -qb[3]
    v = (w1 * x2 + x1 * w2 + y1 * z2 - z1 * y2, w1 * y2 - x1 * z2 + y1 * w2 + z1 * x2,
         w1 * z2 + x1 * y2 - y1 * x2 + z1 * w2)
    return 2 * math.asin(min(1.0, math.sqrt(sum(c * c for c in v))))


def compare_poses(a_path, b_path):
    pa, pb = parse_poses(a_path), parse_poses(b_path)
    for name in sorted(set(pa) & set(pb)):
        (ta, xa, qa), (tb, xb, qb) = pa[name], pb[name]
        d = [u - v for u, v in zip(xa, xb)]
        print(f"pose {name}: tick {ta} / {tb}; position A ({xa[0]:.6f} {xa[1]:.6f} {xa[2]:.6f}) "
              f"B ({xb[0]:.6f} {xb[1]:.6f} {xb[2]:.6f}) m; difference "
              f"({d[0]:.2e} {d[1]:.2e} {d[2]:.2e}) m, "
              f"|d| {math.sqrt(sum(c * c for c in d)):.3e} m; "
              f"rotation difference {quat_angle(qa, qb):.3e} rad")


def run_compare(a_path, b_path, win=0):
    a, b = parse_states(a_path), parse_states(b_path)
    if len(a) != len(b):
        sys.exit(f"compare: {len(a)} states against {len(b)}")
    groups = {"q": range(0, 7), "qd": range(7, 14), "tau": range(14, 21), "grip": range(21, 22)}
    worst = {g: 0.0 for g in groups}
    at = {g: {} for g in groups}
    per = {}     # window number -> worst difference of each group inside it (only if win)
    flags_diff = id_diff = 0
    for k, ((ta, fa, ra, va), (tb, fb, rb, vb)) in enumerate(zip(a, b)):
        flags_diff += fa != fb
        id_diff += (ta, ra) != (tb, rb)
        for g, idx in groups.items():
            d = max(abs(va[i] - vb[i]) for i in idx)
            worst[g] = max(worst[g], d)
            if k + 1 in (100, len(a) // 4, len(a) // 2, 3 * len(a) // 4, len(a)):
                at[g][k + 1] = d
            if win:
                row = per.setdefault(k // win, dict.fromkeys(groups, 0.0))
                row[g] = max(row[g], d)
    print(f"states compared: {len(a)}; tick or req_id mismatches: {id_diff}; "
          f"flag mismatches: {flags_diff}")
    for g in groups:
        marks = "  ".join(f"tick {t}: {d:.3e}" for t, d in sorted(at[g].items()))
        print(f"max |{g:<4} diff| over all ticks = {worst[g]:.3e}   ({marks})")
    grip = bridges.F_GRIP_CONTACT
    for name, rows in (("A", a), ("B", b)):
        on = [t for t, f, _, _ in rows if f & grip]
        print(f"GRIP_CONTACT in {name}: set on {len(on)} ticks"
              + (f", first tick {on[0]}, last tick {on[-1]}" if on else ""))
    differs = sum((fa ^ fb) & grip != 0 for (_, fa, _, _), (_, fb, _, _) in zip(a, b))
    print(f"GRIP_CONTACT bit differs on {differs} ticks")
    compare_poses(a_path, b_path)
    if win:
        print(f"worst difference per window of {win} ticks:\n  ticks         "
              + " ".join(f"{g:>10}" for g in groups))
        for w in sorted(per):
            print(f"  {w * win + 1:>4}-{min((w + 1) * win, len(a)):<8}"
                  + " ".join(f"{per[w][g]:10.3e}" for g in groups))


def run_bad(host, cmd_port, state_port):
    """Five datagrams a peer must not be trusted to send, then one good command. The plant must
    answer only the good one (run it with --exit-after 1; it then reports 5 bad datagrams)."""
    import struct
    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    rx.bind(("0.0.0.0", state_port))
    rx.settimeout(3.0)
    tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    nan = float("nan")
    good = bridges.ArmCmd(0, bridges.MODE_POSITION, (0.0,) * N, 0.08, 20.0, 99)
    bad = {
        "one byte short": good.pack()[:-1],
        "wrong type": struct.pack("<H", 0x0111) + good.pack()[2:],
        "wrong version": good.pack()[:2] + struct.pack("<H", 9) + good.pack()[4:],
        "mode 7": bridges.ArmCmd(0, 7, good.val, 0.08, 20.0, 98).pack(),
        "NaN position": bridges.ArmCmd(0, bridges.MODE_POSITION, (nan,) + (0.0,) * (N - 1),
                                        0.08, 20.0, 97).pack(),
    }
    for dgram in list(bad.values()) + [good.pack()]:
        tx.sendto(dgram, (host, cmd_port))
    s = bridges.ArmState.unpack(rx.recvfrom(2048)[0])
    print(f"reply to the good command: req_id {s.req_id}, tick {s.tick}")
    try:
        rx.recvfrom(2048)
        sys.exit("bad-input check FAILED: a second reply arrived")
    except socket.timeout:
        print(f"{len(bad)} bad datagrams ({', '.join(bad)}) got no reply: ok")
    if (s.req_id, s.tick) != (99, 1):
        sys.exit("bad-input check FAILED: wrong reply")


def main(argv):
    if len(argv) == 5 and argv[1] == "bad":
        run_bad(argv[2], int(argv[3]), int(argv[4]))
    elif len(argv) >= 2 and argv[1] == "cmds":
        make_cmds(int(argv[2]) if len(argv) > 2 else 1000)
    elif len(argv) >= 4 and argv[1] == "ref":
        run_ref(argv[2], argv[3], argv[4:])
    elif len(argv) in (3, 4) and argv[1] == "pick":
        make_pick(argv[2], argv[3] if len(argv) == 4 else "gear")
    elif len(argv) >= 6 and argv[1] == "drive":
        run_drive(argv[2], argv[3], int(argv[4]), int(argv[5]), argv[6:])
    elif len(argv) in (4, 5) and argv[1] == "compare":
        run_compare(argv[2], argv[3], int(argv[4]) if len(argv) == 5 else 0)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv)
