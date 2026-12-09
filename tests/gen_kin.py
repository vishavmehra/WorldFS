"""Generate the arm parameters and forward-kinematics test cases from the arm model.

Run from the repository root:
    python tests/gen_kin.py --model <path to panda.xml>
(the default path is host/plant/models/menagerie/franka_emika_panda/panda.xml under the root).

Writes:
    qnx/plan/arm_model.gen.h     link transforms, joint axes, tool offset, masses (for kin.c, L8)
    qnx/common/arm_limits.gen.h  joint position and torque limits (included by config.h)
    tests/unit/kin_cases.gen.h   200 random q with MuJoCo's poses (checked by test_kin_fk.c)
    tests/unit/kin_gravity.gen.h 1000 random q, payloads and MuJoCo's gravity torque
                                 (checked by test_kin_gravity.c)

Nothing is invented: every number is read from the model, except the four limits the model does
not have (speed, acceleration, jerk, command rate). Those keep their old values and say PLACEHOLDER.
If the model cannot be loaded or does not have the expected structure the script stops.
Floats are written with repr(), which round-trips exactly. Fixed seed: the output is the same on
every run.
"""
import argparse
import copy
import pathlib
import sys

import mujoco
import numpy as np

SEED = 20261208
NJ = 7
NCASES = 200
NGRAV = 1000
ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_MODEL = ROOT / "host/plant/models/menagerie/franka_emika_panda/panda.xml"

# Not in the model: kept from the earlier hand-written header. Each says why it is a placeholder.
QD_MAX = [2.175, 2.175, 2.175, 2.175, 2.61, 2.61, 2.61]
QDD_MAX = [10.0] * NJ
QDDD_MAX = [100.0] * NJ
CMD_RATE_FRAC = 0.5


def f(x):
    return repr(float(x))


def fmt_vec(v):
    return "{" + ", ".join(f(x) for x in v) + "}"


def arr1(decl, v, width=100):
    """'static const double NAME[n] = {a, b, c};' wrapped so no line passes `width` columns."""
    items = [f(x) for x in v]
    one = decl + " = {" + ", ".join(items) + "};"
    if len(one) <= width:
        return one
    out, line = [decl + " = {"], "   "
    for k, it in enumerate(items):
        tok = " " + it + ("," if k < len(items) - 1 else "")
        if len(line) + len(tok) > width:
            out.append(line)
            line = "   "
        line += tok
    out.append(line)
    out.append("};")
    return "\n".join(out)


def fmt_mat(rows, indent="    "):
    return "{\n" + "\n".join(indent + fmt_vec(r) + "," for r in rows) + "\n}"


def quat_mat(q):
    r = np.zeros(9)
    mujoco.mju_quat2Mat(r, np.asarray(q, dtype=float))
    return r.reshape(3, 3)


def load(path):
    try:
        m = mujoco.MjModel.from_xml_path(str(path))
    except Exception as e:                 # noqa: BLE001 - report and stop, never guess
        sys.exit("gen_kin.py: cannot load the arm model %s: %s" % (path, e))
    return m


