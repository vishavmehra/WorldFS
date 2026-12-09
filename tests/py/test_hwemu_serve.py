"""The emulated servo board over TCP (host/hwemu/serve.py): what a QEMU serial line would see.

EMULATED DEVICE, HOST. Loopback only; no real serial port, no QEMU in this test.
"""
import socket
import threading
import time

import pytest

import hw_driver as hd  # noqa: F401  (puts host/hwemu on sys.path)
import serve
import servo_emu as se
from plant_sink import NullSink

HOME = [-1.6367576, -0.8038060, 0.0628932, -2.8225249, 0.0506214, 2.0202528, -0.0674952]


@pytest.fixture()
def server():
    truth = se.TruthCal.load(hd.CAL_EXAMPLE)
    board = se.build_board(truth, HOME, 0.04, sink=NullSink())
    stop, port = threading.Event(), []
    ready = threading.Event()
    th = threading.Thread(target=serve.serve, args=(board, "127.0.0.1", 0),
                          kwargs=dict(stop=stop, ready=lambda p: (port.append(p), ready.set())),
                          daemon=True)
    th.start()
    assert ready.wait(5)
    yield board, port[0]
    stop.set()
    th.join(5)


def ask(port, req, want):
    with socket.create_connection(("127.0.0.1", port), timeout=3) as c:
        c.sendall(req)
        got = b""
        t0 = time.monotonic()
        while len(got) < want and time.monotonic() - t0 < 3:
            try:
                got += c.recv(64)
            except socket.timeout:
                break
        return got


def test_a_ping_over_tcp_gets_the_servos_status_frame(server):
    board, port = server
    got = ask(port, se.frame(3, se.INSTR_PING), 6)
    assert got == se.frame(3, 0)                       # id 3, no error, no parameters
    assert board.stats["replies"] == 1


def test_a_damaged_request_over_tcp_gets_silence(server):
    board, port = server
    bad = bytearray(se.frame(3, se.INSTR_PING))
    bad[-1] ^= 1
    assert ask(port, bytes(bad), 6) == b""
    assert board.parser.bad_cksum == 1


def test_a_non_loopback_address_is_refused_without_the_flag():
    truth = se.TruthCal.load(hd.CAL_EXAMPLE)
    board = se.build_board(truth, HOME, 0.04, sink=NullSink())
    with pytest.raises(ValueError, match="loopback"):
        serve.serve(board, "0.0.0.0", 0)
