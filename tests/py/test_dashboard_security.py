"""Regression tests for the L13 security findings that touch the dashboard (SEC-07, 08, 09, 10, 18).
Each test names the finding it pins down. Pure host tests: no browser, no network beyond loopback.
Does not touch test_dashboard_bridge.py or test_dashboard_pages.py."""
import http.client
import json
import os
import re
import socket
import sys
import threading

import pytest

DASH = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..",
                                    "host", "dashboard"))
sys.path.insert(0, DASH)
import bridge                                     # noqa: E402
import dash_parse                                 # noqa: E402

LS, PS = chr(0x2028), chr(0x2029)
ZW = [chr(c) for c in range(0x200B, 0x2010)]                      # zero-width and direction marks
BIDI = [chr(c) for c in (0x202A, 0x202B, 0x202C, 0x202D, 0x202E,
                         0x2066, 0x2067, 0x2068, 0x2069)]


def read(name):
    with open(os.path.join(DASH, name), encoding="utf-8") as f:
        return f.read()


def serve(**kw):
    srv = bridge.make_server(**kw)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


def get(srv, path, host=None):
    c = http.client.HTTPConnection("127.0.0.1", srv.server_port, timeout=5)
    c.request("GET", path, headers={"Host": host} if host else {})
    r = c.getresponse()
    body = r.read()
    c.close()
    return r.status, dict(r.getheaders()), body


def world(tmp_path, status, timing="period_us 1000\nmax_us 40\noverruns 0\n", events=""):
    wfs = tmp_path / ".wfs"
    wfs.mkdir()
    (wfs / "status").write_text(status, encoding="utf-8")
    (wfs / "timing").write_text(timing, encoding="utf-8")
    (wfs / "events").write_text(events, encoding="utf-8")
    return str(tmp_path)


GOOD = ("WorldFS 0.1.0   mode: act   stop: clear\n"
        "arm     idle at home                loop 1000 Hz  worst late 41 us  overruns 0\n"
        "scene   7 objects, 0.07 s old       camera 15 fps\n"
        "queue   0 waiting\n"
        "tree=healthy referee=healthy eyes=dead\n")


# ---- SEC-07: a line ends at "\n" and nowhere else; text cannot lie on screen -----------------

def test_sec07_clean_removes_every_invisible_and_reordering_character():
    dirty = "a" + "".join(ZW) + "b" + LS + "c" + PS + "d" + "".join(BIDI) + "e" + chr(0xFEFF) + "f\x1b\x7f\x85"
    assert dash_parse.clean(dirty) == "abcdef"


def test_sec07_a_unicode_line_separator_does_not_start_a_new_status_line():
    # str.splitlines() and a bare str.split() treat U+2028, U+2029 (and \x1c-\x1e, \x85) as breaks
    for sep in (LS, PS, "\x1c", "\x1d", "\x1e", "\x85"):
        st = dash_parse.parse_status("mode: act   stop: clear" + sep + "stop: STOPPED\n")
        assert st["stop"] == "clear", repr(sep)
        st = dash_parse.parse_status("arm   idle at home" + sep + "queue 9 waiting\n")
        assert st["queue"] is None, repr(sep)
    assert ".splitlines(" not in read("dash_parse.py") + read("dash_sources.py")   # never called


def test_sec07_timing_lines_split_on_newline_only():
    for sep in (LS, PS, "\x1c", "\x85"):
        assert dash_parse.parse_timing("max_us 5" + sep + "overruns 9\n") == {}, repr(sep)
    assert dash_parse.parse_timing("max_us 5\noverruns 9\n") == {"max_us": 5, "overruns": 9}


def test_sec07_a_label_with_hidden_characters_reaches_the_page_clean(tmp_path):
    ev = "10:41:07.902 appear bench/ap%sple%sx%sy\n" % (BIDI[4], ZW[0], LS)
    d = bridge.Dashboard(world=world(tmp_path, GOOD, events=ev))
    s = d.state()
    text = json.dumps(s, ensure_ascii=False)
    for ch in ZW + BIDI + [LS, PS]:
        assert ch not in text, hex(ord(ch))
    assert any("apple" in (e["text"] or "") for e in s["log"])


# ---- SEC-08: a bad field costs one field, a bad source never drops the connection ---------------