class Arm:
    """The seven hinge joints, their bodies and the hand, read from the model and checked."""

    def __init__(self, m):
        self.m = m
        self.base = m.body("link0").id
        assert m.body_parentid[self.base] == 0, "link0 must hang off the world"
        # The arm base is the bench frame (glossary 12c), so link0 must sit at the world origin.
        assert np.allclose(m.body_pos[self.base], 0) and np.allclose(m.body_quat[self.base],
                                                                     [1, 0, 0, 0])
        self.bodies, self.joints = [], []
        parent = self.base
        for i in range(1, NJ + 1):
            b = m.body("link%d" % i).id
            j = m.joint("joint%d" % i).id
            assert m.body_parentid[b] == parent, "link%d is not a child of the previous link" % i
            assert m.jnt_bodyid[j] == b and m.body_jntnum[b] == 1
            assert m.jnt_type[j] == mujoco.mjtJoint.mjJNT_HINGE, "joint%d is not a hinge" % i
            assert np.allclose(m.jnt_pos[j], 0), "joint%d is not at its body origin" % i
            assert m.jnt_limited[j], "joint%d has no range" % i
            self.bodies.append(b)
            self.joints.append(j)
            parent = b
        self.hand = m.body("hand").id
        assert m.body_parentid[self.hand] == self.bodies[-1]
        self.fingers = [m.body("left_finger").id, m.body("right_finger").id]
        for fb in self.fingers:
            assert m.body_parentid[fb] == self.hand
        self.tip_z_finger = self.finger_tip_z()
        self.pad_z_finger = self.finger_pad_z()
        # Tool point in the hand frame: midway between the two finger pad centres. Each pad centre
        # lies on its finger's own z axis; the fingers face each other (the right one is turned
        # 180 degrees about z), so the midpoint is on the hand z axis whatever the opening. The
        # pad centre, not the fingertip: the pads are what holds an object, and the mesh of the
        # finger reaches past them (0.0539 against 0.053 for the pads' upper edge, 0.0445 for
        # their middle), so with the fingertip as the tool point an object was held a pad's half
        # height (8.5 mm and the rest) lower than the planner thought.
        tips = []
        for fb in self.fingers:
            p = m.body_pos[fb] + quat_mat(m.body_quat[fb]) @ np.array([0, 0, self.pad_z_finger])
            tips.append(p)
        mid = 0.5 * (tips[0] + tips[1])
        assert abs(mid[0]) < 1e-12 and abs(mid[1]) < 1e-12, "fingertip midpoint is off the axis"
        self.tool_in_hand = np.array([0.0, 0.0, mid[2]])

    def finger_tip_z(self):
        """Largest z, in the finger's own frame, of any collision geometry of a finger.

        Meshes: every vertex. Boxes: every corner. Both fingers are the same shape, so the
        left finger gives the answer; the right one is asserted to agree."""
        m = self.m
        zs = []
        for fb in self.fingers:
            best = -np.inf
            for g in range(m.ngeom):
                if m.geom_bodyid[g] != fb or not (m.geom_contype[g] or m.geom_conaffinity[g]):
                    continue
                R = quat_mat(m.geom_quat[g])
                if m.geom_type[g] == mujoco.mjtGeom.mjGEOM_MESH:
                    mid = m.geom_dataid[g]
                    a, n = m.mesh_vertadr[mid], m.mesh_vertnum[mid]
                    pts = m.mesh_vert[a:a + n]
                elif m.geom_type[g] == mujoco.mjtGeom.mjGEOM_BOX:
                    s = m.geom_size[g]
                    pts = np.array([[sx * s[0], sy * s[1], sz * s[2]]
                                    for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)])
                else:
                    sys.exit("gen_kin.py: unexpected finger geometry type %d" % m.geom_type[g])
                best = max(best, float((m.geom_pos[g] + pts @ R.T)[:, 2].max()))
            zs.append(best)
        assert abs(zs[0] - zs[1]) < 1e-9, "the two fingers differ in length"
        return zs[0]

    def finger_pad_z(self):
        """Middle, in the finger's own z, of the finger's contact pads: the boxes of its collision
        geometry, which are the fingertip pads of the model (the mesh is the finger's body).
        Both fingers are the same shape, so the left finger gives the answer; the right one is
        asserted to agree."""
        m = self.m
        mids = []
        for fb in self.fingers:
            lo, hi = np.inf, -np.inf
            for g in range(m.ngeom):
                if (m.geom_bodyid[g] != fb or not (m.geom_contype[g] or m.geom_conaffinity[g])
                        or m.geom_type[g] != mujoco.mjtGeom.mjGEOM_BOX):
                    continue
                R = quat_mat(m.geom_quat[g])
                s = m.geom_size[g]
                pts = np.array([[sx * s[0], sy * s[1], sz * s[2]]
                                for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)])
                z = (m.geom_pos[g] + pts @ R.T)[:, 2]
                lo, hi = min(lo, float(z.min())), max(hi, float(z.max()))
            assert hi > lo, "finger %d has no contact pad box" % fb
            mids.append(0.5 * (lo + hi))
        assert abs(mids[0] - mids[1]) < 1e-9, "the two fingers' pads differ"
        return mids[0]

    # ---- parameters for arm_model.gen.h ----------------------------------------------------

    def link_pos(self):
        return [self.m.body_pos[b] for b in self.bodies]

    def link_quat(self):
        return [self.m.body_quat[b] for b in self.bodies]

    def joint_axis(self):
        return [self.m.jnt_axis[j] for j in self.joints]

    def tool_in_link7(self):
        m = self.m
        R = quat_mat(m.body_quat[self.hand])
        pos = m.body_pos[self.hand] + R @ self.tool_in_hand
        return pos, m.body_quat[self.hand].copy()

    def link_mass(self):
        return [float(self.m.body_mass[b]) for b in self.bodies]

    def link_com(self):
        return [self.m.body_ipos[b] for b in self.bodies]

    def hand_mass_com(self):
        """Hand plus both fingers as one mass in the link7 frame. The fingers move by equal and
        opposite amounts (the model ties them together), so the opening does not move this."""
        m = self.m
        Rh = quat_mat(m.body_quat[self.hand])
        parts = [(float(m.body_mass[self.hand]), m.body_ipos[self.hand])]
        for fb in self.fingers:
            c = m.body_pos[fb] + quat_mat(m.body_quat[fb]) @ m.body_ipos[fb]
            parts.append((float(m.body_mass[fb]), c))
        mass = sum(p[0] for p in parts)
        com_h = sum(p[0] * np.asarray(p[1]) for p in parts) / mass
        return mass, m.body_pos[self.hand] + Rh @ com_h

    def gravity(self):
        return [float(x) for x in self.m.opt.gravity]

    # ---- limits ----------------------------------------------------------------------------

    def q_range(self):
        r = np.array([self.m.jnt_range[j] for j in self.joints])
        return r[:, 0], r[:, 1]

    def tau_max(self):
        m = self.m
        out = []
        for j in self.joints:
            acts = [a for a in range(m.nu) if m.actuator_trntype[a] == mujoco.mjtTrn.mjTRN_JOINT
                    and m.actuator_trnid[a, 0] == j]
            assert len(acts) == 1, "joint %d needs exactly one actuator" % j
            a = acts[0]
            assert m.actuator_forcelimited[a], "actuator %d has no forcerange" % a
            lo, hi = m.actuator_forcerange[a]
            assert lo == -hi, "asymmetric forcerange"
            out.append(float(hi))
        return out

    # ---- MuJoCo reference poses -------------------------------------------------------------

    def reference(self, d, q, grip):
        """Poses after mj_kinematics: link1..link7 and the tool point, as 8 rows (p, q)."""
        m = self.m
        d.qpos[:] = 0.0
        d.qpos[:NJ] = q
        d.qpos[NJ:NJ + 2] = grip            # both fingers open by the same amount
        mujoco.mj_kinematics(m, d)
        rows = [np.concatenate([d.xpos[b], d.xquat[b]]) for b in self.bodies]
        tips = [d.xpos[fb] + d.xmat[fb].reshape(3, 3) @ np.array([0, 0, self.pad_z_finger])
                for fb in self.fingers]
        rows.append(np.concatenate([0.5 * (tips[0] + tips[1]), d.xquat[self.hand]]))
        return rows


