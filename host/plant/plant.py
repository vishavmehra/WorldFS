"""The simulated world: MuJoCo stepped at the control rate, with UDP and TCP bridges to QNX.

Timestep: the scene's mjOption.timestep is WFS_CTRL_PERIOD_US (1 ms), so one control tick is
exactly one mj_step. No substepping.

Two clocks (decisions D-28):
  --lockstep  The plant advances one tick per valid arm command and replies with the new state.
              No wall clock is read, so a run depends only on its inputs. Used by every test.
  --realtime  The plant steps on the wall clock (perf_counter pacing, spin for the last
              millisecond) and uses the newest command received. It cannot be hard real time: the
              host is not a real-time system, which is the point of the QNX side.

Command modes (wfs_arm_cmd_t.mode):
  POSITION  val[i] is a joint position target in rad for the model's own position actuators
            (stiff PD servos with the model's gains and force limits).
  TORQUE    val[i] is a torque in N*m. The arm actuators are neutralised (gain and bias zeroed, so
            they output nothing) and the torque is written to qfrc_applied, clipped to the
            actuator force range because a real arm saturates. Gravity is NOT compensated here;
            that is the controller's job.
  Gripper, both modes: the two finger joints are driven through qfrc_applied by a PD law toward
  grip_target_m (total opening), each finger limited to grip_force_n newtons and to GRIP_V_MAX
  m/s (a hand has a rated closing speed). The model's own gripper actuator is neutralised for
  the same reason.

State: tau reports the torque the actuators and qfrc_applied put on each joint at the last tick.
tick is the plant's own counter (ticks since reset); hdr.req_id echoes the command's.

Frames: when a TCP client is connected, a frame record is produced every 1/WFS_CAM_FPS seconds
of SIMULATED time, so frame timing is deterministic too. Lock-step renders inline (FramePump).
Realtime hands a (seq, t_ns, qpos) snapshot to a separate render process (render_proc.RenderPump)
that owns its own model and the TCP server, so a slow render never delays a state reply.

Usage: python host/plant/plant.py --scene data/warehouse_scene.xml --lockstep
"""
import argparse
import hashlib
import math
import os
import sys
import time

import mujoco
import numpy as np

import bridges
import cfg
import render_proc
import scene
from bridges import ArmCmd, ArmState

# The park pose: the arm's start and rest pose, WFS_ARM_PARK_Q of config.h, read from there so the
# plant, the planner and the controller cannot disagree about it. It keeps the arm out of the
# overhead camera's way (tests/py/test_park_visibility.py counts the pixels) and clear of itself by
# the planner's margin (host/plant/park_check.py). The old centred pose is kept below only so that
# test can show the difference.
PARK_Q = cfg.get_array("WFS_ARM_PARK_Q")
OLD_HOME_Q = (0.0, -math.pi / 4, 0.0, -3 * math.pi / 4, 0.0, math.pi / 2, math.pi / 4)
HOME_Q = PARK_Q    # the name callers use for "where the arm starts"
PAD_CONDIM = 4     # 4 = sliding friction plus torsional: a rubber pad meets the part over a patch, not a
                   # point, so the pinch resists the part twisting about the pad normal (coefficient
                   # 0.005 m from the arm model). With 3 a gripped gear pivoted out of level.
GRIP_KP = 5000.0   # N/m per finger: a 4 mm squeeze reaches the 20 N limit
GRIP_KD = 20.0     # N*s/m per finger
GRIP_V_MAX = 0.10  # m/s per finger. A hand closes at a rated speed; without a limit an 8 N finger
                   # (15 g) reached 5 m/s over the 30 mm to a part, slammed 8 mm into an 18 g vial and
                   # shoved it off the pad. Done by slewing the finger setpoint, not by braking, so the
                   # squeeze force still builds to the limit once a part stops the finger. 0.10 m/s closes
                   # the full 40 mm stroke in the 0.4 s the planner allows.
N = bridges.NJOINTS


def _id(model, kind, name):
    i = mujoco.mj_name2id(model, kind, name)
    if i < 0:
        raise ValueError(f"model has no {kind.name} named {name!r}")
    return i


