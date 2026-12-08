"""Regression tests for the L13 security review of host/coproc: SEC-10 (no second bind on a
port), SEC-11 (connection cap and a per-request deadline) and SEC-12 (a pattern ended with `$`
accepts a trailing newline). No network beyond loopback sockets of the test's own."""
import json
import shutil
import socket
import sys
import threading
import time

import pytest

from test_coproc_hosted_fakes import ROOT, block_network, hosted  # noqa: F401
import replay  # noqa: E402
import server as srv  # noqa: E402
from prompts import PROMPT_VERSIONS  # noqa: E402

# ---- SEC-12: `$` matches before a final newline; \Z does not ----------------------------------

COMMANDS = ["mv /world/shelf/gear /world/orders/1043/", "ls /world/orders/1043",
            "cat /world/shelf/gear/.mass", "wfs plan /world/shelf/gear /world/orders/1043"]


@pytest.mark.parametrize("line", COMMANDS)
def test_a_command_with_a_trailing_newline_is_not_valid(line):
    assert replay.valid_command(line)
    for tail in ("\n", "\n\n", "\r\n", " "):
        assert not replay.valid_command(line + tail), repr(tail)


def test_a_label_with_a_trailing_newline_is_not_a_label():
    assert replay.LABEL_RE.match("ball-bearing") and not replay.LABEL_RE.match("gear\n")


def test_the_request_line_patterns_end_at_the_end_of_the_string():
    for rx, good in ((srv.INT_RE, "42"), (srv.COLOR_RE, "grey"), (srv.USER_RE, "alex"),
                     (srv.GROUPS_RE, "alex,sam"), (hosted.MODEL_RE, "claude-opus-5-5"),
                     (hosted.KEY_RE, "abcdefgh12345"), (hosted.TOKEN_RE, "abcdefgh12345")):
        assert rx.match(good) and not rx.match(good + "\n"), rx.pattern


def write_cache(tmp_path, agent_entries, label_entries=None):
    for name, kind, entries in (("labels.json", "rp1", label_entries or {}),
                                ("agent.json", "rp3", agent_entries)):
        doc = {"v": 1, "stub": True, "_meta": {"prompt_version": PROMPT_VERSIONS[kind]},
               "entries": entries}
        (tmp_path / name).write_text(json.dumps(doc), encoding="utf-8")


def test_a_cache_file_cannot_smuggle_a_newline_through_a_command(tmp_path):
    write_cache(tmp_path, {"x": {"cmds": ["ls /world/a"]}})
    replay.Cache(tmp_path)                                         # the control: this one loads
    write_cache(tmp_path, {"x": {"cmds": ["ls /world/a\nrm -rf /world"]}})
    with pytest.raises(replay.CacheError):
        replay.Cache(tmp_path)
    write_cache(tmp_path, {"x": {"cmds": ["ls /world/a\n"]}})
    with pytest.raises(replay.CacheError):
        replay.Cache(tmp_path)


def test_a_cache_label_with_a_trailing_newline_is_refused(tmp_path):
    entry = {"label": "gear\n", "conf": 0.9, "fragile": False, "mass_kg": 0.3}
    write_cache(tmp_path, {}, {"cylinder grey": entry})
    with pytest.raises(replay.CacheError):
        replay.Cache(tmp_path)


# ---- the server: SEC-10 and SEC-11 ------------------------------------------------------------

def make_server():
    return srv.Server(("127.0.0.1", 0), replay.Cache(ROOT / "data" / "cache"), "replay")


@pytest.fixture
def live():
    server = make_server()
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    yield server
    server.shutdown()
    server.server_close()
    thread.join(5)


class Conn:
    def __init__(self, server):
        self.sock = socket.create_connection(("127.0.0.1", server.server_address[1]), timeout=5)
        self.f = self.sock.makefile("rb")

    def line(self):
        return self.f.readline()

    def call(self, data):
        self.sock.sendall(data)
        return self.f.readline()

    def close(self):
        self.f.close()
        self.sock.close()