class GravityRef:
    """MuJoCo's gravity torque at rest, with and without a point payload on the gripper.

    qfrc_bias at qvel = 0 is the torque each joint must supply to hold the arm still. The
    payload is added the way a model edit would: in a copy of the model the hand body's mass
    becomes hand + payload and its centre of mass moves to the mass-weighted point. Inertia is
    left alone, because at rest gravity does not depend on it. Both fingers open by the same
    amount in every case (the hand mass in arm_model.gen.h must not depend on it)."""

    def __init__(self, arm):
        self.arm = arm
        self.m0 = arm.m
        self.d0 = mujoco.MjData(arm.m)
        self.m1 = copy.deepcopy(arm.m)
        self.d1 = mujoco.MjData(self.m1)
        self.hand_mass = float(arm.m.body_mass[arm.hand])
        self.hand_ipos = arm.m.body_ipos[arm.hand].copy()

    def bias(self, m, d, q, grip):
        d.qpos[:] = 0.0
        d.qpos[:NJ] = q
        d.qpos[NJ:NJ + 2] = grip
        d.qvel[:] = 0.0
        mujoco.mj_forward(m, d)
        return d.qfrc_bias[:NJ].copy()

    def torque(self, q, grip, mass, com_tool):
        """(tau without the payload, tau with it); com_tool is in the tool frame."""
        arm = self.arm
        tau0 = self.bias(self.m0, self.d0, q, grip)
        # Tool frame = hand frame shifted along z (same orientation), so the payload point in
        # the hand frame is the shift plus the point in the tool frame.
        com_hand = arm.tool_in_hand + np.asarray(com_tool)
        total = self.hand_mass + mass
        self.m1.body_mass[arm.hand] = total
        self.m1.body_ipos[arm.hand] = (self.hand_mass * self.hand_ipos + mass * com_hand) / total
        return tau0, self.bias(self.m1, self.d1, q, grip)