class Plant:
    def __init__(self, scene_path, settle_s=0.3):
        self.model = scene.load_model(scene_path)
        self.data = mujoco.MjData(self.model)
        self.dt = self.model.opt.timestep
        m, J, A, B = self.model, mujoco.mjtObj.mjOBJ_JOINT, mujoco.mjtObj.mjOBJ_ACTUATOR, \
            mujoco.mjtObj.mjOBJ_BODY
        pre = scene.ARM_PREFIX
        jid = [_id(m, J, f"{pre}joint{i + 1}") for i in range(N)]
        fid = [_id(m, J, f"{pre}finger_joint{i + 1}") for i in range(2)]
        self.qadr = np.array([m.jnt_qposadr[j] for j in jid])
        self.dadr = np.array([m.jnt_dofadr[j] for j in jid])
        self.fqadr = np.array([m.jnt_qposadr[j] for j in fid])
        self.fdadr = np.array([m.jnt_dofadr[j] for j in fid])
        act = [_id(m, A, f"{pre}actuator{i + 1}") for i in range(N + 1)]
        self._act = np.array(act[:N])
        self._gain = m.actuator_gainprm[act[:N]].copy()
        self._bias = m.actuator_biasprm[act[:N]].copy()
        self._tau_max = np.abs(m.actuator_forcerange[act[:N]]).max(axis=1)
        m.actuator_gainprm[act[N]] = 0   # gripper: driven through qfrc_applied
        m.actuator_biasprm[act[N]] = 0
        free = [b for b in range(m.nbody) if m.body_jntnum[b] == 1
                and m.jnt_type[m.body_jntadr[b]] == mujoco.mjtJoint.mjJNT_FREE]
        self.objects = {mujoco.mj_id2name(m, B, b): m.jnt_qposadr[m.body_jntadr[b]] for b in free}
        self._free_bodies = set(free)
        fingers = {_id(m, B, f"{pre}left_finger"), _id(m, B, f"{pre}right_finger")}
        self._finger_geoms = {g for g in range(m.ngeom) if m.geom_bodyid[g] in fingers}
        for g in self._finger_geoms:   # stiff pad contacts, as the objects have (scene.SOLIMP)
            m.geom_solimp[g] = [float(v) for v in scene.SOLIMP.split()]
            m.geom_condim[g] = PAD_CONDIM
        self.reset(settle_s)

    # ---- state ------------------------------------------------------------------------------

    def reset(self, settle_s=0.3):
        """Back to the start: arm at PARK_Q, gripper open, objects dropped on their supports and
        settled for settle_s of simulated time. tick and time restart at 0 afterwards."""
        m, d = self.model, self.data
        mujoco.mj_resetData(m, d)
        d.qpos[self.qadr] = HOME_Q
        d.qpos[self.fqadr] = cfg.get("WFS_ARM_GRIP_MAX_M") / 2
        self._gset = d.qpos[self.fqadr].copy()
        self._mode = None
        self._set_mode(bridges.MODE_POSITION)
        self._cmd = ArmCmd(mode=bridges.MODE_POSITION, val=HOME_Q,
                           grip_target_m=cfg.get("WFS_ARM_GRIP_MAX_M"),
                           grip_force_n=cfg.get("WFS_ARM_GRIP_FORCE_N"))
        mujoco.mj_forward(m, d)
        for _ in range(round(settle_s / self.dt)):
            self._step_once()
        d.time = 0.0
        self.tick = 0

    @property
    def sim_time_s(self):
        return self.tick * self.dt

    def state(self, req_id=0):
        d = self.data
        flags = bridges.F_ENABLED | (bridges.F_GRIP_CONTACT if self._gripping() else 0)
        tau = d.qfrc_actuator[self.dadr] + d.qfrc_applied[self.dadr]
        return ArmState(self.tick, flags, tuple(map(float, d.qpos[self.qadr])),
                        tuple(map(float, d.qvel[self.dadr])), tuple(map(float, tau)),
                        float(d.qpos[self.fqadr].sum()), req_id)

    def _gripping(self):
        """True while a finger touches a free object."""
        m, d = self.model, self.data
        for c in d.contact[:d.ncon]:
            a, b = c.geom1 in self._finger_geoms, c.geom2 in self._finger_geoms
            if a != b and m.geom_bodyid[c.geom2 if a else c.geom1] in self._free_bodies:
                return True
        return False

    def object_pose(self, name):
        """((x, y, z), (w, x, y, z)) of an object's bounding-box centre, from the joint state."""
        q = self.data.qpos[self.objects[name]:self.objects[name] + 7]
        return tuple(map(float, q[:3])), tuple(map(float, q[3:]))

    def state_hash(self):
        """Digest of the full dynamic state: equal digests mean equal states, bit for bit."""
        d = self.data
        h = hashlib.sha256(np.int64(self.tick).tobytes())
        h.update(d.qpos.tobytes())
        h.update(d.qvel.tobytes())
        return h.hexdigest()

    # ---- stepping ---------------------------------------------------------------------------

    def apply_cmd(self, cmd):
        """Latch a command; it stays in force until the next one arrives."""
        self._set_mode(cmd.mode)
        self._cmd = cmd

    def _set_mode(self, mode):
        if mode == self._mode:
            return
        m = self.model
        zero = mode == bridges.MODE_TORQUE
        m.actuator_gainprm[self._act] = 0 if zero else self._gain
        m.actuator_biasprm[self._act] = 0 if zero else self._bias
        self._mode = mode

    def _step_once(self):
        c, d = self._cmd, self.data
        val = np.asarray(c.val, dtype=float)
        if c.mode == bridges.MODE_POSITION:
            d.ctrl[self._act] = val
            d.qfrc_applied[self.dadr] = 0
        else:
            d.ctrl[self._act] = 0
            d.qfrc_applied[self.dadr] = np.clip(val, -self._tau_max, self._tau_max)
        target = min(max(c.grip_target_m, 0.0), cfg.get("WFS_ARM_GRIP_MAX_M")) / 2
        f_max = max(c.grip_force_n, 0.0)
        # the finger setpoint slews toward the target at GRIP_V_MAX; the PD law follows it
        self._gset += np.clip(target - self._gset, -GRIP_V_MAX * self.dt, GRIP_V_MAX * self.dt)
        f = GRIP_KP * (self._gset - d.qpos[self.fqadr]) - GRIP_KD * d.qvel[self.fdadr]
        d.qfrc_applied[self.fdadr] = np.clip(f, -f_max, f_max)
        mujoco.mj_step(self.model, d)

    def step(self, n=1):
        for _ in range(n):
            self._step_once()
            self.tick += 1


