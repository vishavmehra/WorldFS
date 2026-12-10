"""Sinks for the emulated servo board: where the servo positions go. HOST ONLY.

EMULATED DEVICE, HOST. A sink sees the present position of every emulated servo whenever the
bus clock moves, and does something with it:
  NullSink   keeps the last positions and nothing else (tests that need no physics);
  PlantSink  turns the servo positions into joint angles with the TRUTH calibration and drives
             the MuJoCo arm of host/plant/plant.py with them, then tells the gripper servo when
             the plant says the pads touch an object (the servo then cannot close further).
The pulse the driver sent is thus what moves the simulated arm: bus bytes, servo, MuJoCo.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host" / "plant"))


class NullSink:
    def __init__(self):
        self.t_ns = 0
        self.last = {}

    def start(self, board):
        self.last = {sid: s.pos for sid, s in board.servos.items()}

    def update(self, t_ns, board):
        self.t_ns = t_ns
        self.last = {sid: s.pos for sid, s in board.servos.items()}


class PlantSink:
    """truth: servo_emu.TruthCal. The plant is stepped in whole timesteps of simulated time."""

    def __init__(self, plant, truth, grip_force_open_n=None):
        import bridges  # host/plant, imported late so NullSink users need no MuJoCo
        self.bridges, self.plant, self.truth = bridges, plant, truth
        self.t_ns = 0
        self.steps = 0
        self.dt_ns = round(plant.dt * 1e9)
        self.contact = False

    def start(self, board):
        self.board = board
        self.ids = [c["id"] for c in self.truth.ch]
        self.t_ns = board.now_ns

    def units(self, board):
        """(q[7], grip_m) of the servo positions under the truth calibration."""
        raw = [board.servos[i].pos for i in self.ids]
        return [self.truth.to_unit(k, raw[k]) for k in range(7)], self.truth.to_unit(7, raw[7])

    def update(self, t_ns, board):
        n = (t_ns - self.t_ns) // self.dt_ns
        if n <= 0:
            return
        q, grip = self.units(board)
        g = board.servos[self.ids[7]]
        p = self.truth.profile
        limit = g._reg_u16(p.reg_torque_limit) if p.reg_torque_limit else p.torque_full
        force = self.truth.grip_force_full_n * limit / p.torque_full
        self.plant.apply_cmd(self.bridges.ArmCmd(mode=self.bridges.MODE_POSITION, val=tuple(q),
                                                 grip_target_m=grip, grip_force_n=force))
        self.plant.step(int(n))
        self.steps += int(n)
        self.t_ns += int(n) * self.dt_ns
        touching = bool(self.plant.state().flags & self.bridges.F_GRIP_CONTACT)
        if touching and g.block is None and g.goal != round(g.pos):
            g.block = (g.pos, 1 if g.goal > g.pos else -1)
        elif not touching:
            g.block = None
        self.contact = touching

    def arm_q(self):
        return self.plant.state().q

    def servo_q(self, board):
        return self.units(board)[0]
