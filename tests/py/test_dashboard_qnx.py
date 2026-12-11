"""The live link to the QNX guest: wfs-export's snapshot, the bridge's reader, and what the page is told.

The snapshot text below is the same literal tests/unit/test_tools_export.c makes the C exporter produce
from a small /world, so the two sides are tied together by it. The guest is stood in for by a local
socket that sends exactly those bytes; the real thing (the C program in QEMU) is shown in results/ui/.
No conftest or __init__ (lane L7 owns those)."""
import json
import os
import socket
import sys
import threading
import time

import pytest

DASH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "host", "dashboard")
sys.path.insert(0, os.path.abspath(DASH))
import bridge                                     # noqa: E402
import dash_qnx as Q                              # noqa: E402

SYSTEM = "QNX worldfs 8.0.0 2026/10/30 x86pc x86_64\ntarget qemu"
STATUS = ("WorldFS 0.1.0   mode: act   stop: clear\nqueue   0 waiting\nlast    none\n")
TIMING = "period_us 1000\nmax_us 41\n"
EVENTS = "10:41:01 appear shelf/gear\n10:41:07 moved shelf/gear -> orders/1042\n"
TREE = ("p\t\t\tbench\np\t\t\torders\np\t\t\torders/1042\n"
        "o\tvisible\t0.142 kg\torders/1042/bearing\np\t\t\tshelf\n"
        "o\tvisible\t0.310 kg (estimated)\tshelf/gear\no\tmoving\t0.018 kg\tshelf/vial\n")


def section(name, text):
    return b"%s -1\n" % name.encode() if text is None else b"%s %d\n%s\n" % (name.encode(), len(text.encode()), text.encode())


def snapshot(**over):
    """The bytes wfs-export sends. Pass name=None for a file the guest could not read."""
    s = dict(system=SYSTEM, clock="10:41:12", status=STATUS, timing=TIMING, why="", events=EVENTS, tree=TREE)
    s.update(over)
    return b"WFSX 1\n" + b"".join(section(k, s[k]) for k in
                                  ("system", "clock", "status", "timing", "why", "events", "tree")) + b"end\n"