class FramePump:
    """Renders a frame record every 1/WFS_CAM_FPS of simulated time while a client is connected.
    Inline, so use it only where nothing is timing the loop: lock-step and tests."""

    def __init__(self, plant, server):
        self.plant, self.server = plant, server
        self._period_s = 1.0 / cfg.get("WFS_CAM_FPS")
        self._next_s = 0.0
        self._seq = 0
        self._cam = None   # created on first use

    def tick(self):
        p = self.plant
        if p.sim_time_s < self._next_s:
            return
        self._next_s += self._period_s
        if self.server.client_count() == 0:
            return
        import camera
        if self._cam is None:
            self._cam = camera.Camera(p.model)
        self.server.broadcast(self._cam.capture(p.data, self._seq, int(round(p.sim_time_s * 1e9))))
        self._seq += 1


# ---- run loops ------------------------------------------------------------------------------

def lockstep_once(plant, link, pump=None, timeout=1.0, actuators=None):
    """Wait for one command, advance exactly one tick, reply. False if none arrived in time.
    Door and switch commands (actuate_cmd.CommandSocket) are taken just before the step."""
    cmd = link.recv_cmd(timeout)
    if cmd is None:
        return False
    plant.apply_cmd(cmd)
    if actuators:
        actuators.poll()
    plant.step()
    link.send_state(plant.state(cmd.req_id))
    if pump:
        pump.tick()
    return True


