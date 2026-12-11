"""Dashboard bridge: the page is served, the JSON has every field, the formats parse, a missing
source reads as 'disconnected', and nothing listens beyond loopback. Display-only checks too:
the page has nothing that can command anything. No conftest or __init__ (lane L7 owns those)."""
import http.client
import json
import os
import re
import socket
import sys
import threading

import pytest

DASH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "host", "dashboard")
sys.path.insert(0, os.path.abspath(DASH))
import bridge                                     # noqa: E402
import dash_offline                                  # noqa: E402
import dash_parse as P                            # noqa: E402
import dash_sources as S                          # noqa: E402

FIELDS = {"offline", "connected", "clock", "mode", "stop", "scene_age_s", "stale", "stale_limit_s",
          "scene_objects", "arm", "loop", "queue", "tree", "last_event", "event", "banner",
          "processes", "frame"}

STATUS = """WorldFS 0.1.0   mode: act   stop: clear
arm     idle at home                loop 1000 Hz  worst late 41 us  overruns 0
scene   7 objects, 0.07 s old       camera 15 fps
queue   0 waiting
last    10:41:07 ok   mv shelf/gear -> orders/1042   8.2 s   by vishav
"""
EVENTS = """10:40:12.331 appear shelf/gear
10:41:07.902 moved shelf/gear -> orders/1042
10:44:51.006 nudged bench/apple 0.04 m
10:47:30.512 stop set by lead
10:49:10.220 proc wfs-eyes restarted
"""
TIMING = ("period_us 1000\nsamples 600000\nmedian_us 18\np99_us 44\np999_us 71\n"
          "max_us 163\noverruns 0\n")


def get(srv, path, method="GET", host=None):
    c = http.client.HTTPConnection("127.0.0.1", srv.server_port, timeout=5)
    c.putrequest(method, path, skip_host=host is not None)
    if host is not None:
        c.putheader("Host", host)
    c.endheaders()
    r = c.getresponse()
    body = r.read()
    c.close()
    return r.status, dict(r.getheaders()), body


def state(srv, t):
    return json.loads(get(srv, "/api/state?t=%s" % t)[2])


@pytest.fixture(scope="module")
def offline_srv():
    srv = bridge.make_server(offline=True)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    yield srv
    srv.shutdown()
    srv.server_close()


def serve(**kw):
    srv = bridge.make_server(**kw)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


# ---- the server ---------------------------------------------------------------------------

def test_page_and_assets_are_served(offline_srv):
    code, hdr, body = get(offline_srv, "/")
    assert code == 200 and hdr["Content-Type"].startswith("text/html") and b"WorldFS" in body
    assert get(offline_srv, "/app.js")[0] == 200 and get(offline_srv, "/style.css")[0] == 200
    assert get(offline_srv, "/nope")[0] == 404
    assert get(offline_srv, "/../bridge.py")[0] == 404                 # only the whitelist is served
    assert "default-src 'none'" in hdr["Content-Security-Policy"]


def test_state_has_every_field_and_says_offline(offline_srv):
    s = state(offline_srv, 6)
    assert FIELDS <= set(s) and s["offline"] is True and s["connected"] is True
    assert [p["name"] for p in s["processes"]] == list(P.PROCS) and len(s["tree"]) > 5
    assert s["mode"] == "act" and s["stop"] == "clear" and s["arm"].startswith("moving")
    code, hdr, jpeg = get(offline_srv, "/api/frame.jpg?t=6")
    assert code == 200 and hdr["Content-Type"] == "image/jpeg" and jpeg[:2] == b"\xff\xd8"


