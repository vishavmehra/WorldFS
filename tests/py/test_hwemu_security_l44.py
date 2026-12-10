"""L44-04 and L44-05: the emulated servo board's listener and its request log.

EMULATED DEVICE, HOST. Loopback only, no QEMU.

L44-04  Board.requests kept every valid request for the life of the process (about 115 bytes each,
        measured on the host), so a long run grew without limit. It now holds at most REQUESTS_KEEP.
L44-05  serve() set SO_REUSEADDR, which on Windows lets a second process bind a port that is already
        listening (the same hole as SEC-10): a look-alike could take the guest's serial line.
"""
import socket
import threading

import pytest

import hw_driver as hd  # noqa: F401  (puts host/hwemu on sys.path)
import serve
import servo_emu as se
from plant_sink import NullSink

HOME = [-1.6367576, -0.8038060, 0.0628932, -2.8225249, 0.0506214, 2.0202528, -0.0674952]


def make_board():
    return se.build_board(se.TruthCal.load(hd.CAL_EXAMPLE), HOME, 0.04, sink=NullSink())


def test_the_request_log_is_bounded_and_the_frame_count_is_not(monkeypatch):
    monkeypatch.setattr(se, "REQUESTS_KEEP", 100)
    board = make_board()
    for _ in range(450):
        board.write(se.frame(3, se.INSTR_PING))
        board.rx.clear()
    assert board.stats["frames"] == 450                     # every one was executed and counted
    assert 50 < len(board.requests) <= 100                  # but the log keeps the recent ones only
    t = [r[0] for r in board.requests]
    assert t == sorted(t) and t[-1] == board.now_ns         # the newest is last


def test_below_the_bound_the_log_is_the_plain_list_the_tests_index():
    board = make_board()
    for _ in range(10):
        board.write(se.frame(3, se.INSTR_PING))
    assert isinstance(board.requests, list) and len(board.requests) == 10
    assert len(board.requests[2:4]) == 2
    assert se.REQUESTS_KEEP >= 10_000


def test_a_second_listener_cannot_take_a_port_that_is_already_serving():
    stop, port, ready = threading.Event(), [], threading.Event()
    first = threading.Thread(target=serve.serve, args=(make_board(), "127.0.0.1", 0), daemon=True,
                             kwargs=dict(stop=stop, ready=lambda p: (port.append(p), ready.set())))
    first.start()
    assert ready.wait(5)
    try:
        late = threading.Event()
        threading.Timer(1.5, late.set).start()              # so a listener that wrongly binds ends
        with pytest.raises(OSError):
            serve.serve(make_board(), "127.0.0.1", port[0], stop=late)
        with socket.create_connection(("127.0.0.1", port[0]), timeout=3) as c:   # still the first one
            c.sendall(se.frame(3, se.INSTR_PING))
            c.settimeout(3)
            assert c.recv(16) == se.frame(3, 0)
    finally:
        stop.set()
        first.join(5)
