"""Self-collision clearance of the arm at a joint pose, by the planner's own rule.

The planner (qnx/plan/collide.c, collide_check_self) places the capsules of
qnx/plan/arm_capsules.gen.h on the arm's kinematic frames and refuses a pose when any pair marked in
WFS_ARM_SELF_CHECK is closer than WFS_COLLISION_MARGIN_M. This file repeats that rule on the plant:
the frames come from MuJoCo's body frames of the arm model (not from qnx/plan/kin.c), so it also
checks the planner's kinematics. The parked pose must clear the margin by PARK_SLACK_M.

    python host/plant/park_check.py [q1 ... q7]      (no arguments: WFS_ARM_PARK_Q of config.h)
"""
import re
import sys

import mujoco
import numpy as np

import cfg
import plant
import scene

PARK_SLACK_M = 0.005     # the rest pose clears the planner's margin by this much (Opus ruling)
HEADER = cfg.REPO / "qnx" / "plan" / "arm_capsules.gen.h"
_CAPS = re.compile(r"\{(\d+), \{([^}]*)\}, \{([^}]*)\}, ([-0-9.e+]+)\},\s*/\* (\w+) \*/")
_ROW = re.compile(r"\{([01](?:,[01])*)\},\s*/\* (\w+) \*/")


def load_capsules(path=HEADER):
    """(frame[], a[], b[], r[], names[], check[][]) from the generated header."""
    text = path.read_text()
    caps = [(int(f), np.array(a.split(","), float), np.array(b.split(","), float), float(r), n)
            for f, a, b, r, n in _CAPS.findall(text)]
    check = np.array([[int(v) for v in row.split(",")] for row, _ in _ROW.findall(text)])
    assert len(caps) == check.shape[0] == check.shape[1], "capsule table not parsed"
    return caps, check


def seg_seg_dist(p1, q1, p2, q2):
    """Smallest distance between segments p1q1 and p2q2 (Ericson, Real-Time Collision Detection)."""
    d1, d2, r = q1 - p1, q2 - p2, p1 - p2
    a, e, f = d1 @ d1, d2 @ d2, d2 @ r
    if a < 1e-18 and e < 1e-18:
        return float(np.linalg.norm(r))
    if a < 1e-18:
        s, t = 0.0, np.clip(f / e, 0, 1)
    else:
        c = d1 @ r
        if e < 1e-18:
            s, t = np.clip(-c / a, 0, 1), 0.0
        else:
            b = d1 @ d2
            den = a * e - b * b
            s = np.clip((b * f - c * e) / den, 0, 1) if den > 1e-18 else 0.0
            t = (b * s + f) / e
            if t < 0:
                t, s = 0.0, np.clip(-c / a, 0, 1)
            elif t > 1:
                t, s = 1.0, np.clip((b - c) / a, 0, 1)
    return float(np.linalg.norm((p1 + d1 * s) - (p2 + d2 * t)))


def self_clearance(model, data, q, qadr, caps_check=None):
    """(smallest clearance in metres over the checked pairs, (name, name)) with the arm at q."""
    caps, check = caps_check or load_capsules()
    d = mujoco.MjData(model)
    d.qpos[:] = data.qpos
    d.qpos[qadr] = q
    mujoco.mj_forward(model, d)
    bodies = [mujoco.mj_name2id(model, mujoco.mjtObj.mjOBJ_BODY, f"{scene.ARM_PREFIX}link{i}")
              for i in range(8)]
    placed = []
    for frame, a, b, r, _ in caps:
        R, p = d.xmat[bodies[frame]].reshape(3, 3), d.xpos[bodies[frame]]
        placed.append((R @ a + p, R @ b + p, r))
    best, pair = 1e9, None
    for i in range(len(caps)):
        for j in range(i + 1, len(caps)):
            if check[i][j]:
                clear = seg_seg_dist(*placed[i][:2], *placed[j][:2]) - placed[i][2] - placed[j][2]
                if clear < best:
                    best, pair = clear, (caps[i][4], caps[j][4])
    return best, pair


def main(argv):
    q = tuple(float(v) for v in argv) if argv else cfg.get_array("WFS_ARM_PARK_Q")
    p = plant.Plant(cfg.REPO / "data" / "warehouse_scene.xml")
    best, pair = self_clearance(p.model, p.data, q, p.qadr)
    lo, hi = p.model.jnt_range[p.qadr, 0], p.model.jnt_range[p.qadr, 1]
    margin = float(np.min(np.minimum(np.asarray(q) - lo, hi - np.asarray(q))))
    need = cfg.get("WFS_COLLISION_MARGIN_M") + PARK_SLACK_M
    print(f"q = {np.round(q, 3).tolist()}")
    print(f"smallest pair clearance {1000 * best:.2f} mm ({pair[0]} - {pair[1]}); "
          f"planner margin {1000 * cfg.get('WFS_COLLISION_MARGIN_M'):.0f} mm, need {1000 * need:.0f} mm")
    print(f"smallest distance to a joint limit {margin:.3f} rad")
    return 0 if best >= need and margin >= 0.1 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