def test_every_designed_state_is_reachable(offline_srv):          # ui-design 3.5
    rows = {r["path"]: r["state"] for r in state(offline_srv, 5)["tree"]}
    assert rows["shelf/gear"] == "moving"                            # the object being moved
    later = {r["path"]: r["state"] for r in state(offline_srv, 14)["tree"]}
    assert later["orders/1042/gear"] == "visible"
    b = state(offline_srv, 16)["banner"]
    assert b["kind"] == "refused" and "limit is 3.0 kg" in b["text"]
    assert b["age_s"] < b["hold_s"] == 4.0
    assert state(offline_srv, 20.5)["banner"] is None                  # held for 4 s, then gone
    assert state(offline_srv, 22)["stop"] == "STOPPED"
    s = state(offline_srv, 27)
    assert s["stale"] and s["scene_age_s"] > s["stale_limit_s"]
    def eyes(t):
        return {p["name"]: p["state"] for p in state(offline_srv, t)["processes"]}["eyes"]

    assert eyes(31) == "dead" and eyes(33) == "restarting" and eyes(35) == "healthy"
    d = state(offline_srv, 37)
    assert d["connected"] is False and d["tree"] == [] and d["offline"] is True


def test_it_only_reads_and_checks_the_host_header(offline_srv):
    for m in ("POST", "PUT", "DELETE", "PATCH"):
        assert get(offline_srv, "/api/state", method=m)[0] == 405
    assert get(offline_srv, "/api/state", host="evil.example")[0] == 403
    assert get(offline_srv, "/api/state", host="localhost:1")[0] == 200


def test_nothing_listens_beyond_loopback(offline_srv):
    assert offline_srv.server_address[0] == "127.0.0.1"
    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        probe.connect(("192.0.2.1", 9))                              # picks this host's LAN address
        lan = probe.getsockname()[0]
    except OSError:
        lan = None
    finally:
        probe.close()
    if lan is None or lan.startswith("127."):
        pytest.skip("no non-loopback address on this machine")
    with pytest.raises(OSError):
        socket.create_connection((lan, offline_srv.server_port), timeout=2).close()


def test_t_is_ignored_outside_offline_mode(tmp_path):
    srv = serve(world=str(tmp_path / "missing"))
    try:
        s = state(srv, 6)
        assert s["offline"] is False and s["connected"] is False
    finally:
        srv.shutdown()
        srv.server_close()


# ---- a missing or unreadable source is 'disconnected', never a crash ------------------------

def test_missing_world_is_disconnected(tmp_path):
    srv = serve(world=str(tmp_path / "nope"))
    try:
        s = json.loads(get(srv, "/api/state")[2])
        assert FIELDS <= set(s) and s["connected"] is False and s["offline"] is False
        assert all(p["state"] == "unknown" for p in s["processes"]) and s["banner"] is None
        assert get(srv, "/api/frame.jpg")[0] == 404
    finally:
        srv.shutdown()
        srv.server_close()


def test_unreadable_status_is_disconnected(tmp_path):
    (tmp_path / ".wfs" / "status").mkdir(parents=True)               # a directory, not a file
    assert bridge.Dashboard(world=str(tmp_path)).state()["connected"] is False
    (tmp_path / ".wfs" / "status").rmdir()
    (tmp_path / ".wfs" / "status").write_text("   \n")               # empty
    assert bridge.Dashboard(world=str(tmp_path)).state()["connected"] is False


def test_reads_a_real_directory(tmp_path):
    w = tmp_path
    (w / ".wfs").mkdir()
    (w / ".wfs" / "status").write_text(STATUS + "tree=healthy referee=healthy eyes=dead\n"
                                       "safety=healthy ask=absent\n")
    (w / ".wfs" / "timing").write_text(TIMING)
    (w / ".wfs" / "events").write_text(EVENTS)
    for place, obj, mass, st in (("shelf", "gear", "0.310 kg (estimated)", "moving"),
                                 ("bench", "motor", "3.100 kg (estimated)", "visible")):
        d = w / place / obj
        d.mkdir(parents=True)
        (d / ".class").write_text("gear\n")
        (d / ".mass").write_text(mass + "\n")
        (d / ".state").write_text(st + "\n")
    (w / "by-class" / "gear").mkdir(parents=True)                    # a view, not part of the tree
    s = bridge.Dashboard(world=str(w)).state()
    assert s["connected"] and s["mode"] == "act" and s["stop"] == "clear" and not s["stale"]
    assert [(r["path"], r["mass"], r["state"]) for r in s["tree"]] == [
        ("bench", None, None), ("bench/motor", "3.1 kg", "visible"),
        ("shelf", None, None), ("shelf/gear", "310 g", "moving")]
    procs = {p["name"]: p["state"] for p in s["processes"]}
    assert procs["eyes"] == "dead" and procs["ask"] == "absent" and procs["ctrl"] == "unknown"
    assert s["loop"] == {"hz": 1000, "overruns": 0, "worst_us": 163}
    assert s["last_event"].startswith("10:41:07 ok") and s["event"].endswith("restarted")
    assert bridge.Dashboard(world=str(w), stale_s=0.05).state()["stale"] is True


