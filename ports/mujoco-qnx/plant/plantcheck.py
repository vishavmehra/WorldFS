"""Check the QNX plant (plant.c) against the host plant (host/plant/plant.py) on one sequence.

  plantcheck.py cmds [N]                         write the command sequence (default 1000 ticks)
  plantcheck.py ref  CMDS SCENE_XML              run the HOST plant in-process; print states
  plantcheck.py drive CMDS HOST CMD_PORT STATE_PORT   send CMDS over UDP to a plant; print states
  plantcheck.py bad HOST CMD_PORT STATE_PORT     five malformed datagrams, then one good command
  plantcheck.py compare A B                      per-field maximum difference of two state files

`cmds` and `ref` are the only parts that need `mujoco`: run them with the project's venv python.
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
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "host" / "plant"))
import bridges  # noqa: E402  (stdlib only)

N = bridges.NJOINTS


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


def run_ref(path, scene):
    import plant   # the host plant (host/plant/plant.py): needs mujoco and numpy
    p = plant.Plant(scene)
    for i, (mode, val, gt, gf) in enumerate(read_cmds(path)):
        p.apply_cmd(bridges.ArmCmd(i, mode, val, gt, gf, i + 1))
        p.step()
        print(state_line(p.state(i + 1)))


def run_drive(path, host, cmd_port, state_port):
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


def parse_states(path):
    rows = []
    for line in Path(path).read_text().splitlines():
        p = line.split()
        if p and p[0] == "state":
            rows.append((int(p[1]), int(p[2]), int(p[3]), [float(x) for x in p[4:]]))
    return rows


def run_compare(a_path, b_path):
    a, b = parse_states(a_path), parse_states(b_path)
    if len(a) != len(b):
        sys.exit(f"compare: {len(a)} states against {len(b)}")
    groups = {"q": range(0, 7), "qd": range(7, 14), "tau": range(14, 21), "grip": range(21, 22)}
    worst = {g: 0.0 for g in groups}
    at = {g: {} for g in groups}
    flags_diff = id_diff = 0
    for k, ((ta, fa, ra, va), (tb, fb, rb, vb)) in enumerate(zip(a, b)):
        flags_diff += fa != fb
        id_diff += (ta, ra) != (tb, rb)
        for g, idx in groups.items():
            d = max(abs(va[i] - vb[i]) for i in idx)
            worst[g] = max(worst[g], d)
            if k + 1 in (100, 400, 700, len(a)):
                at[g][k + 1] = d
    print(f"states compared: {len(a)}; tick or req_id mismatches: {id_diff}; "
          f"flag mismatches: {flags_diff}")
    for g in groups:
        marks = "  ".join(f"tick {t}: {d:.3e}" for t, d in sorted(at[g].items()))
        print(f"max |{g:<4} diff| over all ticks = {worst[g]:.3e}   ({marks})")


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
    elif len(argv) == 4 and argv[1] == "ref":
        run_ref(argv[2], argv[3])
    elif len(argv) == 6 and argv[1] == "drive":
        run_drive(argv[2], argv[3], int(argv[4]), int(argv[5]))
    elif len(argv) == 4 and argv[1] == "compare":
        run_compare(argv[2], argv[3])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv)
