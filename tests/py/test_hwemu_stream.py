"""The hardware back end over a real byte stream to the emulated servo board.

EMULATED DEVICE, HOST. The bus policy is the real C (qnx/armdrv/hw_bus.c through tests/py/hw_shim.c);
the servos are the Python emulator of host/hwemu/, served by host/hwemu/serve.py on loopback TCP.
Between the two there is a socket, not a function call: the bytes the C encoder produced cross the
stream in whatever pieces the OS hands them over, the board answers on the wall clock, and the C
side reads them back with a timeout, the way hw_backend.c reads a serial line with poll() and
read(). That is the part test_hwemu_driver.py (which calls the board directly, on virtual time)
cannot show. It is the stand-in for a pty or a QEMU serial line; no real serial port, no QEMU.

The bus's reply timeout is 2 ms and Python on a loaded host cannot keep that, so bus time here runs
SLOW times slower than the wall clock: the C code still decides everything with its own 2 ms rule,
but the emulator and the OS get 100 ms of real time to answer.

Four things are shown: start-up syncs goal = position before torque; a goal reaches the servo
exactly as calibrated; a servo error latches and stops all goals; a command that is out of range or
not finite is refused whole and not one goal byte reaches the line (never clamped).
"""
import select
import shutil
import socket
import threading
import time

import pytest

import hw_driver as hd
import serve
import servo_emu as se
from plant_sink import NullSink
from test_hwemu_driver import (E_FAULT, E_LINK, E_MODE, E_NOSERVO, E_RANGE, F_FAULT, HOME,
                               goals_sent, hold_cmd, nothing_moves, torque_on)

pytestmark = pytest.mark.skipif(shutil.which("gcc") is None, reason="needs gcc")

SLOW = 50          # wall nanoseconds per bus nanosecond


class StreamWire:
    """What hw_backend.c's io_write, io_read, io_now and io_drain do, over a socket."""

    def __init__(self, port, per_read=64):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.t0 = time.monotonic_ns()
        self.per_read = per_read        # at most this many bytes per read, like a slow UART
        self.buf = bytearray()
        self.bytes_out = self.bytes_in = 0

    @property
    def now_ns(self):
        return (time.monotonic_ns() - self.t0) // SLOW

    def write(self, data):
        self.sock.sendall(data)
        self.bytes_out += len(data)
        return len(data)

    def read(self, cap, timeout_us):
        deadline = time.monotonic() + timeout_us * SLOW / 1e6
        while not self.buf:
            left = deadline - time.monotonic()
            if left <= 0:
                return b""
            if select.select([self.sock], [], [], left)[0]:
                chunk = self.sock.recv(4096)
                if not chunk:
                    raise ConnectionError("the board closed the stream")
                self.buf += chunk
        n = min(cap, self.per_read, len(self.buf))
        out = bytes(self.buf[:n])
        del self.buf[:n]
        self.bytes_in += n
        return out

    def drain(self):
        self.buf.clear()
        while select.select([self.sock], [], [], 0)[0]:
            if not self.sock.recv(4096):
                break

    def close(self):
        self.sock.close()


@pytest.fixture()
def truth():
    return se.TruthCal.load(hd.CAL_EXAMPLE)


@pytest.fixture()
def rig(truth):
    """make(cal_text=None, per_read=64) -> (board, wire, driver), the board served on loopback."""
    stop, ready, port, made = threading.Event(), threading.Event(), [], []
    board = se.build_board(truth, HOME, 0.04, sink=NullSink())
    th = threading.Thread(target=serve.serve, args=(board, "127.0.0.1", 0),
                          kwargs=dict(stop=stop, ready=lambda p: (port.append(p), ready.set())),
                          daemon=True)
    th.start()
    assert ready.wait(5)

    def make(cal_text=None, per_read=64):
        wire = StreamWire(port[0], per_read)
        drv = hd.HwDriver(wire, cal_text)
        made.append((wire, drv))
        return board, wire, drv

    yield make
    for wire, drv in made:
        wire.close()
        assert drv.cb_error is None, drv.cb_error      # a Python error inside a C callback
    stop.set()
    th.join(5)


@pytest.mark.parametrize("per_read", [64, 1])
def test_start_over_the_stream_syncs_goal_to_position_before_torque(rig, per_read):
    """Byte at a time as well as whole frames: a frame may straddle reads."""
    board, wire, drv = rig(per_read=per_read)
    assert drv.start() == hd.HW_OK, drv.info("bad_ch")
    assert drv.info("state") == hd.BUS_READY
    assert all(torque_on(board))
    assert [s.jump_events for s in board.servos.values()] == [0] * 8
    assert all(abs(s.goal - round(s.pos)) <= 3 for s in board.servos.values())
    assert wire.bytes_out > 0 and wire.bytes_in > 0              # it did cross the stream


