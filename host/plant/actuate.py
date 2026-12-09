"""What runs on the extra worlds of worlds.py: doors and switches that report their own state, an arm
rig for each arm of a cell, a planar mobile base, and a Cell that steps them all.

The plant's own class (plant.Plant) drives one arm with the prefix `arm_` and nothing else; it is
left alone. A world with a door or a lamp loads in it as it is, and ActuatorSet(plant.model,
plant.data) then works on the same model and data, because the plant steps whatever is in d.ctrl.
A world with two arms or a mobile base is run by Cell, which uses the plant's gripper law and its
constants (plant.GRIP_KP and the rest), so a gripper here behaves like the one there.

State codes are the ones of qnx/referee/actuate.h; tests/py/test_actuate_world.py checks them
against that header.

The state of a thing is what the plant measures, not what was asked for:
  door   the hinge angle: CLOSED at or below DOOR_CLOSED_RAD, OPEN at or above DOOR_OPEN_RAD,
         MOVING between
  lamp   the light's switch in the model (it has no inertia)
  mixer  the turntable's speed: ON from SPIN_ON_FRAC of the commanded speed up, OFF below
"""
import math
import struct

import mujoco
import numpy as np

import cfg
import plant
import scene
import worlds

# qnx/referee/actuate.h
KIND_DOOR, KIND_POWER = 1, 2
DOOR_CLOSED, DOOR_OPEN, DOOR_MOVING = 0, 1, 2
POWER_OFF, POWER_ON = 0, 1
ACTUATE_MAX = 32                                  # the table's capacity in that header
ACTUATORS_FMT = "<II" + "IIII" * ACTUATE_MAX      # wfs_actuators_t: n, pad, then 16-byte rows

rooms_const = worlds.rooms_const


def fold(a):
    """The angle a folded into (-pi, pi], as fold() in qnx/plan/rooms.c does."""
    r = (a + math.pi) % (2 * math.pi)
    if r <= 0.0:
        r += 2 * math.pi
    return r - math.pi


def _id(model, kind, name):
    i = mujoco.mj_name2id(model, kind, name)
    if i < 0:
        raise ValueError(f"model has no {kind.name} named {name!r}")
    return i


# ---- doors and switches ------------------------------------------------------------------------