# ---- the formats ---------------------------------------------------------------------------

def test_status_from_content_md():
    s = P.parse_status(STATUS)
    assert (s["mode"], s["stop"], s["queue"], s["arm"]) == ("act", "clear", 0, "idle at home")
    assert s["loop"] == {"hz": 1000, "worst_us": 41, "overruns": 0}
    assert (s["scene_age_s"], s["scene_objects"]) == (0.07, 7)
    assert (s["last"]["time"], s["last"]["result"]) == ("10:41:07", "ok")
    assert s["last"]["text"].startswith("mv shelf/gear -> orders/1042")
    assert P.parse_status(STATUS.replace("stop: clear", "stop: STOPPED"))["stop"] == "STOPPED"
    # what a real guest prints for a latched stop (qnx/tree/control.c): "set"
    assert P.parse_status(STATUS.replace("stop: clear", "stop: set"))["stop"] == "STOPPED"
    r = P.parse_status("last    10:42:19 refused mv bench/motor -> shelf/top EFBIG\n")["last"]
    assert r["result"] == "refused" and r["text"].endswith("EFBIG")


def test_status_from_filesystem_spec():
    s = P.parse_status("mode=act safety=armed queue=2 scene_age_ms=42 spec=1\n"
                       "tree=healthy referee=healthy plan=healthy ctrl=healthy armdrv=healthy\n"
                       "safety=healthy scene=healthy eyes=healthy ask=absent\n")
    assert (s["mode"], s["stop"], s["queue"], s["scene_age_s"]) == ("act", "clear", 2, 0.042)
    assert s["procs"]["safety"] == "healthy" and s["procs"]["ask"] == "absent"   # not 'armed'
    assert len(s["procs"]) == 9
    assert P.parse_status("mode=act safety=stopped\n")["stop"] == "STOPPED"


def test_timing_both_forms():
    t = P.parse_timing(TIMING)
    assert (t["period_us"], t["p99_us"], t["max_us"], t["overruns"]) == (1000, 44, 163, 0)
    t = P.parse_timing("period_us=1000 samples=600000 late_med_us=11 late_max_us=143 overruns=0\n")
    assert t["late_max_us"] == 143 and t["samples"] == 600000


def test_events_both_forms():
    ev = P.parse_events(EVENTS.splitlines())
    assert [e["kind"] for e in ev] == ["appear", "moved", "nudged", "stop", "proc"]
    assert (ev[1]["subject"], ev[1]["detail"]) == ("shelf/gear", "-> orders/1042")
    e = P.parse_events(["2026-12-12T10:41:07+05:30 REFUSED shelf/solvent EACCES"])[0]
    assert (e["kind"], e["subject"], e["detail"]) == ("refused", "shelf/solvent", "EACCES")


def test_mass_text():
    got = [P.fmt_mass(x) for x in ("0.310 kg (estimated)", "3.100 kg (measured)", "0.018 kg", "x")]
    assert got == ["310 g", "3.1 kg", "18 g", None]


def test_labels_are_cleaned():
    assert P.clean("gear\x1b[31m\x00\x07\nx") == "gear[31mx" and len(P.clean("a" * 999)) == 200


def test_event_tail_returns_whole_lines_only(tmp_path):
    f = tmp_path / "events"
    f.write_bytes(b"10:00:00.000 appear a/b\n10:00:01.000 mo")
    tail = S.EventTail(str(f))
    assert tail.poll() == ["10:00:00.000 appear a/b"]
    with open(f, "ab") as fh:
        fh.write(b"ved a/b -> c/d\n")
    assert tail.poll()[-1] == "10:00:01.000 moved a/b -> c/d" and len(tail.poll()) == 2


