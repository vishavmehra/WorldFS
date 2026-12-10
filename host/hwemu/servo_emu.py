"""Emulated servo board: a half-duplex serial bus with smart servos. HOST ONLY.

EMULATED DEVICE, HOST. Nothing here has touched a real servo. It is a model of the servo class
the hardware back end (qnx/armdrv/hw_bus.c) was written for, with the limits and the faults such a
board has, so the driver's behaviour can be tested before the parts arrive. The register map and
the wire format come from the proposed decision recorded with qnx/armdrv/hw_proto.h and are
VERIFY ON HARDWARE; every limit below that is a number rather than a rule is an assumption
(marked PLACEHOLDER) until a real servo has been measured.

What it does:
  * parses the same frames as qnx/armdrv/hw_proto.c, with its own independent decoder, and ignores
    a frame with a bad checksum the way a servo does (silence, no error reply);
  * keeps a register file per servo and answers PING, READ, WRITE and SYNC_WRITE (broadcast);
  * moves each servo toward its goal under a speed ceiling, an acceleration ceiling and its
    angle limits, only while torque is on;
  * keeps a virtual clock: bytes cost 10 bits each at the baud rate, a servo answers after a
    return delay, so one bus cycle costs the wire time a real one would;
  * can be told to fail: a silent servo, a damaged checksum, a reply from the wrong id, a cut-off
    or too-short reply, an error byte, a dead bus, noise, extra latency, requests that come too
    close together, a goal broadcast that is lost;
  * hands every servo's present position to a sink, which can drive the MuJoCo arm (plant_sink).
"""
import collections
import math
import re
from pathlib import Path

HEADER = 0xFF
ID_BROADCAST = 0xFE
INSTR_PING, INSTR_READ, INSTR_WRITE, INSTR_SYNC_WRITE = 0x01, 0x02, 0x03, 0x83

# status-frame error bits of the emulated servo class (VERIFY ON HARDWARE)
ERR_VOLTAGE, ERR_ANGLE, ERR_OVERHEAT, ERR_OVERLOAD, ERR_INSTR = 0x01, 0x02, 0x04, 0x20, 0x40

# PLACEHOLDER assumptions about the servo; measure on hardware.
VMAX_RAW_S = 3000.0          # free-running speed ceiling, counts/s
ACCEL_UNIT_RAW_S2 = 100.0    # counts/s^2 per LSB of the acceleration register (0 = unlimited)
JUMP_RAW = 40                # torque-on with a goal this far from the position is a "jump"
KP_RAW_S = 25.0              # speed command per count of error, 1/s
REQUESTS_KEEP = 50_000       # L44-04: the most valid requests Board.requests holds; the oldest half goes


def checksum(body):
    return (~sum(body)) & 0xFF


def frame(sid, kind, params=b""):
    """A frame; kind is the instruction (request) or the error byte (status)."""
    body = bytes([sid, len(params) + 2, kind]) + bytes(params)
    return bytes([HEADER, HEADER]) + body + bytes([checksum(body)])


# ---- configuration ----------------------------------------------------------------------------

def parse_conf(text):
    """The "key value" format of qnx/common/conf.h: # comments, key = value also accepted, the
    first line of a key wins."""
    out = {}
    for line in text.splitlines():
        line = re.sub(r"(^|\s)#.*$", "", line).strip()
        if not line:
            continue
        key, _, val = re.sub(r"\s*=\s*", " ", line, count=1).partition(" ")
        out.setdefault(key, val.strip())
    return out


class Profile:
    """Register map and byte order; defaults are those of qnx/armdrv/hw_cal.c."""
    DEFAULTS = dict(big_endian=0, ack_writes=1, echo_tx=0, reg_torque_enable=40, reg_accel=41,
                    reg_goal_pos=42, reg_goal_speed=46, reg_torque_limit=48, reg_present=56,
                    speed_sign_bit=15, load_sign_bit=10, raw_full=4095, torque_full=1000)
    KEYS = dict(big_endian="hw.big_endian", ack_writes="hw.ack_writes", echo_tx="hw.echo_tx",
                reg_torque_enable="hw.reg.torque_enable", reg_accel="hw.reg.accel",
                reg_goal_pos="hw.reg.goal_pos", reg_goal_speed="hw.reg.goal_speed",
                reg_torque_limit="hw.reg.torque_limit", reg_present="hw.reg.present",
                speed_sign_bit="hw.speed_sign_bit", load_sign_bit="hw.load_sign_bit",
                raw_full="hw.raw_full", torque_full="hw.torque_full")

    def __init__(self, conf=None):
        conf = conf or {}
        for name, default in self.DEFAULTS.items():
            setattr(self, name, int(conf.get(self.KEYS[name], default)))

    def u16(self, data):
        return int.from_bytes(bytes(data[:2]), "big" if self.big_endian else "little")

    def pack_u16(self, v):
        return int(v).to_bytes(2, "big" if self.big_endian else "little")

    def signmag(self, v, bit):
        mag = min(abs(int(v)), (1 << bit) - 1 if bit else 0xFFFF)
        return mag | ((1 << bit) if (v < 0 and bit) else 0)