def test_a_second_server_cannot_bind_a_port_that_is_in_use():
    first = make_server()
    try:
        with pytest.raises(OSError):
            srv.Server(first.server_address, replay.Cache(ROOT / "data" / "cache"), "replay")
    finally:
        first.server_close()


@pytest.mark.skipif(not hasattr(socket, "SO_EXCLUSIVEADDRUSE"), reason="a Windows socket option")
def test_on_windows_a_reuseaddr_socket_cannot_share_the_port():
    first = make_server()
    other = socket.socket()
    try:
        assert srv.Server.allow_reuse_address is False
        other.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        with pytest.raises(OSError):
            other.bind(first.server_address)
    finally:
        other.close()
        first.server_close()


def test_connections_past_the_cap_are_told_busy_and_a_slot_comes_back(live):
    held = [Conn(live) for _ in range(srv.MAX_CONNS)]
    try:
        for c in held:                                  # every one is accepted and being served
            assert c.call(b"PING\n").startswith(b"PONG replay")
        extra = Conn(live)
        assert extra.line() == b"ERR busy\n" and extra.line() == b""      # told, then closed
        extra.close()
    finally:
        for c in held:
            c.close()
    for _ in range(60):                                 # the held threads end; a slot is free
        c = Conn(live)
        reply = c.call(b"PING\n")
        c.close()
        if reply.startswith(b"PONG"):
            break
        time.sleep(0.05)
    assert reply.startswith(b"PONG replay")


def test_a_trickled_request_is_cut_off_at_the_deadline(live, monkeypatch):
    monkeypatch.setattr(srv, "REQUEST_S", 0.6)
    c = Conn(live)
    c.sock.sendall(b"LABEL 1 box 1 1 1 grey 100\n")     # promises 100 bytes, sends one per 0.15 s
    c.sock.settimeout(0.15)
    start, reply = time.monotonic(), b""
    while time.monotonic() - start < 5 and not reply:
        try:
            c.sock.sendall(b"x")
            reply = c.sock.recv(100)
        except socket.timeout:
            pass
        except OSError:
            break
    assert reply == b"ERR request too slow\n" and time.monotonic() - start < 3
    c.sock.settimeout(2)
    assert c.sock.recv(100) == b""                       # and the thread let go of the socket
    c.sock.close()


def test_a_trickled_request_line_is_cut_off_too(live, monkeypatch):
    monkeypatch.setattr(srv, "REQUEST_S", 0.5)
    c = Conn(live)
    c.sock.settimeout(0.15)
    start, reply = time.monotonic(), b""
    while time.monotonic() - start < 5 and not reply:   # never sends the newline
        try:
            c.sock.sendall(b"P")
            reply = c.sock.recv(100)
        except socket.timeout:
            pass
        except OSError:
            break
    assert reply == b"ERR request too slow\n" and time.monotonic() - start < 3
    c.sock.close()


def test_a_slow_but_in_time_request_and_idle_gaps_between_requests_are_fine(live, monkeypatch):
    monkeypatch.setattr(srv, "REQUEST_S", 1.5)
    c = Conn(live)
    c.sock.sendall(b"PI")
    time.sleep(0.3)
    assert c.call(b"NG\n").startswith(b"PONG")           # one request, in two pieces
    time.sleep(1.8)                                      # idle for longer than REQUEST_S
    assert c.call(b"PING\nPING\n").startswith(b"PONG")   # two requests in one segment
    assert c.line().startswith(b"PONG")
    c.close()


def test_a_silent_connection_is_closed_quietly_after_the_idle_limit(live, monkeypatch):
    monkeypatch.setattr(srv, "IDLE_S", 0.3)
    c = Conn(live)
    assert c.line() == b""                               # no error text: nothing was asked
    c.close()


def test_a_payload_larger_than_one_read_still_arrives_whole(live):
    png = bytes(range(256)) * 300                        # 76800 bytes, over the 64 KiB read size
    head = f"LABEL 7 cylinder 0.06 0.06 0.02 grey {len(png)}\n".encode()
    c = Conn(live)
    assert c.call(head + png) == b"OK 7 gear 0.91 0 0.310\n"
    c.close()
