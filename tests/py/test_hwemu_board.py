"""The emulated servo board on its own: frames, registers, limits, timing, faults.

EMULATED DEVICE, HOST. The requests are built by the real C encoder (qnx/armdrv/hw_proto.c, via
the shim library) and the board answers with its own independent decoder and encoder, so a frame
format that one side misreads fails here. Nothing in this file touches a real servo.
"""
import ctypes
import shutil
import sys
from ctypes import c_size_t, c_uint8, c_void_p

import pytest

import hw_driver as hd  # noqa: F401  (puts host/hwemu and host/plant on sys.path)
import servo_emu as se
from plant_sink import NullSink

pytestmark = pytest.mark.skipif(shutil.which("gcc") is None, reason="needs gcc")

HOME = [-1.6367576, -0.8038060, 0.0628932, -2.8225249, 0.0506214, 2.0202528, -0.0674952]


@pytest.fixture(scope="module")
def lib():
    lib = hd.load_lib()
    lib.hw_enc_ping.argtypes = [c_uint8, c_void_p, c_size_t]
    lib.hw_enc_ping.restype = c_size_t
    lib.hw_enc_read.argtypes = [c_uint8, c_uint8, c_uint8, c_void_p, c_size_t]
    lib.hw_enc_read.restype = c_size_t
    lib.hw_enc_write.argtypes = [c_uint8, c_uint8, c_void_p, c_size_t, c_void_p, c_size_t]
    lib.hw_enc_write.restype = c_size_t
    lib.hw_enc_sync_write.argtypes = [c_uint8, c_uint8, c_void_p, c_void_p, c_size_t, c_void_p,
                                      c_size_t]
    lib.hw_enc_sync_write.restype = c_size_t
    return lib


class Wire:
    """Requests from the C encoder."""

    def __init__(self, lib):
        self.lib = lib

    def _out(self, fn, *args):
        buf = ctypes.create_string_buffer(80)
        n = fn(*args, buf, 80)
        assert n > 0
        return buf.raw[:n]

    def ping(self, i):
        return self._out(self.lib.hw_enc_ping, i)

    def read(self, i, addr, n):
        return self._out(self.lib.hw_enc_read, i, addr, n)

    def write(self, i, addr, data):
        d = ctypes.create_string_buffer(bytes(data), len(data))
        return self._out(self.lib.hw_enc_write, i, addr, d, len(data))

    def sync(self, addr, items):
        """items: [(id, bytes)] with equal lengths."""
        ids = ctypes.create_string_buffer(bytes(i for i, _ in items), len(items))
        data = b"".join(d for _, d in items)
        each = len(items[0][1])
        dbuf = ctypes.create_string_buffer(data, len(data))
        return self._out(self.lib.hw_enc_sync_write, addr, each, ids, dbuf, len(items))


@pytest.fixture()
def wire(lib):
    return Wire(lib)


@pytest.fixture()
def truth():
    return se.TruthCal.load(hd.CAL_EXAMPLE)


def make_board(truth, **kw):
    return se.build_board(truth, HOME, 0.04, sink=NullSink(), **kw)


def talk(board, req, timeout_us=2000):
    """Send one request, collect everything that comes back before the line goes quiet."""
    board.write(req)
    out = b""
    while True:
        got = board.read(64, timeout_us)
        if not got:
            return out
        out += got


def status(raw):
    """(id, error, params) of one status frame, checksum verified."""
    assert raw[:2] == b"\xff\xff", raw.hex()
    assert se.checksum(raw[2:-1]) == raw[-1], raw.hex()
    assert raw[3] == len(raw) - 4
    return raw[2], raw[4], raw[5:-1]


def run_for(board, seconds):
    board.idle_until(board.now_ns + int(seconds * 1e9))


# ---- the two frame implementations agree ------------------------------------------------------

def test_encoders_agree_with_known_vectors(wire):
    assert wire.ping(1) == bytes.fromhex("ffff010201fb")
    assert wire.read(1, 0x38, 2) == bytes.fromhex("ffff0104023802be")
    assert wire.write(1, 0x2A, b"\x00\x08") == se.frame(1, se.INSTR_WRITE, b"\x2a\x00\x08")
    assert wire.sync(0x2A, [(1, b"\x00\x08"), (2, b"\x00\x08")]) == bytes.fromhex(
        "fffffe0a832a0201000802000835")
    for i in (1, 7, 253):
        assert wire.ping(i) == se.frame(i, se.INSTR_PING)
        assert wire.read(i, 56, 6) == se.frame(i, se.INSTR_READ, bytes([56, 6]))


# ---- request, reply, registers -------------------------------------------------------------------