def write(path, text):
    pathlib.Path(path).write_text(text, newline="\n")
    print("wrote %s (%d bytes)" % (path, pathlib.Path(path).stat().st_size))


def gen_model_header(arm):
    tool_p, tool_q = arm.tool_in_link7()
    hand_m, hand_c = arm.hand_mass_com()
    return f"""/* qnx/plan/arm_model.gen.h
 *
 * GENERATED by tests/gen_kin.py, do not edit. Source: the arm model panda.xml, read with MuJoCo
 * {mujoco.__version__}. Pure data for kin.c and for the gravity term in the controller.
 *
 * Index i = 0..6 is link i+1 (joint i+1 turns it). Link i+1 sits in link i's frame (the base,
 * link 0, for i = 0); the joint turns about WFS_ARM_JOINT_AXIS[i], given in the link's own frame
 * and passing through the link's origin. Quaternions are (w, x, y, z), unit length.
 */
#ifndef WFS_ARM_MODEL_GEN_H
#define WFS_ARM_MODEL_GEN_H

/* Origin of link i+1 in its parent's frame, m (the link at joint angle 0). */
static const double WFS_ARM_LINK_POS[7][3] = {fmt_mat(arm.link_pos())};

/* Orientation of link i+1 in its parent's frame at joint angle 0. */
static const double WFS_ARM_LINK_QUAT[7][4] = {fmt_mat(arm.link_quat())};

/* Joint axis in the link's own frame. */
static const double WFS_ARM_JOINT_AXIS[7][3] = {fmt_mat(arm.joint_axis())};

/* Tool point in the link 7 frame. How it is derived: the hand body sits at the model's hand
 * offset from link 7; each finger is a body whose own z axis points out of the gripper; the
 * pad centre is the middle, in the finger frame, of the z range of the boxes of the finger's
 * collision geometry, the fingertip pads ({f(arm.pad_z_finger)} m; the finger's mesh reaches
 * to {f(arm.tip_z_finger)} m, the fingertip); the tool point is the midpoint of the two pad
 * centres, which lies on the hand z axis for any opening. Orientation is the hand frame: z out
 * of the gripper along the approach direction, y along the jaw opening. */
{arr1('static const double WFS_ARM_TOOL_POS[3]', tool_p)}
{arr1('static const double WFS_ARM_TOOL_QUAT[4]', tool_q)}

/* How far the fingertip, the lowest point of the finger's mesh, is past the tool point along the
 * tool z axis (the pad centre): {f(arm.tip_z_finger - arm.pad_z_finger)} m. The planner keeps
 * this far from a surface it must not touch (grasp height, contact stages); the capsules of
 * the fingers (arm_capsules.gen.h) reach further and are only for the clearance margin. */
static const double WFS_ARM_FINGERTIP_BELOW_TOOL_M = {f(arm.tip_z_finger - arm.pad_z_finger)};

/* Mass, kg, of link i+1 alone (the hand is separate, below). */
{arr1('static const double WFS_ARM_LINK_MASS_KG[7]', arm.link_mass())}

/* Centre of mass of link i+1 in its own frame, m. */
static const double WFS_ARM_LINK_COM[7][3] = {fmt_mat(arm.link_com())};

/* Hand plus both fingers as one mass, riding on link 7: mass, kg, and centre of mass in the
 * link 7 frame, m. The fingers open by equal and opposite amounts, so the opening leaves the
 * centre of mass where it is. */
#define WFS_ARM_HAND_MASS_KG {f(hand_m)}
{arr1('static const double WFS_ARM_HAND_COM[3]', hand_c)}

/* Gravity, m/s^2, in the bench frame, as the model has it (opt.gravity). kin_compute_gravity
 * reads it from here so no file types 9.81 again. */
{arr1('static const double WFS_ARM_GRAVITY[3]', arm.gravity())}

#endif /* WFS_ARM_MODEL_GEN_H */
"""