def run_realtime(plant, link, pump=None, actuators=None):
    t0 = time.perf_counter()
    while True:
        cmd = None
        while (c := link.recv_cmd(0)) is not None:   # drain the socket; the newest command wins
            cmd = c
        if cmd:
            plant.apply_cmd(cmd)
        if actuators:
            actuators.poll()                           # between two steps, never inside one
        plant.step()
        link.send_state(plant.state(cmd.req_id if cmd else 0))
        if pump:
            pump.tick()
        # At 1 kHz the slack left after the work is under a millisecond, so this loop spins.
        # Sleeping for 0.2 to 0.5 ms of it measured no better (Windows host, 10 s runs).
        deadline = t0 + plant.tick * plant.dt
        if time.perf_counter() - deadline > 0.05:   # fell far behind: skip, do not burst
            t0 = time.perf_counter() - plant.tick * plant.dt
        while (rest := deadline - time.perf_counter()) > 0:
            if rest > 0.002:
                time.sleep(rest - 0.001)


def _env_int(name, default):
    return int(os.environ.get(name, default))


def main(argv=None):
    import actuate          # here and not at the top: actuate imports plant
    import actuate_cmd

    ap = argparse.ArgumentParser(description=__doc__.split("Usage:")[0].strip().split("\n")[0])
    ap.add_argument("--scene", default=os.environ.get("WFS_SCENE", "data/warehouse_scene.xml"))
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--lockstep", action="store_true", help="one tick per command, no clock")
    mode.add_argument("--realtime", action="store_true", help="step on the wall clock")
    ap.add_argument("--bind", default="127.0.0.1")
    ap.add_argument("--cmd-port", type=int, default=_env_int("WFS_PLANT_CMD_PORT", 47001))
    ap.add_argument("--state-port", type=int, default=_env_int("WFS_PLANT_STATE_PORT", 47002))
    ap.add_argument("--camera-port", type=int, default=_env_int("WFS_CAMERA_PORT", 47003))
    ap.add_argument("--state-peer", default=os.environ.get("WFS_PLANT_STATE_PEER") or None,
                    help="send states here before any command arrives (QEMU: 127.0.0.1, which "
                         "the host-forward carries to the guest); unset: wait for a command")
    ap.add_argument("--actuate-port", type=int,
                    default=_env_int("WFS_PLANT_ACTUATE_PORT", actuate_cmd.DEFAULT_PORT))
    ap.add_argument("--actuator-ids", default=os.environ.get("WFS_ACTUATOR_IDS", ""),
                    help="name=id,... for the scene's doors and switches, e.g. cabinet=3,lamp=9")
    ap.add_argument("--no-render", action="store_true",
                    default=os.environ.get("WFS_PLANT_RENDER", "1") == "0")
    a = ap.parse_args(argv)
    lockstep = a.lockstep or (not a.realtime and os.environ.get("WFS_PLANT_REALTIME", "1") == "0")

    try:
        plant = Plant(a.scene)
    except scene.ArmModelMissing as e:
        print(f"plant: {e}", file=sys.stderr)
        return 1
    link = bridges.ArmLink(a.bind, a.cmd_port, a.state_port, peer_ip=a.state_peer)
    acts = actuate.ActuatorSet(plant.model, plant.data)
    actuators = None
    if acts.doors or acts.powers:       # a scene without a door or a switch opens no port
        acts.reset()
        actuators = actuate_cmd.CommandSocket(
            actuate_cmd.CommandPort(acts, actuate_cmd.parse_ids(a.actuator_ids)), a.bind,
            a.actuate_port)
    pump = None
    if not a.no_render and lockstep:
        pump = FramePump(plant, bridges.FrameServer(a.bind, a.camera_port))
        frame_port = pump.server.port
    elif not a.no_render:
        try:
            pump = render_proc.RenderPump(plant, a.scene, a.bind, a.camera_port)
            frame_port = pump.port
        except RuntimeError as e:   # frames are optional; the arm is not
            print(f"plant: no frames: {e}", file=sys.stderr)
    print(f"plant: {a.scene}, {'lockstep' if lockstep else 'realtime'}, udp cmd "
          f"{a.bind}:{link.port} -> state port {a.state_port}, frames tcp "
          f"{frame_port if pump else 'off'}", file=sys.stderr)
    try:
        if lockstep:
            while True:
                lockstep_once(plant, link, pump, actuators=actuators)
        else:
            run_realtime(plant, link, pump, actuators)
    except KeyboardInterrupt:
        pass
    finally:
        if isinstance(pump, render_proc.RenderPump):
            pump.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