def test_ping_and_read_reply_with_the_right_bytes_and_timing(truth, wire):
    b = make_board(truth)
    t0 = b.now_ns
    raw = talk(b, wire.ping(3))
    assert status(raw) == (3, 0, b"")
    # the reply starts after the request ended and the return delay, never before
    first_arrival = t0 + 6 * b.byte_ns + b.return_delay_ns + 1 * b.byte_ns
    assert b.now_ns >= first_arrival

    raw = talk(b, wire.read(3, 56, 6))
    sid, err, par = status(raw)
    assert (sid, err, len(par)) == (3, 0, 6)
    pos = int.from_bytes(par[:2], "little")
    assert pos == round(truth.to_raw(2, HOME[2]))
    assert int.from_bytes(par[2:4], "little") == 0      # not moving
    assert b.stats["replies"] == 2


def test_negative_speed_and_load_use_the_sign_bit(truth, wire):
    b = make_board(truth)
    s = b.servo(1)
    talk(b, wire.write(1, 41, b"\x00"))                  # no acceleration limit
    here = round(s.pos)
    talk(b, wire.write(1, 42, here.to_bytes(2, "little")))
    talk(b, wire.write(1, 40, b"\x01"))
    talk(b, wire.write(1, 42, (here - 400).to_bytes(2, "little")))
    run_for(b, 0.05)
    par = status(talk(b, wire.read(1, 56, 6)))[2]
    speed = int.from_bytes(par[2:4], "little")
    load = int.from_bytes(par[4:6], "little")
    assert speed & 0x8000 and (speed & 0x7FFF) > 0       # moving down: sign bit set
    assert load & 0x0400                                  # pulling down: sign bit 10


def test_goal_does_not_move_a_servo_with_torque_off(truth, wire):
    b = make_board(truth)
    s = b.servo(2)
    p0 = s.pos
    talk(b, wire.write(2, 42, (round(p0) + 300).to_bytes(2, "little")))
    run_for(b, 0.5)
    assert s.pos == p0 and not s.torque
    assert s.jump_events == 0


def test_speed_and_acceleration_limits_hold(truth, wire):
    b = make_board(truth)
    s = b.servo(1)
    start = round(s.pos)
    vmax, acc = 800, 20                                  # counts/s, and 20 * 100 counts/s^2
    talk(b, wire.write(1, 46, vmax.to_bytes(2, "little")))
    talk(b, wire.write(1, 41, bytes([acc])))
    talk(b, wire.write(1, 42, start.to_bytes(2, "little")))
    talk(b, wire.write(1, 40, b"\x01"))
    talk(b, wire.write(1, 42, (start + 600).to_bytes(2, "little")))
    speeds, last, t = [], s.pos, b.now_ns
    for _ in range(1500):
        b.idle_until(b.now_ns + 2_000_000)               # 2 ms steps
        speeds.append((s.pos - last) / 0.002)
        last = s.pos
    assert max(speeds) <= vmax * 1.02
    assert max(speeds) >= vmax * 0.9                      # it does reach the ceiling
    # the last few counts are the servo settling on its goal, not part of the ramp
    ramp = [v for k, v in enumerate(speeds) if abs(start + 600 - (start + sum(speeds[:k]) * 0.002)) > 5]
    accels = [abs(ramp[k + 1] - ramp[k]) / 0.002 for k in range(len(ramp) - 1)]
    assert max(accels) <= acc * se.ACCEL_UNIT_RAW_S2 * 1.1
    assert abs(s.pos - (start + 600)) <= 1                # and it arrives


def test_goal_outside_the_angle_limit_is_refused_and_flagged(truth, wire):
    b = make_board(truth)
    s = b.servo(2)
    talk(b, wire.write(2, 42, round(s.pos).to_bytes(2, "little")))
    talk(b, wire.write(2, 40, b"\x01"))
    far = s.phys_max + 300
    sid, err, _ = status(talk(b, wire.write(2, 42, far.to_bytes(2, "little"))))
    assert err & se.ERR_ANGLE                              # the reply to the write carries it
    run_for(b, 2.0)
    assert s.pos <= s.phys_max + 1                         # it never went past its limit
    assert status(talk(b, wire.ping(2)))[1] & se.ERR_ANGLE  # and the flag stays
    talk(b, wire.write(2, 40, b"\x00"))                    # a torque cycle clears it
    assert status(talk(b, wire.ping(2)))[1] == 0


def test_a_bad_checksum_request_gets_silence(truth, wire):
    b = make_board(truth)
    req = bytearray(wire.write(1, 42, b"\x00\x08"))
    req[-1] ^= 0x01
    assert talk(b, bytes(req)) == b""
    assert b.parser.bad_cksum == 1
    assert b.servo(1).writes == 0
    assert status(talk(b, wire.ping(1)))[0] == 1           # and the next good one works