def gen_limits_header(arm):
    lo, hi = arm.q_range()
    return f"""/* qnx/common/arm_limits.gen.h
 *
 * GENERATED by tests/gen_kin.py from the arm model panda.xml, do not edit.
 * Position and torque limits are read from the model. Speed, acceleration, jerk and command-rate
 * limits are not in the model: they keep the earlier values and are marked PLACEHOLDER.
 */
#ifndef WFS_ARM_LIMITS_GEN_H
#define WFS_ARM_LIMITS_GEN_H

/* Joint position limits, rad. From the joint ranges of the model. */
{arr1('static const double WFS_ARM_Q_MIN[7]', lo)}
{arr1('static const double WFS_ARM_Q_MAX[7]', hi)}

/* Joint velocity limits, rad/s. PLACEHOLDER: the model has no velocity limit (its actuators
 * are position servos); these are the published limits of a common 7-joint research arm. */
{arr1('static const double WFS_ARM_QD_MAX[7]', QD_MAX)}

/* Joint acceleration limits, rad/s^2. PLACEHOLDER: not in the model. config-thresholds 3:
 * "10 rad/s^2 if absent". */
{arr1('static const double WFS_ARM_QDD_MAX[7]', QDD_MAX)}

/* Joint jerk limits, rad/s^3. PLACEHOLDER: not in the model. config-thresholds 3: a guess. */
{arr1('static const double WFS_ARM_QDDD_MAX[7]', QDDD_MAX)}

/* Joint torque limits, N*m. From the forcerange of each joint's actuator in the model. */
{arr1('static const double WFS_ARM_TAU_MAX[7]', arm.tau_max())}

/* Largest command change per tick as a fraction of the limit. PLACEHOLDER: not in the model.
 * config-thresholds 3: "0.5 x limit per tick". */
#define WFS_ARM_CMD_RATE_FRAC {CMD_RATE_FRAC}

#endif /* WFS_ARM_LIMITS_GEN_H */
"""


def gen_cases_header(arm, d):
    rng = np.random.default_rng(SEED)
    lo, hi = arm.q_range()
    qs, poses = [], []
    for _ in range(NCASES):
        q = rng.uniform(lo, hi)
        grip = rng.uniform(0.0, 0.04)
        qs.append(q)
        poses.append(arm.reference(d, q, grip))
    lines = [
        "/* GENERATED by tests/gen_kin.py (seed %d), do not edit." % SEED,
        " * %d random joint vectors inside the limits, with the pose MuJoCo gives (mj_kinematics)" %
        NCASES,
        " * for link 1..7 and the tool point, in the bench frame (the arm base: link 0 sits at the",
        " * world origin in the model). The gripper opening is random per case: the tool point",
        " * must not depend on it. Pose row = px, py, pz, qw, qx, qy, qz. */",
        "#ifndef WFS_KIN_CASES_GEN_H",
        "#define WFS_KIN_CASES_GEN_H",
        "",
        "#define KIN_NCASES %d" % NCASES,
        "",
        "static const double KIN_Q[KIN_NCASES][7] = {",
    ]
    lines += ["    " + fmt_vec(q) + "," for q in qs]
    lines += ["};", "",
              "/* [case][0..6] = link 1..7, [case][7] = tool point. */",
              "static const double KIN_POSE[KIN_NCASES][8][7] = {"]
    for rows in poses:
        lines.append("    {")
        lines += ["        " + fmt_vec(r) + "," for r in rows]
        lines.append("    },")
    lines += ["};", "", "#endif /* WFS_KIN_CASES_GEN_H */", ""]
    return "\n".join(lines)