class TruthCal:
    """The calibration of the EMULATED device: where each servo really is, in joint units. The
    driver is given its own copy of a calibration; the two agree on the happy path and the tests
    make them disagree on purpose."""

    def __init__(self, text):
        conf = parse_conf(text)
        self.profile = Profile(conf)
        self.ch = []
        for i in range(8):
            p = f"hw.j{i}" if i < 7 else "hw.grip"
            self.ch.append(dict(id=int(conf[p + ".id"]), dir=int(conf[p + ".dir"]),
                                zero=int(conf[p + ".zero"]), scale=float(conf[p + ".scale"]),
                                min=int(conf[p + ".min"]), max=int(conf[p + ".max"])))
        self.grip_force_full_n = float(conf.get("hw.grip.force_full_n", 25.0))

    @classmethod
    def load(cls, path):
        return cls(Path(path).read_text())

    def to_unit(self, i, raw):
        c = self.ch[i]
        return c["dir"] * (raw - c["zero"]) / c["scale"]

    def to_raw(self, i, x):
        c = self.ch[i]
        return c["zero"] + c["dir"] * x * c["scale"]


# ---- one servo --------------------------------------------------------------------------------

class Servo:
    def __init__(self, sid, prof, raw0, phys_min, phys_max, boot_goal=0):
        self.id, self.prof = sid, prof
        self.pos, self.vel = float(round(raw0)), 0.0
        self.phys_min, self.phys_max = phys_min, phys_max
        self.regs = bytearray(256)
        self.torque = False
        self.goal = int(boot_goal)          # a power-up goal that is NOT where the servo is
        self._store(prof.reg_goal_pos, prof.pack_u16(self.goal))
        if prof.reg_torque_limit:
            self._store(prof.reg_torque_limit, prof.pack_u16(prof.torque_full))   # factory default
        self.error = 0
        self.block = None                   # (raw, side): an obstacle the servo cannot pass
        self.jump_events = self.max_jump = 0
        self.writes = 0
        # fault switches; counters count down one reply at a time
        self.silent = False
        self.garble = self.wrong_id = self.trunc = self.short = 0
        self.extra_delay_us = 0.0

    def _store(self, addr, data):
        self.regs[addr:addr + len(data)] = data

    def _reg_u16(self, addr):
        return self.prof.u16(self.regs[addr:addr + 2])

    # -- register access --
    def read(self, addr, n):
        if n < 1 or addr + n > 256:
            return None
        self._refresh()
        return bytes(self.regs[addr:addr + n])

    def write(self, addr, data):
        if not data or addr + len(data) > 256 or addr >= self.prof.reg_present:
            return False                    # outside the table, or the read-only present block
        self._store(addr, data)
        self.writes += 1
        p, end = self.prof, addr + len(data)
        if addr <= p.reg_goal_pos and p.reg_goal_pos + 2 <= end:
            self._set_goal(self._reg_u16(p.reg_goal_pos))
        if addr <= p.reg_torque_enable < end:
            self._set_torque(self.regs[p.reg_torque_enable] != 0)
        return True

    def _set_goal(self, v):
        v = max(0, min(self.prof.raw_full, v))
        if v < self.phys_min or v > self.phys_max:
            self.error |= ERR_ANGLE         # the servo refuses to go there and says so
            v = max(self.phys_min, min(self.phys_max, v))
        self.goal = v

    def _set_torque(self, on):
        if on and not self.torque and abs(self.goal - round(self.pos)) > JUMP_RAW:
            self.jump_events += 1
            self.max_jump = max(self.max_jump, abs(self.goal - round(self.pos)))
        self.torque = on
        if not on:
            self.vel = 0.0
            self.error = 0                  # a torque cycle clears the protective flags

    def _limit(self, reg, size_ok, scale):
        return self._reg_u16(reg) * scale if reg and size_ok else 0.0

    # -- motion --
    def advance(self, dt):
        if dt <= 0:
            return
        n = max(1, math.ceil(dt / 0.001))
        for _ in range(n):
            self._step(dt / n)

    def _step(self, h):
        if not self.torque:
            self.vel = 0.0
            return
        p = self.prof
        vmax = self._reg_u16(p.reg_goal_speed) if p.reg_goal_speed else 0
        vmax = min(vmax, VMAX_RAW_S) if vmax > 0 else VMAX_RAW_S
        amax = self.regs[p.reg_accel] * ACCEL_UNIT_RAW_S2 if p.reg_accel else 0.0
        err = self.goal - self.pos
        v_des = min(vmax, KP_RAW_S * abs(err))
        if amax > 0:
            v_des = min(v_des, math.sqrt(2.0 * amax * abs(err)))
        v_des = math.copysign(v_des, err)
        dv = v_des - self.vel
        if amax > 0:
            dv = max(-amax * h, min(amax * h, dv))
        self.vel += dv
        new = self.pos + self.vel * h
        if (self.goal - new) * err < 0:     # passed the goal inside one step: stop on it
            new, self.vel = float(self.goal), 0.0
        if self.block is not None:
            edge, side = self.block
            if (new - edge) * side > 0:
                new, self.vel = float(edge), 0.0
        self.pos = new

    def _refresh(self):
        p = self.prof
        err = self.goal - self.pos
        limit = (self._reg_u16(p.reg_torque_limit) if p.reg_torque_limit else p.torque_full)
        load = min(p.torque_full, 4.0 * abs(err)) * limit / p.torque_full if self.torque else 0
        if self.block is not None and self.torque and abs(err) > 3:
            load = limit * 0.4              # pushing on an obstacle
        block = p.pack_u16(max(0, min(p.raw_full, round(self.pos))))
        block += p.pack_u16(p.signmag(round(self.vel), p.speed_sign_bit))
        block += p.pack_u16(p.signmag(round(math.copysign(load, err)), p.load_sign_bit))
        block += bytes([74, 30])            # voltage 7.4 V in 0.1 V, 30 degC (unused by the driver)
        self._store(p.reg_present, block)


