"""How much mass the gripper holds at a given force, measured in the simulated plant.

    python tests/py/grip_margin.py            # the table
    pytest tests/py/test_grip_margin.py       # the same measurement, two checks on it

Host simulation only: MuJoCo contacts and the plant's own force-limited finger law. It says
nothing about a real hand. The numbers come from the plant as it is checked out (finger and
object friction, finger gains), so they move when the plant's gripper changes.

Method. The arm stands at HOME_Q in position mode. A cylinder is put between the open fingers,
held up by an external force equal to its weight while the fingers close with a per-finger force
limit F. The support is then ramped away and an extra downward force m * a is applied to the
object (the inertial force of a hand that accelerates upward at a), and the object is watched
for HOLD_S. It is held if it slid less than SLIP_LIMIT_M. The largest held mass is found by
bisection.
"""
import argparse
import re

import conftest  # noqa: F401  puts host/plant on sys.path and finds the arm model
import mujoco
import numpy as np

import bridges
import cfg
import plant

XML = cfg.REPO / "data" / "warehouse_scene.xml"
OBJECT = "gear"            # the body that is reshaped and weighed for the test
RADIUS_M = 0.030           # cylinder radius: 60 mm across, inside the 80 mm opening
HALF_HEIGHT_M = 0.020
OPEN_PHASE_S, CLOSE_PHASE_S, RAMP_S, SETTLE_S, HOLD_S = 0.10, 0.40, 0.05, 0.20, 1.0
SLIP_LIMIT_M = 0.025       # slid further than this during HOLD_S means not held: a pad is
                           # 17 mm tall, so the object is leaving it
MASS_LO_KG, MASS_HI_KG = 0.05, 8.0
MASS_STEP_KG = 0.01
FORCE_LO_N, FORCE_HI_N, FORCE_STEP_N = 2.0, 60.0, 0.25

# What the referee lets through: treated mass m * margin <= WFS_ARM_PAYLOAD_KG (payload.h).
REFEREE_MAX_KG = {
    "estimated": cfg.get("WFS_ARM_PAYLOAD_KG") / cfg.get("WFS_MASS_MARGIN_ESTIMATED"),
    "measured": cfg.get("WFS_ARM_PAYLOAD_KG") / cfg.get("WFS_MASS_MARGIN_MEASURED"),
}


def _qdd_max():
    text = (cfg.REPO / "qnx" / "common" / "arm_limits.gen.h").read_text()
    body = re.search(r"WFS_ARM_QDD_MAX\[\d+\]\s*=\s*\{([^}]*)\}", text).group(1)
    return np.array([float(x) for x in body.split(",")])


