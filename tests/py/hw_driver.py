"""The real hardware back end, called from Python, wired to the emulated servo board.

EMULATED DEVICE, HOST. Builds tests/py/hw_shim.c with the repository's own qnx/armdrv/hw_bus.c,
hw_cal.c, hw_proto.c, limits.c and qnx/common/conf.c into a shared library (gcc), and gives the
tests a HwDriver whose I/O is the Python servo board of host/hwemu/servo_emu.py. So the frames on
the "wire" are the ones the C encoder produced and the replies are the ones the Python emulator
produced: two independent implementations that must agree.

Not a test file (pytest does not collect it); the test_hwemu_*.py files import it.
"""
import ctypes
import hashlib
import os
import subprocess
import sys
import tempfile
from ctypes import (CFUNCTYPE, POINTER, Structure, byref, c_char_p, c_double, c_int, c_size_t,
                    c_uint8, c_uint16, c_uint32, c_uint64, c_void_p)
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host" / "hwemu"))
sys.path.insert(0, str(ROOT / "host" / "plant"))

SOURCES = ["tests/py/hw_shim.c", "qnx/armdrv/hw_bus.c", "qnx/armdrv/hw_cal.c",
           "qnx/armdrv/hw_proto.c", "qnx/armdrv/limits.c", "qnx/common/conf.c"]
# No -Iqnx/armdrv: its limits.h would shadow the system <limits.h>.
INCLUDES = ["qnx/common"]
CAL_EXAMPLE = ROOT / "host" / "hwemu" / "hw_cal.example"
NJ = 7

HW_OK, HW_E_STATE, HW_E_FAULT, HW_E_LINK = 0, -9, -10, -11
REFUSED_BY_LIMITS = -100
BUS_NEW, BUS_READY, BUS_FAULT, BUS_DEAD = 0, 1, 2, 3


class Hdr(Structure):
    _fields_ = [("type", c_uint16), ("version", c_uint16), ("req_id", c_uint32)]


class State(Structure):
    _fields_ = [("hdr", Hdr), ("tick", c_uint32), ("flags", c_uint32), ("q", c_double * NJ),
                ("qd", c_double * NJ), ("tau", c_double * NJ), ("grip_m", c_double)]


class Cmd(Structure):
    _fields_ = [("hdr", Hdr), ("tick", c_uint32), ("mode", c_uint32), ("val", c_double * NJ),
                ("grip_target_m", c_double), ("grip_force_n", c_double)]


WRITE_FN = CFUNCTYPE(c_int, c_void_p, POINTER(c_uint8), c_size_t)
READ_FN = CFUNCTYPE(c_int, c_void_p, POINTER(c_uint8), c_size_t, c_uint32)
NOW_FN = CFUNCTYPE(c_uint64, c_void_p)
DRAIN_FN = CFUNCTYPE(None, c_void_p)


class IO(Structure):
    _fields_ = [("ctx", c_void_p), ("write", WRITE_FN), ("read", READ_FN), ("now_ns", NOW_FN),
                ("drain", DRAIN_FN)]


def _digest():
    h = hashlib.sha256()
    for s in SOURCES + ["qnx/armdrv/hw_bus.h", "qnx/armdrv/hw_cal.h", "qnx/armdrv/hw_proto.h",
                        "qnx/armdrv/limits.h", "qnx/common/conf.h", "qnx/common/ipc.h",
                        "qnx/common/config.h"]:
        h.update(s.encode())
        h.update((ROOT / s).read_bytes())
    return h.hexdigest()[:16]