# ---- the bus ----------------------------------------------------------------------------------

class _Parser:
    """The servo's frame decoder: header, id, length, instruction, parameters, checksum. A frame
    with a bad checksum or an impossible length is dropped without a reply."""

    def __init__(self):
        self.buf, self.bad_cksum, self.bad_len, self.skipped = bytearray(), 0, 0, 0

    def feed(self, b):
        buf = self.buf
        if len(buf) < 2:
            if b == HEADER:
                buf.append(b)
            else:
                buf.clear()
                self.skipped += 1
            return None
        buf.append(b)
        if len(buf) == 3 and b == HEADER:
            del buf[0]                      # a third 0xFF: the header slides along
            return None
        if len(buf) >= 4:
            ln = buf[3]
            if ln < 2 or ln > 64:
                self.bad_len += 1
                buf.clear()
                return None
            if len(buf) == 4 + ln:
                body, ck = bytes(buf[2:-1]), buf[-1]
                buf.clear()
                if checksum(body) != ck:
                    self.bad_cksum += 1
                    return None
                return body[0], body[2], body[3:]
        return None


class Board:
    """The bus with its servos. Time is virtual: write() and read() advance now_ns."""

    def __init__(self, servos, profile, baud=1_000_000, return_delay_us=150.0, min_gap_us=0.0,
                 sink=None):
        self.servos = {s.id: s for s in servos}
        self.prof, self.sink = profile, sink
        self.baud = baud
        self.byte_ns = round(1e10 / baud)
        self.return_delay_ns = round(return_delay_us * 1000)
        self.min_gap_ns = round(min_gap_us * 1000)
        self.now_ns = 0
        self.dead = False                   # nothing answers, nothing is heard
        self.drop_sync = 0                  # goal broadcasts that never arrive (nobody can tell)
        self.parser = _Parser()
        self.rx = collections.deque()       # (arrival ns, byte)
        self.stats = collections.Counter()
        self.requests = []                  # (t_ns, id, instr, params) of every valid request
        self._last_end = -(1 << 62)
        self._reply_free = 0
        self._t_servo = 0
        if sink is not None:
            sink.start(self)

    # -- driver side --
    def write(self, data):
        t = self.now_ns
        for b in data:
            t += self.byte_ns
            if self.prof.echo_tx:
                self.rx.append((t, b))
            fr = None if self.dead else self.parser.feed(b)
            if fr is not None:
                self._execute(fr, t)
        self.now_ns = t
        self._advance(t)
        return len(data)

    def read(self, cap, timeout_us):
        """Wait up to timeout_us, return the bytes that have arrived (possibly a part of a frame)."""
        deadline = self.now_ns + round(timeout_us * 1000)
        if not self.rx or self.rx[0][0] > deadline:
            self.now_ns = deadline
            self._advance(self.now_ns)
            return b""
        self.now_ns = max(self.now_ns, self.rx[0][0])
        out = bytearray()
        while self.rx and self.rx[0][0] <= self.now_ns and len(out) < cap:
            out.append(self.rx.popleft()[1])
        self._advance(self.now_ns)
        return bytes(out)

    def drain(self):
        while self.rx and self.rx[0][0] <= self.now_ns:
            self.rx.popleft()

    def idle_until(self, t_ns):
        self.now_ns = max(self.now_ns, t_ns)
        self._advance(self.now_ns)

    # -- fault knobs --
    def noise(self, data):
        """Garbage that arrives on the line right now."""
        for i, b in enumerate(data):
            self.rx.append((self.now_ns + (i + 1) * self.byte_ns, b))

    def servo(self, sid):
        return self.servos[sid]

    # -- internals --
    def _advance(self, t_ns):
        if t_ns > self._t_servo:
            dt = (t_ns - self._t_servo) * 1e-9
            for s in self.servos.values():
                s.advance(dt)
            self._t_servo = t_ns
        if self.sink is not None:
            self.sink.update(t_ns, self)

    def _execute(self, fr, t_end):
        if t_end - self._last_end < self.min_gap_ns:
            self.stats["dropped_gap"] += 1
            self._last_end = t_end
            return
        self._last_end = t_end
        self._advance(t_end)
        sid, instr, params = fr
        self.stats["frames"] += 1
        self.requests.append((t_end, sid, instr, bytes(params)))
        if len(self.requests) > REQUESTS_KEEP:      # about 115 bytes each, measured on the host
            del self.requests[:REQUESTS_KEEP // 2]
        if instr == INSTR_SYNC_WRITE:
            self._sync_write(params)
        elif sid == ID_BROADCAST:
            self.stats["broadcast"] += 1
            if instr == INSTR_WRITE and params:
                for s in self.servos.values():
                    s.write(params[0], params[1:])
        elif sid in self.servos:
            self._answer(self.servos[sid], instr, params, t_end)

    def _sync_write(self, params):
        if self.drop_sync > 0:              # a broadcast has no reply, so a lost one is silent
            self.drop_sync -= 1
            self.stats["dropped_sync"] += 1
            return
        if len(params) < 2:
            return
        addr, ln = params[0], params[1]
        rest = params[2:]
        if ln < 1 or len(rest) % (1 + ln):
            self.stats["bad_sync"] += 1
            return
        for k in range(0, len(rest), 1 + ln):
            s = self.servos.get(rest[k])
            if s is not None:
                s.write(addr, rest[k + 1:k + 1 + ln])

    def _answer(self, s, instr, params, t_end):
        err, data = s.error, b""
        if instr == INSTR_READ and len(params) == 2:
            data = s.read(params[0], params[1])
            if data is None:
                err, data = err | ERR_INSTR, b""
        elif instr == INSTR_WRITE and params:
            ok = s.write(params[0], params[1:])
            err = s.error | (0 if ok else ERR_INSTR)     # the flags as they are after the write
            if not self.prof.ack_writes:
                return
        elif instr != INSTR_PING:
            err |= ERR_INSTR
        if s.silent:
            return
        self._reply(s, err, data, t_end)

    def _reply(self, s, err, data, t_end):
        sid = s.id
        if s.short > 0 and len(data) > 2:
            s.short -= 1
            data = data[:2]
        if s.wrong_id > 0:
            s.wrong_id -= 1
            sid = sid + 1 if sid < 250 else 1
        raw = bytearray(frame(sid, err, data))
        if s.garble > 0:
            s.garble -= 1
            raw[-1] ^= 0x55
        if s.trunc > 0:
            s.trunc -= 1
            del raw[-3:]
        t = max(t_end + self.return_delay_ns + round(s.extra_delay_us * 1000), self._reply_free)
        for b in raw:
            t += self.byte_ns
            self.rx.append((t, b))
        self._reply_free = t
        self.stats["replies"] += 1


def build_board(truth, q0, grip_m, sink=None, phys_margin=20, boot_goal=0, **kw):
    """A board with the 7 joint servos and the gripper servo of a TruthCal, parked at q0 (rad)
    and grip_m (m). A servo's own angle limits are the calibrated range widened by phys_margin
    counts. boot_goal is the power-up goal register: not where the servo is, as on a real one."""
    servos = []
    for i in range(8):
        c = truth.ch[i]
        x = q0[i] if i < 7 else grip_m
        servos.append(Servo(c["id"], truth.profile, truth.to_raw(i, x), c["min"] - phys_margin,
                            c["max"] + phys_margin, boot_goal))
    return Board(servos, truth.profile, sink=sink, **kw)