def test_sec08_non_finite_and_huge_numbers_are_dropped_not_raised():
    st = dash_parse.parse_status(
        "arm   idle   loop inf Hz  worst late 99999999999999999999 us  overruns nan\n"
        "scene   nan objects, nan s old\n"
        "queue   0 waiting\n")
    assert st["queue"] == 0                                     # the line after the bad ones is read
    assert st["scene_age_s"] is None or st["scene_age_s"] == st["scene_age_s"]   # never NaN
    assert dash_parse.parse_timing("max_us nan\nmedian_us inf\np99_us -inf\nok_us 7\n") == {"ok_us": 7}
    assert dash_parse.parse_timing("max_us 1e999\nx 3\n") == {"x": 3}       # float('1e999') is inf


def test_sec08_the_state_never_carries_nan_or_inf(tmp_path):
    status = GOOD.replace("0.07 s old", "nan s old").replace("1000 Hz", "inf Hz")
    d = bridge.Dashboard(world=world(tmp_path, status, timing="max_us nan\noverruns inf\n"))
    s = d.state()
    assert s["connected"] is True
    json.dumps(s, allow_nan=False)                              # raises on NaN or Infinity


def test_sec08_a_parser_fault_is_connected_false_with_a_note_and_the_poll_goes_on(tmp_path, monkeypatch):
    w = world(tmp_path, GOOD)
    d = bridge.Dashboard(world=w)
    assert d.state()["connected"] is True

    def boom(_text):
        raise RuntimeError("parser fault")
    monkeypatch.setattr(bridge, "parse_status", boom)
    s = d.state()
    assert s["connected"] is False and s["note"] == "parse error: RuntimeError"
    assert len(s["processes"]) == 9 and s["tree"] == []          # the full shape, so the page can draw it
    srv = serve(world=w)                                         # the same fault, over HTTP
    try:
        code, hdr, body = get(srv, "/api/state")
        assert code == 200 and hdr["Content-Type"] == "application/json"
        assert json.loads(body)["note"] == "parse error: RuntimeError"
        assert get(srv, "/api/state")[0] == 200                  # and it keeps answering
    finally:
        srv.shutdown()
        srv.server_close()
    monkeypatch.undo()
    assert d.state()["connected"] is True                        # the next good read recovers


def test_sec08_an_unexpected_error_in_a_handler_is_a_500_and_not_a_dead_server(monkeypatch):
    srv = serve(offline=True)
    try:
        def boom(self, t=None):
            raise MemoryError("x")
        monkeypatch.setattr(bridge.Dashboard, "frame", boom)
        assert get(srv, "/api/frame.jpg")[0] == 500
        assert get(srv, "/api/state?t=6")[0] == 200              # the server is still up
    finally:
        srv.shutdown()
        srv.server_close()


# ---- SEC-09: no prototype in a lookup table, and one bad frame cannot stop the poll --------------

def test_sec09_names_from_the_server_cannot_hit_a_prototype(tmp_path):
    wd = tmp_path / "bench"
    wd.mkdir()
    for name in ("__proto__", "constructor", "toString", "hasOwnProperty"):
        (wd / name).mkdir()
    d = bridge.Dashboard(world=world(tmp_path, GOOD))
    s = d.state()
    assert s["connected"] is True
    names = {r["name"] for r in s["tree"]}
    assert {"__proto__", "constructor", "toString"} <= names     # they arrive as plain names
    assert [p["name"] for p in s["processes"]] == list(dash_parse.PROCS)   # the nine, in order


def test_sec09_the_page_keeps_its_tables_prototype_free():
    common, app = read("common.js"), read("app.js")
    assert common.count("Object.create(null)") >= 3
    assert "new Map" in app and "new Set" in app
    for js in (common, app):
        assert not re.search(r"(?:var|let|const)\s+\w+\s*=\s*\{\s*\}\s*;", js)    # no `var x = {};` table
    assert re.search(r"finally\s*\{\s*setTimeout\(poll, POLL_MS\)", common)         # poll re-armed in finally
    assert "hasOwnProperty" not in common + app                                       # nothing leans on the prototype


# ---- SEC-10: on Windows a second process must not be able to share the port ---------------------

