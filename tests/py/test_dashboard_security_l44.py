"""L44-02 (BUG-031, SEC-49): the dashboard bridge bounds its threads and the time one request may take.

Before: a ThreadingHTTPServer with no cap on connections, and a per-read socket timeout that every
byte restarts, so a client that sends a byte every few seconds held a thread for as long as it liked.
Loopback only, so the clients here are local processes, as on the machine that runs the walkthrough.
"""
import os
import socket
import sys
import threading
import time

import pytest

DASH = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..",
                                    "host", "dashboard"))
sys.path.insert(0, DASH)
import bridge  # noqa: E402


@pytest.fixture
def small(monkeypatch):
    monkeypatch.setattr(bridge, "MAX_CONNS", 3)
    monkeypatch.setattr(bridge, "REQUEST_S", 1.0)
    srv = bridge.make_server(offline=True)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    yield srv
    srv.shutdown()
    srv.server_close()


def connect(srv):
    return socket.create_connection(("127.0.0.1", srv.server_port), timeout=5)


def get_status(srv):
    c = connect(srv)
    c.sendall(b"GET /favicon.ico HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
    head = b""
    while b"\r\n" not in head:
        chunk = c.recv(200)
        if not chunk:
            break
        head += chunk
    c.close()
    return head.split(b"\r\n")[0]


def wait_closed(sock, limit_s):
    """True if the server closes `sock` within limit_s seconds."""
    sock.settimeout(0.2)
    end = time.monotonic() + limit_s
    while time.monotonic() < end:
        try:
            if sock.recv(1) == b"":
                return True
        except socket.timeout:
            continue
        except OSError:
            return True
    return False


def test_sec49_a_drip_of_bytes_is_cut_off_when_the_request_time_is_up(small):
    c = connect(small)
    start = time.monotonic()
    cut = False
    while time.monotonic() - start < 6:
        try:
            c.sendall(b"X")                       # the line never ends, and each byte restarts a read timeout
        except OSError:
            cut = True
            break
        if wait_closed(c, 0.3):
            cut = True
            break
    c.close()
    assert cut, "a client sending a byte every 0.3 s still held its connection after 6 s"
    assert time.monotonic() - start < 4           # REQUEST_S is 1 s here; a loaded host gets slack


def test_sec49_a_connection_past_the_cap_is_closed_without_a_thread(small):
    held = [connect(small) for _ in range(3)]     # idle: the server waits for their request lines
    time.sleep(0.3)                               # let the server take all three
    extra = connect(small)
    try:
        assert wait_closed(extra, 2), "the fourth connection was kept"
    finally:
        extra.close()
    for c in held:
        c.close()


def test_sec49_a_slot_comes_back_when_a_connection_ends(small):
    held = [connect(small) for _ in range(3)]
    time.sleep(0.3)
    for c in held:
        c.close()
    deadline = time.monotonic() + 3
    status = b""
    while time.monotonic() < deadline:
        status = get_status(small)
        if status.startswith(b"HTTP/1.0 204"):
            break
        time.sleep(0.1)
    assert status.startswith(b"HTTP/1.0 204"), status


def test_sec49_an_ordinary_request_is_untouched(small):
    assert get_status(small).startswith(b"HTTP/1.0 204")


def test_sec49_the_real_limits_are_sane():
    assert 8 <= bridge.MAX_CONNS <= 256
    assert bridge.REQUEST_S >= bridge.Handler.timeout > 0