def gen_gravity_header(arm):
    ref = GravityRef(arm)
    rng = np.random.default_rng(SEED + 1)           # its own stream: kin_cases.gen.h is unchanged
    lo, hi = arm.q_range()
    qs, masses, coms, tau0, tau1 = [], [], [], [], []
    for n in range(NGRAV):
        q = rng.uniform(lo, hi)
        grip = rng.uniform(0.0, 0.04)
        mass = 0.0 if n % 5 == 0 else float(rng.uniform(0.05, 2.0))
        # A quarter of the payloads sit exactly at the tool point: that is what a NULL
        # payload_com_tool means in the C call, so that path is checked against MuJoCo too.
        com = np.zeros(3) if n % 4 == 0 else rng.uniform([-0.05, -0.05, -0.10],
                                                         [0.05, 0.05, 0.05])
        t0, t1 = ref.torque(q, grip, mass, com)
        qs.append(q), masses.append(mass), coms.append(com), tau0.append(t0), tau1.append(t1)
    lines = [
        "/* GENERATED by tests/gen_kin.py (seed %d + 1), do not edit." % SEED,
        " * %d random joint vectors inside the limits, each with a payload (mass, kg, and centre" %
        NGRAV,
        " * of mass in the tool frame, m; every fifth case has no payload, every fourth is at the",
        " * tool point) and the gravity torque MuJoCo gives (qfrc_bias at qvel = 0, N*m):",
        " * KIN_G_TAU0 without the payload, KIN_G_TAU1 with it (the payload added to the hand body",
        " * of a copy of the model, same way kin_compute_gravity adds it). */",
        "#ifndef WFS_KIN_GRAVITY_GEN_H",
        "#define WFS_KIN_GRAVITY_GEN_H",
        "",
        "#define KIN_G_NCASES %d" % NGRAV,
        "",
        "static const double KIN_G_Q[KIN_G_NCASES][7] = {",
    ]
    lines += ["    " + fmt_vec(x) + "," for x in qs]
    lines += ["};", "", arr1("static const double KIN_G_MASS[KIN_G_NCASES]", masses), "",
              "static const double KIN_G_COM[KIN_G_NCASES][3] = {"]
    lines += ["    " + fmt_vec(x) + "," for x in coms]
    lines += ["};", "", "static const double KIN_G_TAU0[KIN_G_NCASES][7] = {"]
    lines += ["    " + fmt_vec(x) + "," for x in tau0]
    lines += ["};", "", "static const double KIN_G_TAU1[KIN_G_NCASES][7] = {"]
    lines += ["    " + fmt_vec(x) + "," for x in tau1]
    lines += ["};", "", "#endif /* WFS_KIN_GRAVITY_GEN_H */", ""]
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--model", default=str(DEFAULT_MODEL))
    ap.add_argument("--root", default=str(ROOT), help="repository root to write into")
    a = ap.parse_args()
    root = pathlib.Path(a.root)
    m = load(a.model)
    arm = Arm(m)
    d = mujoco.MjData(m)
    write(root / "qnx/plan/arm_model.gen.h", gen_model_header(arm))
    write(root / "qnx/common/arm_limits.gen.h", gen_limits_header(arm))
    write(root / "tests/unit/kin_cases.gen.h", gen_cases_header(arm, d))
    write(root / "tests/unit/kin_gravity.gen.h", gen_gravity_header(arm))
    tp, _ = arm.tool_in_link7()
    print("tool point in link 7 frame: %s  (pad centre z in finger frame %.6f, fingertip %.6f)"
          % (tp, arm.pad_z_finger, arm.tip_z_finger))
    return 0


if __name__ == "__main__":
    sys.exit(main())