def test_unknown_address_and_bad_read_set_the_instruction_error(truth, wire):
    b = make_board(truth)
    assert status(talk(b, wire.read(1, 250, 20)))[1] & se.ERR_INSTR
    assert status(talk(b, wire.write(1, 60, b"\x01")))[1] & se.ERR_INSTR   # present block is read-only
    assert talk(b, wire.ping(77)) == b""                  # no such servo: silence


def test_sync_write_reaches_every_listed_servo_and_nobody_answers(truth, wire):
    b = make_board(truth)
    goals = {1: 1000, 4: 2222}
    req = wire.sync(42, [(i, g.to_bytes(2, "little")) for i, g in goals.items()])
    assert talk(b, req) == b""
    assert {i: b.servo(i).goal for i in goals} == goals
    assert b.stats["replies"] == 0
    # a malformed one (length not a multiple of the item size) changes nothing
    bad = bytearray(se.frame(se.ID_BROADCAST, se.INSTR_SYNC_WRITE, bytes([42, 2, 1, 0, 1, 2])))
    talk(b, bytes(bad))
    assert b.servo(2).goal == 0 and b.stats["bad_sync"] == 1


def test_torque_on_with_a_stale_goal_is_counted_as_a_jump(truth, wire):
    b = make_board(truth)                                  # boot goal is 0, servo is at ~2000
    talk(b, wire.write(1, 40, b"\x01"))
    assert b.servo(1).jump_events == 1 and b.servo(1).max_jump > 500
    b2 = make_board(truth)                                 # the safe order: goal first
    talk(b2, wire.write(1, 42, round(b2.servo(1).pos).to_bytes(2, "little")))
    talk(b2, wire.write(1, 40, b"\x01"))
    assert b2.servo(1).jump_events == 0


def test_requests_too_close_together_are_dropped(truth, wire):
    b = make_board(truth, min_gap_us=500.0)
    b.write(wire.ping(1))
    b.write(wire.ping(2))                                  # right behind it: dropped
    assert b.stats["dropped_gap"] == 1
    assert status(talk(b, b""))[0] == 1                    # only the first one was answered
    b.idle_until(b.now_ns + 1_000_000)
    assert status(talk(b, wire.ping(2)))[0] == 2


def test_a_dead_bus_is_silent_and_deaf(truth, wire):
    b = make_board(truth)
    b.dead = True
    assert talk(b, wire.ping(1)) == b""
    assert b.stats["frames"] == 0
    b.dead = False
    assert status(talk(b, wire.ping(1)))[0] == 1


def test_echo_returns_the_hosts_own_bytes_first(truth, wire):
    conf = se.parse_conf(hd.CAL_EXAMPLE.read_text())
    conf["hw.echo_tx"] = "1"
    truth.profile = se.Profile(conf)
    b = make_board(truth)
    req = wire.ping(1)
    raw = talk(b, req)
    assert raw[:len(req)] == req
    assert status(raw[len(req):])[0] == 1


def test_a_whole_bus_cycle_costs_its_wire_time(truth, wire, lib):
    """192 bytes per cycle for 8 servos: the time must come out of the baud rate, not luck."""
    nbytes = int(lib.hw_cycle_bytes())
    assert nbytes == 192
    for baud, lo, hi in ((1_000_000, 1.92, 4.5), (115_200, 16.0, 30.0)):
        b = make_board(truth, baud=baud)
        t0 = b.now_ns
        b.write(wire.sync(42, [(i, b"\x00\x08") for i in range(1, 9)]))
        for i in range(1, 9):
            b.write(wire.read(i, 56, 6))
            got = b""
            while len(got) < 12:                               # a 6-byte block: 12-byte reply
                got += b.read(12 - len(got), 2000)
            assert status(got)[0] == i
        ms = (b.now_ns - t0) / 1e6
        assert lo <= ms <= hi, (baud, ms)


def test_independent_decoder_survives_noise(truth, wire):
    b = make_board(truth)
    b.write(bytes([0x00, 0xFF, 0xFF, 0xFF, 0x01, 0x02]) + b"\x00" * 3)   # noise and a stub
    assert status(talk(b, wire.ping(5)))[0] == 5
    b.write(bytes([0xFF, 0xFF, 0x01, 0x70, 0x01]))                       # impossible length
    assert b.parser.bad_len == 1
    assert status(talk(b, wire.ping(5)))[0] == 5


if __name__ == "__main__":
    sys.exit(pytest.main([__file__, "-q"]))