class ActuatorSet:
    """The doors and switches of a model, found by name: `<n>_door_joint` with `<n>_door_act`,
    `<n>_light`, `<n>_spin` with `<n>_spin_act`. Works on any model that has them, or none."""

    def __init__(self, model, data):
        self.m, self.d = model, data
        J, A, L, G = (mujoco.mjtObj.mjOBJ_JOINT, mujoco.mjtObj.mjOBJ_ACTUATOR,
                      mujoco.mjtObj.mjOBJ_LIGHT, mujoco.mjtObj.mjOBJ_GEOM)
        names = lambda kind, n: [mujoco.mj_id2name(model, kind, i) for i in range(n)]  # noqa: E731
        self._door = {j[:-len("_door_joint")]: (model.jnt_qposadr[_id(model, J, j)],
                                                 _id(model, A, j[:-len("_joint")] + "_act"))
                      for j in names(J, model.njnt) if j and j.endswith("_door_joint")}
        self._light = {n[:-len("_light")]: (_id(model, L, n), _id(model, G, n[:-len("_light")] + "_bulb"))
                       for n in names(L, model.nlight) if n and n.endswith("_light")}
        self._spin = {j[:-len("_spin")]: (model.jnt_dofadr[_id(model, J, j)], _id(model, A, j + "_act"))
                      for j in names(J, model.njnt) if j and j.endswith("_spin")}
        self._dim = {n: model.geom_rgba[g].copy() for n, (_, g) in self._light.items()}
        self._lit = {n: np.array([1.0, 0.95, 0.55, 1.0]) for n in self._light}

    @property
    def doors(self):
        return sorted(self._door)

    @property
    def powers(self):
        return sorted(set(self._light) | set(self._spin))

    def reset(self):
        """Everything shut and off, as after plant.reset (which clears d.ctrl but not the lights)."""
        for n in self._door:
            self.set_door(n, False)
        for n in self.powers:
            self.set_power(n, False)

    # -- doors
    def door_angle(self, name):
        return float(self.d.qpos[self._door[name][0]])

    def door_state(self, name):
        a = self.door_angle(name)
        return DOOR_CLOSED if a <= worlds.DOOR_CLOSED_RAD else DOOR_OPEN if a >= worlds.DOOR_OPEN_RAD \
            else DOOR_MOVING

    def set_door(self, name, open_):
        self.d.ctrl[self._door[name][1]] = worlds.DOOR_OPEN_CMD_RAD if open_ else 0.0

    # -- switches
    def power_state(self, name):
        if name in self._light:
            return POWER_ON if self.m.light_active[self._light[name][0]] else POWER_OFF
        v = float(self.d.qvel[self._spin[name][0]])
        return POWER_ON if v >= worlds.SPIN_ON_FRAC * worlds.SPIN_CMD_RAD_S else POWER_OFF

    def set_power(self, name, on):
        if name in self._light:
            lid, gid = self._light[name]
            self.m.light_active[lid] = 1 if on else 0
            self.m.geom_rgba[gid] = self._lit[name] if on else self._dim[name]
        else:
            self.d.ctrl[self._spin[name][1]] = worlds.SPIN_CMD_RAD_S if on else 0.0

    # -- what the plant reports to the rest of the system
    def states(self):
        """[(name, kind, state)]: the doors, then the switches, each in name order."""
        return ([(n, KIND_DOOR, self.door_state(n)) for n in self.doors] +
                [(n, KIND_POWER, self.power_state(n)) for n in self.powers])

    def pack(self, ids):
        """The table as wfs_actuators_t bytes. ids maps a name to the target id the scene gives
        that place or object (the plant does not know the ids)."""
        rows = self.states()
        if len(rows) > ACTUATE_MAX:
            raise ValueError("more doors and switches than the table holds")
        flat = [v for n, kind, state in rows for v in (ids[n], kind, state, 0)]
        flat += [0] * (4 * ACTUATE_MAX - len(flat))
        return struct.pack(ACTUATORS_FMT, len(rows), 0, *flat)


# ---- an arm ------------------------------------------------------------------------------------

class ArmRig:
    """One arm of a model: position targets for its joints, and the plant's gripper law."""

    def __init__(self, model, data, prefix=scene.ARM_PREFIX):
        m, J, A, B = model, mujoco.mjtObj.mjOBJ_JOINT, mujoco.mjtObj.mjOBJ_ACTUATOR, mujoco.mjtObj.mjOBJ_BODY
        self.m, self.d, self.prefix = m, data, prefix
        n = plant.N
        jid = [_id(m, J, f"{prefix}joint{i + 1}") for i in range(n)]
        fid = [_id(m, J, f"{prefix}finger_joint{i + 1}") for i in range(2)]
        self.qadr = np.array([m.jnt_qposadr[j] for j in jid])
        self.fqadr = np.array([m.jnt_qposadr[j] for j in fid])
        self.fdadr = np.array([m.jnt_dofadr[j] for j in fid])
        act = [_id(m, A, f"{prefix}actuator{i + 1}") for i in range(n + 1)]
        self.act = np.array(act[:n])
        m.actuator_gainprm[act[n]] = 0    # the hand is driven through qfrc_applied
        m.actuator_biasprm[act[n]] = 0
        fingers = {_id(m, B, f"{prefix}left_finger"), _id(m, B, f"{prefix}right_finger")}
        for g in range(m.ngeom):
            if m.geom_bodyid[g] in fingers:
                m.geom_solimp[g] = [float(v) for v in scene.SOLIMP.split()]
                m.geom_condim[g] = plant.PAD_CONDIM
        self.bodies = {b for b in range(m.nbody)
                       if (mujoco.mj_id2name(m, B, b) or "").startswith(prefix)}
        self.q = np.array(plant.PARK_Q)
        self.grip_m = cfg.get("WFS_ARM_GRIP_MAX_M")
        self.force_n = cfg.get("WFS_ARM_GRIP_FORCE_N")
        self._gset = self.grip_m / 2

    def park(self):
        """The arm at the park pose, the hand open, the targets the same."""
        self.d.qpos[self.qadr] = plant.PARK_Q
        self.d.qpos[self.fqadr] = cfg.get("WFS_ARM_GRIP_MAX_M") / 2
        self._gset = cfg.get("WFS_ARM_GRIP_MAX_M") / 2
        self.command(plant.PARK_Q, cfg.get("WFS_ARM_GRIP_MAX_M"))

    def command(self, q, grip_m, force_n=None):
        self.q = np.asarray(q, float)
        self.grip_m = grip_m
        if force_n is not None:
            self.force_n = force_n

    def joints(self):
        return self.d.qpos[self.qadr].copy()

    def apply(self, dt):
        d = self.d
        d.ctrl[self.act] = self.q
        target = min(max(self.grip_m, 0.0), cfg.get("WFS_ARM_GRIP_MAX_M")) / 2
        self._gset += np.clip(target - self._gset, -plant.GRIP_V_MAX * dt, plant.GRIP_V_MAX * dt)
        f = plant.GRIP_KP * (self._gset - d.qpos[self.fqadr]) - plant.GRIP_KD * d.qvel[self.fdadr]
        f_max = max(self.force_n, 0.0)
        d.qfrc_applied[self.fdadr] = np.clip(f, -f_max, f_max)