def test_sec10_a_second_server_cannot_bind_the_same_port():
    first = serve(offline=True)
    try:
        with pytest.raises(OSError):
            bridge.make_server(offline=True, port=first.server_port)
        assert get(first, "/api/state?t=6")[0] == 200            # the first one is untouched
    finally:
        first.shutdown()
        first.server_close()


def test_sec10_the_bind_is_exclusive_on_windows_and_plain_elsewhere():
    assert bridge.Server.allow_reuse_address is (os.name != "nt")
    assert "SO_EXCLUSIVEADDRUSE" in read("bridge.py")
    srv = bridge.make_server(offline=True)
    try:
        assert srv.server_address[0] == "127.0.0.1"              # loopback only, never 0.0.0.0
    finally:
        srv.server_close()


def test_sec10_a_port_can_be_taken_again_after_the_server_stops():
    srv = serve(offline=True)
    port = srv.server_port
    srv.shutdown()
    srv.server_close()
    s = socket.socket()
    try:
        s.bind(("127.0.0.1", port))                              # a restart of the dashboard must work
    finally:
        s.close()


# ---- SEC-18: headers, ?t and hidden characters ------------------------------------------------

def test_sec18_cross_origin_resource_policy_is_on_every_answer():
    srv = serve(offline=True)
    try:
        for path in ("/", "/app.js", "/style.css", "/fonts/archivo-var.woff2", "/api/state?t=6",
                     "/api/frame.jpg?t=6", "/nope", "/favicon.ico"):
            code, hdr, _ = get(srv, path)
            assert hdr["Cross-Origin-Resource-Policy"] == "same-origin", (path, code)
        code, hdr, _ = get(srv, "/", host="evil.example")         # the rebinding guard answers too
        assert code == 403 and hdr["Cross-Origin-Resource-Policy"] == "same-origin"
    finally:
        srv.shutdown()
        srv.server_close()


def test_sec18_a_non_finite_t_is_ignored_and_never_a_500():
    srv = serve(offline=True)
    try:
        for bad in ("nan", "inf", "-inf", "NaN", "Infinity", "1e999", "abc", ""):
            code, _, body = get(srv, "/api/state?t=" + bad)
            assert code == 200, bad
            assert "clock" in json.loads(body), bad
            assert get(srv, "/api/frame.jpg?t=" + bad)[0] in (200, 404), bad
        frozen = json.loads(get(srv, "/api/state?t=6")[2])
        assert frozen["clock"] == "10:40:06"                      # a finite t still freezes the offline
    finally:
        srv.shutdown()
        srv.server_close()


def test_sec18_t_means_nothing_to_a_real_source(tmp_path):
    srv = serve(world=world(tmp_path, GOOD))
    try:
        a = json.loads(get(srv, "/api/state?t=6")[2])
        assert a["offline"] is False and a["clock"] != "10:40:06"    # the real clock, not an offline one
        assert a["measured"] is None                           # the timing file does not say: no label, no guess
    finally:
        srv.shutdown()
        srv.server_close()


# ---- the two source-labelling options the page relies on ------------------------------------

class Frames:
    def latest(self):
        return b"\xff\xd8abc", 1.25


def test_where_and_camera_reach_the_state(tmp_path):
    w = world(tmp_path, GOOD, timing="period_us 1000\nmax_us 40\noverruns 0\nwhere host\n")
    s = bridge.Dashboard(world=w, frames=Frames(), camera="camera").state()
    assert s["measured"] == "host" and s["frame"] == {"available": True, "age_s": 1.25, "source": "camera"}
    s = bridge.Dashboard(world=w, frames=Frames()).state()
    assert s["measured"] == "host" and s["frame"]["source"] == "simulated"      # the file says it, the flag does not
    s = bridge.Dashboard(world=w, camera="anything").state()
    assert s["frame"]["source"] == "camera"                                      # unknown fails closed
    assert bridge.Dashboard(offline=True).state(6)["measured"] is None