class Guest(threading.Thread):
    """Listens on a loopback port and sends `payload` to every connection, then closes it."""

    def __init__(self, payload, hold_s=0.0):
        super().__init__(daemon=True)
        self.payload, self.hold_s = payload, hold_s
        self.sock = socket.socket()
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(4)
        self.port = self.sock.getsockname()[1]
        self.start()

    def run(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            try:
                c.sendall(self.payload)
                time.sleep(self.hold_s)
            except OSError:
                pass
            c.close()

    def close(self):
        self.sock.close()


@pytest.fixture
def guest():
    made = []

    def make(payload, hold_s=0.0):
        g = Guest(payload, hold_s)
        made.append(g)
        return g
    yield make
    for g in made:
        g.close()


def dash_for(port, timeout=2.0):
    d = bridge.Dashboard(qnx=("127.0.0.1", port))
    d.source.timeout = timeout
    return d


# ---- the wire format -------------------------------------------------------------------------

def test_snapshot_parses_into_its_sections():
    parts = Q.parse_snapshot(snapshot())
    assert parts["status"] == STATUS and parts["timing"] == TIMING and parts["why"] == ""
    assert parts["clock"] == "10:41:12" and parts["events"] == EVENTS and parts["system"] == SYSTEM


def test_a_file_the_guest_could_not_read_is_none():
    parts = Q.parse_snapshot(snapshot(status=None, timing=None))
    assert parts["status"] is None and parts["timing"] is None and parts["tree"] == TREE


def test_file_text_cannot_pose_as_a_section():
    evil = "line\nend\nstatus 5\nhello\nWFSX 1\n"
    parts = Q.parse_snapshot(snapshot(why=evil))
    assert parts["why"] == evil and parts["status"] == STATUS       # the length says where it ends


@pytest.mark.parametrize("data", [
    b"", b"HTTP/1.0 200 OK\r\n\r\n", b"WFSX 2\nend\n",
    snapshot()[:-4],                                                  # no end
    snapshot()[:40],                                                  # cut inside a section
    b"WFSX 1\nstatus 99999999999\nx\nend\n",                          # a length too big to be believed
    b"WFSX 1\nstatus 3\nabcX\nend\n",                                 # no newline after the body
    b"WFSX 1\nstatus 1\na\nstatus 1\nb\nend\n",                       # a section twice
    b"WFSX 1\nSTATUS 1\na\nend\n",                                    # not a section name
])
def test_not_a_snapshot_is_refused(data):
    with pytest.raises(ValueError):
        Q.parse_snapshot(data)


def test_tree_rows_match_what_a_directory_gives():
    rows = Q.tree_rows(TREE)
    assert [r["path"] for r in rows] == ["bench", "orders", "orders/1042", "orders/1042/bearing", "shelf",
                                         "shelf/gear", "shelf/vial"]
    gear = rows[5]
    assert gear == {"path": "shelf/gear", "name": "gear", "depth": 1, "kind": "object", "mass": "310 g",
                    "state": "visible"}
    assert rows[2]["kind"] == "place" and rows[2]["mass"] is None and rows[2]["state"] is None
    assert rows[6]["state"] == "moving" and rows[3]["depth"] == 2


def test_tree_rows_drop_what_is_not_a_row_and_what_would_lie():
    rows = Q.tree_rows("x\ty\n\n" "o\tv\t1 kg\t\n" "q\t\t\tbad\n" "o\t‮visible\t0.1 kg\ta‮b\n")
    assert [r["path"] for r in rows] == ["ab"] and rows[0]["state"] == "visible"      # bidi controls cleaned
    many = "".join("p\t\t\tn%d\n" % i for i in range(Q.MAX_NODES + 50))
    assert len(Q.tree_rows(many)) == Q.MAX_NODES


def test_system_line_and_label_say_only_what_the_guest_said():
    sysd = Q.describe(SYSTEM)
    assert sysd["sysname"] == "QNX" and sysd["release"] == "8.0.0" and sysd["target"] == "qemu"
    assert Q.label_of(sysd) == "live: QNX 8.0 in QEMU"
    assert Q.label_of(Q.describe("QNX w 8.0.0 v x86pc x86_64\ntarget board")) == "live: QNX 8.0 on a board"
    assert Q.label_of(Q.describe("QNX w 8.0.0 v x86pc x86_64\ntarget unspecified")) == "live: QNX 8.0"
    assert Q.label_of(Q.describe("Linux h 6.1 #1 x86_64")) == "live: Linux 6.1"      # never says QNX for a Linux box
    assert Q.label_of({}) == "live: a guest that did not say what it is"


# ---- the reader ------------------------------------------------------------------------------

def test_reader_returns_what_a_directory_source_returns(guest):
    g = guest(snapshot())
    src = Q.QnxSource(("127.0.0.1", g.port))
    raw = src.read()
    assert set(raw) == {"status", "timing", "why", "events", "tree", "clock"}
    assert raw["status"] == STATUS and raw["clock"] == "10:41:12"
    assert raw["events"] == EVENTS.strip().split("\n") and len(raw["tree"]) == 7
    assert src.problem is None and src.system["target"] == "qemu"


def test_nothing_listening_is_said_plainly():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    src = Q.QnxSource(("127.0.0.1", port), timeout=1.0)
    assert src.read() is None
    assert "127.0.0.1:%d" % port in src.problem and "wfs-export running" in src.problem   # refused, or (Windows) no answer


def test_a_guest_without_wfs_tree_is_not_connected(guest):
    g = guest(snapshot(status=None, timing=None, why=None, tree=""))
    src = Q.QnxSource(("127.0.0.1", g.port))
    assert src.read() is None and "wfs-tree" in src.problem


def test_a_peer_that_is_not_the_exporter_is_refused(guest):
    g = guest(b"SSH-2.0-OpenSSH_9.6\r\n")
    src = Q.QnxSource(("127.0.0.1", g.port))
    assert src.read() is None and "not with a wfs-export snapshot" in src.problem


def test_a_peer_that_never_ends_cannot_hold_a_poll(guest):
    g = guest(snapshot()[:-4], hold_s=5.0)                  # sends all but "end", then keeps the line open
    src = Q.QnxSource(("127.0.0.1", g.port), timeout=0.6)
    t0 = time.monotonic()
    assert src.read() is None
    assert time.monotonic() - t0 < 2.0 and src.problem


def test_a_flood_is_cut_off(guest):
    g = guest(b"WFSX 1\n" + b"x" * (Q.MAX_TOTAL + 70000))
    src = Q.QnxSource(("127.0.0.1", g.port))
    assert src.read() is None and src.problem


# ---- what the page is told -------------------------------------------------------------------

def test_state_for_a_live_guest_names_its_source(guest):
    g = guest(snapshot())
    st = dash_for(g.port).state()
    assert st["connected"] is True and st["offline"] is False
    assert st["source"]["kind"] == "qnx" and st["source"]["label"] == "live: QNX 8.0 in QEMU"
    assert st["source"]["system"] == "QNX worldfs 8.0.0 2026/10/30 x86pc x86_64"
    assert st["source"]["peer"] == "127.0.0.1:%d" % g.port and st["source"]["problem"] is None
    assert st["clock"] == "10:41:12" and st["mode"] == "act" and st["stop"] == "clear"
    assert st["status_text"] == ["WorldFS 0.1.0   mode: act   stop: clear", "queue   0 waiting", "last    none"]
    assert [r["path"] for r in st["tree"]][:2] == ["bench", "orders"]
    assert st["log"][-1]["kind"] == "moved" and st["loop"]["worst_us"] == 41


def test_state_without_the_guest_invents_nothing():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    d = dash_for(port, timeout=1.0)
    st = d.state()
    assert st["connected"] is False and st["tree"] == [] and st["status_text"] == []
    assert st["mode"] is None and st["stop"] is None and st["loop"] is None and st["timing"] is None
    assert st["source"]["kind"] == "qnx" and "not connected" in st["source"]["label"]
    assert st["source"]["problem"] and st["source"]["system"] is None
    assert all(p["state"] == "unknown" for p in st["processes"])


def test_no_source_at_all_says_the_qnx_side_is_not_connected():
    st = bridge.Dashboard().state()
    assert st["connected"] is False and st["source"]["kind"] == "none"
    assert st["source"]["label"] == "QNX side not connected" and st["tree"] == []


def test_a_directory_is_labelled_as_a_directory(tmp_path):
    (tmp_path / ".wfs").mkdir()
    (tmp_path / ".wfs" / "status").write_text(STATUS)
    st = bridge.Dashboard(world=str(tmp_path)).state()
    assert st["connected"] is True and st["source"]["kind"] == "directory"
    assert "not a QNX guest" in st["source"]["detail"] and "QNX 8" not in st["source"]["label"]


def test_the_recorded_sequence_says_it_is_not_live():
    st = bridge.Dashboard(offline=True).state(t=6)
    assert st["source"]["kind"] == "recorded" and st["source"]["label"] == "Recorded sequence (not live)"


def test_cli_checks_the_qnx_address():
    with pytest.raises(SystemExit) as e:
        bridge.main(["--qnx", "nonsense"])
    assert e.value.code == 2
    with pytest.raises(SystemExit):
        bridge.main(["--qnx", "127.0.0.1:99999"])
    with pytest.raises(SystemExit):
        bridge.main(["--qnx", "127.0.0.1:1", "--world", "x"])            # one source at a time


def test_the_state_route_serves_the_live_source(guest):
    import http.client
    g = guest(snapshot())
    srv = bridge.make_server(port=0, qnx=("127.0.0.1", g.port))
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    try:
        c = http.client.HTTPConnection("127.0.0.1", srv.server_port, timeout=5)
        c.request("GET", "/api/state")
        body = json.loads(c.getresponse().read())
        assert body["source"]["label"] == "live: QNX 8.0 in QEMU" and body["connected"] is True
    finally:
        srv.shutdown()
        srv.server_close()