class Rig:
    def __init__(self):
        self.p = plant.Plant(XML)
        m = self.p.model
        self.body = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_BODY, OBJECT)
        self.geoms = [g for g in range(m.ngeom) if m.geom_bodyid[g] == self.body]
        self.mass0 = float(m.body_mass[self.body])
        self.inertia0 = m.body_inertia[self.body].copy()
        self.size0 = {g: m.geom_size[g].copy() for g in self.geoms}
        jnt = m.body_jntadr[self.body]
        self.qadr, self.dadr = m.jnt_qposadr[jnt], m.jnt_dofadr[jnt]
        left = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_BODY, "arm_left_finger")
        right = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_BODY, "arm_right_finger")
        self.pads = []
        for body in (left, right):
            gs = [g for g in self.p._finger_geoms
                  if m.geom_bodyid[g] == body and m.geom_contype[g] and m.geom_type[g] == 6]
            self.pads.append(max(gs, key=lambda g: np.prod(m.geom_size[g])))
        self.fingers = [g for g in self.p._finger_geoms if m.geom_contype[g]]   # pad and tip boxes
        self.pad_mu = float(max(m.geom_friction[g][0] for g in self.fingers))
        self.obj_mu = float(max(m.geom_friction[g][0] for g in self.geoms))
        self.g = float(-m.opt.gravity[2])

    def _shape(self, mass_kg):
        """The test cylinder, with this mass."""
        m = self.p.model
        for g in self.geoms:
            if m.geom_type[g] == mujoco.mjtGeom.mjGEOM_CYLINDER:
                m.geom_size[g][:2] = (RADIUS_M, HALF_HEIGHT_M)
        m.body_mass[self.body] = mass_kg
        m.body_inertia[self.body] = self.inertia0 * (mass_kg / self.mass0)
        mujoco.mj_setConst(m, mujoco.MjData(m))   # not p.data: it resets that to qpos0

    def _pad_centre(self):
        return np.mean([self.p.data.geom_xpos[g] for g in self.pads], axis=0)

    def trial(self, mass_kg, force_n, accel):
        """(held, slip_m, normal_n): one grasp of mass_kg at force_n per finger while the hand
        accelerates upward at accel m/s^2. slip_m is how far the object slid down the pads in
        the last HOLD_S, normal_n the mean contact normal force per finger just before the load
        is applied."""
        p = self.p
        m, d = p.model, p.data
        self._shape(mass_kg)
        p.reset()
        d.qpos[self.qadr:self.qadr + 7] = (*self._pad_centre(), 1, 0, 0, 0)
        d.qvel[self.dadr:self.dadr + 6] = 0
        mujoco.mj_forward(m, d)
        weight = mass_kg * self.g
        dt = p.dt

        def run(seconds, grip_m, f_n, support):
            for i in range(round(seconds / dt)):
                d.xfrc_applied[self.body, :] = 0
                d.xfrc_applied[self.body, 2] = support(i * dt)
                p.apply_cmd(bridges.ArmCmd(p.tick, bridges.MODE_POSITION, plant.HOME_Q,
                                           grip_m, f_n))
                p.step()

        run(OPEN_PHASE_S, cfg.get("WFS_ARM_GRIP_MAX_M"), force_n, lambda t: weight)
        run(CLOSE_PHASE_S, 0.0, force_n, lambda t: weight)
        normal = self._normal_per_finger()

        def height():
            return d.qpos[self.qadr + 2] - self._pad_centre()[2]

        run(RAMP_S, 0.0, force_n,
            lambda t: weight * (1 - t / RAMP_S) - mass_kg * accel * t / RAMP_S)
        run(SETTLE_S, 0.0, force_n, lambda t: -mass_kg * accel)   # the soft contacts give a little
        z0 = height()
        run(HOLD_S, 0.0, force_n, lambda t: -mass_kg * accel)
        slip = z0 - height()
        return slip < SLIP_LIMIT_M, float(slip), normal

    def _normal_per_finger(self):
        m, d = self.p.model, self.p.data
        total, f6 = 0.0, np.zeros(6)
        for i in range(d.ncon):
            c = d.contact[i]
            f1, f2 = c.geom1 in self.fingers, c.geom2 in self.fingers
            if (f1 and c.geom2 in self.geoms) or (f2 and c.geom1 in self.geoms):
                mujoco.mj_contactForce(m, d, i, f6)
                total += abs(f6[0])
        return total / 2

    def max_mass(self, force_n, accel):
        """Largest mass held, kg, to MASS_STEP_KG; 0 if even MASS_LO_KG slips."""
        if not self.trial(MASS_LO_KG, force_n, accel)[0]:
            return 0.0
        lo, hi = MASS_LO_KG, MASS_HI_KG
        if self.trial(hi, force_n, accel)[0]:
            return hi
        while hi - lo > MASS_STEP_KG:
            mid = (lo + hi) / 2
            lo, hi = (mid, hi) if self.trial(mid, force_n, accel)[0] else (lo, mid)
        return lo

    def min_force(self, mass_kg, accel):
        """Smallest per-finger force that holds mass_kg, N, to FORCE_STEP_N; FORCE_HI_N if even
        that slips."""
        lo, hi = FORCE_LO_N, FORCE_HI_N
        if self.trial(mass_kg, lo, accel)[0]:
            return lo
        if not self.trial(mass_kg, hi, accel)[0]:
            return hi
        while hi - lo > FORCE_STEP_N:
            mid = (lo + hi) / 2
            lo, hi = (lo, mid) if self.trial(mass_kg, mid, accel)[0] else (mid, hi)
        return hi

    def fragile_accel(self):
        """Upper bound on the hand's vertical acceleration on a fragile move at HOME_Q, m/s^2:
        every joint at the peak acceleration the trajectory allows (speed_frac * ACC_FRAC *
        QDD_MAX, speed_frac the referee's WFS_FRAGILE_SPEED_FRAC), all adding up. Centripetal
        terms are left out: the speeds are low."""
        p = self.p
        p.reset()
        hand = mujoco.mj_name2id(p.model, mujoco.mjtObj.mjOBJ_BODY, "arm_hand")
        jacp = np.zeros((3, p.model.nv))
        mujoco.mj_jacBody(p.model, p.data, jacp, None, hand)
        alpha = cfg.get("WFS_FRAGILE_SPEED_FRAC") * cfg.get("WFS_TRAJ_ACC_FRAC") * _qdd_max()
        return float(np.sum(np.abs(jacp[2, p.dadr]) * alpha))


# Two settings of the friction constraint. MuJoCo's default (impratio 1) lets a gripped object
# creep at a speed proportional to the load, and the plant uses it. impratio 10 makes the friction
# constraint stiff enough to act like Coulomb friction, so the held mass comes out near
# 2 * mu * F / (g + a): the physical limit, which the plant's default only approaches.
FRICTION_MODELS = (("plant as it is (impratio 1)", 1.0), ("stiff friction (impratio 10)", 10.0))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--forces", type=float, nargs="+",
                    default=[cfg.get("WFS_ARM_GRIP_FORCE_FRAGILE_N"),
                             cfg.get("WFS_ARM_GRIP_FORCE_N")])
    args = ap.parse_args()
    rig = Rig()
    a_frag = rig.fragile_accel()
    mu = max(rig.pad_mu, rig.obj_mu)
    ref = REFEREE_MAX_KG
    print(f"friction: finger {rig.pad_mu:.2f}, object {rig.obj_mu:.2f}, contact uses {mu:.2f}")
    print(f"fragile-move vertical acceleration bound at HOME_Q: {a_frag:.2f} m/s^2 "
          f"(g = {rig.g:.2f})")
    print(f"the referee passes a real mass up to {ref['estimated']:.2f} kg if estimated, "
          f"{ref['measured']:.2f} kg if measured")
    for name, impratio in FRICTION_MODELS:
        rig.p.model.opt.impratio = impratio
        print(f"\n{name}")
        print(f"  {'force N':>8} {'accel':>6} {'held kg':>8} {'theory kg':>10} {'normal N':>9}"
              f" {'/est max':>9} {'/meas max':>10}")
        for f in args.forces:
            for a in (0.0, a_frag):
                held = rig.max_mass(f, a)
                theory = 2 * mu * f / (rig.g + a)
                normal = rig.trial(MASS_LO_KG, f, a)[2]
                print(f"  {f:8.1f} {a:6.2f} {held:8.2f} {theory:10.2f} {normal:9.2f}"
                      f" {held / ref['estimated']:9.2f} {held / ref['measured']:10.2f}")
        for kind, mass in ref.items():
            print(f"  force per finger that holds {mass:.2f} kg ({kind}) at {a_frag:.2f} m/s^2: "
                  f"{rig.min_force(mass, a_frag):.2f} N")


if __name__ == "__main__":
    main()