def test_frame_source_is_simulated_or_camera_and_nothing_else(tmp_path):
    """The cloud mirror sends a frame only when frame.source == "simulated" and refuses all else."""
    w = world(tmp_path, GOOD)
    seen = set()
    for kw in ({"offline": True}, {"offline": True, "camera": "camera"},              # the offline stream
               {"world": w, "frames": Frames()},                                 # the plant's render
               {"world": w, "frames": Frames(), "camera": "simulated"},
               {"world": w, "frames": Frames(), "camera": "camera"},             # a real camera
               {"world": w, "camera": "desk"}, {"world": w, "camera": None}):    # garbage: not the open word
        src = bridge.Dashboard(**kw).state(6)["frame"]["source"]
        assert src in ("simulated", "camera"), kw
        seen.add(src)
    assert seen == {"simulated", "camera"}
    assert bridge.Dashboard(offline=True, camera="camera").state(6)["frame"]["source"] == "simulated"
    assert bridge.Dashboard(world=w, camera="desk").state()["frame"]["source"] == "camera"
    assert bridge.Dashboard(world=w, camera="camera").state()["frame"]["source"] == "camera"
    assert bridge.Dashboard(world=w).state()["frame"]["source"] == "simulated"


# ---- SEC-45: the invisible characters a label could use, every one through clean() --------------

SEC45 = ([0xAD, 0x34F, 0x61C, 0x3164, 0xFFA0]
         + list(range(0x115F, 0x1161)) + list(range(0x17B4, 0x17B6))
         + list(range(0x180B, 0x1810)) + list(range(0x2060, 0x2070))
         + list(range(0xFE00, 0xFE10)) + list(range(0xFFF9, 0xFFFC))
         + [0xE0000, 0xE0001, 0xE0020, 0xE007F, 0xE0100, 0xE01EF, 0xE0FFF])


@pytest.mark.parametrize("cp", SEC45, ids=lambda c: "U+%04X" % c)
def test_sec45_clean_removes_every_listed_invisible_character(cp):
    assert dash_parse.clean("ab" + chr(cp) + "cd") == "abcd"
    assert dash_parse.clean(chr(cp)) == ""


def test_sec45_the_range_ends_are_covered_and_neighbours_are_kept():
    for lo, hi in ((0x115F, 0x1160), (0x17B4, 0x17B5), (0x180B, 0x180F), (0x2060, 0x206F),
                   (0xFE00, 0xFE0F), (0xFFF9, 0xFFFB), (0xE0000, 0xE0FFF)):
        assert dash_parse.clean(chr(lo) + "x" + chr(hi)) == "x", (hex(lo), hex(hi))
    for keep in (0xAC, 0xAE, 0x34E, 0x350, 0x61B, 0x61D, 0x1161, 0x17B3, 0x17B6, 0x1810, 0x205F,
                 0x2070, 0x3163, 0x3165, 0xFE10, 0xFFA1, 0xFFF8, 0xFFFC, 0xE1000, 0x4E2D, 0xE9):
        assert dash_parse.clean("a" + chr(keep) + "b") == "a" + chr(keep) + "b", hex(keep)


def test_sec45_a_label_made_of_invisible_characters_arrives_clean(tmp_path):
    ev = "10:41:07.902 appear bench/%sapple\n" % "".join(chr(c) for c in (0xAD, 0x2060, 0xFE0F, 0xE0041))
    s = bridge.Dashboard(world=world(tmp_path, GOOD, events=ev)).state()
    assert any(e["text"] == "bench/apple" for e in s["log"]), s["log"]


# ---- SEC-43: the colour frame from the plant is capped at 2 MiB, like the camera source ---------

class Feed:
    def __init__(self, data):
        self.data = data

    def recv(self, n):
        out, self.data = self.data[:n], self.data[n:]
        return out


def frame_bytes(color_len, depth_len=0, enc=1):
    import struct
    import dash_sources as ds
    hdr = ds.FRAME_HDR.pack(ds.FRAME_MAGIC, 1, enc, 640, 480, 7, 0, color_len, depth_len,
                            *([0.0] * 4), *([0.0] * 7))
    return hdr


def test_sec43_the_colour_cap_is_two_mebibytes():
    import dash_sources as ds
    assert ds.MAX_COLOR == 2 * 1024 * 1024
    jpeg = b"\xff\xd8" + b"j" * (ds.MAX_COLOR - 2)
    assert ds.read_frame(Feed(frame_bytes(ds.MAX_COLOR) + jpeg)) == jpeg          # exactly 2 MiB: shown
    with pytest.raises(ValueError):
        ds.read_frame(Feed(frame_bytes(ds.MAX_COLOR + 1)))                       # one byte more: dropped


