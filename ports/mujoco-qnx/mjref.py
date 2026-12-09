"""Host reference and comparison for the QNX MuJoCo port (ports/mujoco-qnx/test/mjtest.c).

  python mjref.py run <model.xml> [steps]      same steps, same output lines as mjtest
  python mjref.py compare <host.txt> <qnx.txt> max |qpos| and |qvel| difference, row by row

Run it with the project's venv python (mujoco 4.1.0). It only reads the model; it writes to stdout.
"""
import sys
import time

import mujoco


def run(path, steps):
    m = mujoco.MjModel.from_xml_path(path)
    d = mujoco.MjData(m)
    if m.nkey > 0:
        mujoco.mj_resetDataKeyframe(m, d, 0)
    t0 = time.perf_counter()
    for _ in range(steps):
        mujoco.mj_step(m, d)
    wall = time.perf_counter() - t0
    print("version", mujoco.mj_versionString())
    print("model nq=%d nv=%d nu=%d nbody=%d ngeom=%d nmesh=%d nkey=%d dt=%.17g"
          % (m.nq, m.nv, m.nu, m.nbody, m.ngeom, m.nmesh, m.nkey, m.opt.timestep))
    print("steps %d time %.17g ncon %d" % (steps, d.time, d.ncon))
    for i, v in enumerate(d.qpos):
        print("qpos %d %.17g" % (i, v))
    for i, v in enumerate(d.qvel):
        print("qvel %d %.17g" % (i, v))
    print("wall_s %.6f" % wall)


def parse(path):
    rows, head = {}, {}
    with open(path) as f:
        for line in f:
            p = line.split()
            if not p:
                continue
            if p[0] in ("qpos", "qvel"):
                rows[(p[0], int(p[1]))] = float(p[2])
            elif p[0] in ("version", "model", "steps", "wall_s"):
                head[p[0]] = " ".join(p[1:])
    return head, rows


def compare(a_path, b_path):
    ha, ra = parse(a_path)
    hb, rb = parse(b_path)
    if ra.keys() != rb.keys():
        print("MISMATCH: different number of qpos/qvel rows", len(ra), len(rb))
        return 1
    for k in ("version", "model", "steps"):
        print("%-8s %s | %s | %s" % (k, "same" if ha.get(k) == hb.get(k) else "DIFF", ha.get(k), hb.get(k)))
    worst = {"qpos": (0.0, -1), "qvel": (0.0, -1)}
    exact = 0
    for (kind, i), va in ra.items():
        diff = abs(va - rb[(kind, i)])
        exact += diff == 0.0
        if diff > worst[kind][0]:
            worst[kind] = (diff, i)
    for kind in ("qpos", "qvel"):
        print("max |%s diff| = %.3e at index %d" % (kind, worst[kind][0], worst[kind][1]))
    print("rows bit-identical: %d of %d" % (exact, len(ra)))
    print("wall_s: %s | %s" % (ha.get("wall_s"), hb.get("wall_s")))
    return 0


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "run":
        run(sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 1000)
    elif len(sys.argv) == 4 and sys.argv[1] == "compare":
        sys.exit(compare(sys.argv[2], sys.argv[3]))
    else:
        sys.exit(__doc__)