# ---- the base ----------------------------------------------------------------------------------

class MobileBase:
    """The planar base of the rooms world: three joints, each with a stiff position servo."""

    def __init__(self, model, data):
        J, A = mujoco.mjtObj.mjOBJ_JOINT, mujoco.mjtObj.mjOBJ_ACTUATOR
        self.d = data
        self.qadr = np.array([model.jnt_qposadr[_id(model, J, n)] for n in ("base_x", "base_y", "base_yaw")])
        self.act = np.array([_id(model, A, f"{n}_act") for n in ("base_x", "base_y", "base_yaw")])

    def pose(self):
        """(x_m, y_m, yaw_rad) of the arm's base frame in the world."""
        return tuple(float(v) for v in self.d.qpos[self.qadr])

    def target(self, x, y, yaw):
        self.d.ctrl[self.act] = (x, y, yaw)

    @staticmethod
    def drive_targets(src, dst, dt):
        """The servo targets, one per tick, for a drive from the dock src to the dock dst (x, y, yaw):
        back out of src, turn on the spot to face dst's pre-dock point, a straight line, turn on the
        spot to dst's heading, creep forward into dst. The speeds, the clearance and the order are
        those of rooms_drive() in qnx/plan/rooms.c, so the duration agrees with its time_s to within
        a tick. The yaw is unwrapped (it follows the turns), so the last target may differ from
        dst's yaw by a whole number of turns."""
        v, w = rooms_const("WFS_ROOMS_BASE_SPEED_MPS"), rooms_const("WFS_ROOMS_BASE_TURN_RAD_S")
        back = rooms_const("WFS_ROOMS_DOCK_CLEAR_M")
        (x0, y0, a0), (x1, y1, a1) = src, dst
        if (x0, y0, a0) == (x1, y1, a1):
            return np.empty((0, 3))
        ax, ay = x0 - back * math.cos(a0), y0 - back * math.sin(a0)
        bx, by = x1 - back * math.cos(a1), y1 - back * math.sin(a1)
        dist = math.hypot(bx - ax, by - ay)
        course = math.atan2(by - ay, bx - ax) if dist > 1e-6 else a0
        t1 = fold(course - a0)
        t2 = fold(a1 - course)
        yc, yb = a0 + t1, a0 + t1 + t2
        # (duration, from, to): back out, turn, run, turn, creep in
        legs = [(back / v, (x0, y0, a0), (ax, ay, a0)),
                (abs(t1) / w, (ax, ay, a0), (ax, ay, yc)),
                (dist / v if dist > 1e-6 else 0.0, (ax, ay, yc), (bx, by, yc)),
                (abs(t2) / w, (bx, by, yc), (bx, by, yb)),
                (back / v, (bx, by, yb), (x1, y1, yb))]
        out = []
        for dur, p0, p1 in legs:
            for k in range(1, math.ceil(dur / dt - 1e-9) + 1):
                s = min(k * dt / dur, 1.0)
                out.append([u + s * (e - u) for u, e in zip(p0, p1)])
        return np.array(out)