def test_a_goal_crosses_the_stream_exactly_as_calibrated(rig, truth):
    board, wire, drv = rig()
    assert drv.start() == hd.HW_OK
    assert drv.command(hold_cmd(drv, 0.0, tick=0)) == hd.HW_OK    # the baseline the rate check uses
    assert drv.cycle()[0] == hd.HW_OK
    j2 = board.servo(truth.ch[2]["id"])
    before = j2.goal
    n = len(board.requests)
    assert drv.command(hold_cmd(drv, 0.006, tick=10)) == hd.HW_OK
    rc, st = drv.cycle()
    assert rc == hd.HW_OK and st is not None
    assert goals_sent(board, n) == 1                              # one broadcast for all servos
    assert j2.goal != before
    assert j2.goal == drv.goal_raw(2)                             # C and the emulator agree
    assert abs(j2.goal - truth.to_raw(2, HOME[2] + 0.006)) <= 1   # and with the truth calibration
    assert all(torque_on(board))


def test_a_servo_error_latches_over_the_stream_and_no_goal_follows(rig):
    board, wire, drv = rig()
    assert drv.start() == hd.HW_OK
    assert drv.command(hold_cmd(drv, 0.0, tick=0)) == hd.HW_OK
    assert drv.cycle()[0] == hd.HW_OK
    board.servo(4).error = se.ERR_OVERLOAD
    rc, st = drv.cycle()
    assert rc == hd.HW_OK and st.flags & F_FAULT                  # the state says so
    assert drv.info("state") == hd.BUS_FAULT
    assert drv.command(hold_cmd(drv, 0.001, tick=10)) == E_FAULT
    n = len(board.requests)
    for _ in range(3):
        rc, st = drv.cycle()
        assert rc == hd.HW_OK and st.flags & F_FAULT
    assert goals_sent(board, n) == 0                              # reading goes on, goals do not
    assert drv.start() == E_FAULT                                 # a restart does not clear it
    board.servo(4).error = 0
    assert drv.start() == hd.HW_OK


def test_a_silent_servo_over_the_stream_leaves_torque_off(rig, truth):
    board, wire, drv = rig()
    board.servo(truth.ch[3]["id"]).silent = True
    assert drv.start() == E_NOSERVO
    assert drv.info("bad_ch") == 3 and drv.info("state") == hd.BUS_NEW
    assert not any(torque_on(board))
    assert goals_sent(board) == 0


@pytest.mark.parametrize("fault", ["garble", "silent"])
def test_a_bad_reply_over_the_stream_publishes_nothing_and_sends_no_goal(rig, fault):
    board, wire, drv = rig()
    assert drv.start() == hd.HW_OK
    assert drv.command(hold_cmd(drv, 0.0, tick=0)) == hd.HW_OK
    assert drv.cycle()[0] == hd.HW_OK
    assert drv.command(hold_cmd(drv, 0.002, tick=5)) == hd.HW_OK
    if fault == "silent":
        board.servo(5).silent = True
    else:
        board.servo(5).garble = 1
    rc, st = drv.cycle()
    assert rc == E_LINK and st is None
    board.servo(5).silent = False
    wire.drain()                                                  # what is left of the bad reply
    n = len(board.requests)
    rc, st = drv.cycle()                                          # clean read, last cycle was bad
    assert rc == hd.HW_OK and st is not None
    assert goals_sent(board, n) == 0


def test_a_refused_command_puts_no_goal_on_the_stream_and_is_not_clamped(rig):
    board, wire, drv = rig()
    assert drv.start() == hd.HW_OK
    assert drv.cycle()[0] == hd.HW_OK
    nan_q = list(HOME)
    nan_q[3] = float("nan")
    nothing_moves(board, drv, hd.cmd(nan_q, tick=1), hd.REFUSED_BY_LIMITS)
    nothing_moves(board, drv, hd.cmd([0.0] * 7, mode=0, tick=2), E_MODE)
    far = list(HOME)
    far[0] += 0.5                                                 # past the speed limit
    nothing_moves(board, drv, hd.cmd(far, tick=3), hd.REFUSED_BY_LIMITS)
    assert drv.info("cmds_ok") == 0 and drv.info("cmds_refused") == 3


def test_a_count_outside_the_calibration_is_refused_over_the_stream(rig, truth):
    """The arm's limits pass it, the servo calibration does not: it is refused, not cut to the top
    count, and the servo's goal stays where it was."""
    text = hd.CAL_EXAMPLE.read_text().replace("hw.j2.max    3957", "hw.j2.max    2089")
    assert "2089" in text
    board, wire, drv = rig(cal_text=text)
    assert drv.start() == hd.HW_OK
    assert drv.cycle()[0] == hd.HW_OK
    q = list(HOME)
    q[2] += 0.002
    nothing_moves(board, drv, hd.cmd(q, tick=1), E_RANGE)
    assert board.servo(truth.ch[2]["id"]).goal <= 2089