# ---- the refusal banner ---------------------------------------------------------------------

def test_banner_holds_four_seconds_and_ignores_history():
    ok = P.parse_status("last    10:40:00 ok   mv a/b -> c/d   1.0 s   by x\n")
    no = P.parse_status("last    10:41:00 refused   mv bench/motor -> shelf/top   EFBIG\n")
    b = bridge.RefusalBanner()
    assert b.update(no, "", [], 100.0) is None            # first poll: an old refusal, no flash
    assert b.update(ok, "", [], 101.0) is None
    shown = b.update(no, "motor is too heavy.", [], 102.0)
    assert shown["text"] == "motor is too heavy." and shown["kind"] == "refused"
    assert b.update(no, "motor is too heavy.", [], 105.9) is not None
    assert b.update(no, "motor is too heavy.", [], 106.1) is None
    failed = P.parse_status("last    10:41:30 failed   mv a/b -> c/d   ECANCELED\n")
    again = b.update(failed, "", [], 110.0)
    assert again["kind"] == "failed"


# ---- the plant's frame link -------------------------------------------------------------------

def frame(color, depth=b"", magic=S.FRAME_MAGIC, enc=S.ENC_JPEG):
    hdr = S.FRAME_HDR.pack(magic, 1, enc, 480, 270, 7, 123, len(color), len(depth),
                           1.0, 1.0, 0.0, 0.0, *([0.0] * 7))
    return hdr + color + depth


def test_frame_link_parses_the_header():
    assert S.FRAME_HDR.size == 104
    a, b = socket.socketpair()
    try:
        jpeg = b"\xff\xd8" + b"x" * 50
        a.sendall(frame(jpeg, b"d" * 30) + frame(jpeg))
        assert S.read_frame(b) == jpeg and S.read_frame(b) == jpeg
        a.sendall(frame(jpeg, magic=0x12345678))
        with pytest.raises(ValueError):
            S.read_frame(b)
    finally:
        a.close()
        b.close()


# ---- display only ---------------------------------------------------------------------------

def read(name):
    with open(os.path.join(DASH, name), encoding="utf-8") as f:
        return f.read()


def test_the_page_cannot_command_anything():
    html, js, css = read("index.html"), read("app.js"), read("style.css")
    for bad in ("<button", "<form", "<input", "<textarea", "<select", "contenteditable"):
        assert bad not in html.lower()
    for bad in ("innerHTML", "insertAdjacentHTML", "document.write", "eval(", "method:", "POST",
                "WebSocket", "XMLHttpRequest", "sendBeacon", "localStorage"):
        assert bad not in js
    assert not re.search(r"https?://|//cdn|@import|url\(", html + js + css)    # works offline
    assert not re.search(r"<link[^>]+href=\"(?!style\.css)", html)


def test_colours_meet_the_contrast_rules():
    def lum(h):
        c = [int(h[i:i + 2], 16) / 255 for i in (1, 3, 5)]
        c = [x / 12.92 if x <= 0.03928 else ((x + 0.055) / 1.055) ** 2.4 for x in c]
        return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]

    def ratio(a, b):
        hi, lo = sorted((lum(a), lum(b)), reverse=True)
        return (hi + 0.05) / (lo + 0.05)

    tok = dict(re.findall(r"--([a-z]+):\s*(#[0-9A-Fa-f]{6})", read("style.css")))
    for bg in (tok["bg"], tok["panel"]):
        assert ratio(tok["text"], bg) >= 7                           # ui-design 7: body text
        for name in ("muted", "accent", "ok", "warn", "stop"):
            assert ratio(tok[name], bg) >= 4.5, name                 # secondary text
    assert "prefers-reduced-motion" in read("style.css")


def test_offline_scenario_is_pure_and_loops():
    assert dash_offline.scenario(6.0) == dash_offline.scenario(6.0 + dash_offline.PERIOD)
    assert os.path.getsize(os.path.join(DASH, "offline", "frame_00.jpg")) < 100000
    assert all(len(dash_offline.frame_bytes(t)) > 1000 for t in range(0, 40, 3))