# ---- a cell: arms, base, doors, one clock ------------------------------------------------------

class Cell:
    """A world of worlds.py loaded with every arm rig, the base and the doors and switches it has."""

    def __init__(self, path, settle_s=0.3):
        self.model = scene.load_model(path)
        self.data = mujoco.MjData(self.model)
        self.dt = self.model.opt.timestep
        J = mujoco.mjtObj.mjOBJ_JOINT
        self.rigs = {p: ArmRig(self.model, self.data, p) for p in (scene.ARM_PREFIX, worlds.ARM_B_PREFIX)
                     if mujoco.mj_name2id(self.model, J, f"{p}joint1") >= 0}
        self.base = MobileBase(self.model, self.data) if mujoco.mj_name2id(self.model, J, "base_x") >= 0 else None
        self.acts = ActuatorSet(self.model, self.data)
        free = [b for b in range(self.model.nbody) if self.model.body_jntnum[b] == 1
                and self.model.jnt_type[self.model.body_jntadr[b]] == mujoco.mjtJoint.mjJNT_FREE]
        self.objects = {mujoco.mj_id2name(self.model, mujoco.mjtObj.mjOBJ_BODY, b):
                        self.model.jnt_qposadr[self.model.body_jntadr[b]] for b in free}
        self.reset(settle_s)

    def reset(self, settle_s=0.3):
        mujoco.mj_resetData(self.model, self.data)
        for rig in self.rigs.values():
            rig.park()
        self.acts.reset()
        if self.base:
            self.base.target(*self.base.pose())
        mujoco.mj_forward(self.model, self.data)
        self.step(round(settle_s / self.dt))
        self.data.time = 0.0

    def step(self, n=1):
        for _ in range(n):
            for rig in self.rigs.values():
                rig.apply(self.dt)
            mujoco.mj_step(self.model, self.data)

    def play(self, prefix, samples):
        """Follow planner samples (n x 22: q, qd, qdd, grip) with one arm, one sample a tick; the
        other arms hold their last command. Returns the largest joint error seen, rad."""
        rig, worst = self.rigs[prefix], 0.0
        for s in samples:
            rig.command(s[:plant.N], s[21], cfg.get("WFS_ARM_GRIP_FORCE_N"))
            self.step()
            worst = max(worst, float(np.abs(rig.joints() - s[:plant.N]).max()))
        return worst

    def drive(self, dst):
        """Drive the base to the pose dst = (x, y, yaw) as rooms_drive() does, then wait a moment
        for the servo to settle. Returns the number of ticks the drive took."""
        src = self.base.pose()
        targets = self.base.drive_targets(src, dst, self.dt)
        for t in targets:
            self.base.target(*t)
            self.step()
        self.base.target(*(targets[-1] if len(targets) else dst))
        self.step(round(0.5 / self.dt))
        return len(targets)

    def object_pose(self, name):
        q = self.data.qpos[self.objects[name]:self.objects[name] + 7]
        return tuple(map(float, q[:3])), tuple(map(float, q[3:]))

    def contacts_between(self, prefix_a, prefix_b):
        """Contacts now between a body of one arm and a body of the other."""
        a, b = self.rigs[prefix_a].bodies, self.rigs[prefix_b].bodies
        bodies = self.model.geom_bodyid
        return sum(1 for c in self.data.contact[:self.data.ncon]
                   if (bodies[c.geom1] in a and bodies[c.geom2] in b)
                   or (bodies[c.geom1] in b and bodies[c.geom2] in a))