def load_lib():
    """Build (once per source digest) and load the shim. Returns the ctypes library."""
    ext = ".dll" if os.name == "nt" else ".so"
    out = Path(tempfile.gettempdir()) / f"worldfs_hw_{_digest()}"
    path = out / f"hwshim{ext}"
    if not path.is_file():
        out.mkdir(parents=True, exist_ok=True)
        tmp = out / f"build_{os.getpid()}{ext}"
        cmd = ["gcc", "-shared", "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror"]
        if os.name == "nt":
            cmd.append("-static-libgcc")
        cmd += [f"-I{ROOT / d}" for d in INCLUDES]
        cmd += ["-o", str(tmp)] + [str(ROOT / s) for s in SOURCES]
        r = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
        assert r.returncode == 0, r.stderr[-3000:]
        os.replace(tmp, path)
    lib = ctypes.CDLL(str(path))
    lib.hw_sim_sizeof.restype = c_size_t
    lib.hw_sim_sizeof.argtypes = [c_int]
    lib.hw_sim_init.argtypes = [c_void_p, POINTER(IO), c_char_p, c_size_t]
    lib.hw_sim_why.restype = c_char_p
    lib.hw_sim_why.argtypes = [c_void_p]
    for name in ("hw_sim_start",):
        getattr(lib, name).argtypes = [c_void_p]
    lib.hw_sim_command.argtypes = [c_void_p, POINTER(Cmd)]
    lib.hw_sim_cycle.argtypes = [c_void_p, POINTER(State)]
    lib.hw_sim_info.argtypes = [c_void_p, c_int]
    for name in ("hw_sim_pos_raw", "hw_sim_goal_raw", "hw_sim_servo_err"):
        getattr(lib, name).argtypes = [c_void_p, c_int]
    lib.hw_cycle_bytes = lib.hw_bus_cycle_bytes
    lib.hw_cycle_bytes.restype = c_size_t
    assert lib.hw_sim_sizeof(1) == ctypes.sizeof(State), "wfs_arm_state_t layout changed"
    assert lib.hw_sim_sizeof(2) == ctypes.sizeof(Cmd), "wfs_arm_cmd_t layout changed"
    assert lib.hw_sim_sizeof(3) == ctypes.sizeof(IO), "hw_io_t layout changed"
    return lib


INFO = dict(state=0, bad_ch=1, cycles=2, timeouts=3, bad_replies=4, io_errors=5, refused=6,
            servo_faults=7, last_limit=8, cmds_ok=9, cmds_refused=10, have_state=11)


def cmd(q, grip_m=0.04, force_n=5.0, tick=0, mode=1):
    """A wfs_arm_cmd_t as bytes-backed ctypes struct, header filled in by host/plant/bridges."""
    import bridges
    packed = bridges.ArmCmd(tick=tick, mode=mode, val=tuple(q), grip_target_m=grip_m,
                            grip_force_n=force_n).pack()
    return Cmd.from_buffer_copy(packed)


class HwDriver:
    """hw_bus.c behind the same call order as wfs-armdrv, over a servo_emu.Board."""

    def __init__(self, board, cal_text=None):
        self.lib = load_lib()
        self.board = board
        self.cb_error = None
        self._io = IO(None, WRITE_FN(self._write), READ_FN(self._read), NOW_FN(self._now),
                      DRAIN_FN(self._drain))
        self.mem = ctypes.create_string_buffer(int(self.lib.hw_sim_sizeof(0)) + 16)
        self.ptr = ctypes.cast(self.mem, c_void_p)
        text = (cal_text if cal_text is not None else CAL_EXAMPLE.read_text()).encode()
        self.init_rc = self.lib.hw_sim_init(self.ptr, byref(self._io), text, len(text))
        self.why = self.lib.hw_sim_why(self.ptr).decode()

    # -- I/O callbacks: a Python exception must not be lost inside ctypes --
    def _write(self, ctx, buf, n):
        try:
            return self.board.write(ctypes.string_at(buf, n))
        except Exception as e:  # noqa: BLE001
            self.cb_error = e
            return -1

    def _read(self, ctx, buf, cap, timeout_us):
        try:
            data = self.board.read(cap, timeout_us)
            ctypes.memmove(buf, data, len(data))
            return len(data)
        except Exception as e:  # noqa: BLE001
            self.cb_error = e
            return -1

    def _now(self, ctx):
        return self.board.now_ns

    def _drain(self, ctx):
        self.board.drain()

    # -- the back end --
    def start(self):
        return self.lib.hw_sim_start(self.ptr)

    def command(self, c):
        return self.lib.hw_sim_command(self.ptr, byref(c))

    def cycle(self):
        st = State()
        rc = self.lib.hw_sim_cycle(self.ptr, byref(st))
        return rc, (st if rc == HW_OK else None)

    def info(self, name):
        return self.lib.hw_sim_info(self.ptr, INFO[name])

    def pos_raw(self, ch):
        return self.lib.hw_sim_pos_raw(self.ptr, ch)

    def goal_raw(self, ch):
        return self.lib.hw_sim_goal_raw(self.ptr, ch)

    def run(self, seconds, period_s=0.005, cmd_fn=None):
        """Cycle the bus every period_s of bus time; cmd_fn(t_s) may return a Cmd to send before
        each cycle. Returns the list of (rc, state) results."""
        out = []
        t0 = self.board.now_ns
        n = int(round(seconds / period_s))
        for k in range(n):
            self.board.idle_until(t0 + int(k * period_s * 1e9))
            if cmd_fn is not None:
                c = cmd_fn(k * period_s)
                if c is not None:
                    self.command(c)
            out.append(self.cycle())
        return out