def test_sec43_an_oversize_header_is_refused_before_any_allocation():
    import dash_sources as ds
    with pytest.raises(ValueError):
        ds.read_frame(Feed(frame_bytes(0xFFFFFFFF)))                             # nothing is read for it
    with pytest.raises(ValueError):
        ds.read_frame(Feed(frame_bytes(10, depth_len=ds.MAX_DEPTH_BYTES + 1)))


# ---- the bridge findings of the third UI pass (SEC-48, 50, 51, 52, 53, 54, 56) ---------------

def test_sec48_the_whole_host_header_is_checked_not_the_front_of_it():
    srv = serve(offline=True)
    try:
        for ok in ("127.0.0.1", "127.0.0.1:8765", "localhost", "localhost:80", "[::1]", "[::1]:9"):
            assert get(srv, "/api/state?t=6", ok)[0] == 200, ok
        for bad in ("127.0.0.1.evil.com", "localhost.evil.com:80", "localhost:80.evil.com", "127.0.0.1:",
                    "localhost:abc", "127.0.0.1:123456", "127.0.0.1 evil.com", "evil.com", "[::1]x",
                    "127.0.0.1:80:80", "LOCALHOST.evil.com"):
            assert get(srv, "/api/state?t=6", bad)[0] == 403, bad
    finally:
        srv.shutdown()
        srv.server_close()


def test_sec50_one_walk_per_interval_for_every_client_and_head_does_not_walk(tmp_path, monkeypatch):
    import dash_sources
    walks = []
    real = dash_sources.read_tree
    monkeypatch.setattr(dash_sources, "read_tree", lambda root: walks.append(1) or real(root))
    monkeypatch.setattr(bridge, "WALK_EVERY_S", 60.0)               # so a slow machine cannot end the interval
    srv = serve(world=world(tmp_path, GOOD))
    try:
        c = http.client.HTTPConnection("127.0.0.1", srv.server_port, timeout=5)
        c.request("HEAD", "/api/state")
        r = c.getresponse()
        r.read()
        assert r.status == 200 and not walks                         # HEAD costs no walk
        out = []
        ts = [threading.Thread(target=lambda: out.append(get(srv, "/api/state")[0])) for _ in range(8)]
        for t in ts:
            t.start()
        for t in ts:
            t.join()
        assert out == [200] * 8 and len(walks) == 1                  # eight clients, one walk
        monkeypatch.setattr(bridge, "WALK_EVERY_S", 0.0)
        get(srv, "/api/state")
        assert len(walks) == 2                                       # and the next interval walks again
    finally:
        srv.shutdown()
        srv.server_close()


def test_sec50_the_lock_also_guards_the_event_tail_and_the_banner():
    src = read("bridge.py")
    assert "self._lock = threading.Lock()" in src
    assert re.search(r"def state\(.*?with self\._lock:\s+return self\._compute", src, re.S)
    assert re.search(r"def shared_state\(.*?with self\._lock:", src, re.S)
    assert src.count("self.source.read()") == 1 and src.count("self.banner.update(") == 1   # both only in _state
    assert "dash.shared_state(" in src and "dash.state(" not in src.split("class Handler")[1]


def test_sec51_a_long_run_of_digits_is_read_in_one_pass():
    import time
    st = dash_parse.parse_status("scene   3 objects, 0.07 s old\n")
    assert st["scene_objects"] == 3 and st["scene_age_s"] == 0.07
    for line in ("scene " + "9" * 8000, "scene " + "9." * 4000, "scene " + "9" * 8000 + " objects",
                 "scene " + "1" * 4000 + " " * 4000, "scene " + "9" * 8000 + " s old"):
        t0 = time.perf_counter()
        st = dash_parse.parse_status(line + "\n")
        assert time.perf_counter() - t0 < 0.1, line[:20]
        assert st["scene_age_s"] is None and st["scene_objects"] is None
    assert dash_parse.parse_status("scene 1 object, 12.345678 s old\n")["scene_age_s"] is None   # not the tail of it


def test_sec52_frames_without_a_camera_word_refuses_to_start(tmp_path, monkeypatch, capsys):
    started = []

    class Link:
        def __init__(self, *a):
            started.append("link")

        def start(self):
            started.append("start")

    def offline_server(*a, **k):
        started.append(a)
        raise KeyboardInterrupt

    monkeypatch.setattr(bridge, "FrameLink", Link)
    monkeypatch.setattr(bridge, "make_server", offline_server)
    w = world(tmp_path, GOOD)
    with pytest.raises(SystemExit) as e:
        bridge.main(["--world", w, "--frames", "127.0.0.1:9"])
    assert e.value.code == 2 and "--camera" in capsys.readouterr().err and started == []   # no link, no server
    for word in ("simulated", "camera"):
        started.clear()
        with pytest.raises(KeyboardInterrupt):
            bridge.main(["--world", w, "--frames", "127.0.0.1:9", "--camera", word])
        assert started[-1][-1] == word                                                      # said, and passed on
    started.clear()
    with pytest.raises(KeyboardInterrupt):                                                  # no frames, no word needed
        bridge.main(["--world", w])
    assert started[-1][-1] == "simulated"


def test_sec53_a_recorded_sequence_never_wears_a_measured_caption():
    import shutil
    import subprocess
    js = read("common.js")
    body = re.search(r"function captionFor\(s, kind\) \{(.*?)\n  \}", js, re.S).group(1)
    assert body.index('kind !== "live"') < body.index('"QEMU"') < body.index('"host"')   # the source kind is asked first
    node = shutil.which("node")
    if not node:
        return
    consts = "\n".join(re.findall(r"var CAPTION_\w+ = .*?;", js))
    prog = consts + "\nfunction captionFor(s, kind) {" + body + "\n}\n" + \
        "console.log(JSON.stringify([captionFor({measured:'QEMU'},'recorded'),captionFor({measured:'host'},'recorded')," \
        "captionFor({measured:'QEMU'},'none'),captionFor({measured:'QEMU'},'live'),captionFor({measured:null},'live')]));"
    out = json.loads(subprocess.run([node, "-e", prog], capture_output=True, text=True, timeout=20).stdout)
    assert out[0] == out[1] == out[2] == ""                       # nothing is claimed about a recording or a dead link
    assert out[3] == "Simulated arm and scene." and out[4] == "Simulated arm and scene."


def test_sec54_an_error_answer_carries_the_same_headers_as_any_other(tmp_path):
    srv = serve(offline=True)
    try:
        for method, path in (("FOO", "/"), ("TRACE", "/api/state"), ("GET", "/" + "a" * 70000)):
            c = http.client.HTTPConnection("127.0.0.1", srv.server_port, timeout=5)
            c.request(method, path)
            r = c.getresponse()
            body = r.read()
            h = {k.lower(): v for k, v in r.getheaders()}
            c.close()
            assert r.status in (404, 405, 414, 501), (method, r.status)
            for need in ("content-security-policy", "x-content-type-options", "cache-control",
                         "referrer-policy", "cross-origin-resource-policy"):
                assert need in h, (method, need)
            assert h["content-type"].startswith("text/plain") and b"<" not in body
        s = socket.create_connection(("127.0.0.1", srv.server_port), timeout=5)       # too many header lines
        s.sendall(b"GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n" + b"X-A: 1\r\n" * 120 + b"\r\n")
        raw = s.recv(4096).lower()
        s.close()
        assert raw.startswith(b"http/1.") and b" 431 " in raw.split(b"\r\n")[0]
        assert b"content-security-policy" in raw and b"<html" not in raw
    finally:
        srv.shutdown()
        srv.server_close()


def test_sec56_a_frame_older_than_the_limit_is_not_the_live_view(tmp_path):
    class Aged:
        def __init__(self, age):
            self.age = age

        def latest(self):
            return b"\xff\xd8abc", self.age

    w = world(tmp_path, GOOD)
    assert bridge.FRAME_MAX_AGE_S == 5.0
    new = bridge.Dashboard(world=w, frames=Aged(bridge.FRAME_MAX_AGE_S - 0.1))
    assert new.state()["frame"]["available"] is True and new.frame() == b"\xff\xd8abc"
    old = bridge.Dashboard(world=w, frames=Aged(bridge.FRAME_MAX_AGE_S + 0.1))
    f = old.state()["frame"]
    assert f["available"] is False and f["age_s"] == 5.1 and old.frame() is None      # the age is still told
    srv = serve(world=w, frames=Aged(60.0))
    try:
        assert get(srv, "/api/frame.jpg")[0] == 404
    finally:
        srv.shutdown()
        srv.server_close()
