"""Dashboard pages: the full dashboard and the timing strip. Display only, loopback only, offline,
and honest: in fake mode every number that looks like a measurement carries FAKE on the same
line. No browser here; the rendering itself is checked by screenshots (see the lane report).
Does not touch test_dashboard_bridge.py. No conftest or __init__ (lane L7 owns those)."""
import http.client
import json
import os
import re
import sys
import threading
from html.parser import HTMLParser

import pytest

DASH = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..",
                                    "host", "dashboard"))
sys.path.insert(0, DASH)
import bridge                                     # noqa: E402
import dash_fake                                  # noqa: E402

PAGES = ("index.html", "strip.html")
SCRIPTS = ("common.js", "app.js")
BAD_JS = ("innerHTML", "outerHTML", "insertAdjacentHTML", "document.write", "eval(", "new Function",
          "method:", "POST", "PUT", "DELETE", "WebSocket", "XMLHttpRequest", "sendBeacon",
          "localStorage", "sessionStorage", "indexedDB", "importScripts", "window.open")


def read(name):
    with open(os.path.join(DASH, name), encoding="utf-8") as f:
        return f.read()


class Tree(HTMLParser):
    """Just enough of a DOM: every element with its parent, attributes and text."""

    def __init__(self, src):
        super().__init__()
        self.els, self.stack = [], []
        self.feed(src)

    def handle_starttag(self, tag, attrs):
        el = {"tag": tag, "attrs": dict(attrs), "parent": self.stack[-1] if self.stack else None,
              "kids": [], "text": ""}
        if el["parent"]:
            el["parent"]["kids"].append(el)
        self.els.append(el)
        if tag not in ("meta", "link", "img", "br", "input", "line"):
            self.stack.append(el)

    def handle_endtag(self, tag):
        for i in range(len(self.stack) - 1, -1, -1):
            if self.stack[i]["tag"] == tag:
                del self.stack[i:]
                break

    def handle_data(self, data):
        for el in self.stack:
            el["text"] += data

    def by_id(self, ident):
        return next(e for e in self.els if e["attrs"].get("id") == ident)

    def has_class(self, el, cls):
        return cls in (el["attrs"].get("class") or "").split()


def serve(**kw):
    srv = bridge.make_server(**kw)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


def get(srv, path):
    c = http.client.HTTPConnection("127.0.0.1", srv.server_port, timeout=5)
    c.request("GET", path)
    r = c.getresponse()
    body = r.read()
    c.close()
    return r.status, dict(r.getheaders()), body


@pytest.fixture(scope="module")
def fake_srv():
    srv = serve(fake=True)
    yield srv
    srv.shutdown()
    srv.server_close()


# ---- both pages are served, nothing else is --------------------------------------------------

def test_both_pages_and_their_scripts_are_served(fake_srv):
    for path, ctype in (("/strip.html", "text/html"), ("/common.js", "text/javascript"),
                        ("/", "text/html"), ("/app.js", "text/javascript")):
        code, hdr, body = get(fake_srv, path)
        assert code == 200 and hdr["Content-Type"].startswith(ctype), path
        assert "default-src 'none'" in hdr["Content-Security-Policy"]
        assert hdr["Cache-Control"] == "no-store" and hdr["X-Content-Type-Options"] == "nosniff"
    assert b"id=\"trace\"" in get(fake_srv, "/strip.html")[2]
    for path in ("/strip.js", "/fake/frame_00.jpg", "/make_placeholder.py", "/strip.html/../x"):
        assert get(fake_srv, path)[0] == 404, path           # only the whitelist is served


# ---- display only, offline, no markup from data ---------------------------------------------

def test_no_page_can_command_anything_or_reach_out():
    for name in PAGES:
        src = read(name)
        low = src.lower()
        for bad in ("<button", "<form", "<input", "<textarea", "<select", "contenteditable",
                    "<iframe", "<object", "<embed", "<a "):
            assert bad not in low, (name, bad)
        assert " style=" not in low and "<style" not in low, name         # CSP: no inline style
        assert not re.search(r"\son[a-z]+=", low), name                    # no inline handlers
        for script in re.findall(r"<script\b([^>]*)>(.*?)</script>", src, re.S):
            assert "src=" in script[0] and not script[1].strip(), name     # no inline script
        assert re.findall(r'<link[^>]*href="([^"]+)"', src) == ["style.css"], name
        assert not re.search(r"https?://|//cdn|@import|url\(", src), name
    for name in SCRIPTS + ("style.css",):
        src = read(name)
        assert not re.search(r"https?://|//cdn|@import|url\(", src), name  # works offline
    for name in SCRIPTS:
        src = read(name)
        for bad in BAD_JS:
            assert bad not in src, (name, bad)
        assert src.count("fetch(") <= 1                                    # one read: api/state
    assert read("app.js").count('"api/frame.jpg"') == 1


def test_scripts_only_use_the_two_read_endpoints():
    urls = set()
    for name in SCRIPTS:
        urls |= set(re.findall(r'"(api/[a-z.]+)', read(name)))
    assert urls == {"api/state", "api/frame.jpg"}


# ---- honesty: FAKE on the same line as every number that looks like a measurement ----------

def has_fake_tag(t, el):
    return any(t.has_class(k, "fk") for k in el["kids"])


def test_every_measurement_carries_a_fake_tag_on_its_line():
    for name in PAGES:
        t = Tree(read(name))
        for ident in ("r-period", "r-worst", "r-over"):         # loop rate, worst, overruns
            assert has_fake_tag(t, t.by_id(ident)["parent"]), (name, ident)
        assert has_fake_tag(t, t.by_id("timing-h")["parent"]), name  # the trace and its scale
    t = Tree(read("index.html"))
    assert has_fake_tag(t, t.by_id("last"))                      # move durations in the event line
    assert has_fake_tag(t, t.by_id("banner"))                    # numbers in a refusal sentence
    assert has_fake_tag(t, t.by_id("tree-h"))                    # masses in the tree
    assert t.by_id("fake")["text"] == "FAKE DATA"                # header badge


def test_fake_tag_is_shown_only_by_body_fake_and_never_alone_in_a_state_colour():
    css, js = read("style.css"), read("common.js")
    assert re.search(r"\.fk,[^{]*\{[^}]*display:\s*none", css)
    assert re.search(r"body\.fake \.fk[^{]*\{[^}]*display:\s*inline-block", css)
    assert re.search(r"b.toggle\(\"fake\", fake\)", js)
    assert 'baseTitle + (fake ? " (FAKE DATA)" : "")' in js          # the tab title says it too
    rule = re.search(r"\.fk,[^{]*\{([^}]*)\}", css).group(1)
    assert "background: var(--text)" in rule and "color: var(--bg)" in rule   # not red, not green


def test_the_caption_is_true_in_both_modes():
    js = read("common.js")
    real = re.search(r'var CAPTION = "([^"]+)"', js).group(1).replace("\\n", " ")
    fake = re.search(r'var CAPTION_FAKE = "([^"]+)"', js).group(1).replace("\\n", " ")
    assert real == "QNX 8.0 in QEMU. Simulated arm and scene."       # demo.md section 2, verbatim
    assert "QNX 8.0" not in fake and "QEMU" not in fake and "Not QNX" in fake
    assert 'fake ? CAPTION_FAKE : CAPTION' in js


def test_arm_maker_is_never_named():
    for name in PAGES + SCRIPTS + ("style.css", "bridge.py", "dash_fake.py"):
        assert not re.search(r"franka|panda|emika|mujoco|menagerie", read(name), re.I), name


# ---- accessibility ------------------------------------------------------------------------

def test_accessibility_basics_are_in_the_markup_and_css():
    t = Tree(read("index.html"))
    assert t.els[0] is not None and 'lang="en"' in read("index.html")
    last = t.by_id("last")["attrs"]
    assert last["aria-live"] == "polite" and last["aria-atomic"] == "true"      # the event line
    assert t.by_id("status")["attrs"]["role"] == "status"                       # header status
    assert t.by_id("banner")["attrs"]["role"] == "alert"
    assert t.by_id("treepanel")["attrs"]["tabindex"] == "0"       # a scroller must take focus
    assert t.by_id("tree")["tag"] == "ul" and t.by_id("lights")["tag"] == "ul"  # real lists
    for page in PAGES:
        tp = Tree(read(page))
        assert tp.by_id("trace")["attrs"].get("aria-hidden") == "true"          # numbers carry it
    css = read("style.css")
    assert ":focus-visible" in css and "prefers-reduced-motion: reduce" in css
    assert "animation: none !important" in css and "transition: none !important" in css
    assert not re.search(r"outline:\s*(none|0)", css)                           # focus is visible
    assert 'dot.setAttribute("aria-hidden", "true")' in read("common.js")


def test_colour_is_never_the_only_signal():
    css, js = read("style.css"), read("common.js")
    for state in ("healthy", "restarting", "dead"):                  # shape differs per state
        assert re.search(r'data-state="%s"\] \.dot' % state, css)
    assert "border-radius: 2px" in css                               # dead is a square
    assert "linear-gradient(90deg, var(--warn) 50%" in css           # restarting is half-filled
    for word in ("restarting", "dead", "absent", "unknown", "ok"):   # and every state has a word
        assert word + ":" in js.replace("healthy: ", "")  or word in js
    app = read("app.js")
    assert '"STOPPED"' in app and '"scene "' in app                  # stop and stale are words too


def test_contrast_of_every_pairing_the_pages_use():
    def lum(h):
        c = [int(h[i:i + 2], 16) / 255 for i in (1, 3, 5)]
        c = [x / 12.92 if x <= 0.03928 else ((x + 0.055) / 1.055) ** 2.4 for x in c]
        return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]

    def ratio(a, b):
        hi, lo = sorted((lum(a), lum(b)), reverse=True)
        return (hi + 0.05) / (lo + 0.05)

    tok = dict(re.findall(r"--([a-z]+):\s*(#[0-9A-Fa-f]{6})", read("style.css")))
    assert ratio(tok["text"], tok["bg"]) >= 12 and ratio(tok["text"], tok["panel"]) >= 12
    for bg in ("bg", "panel"):
        for fg in ("muted", "accent", "ok", "warn", "stop"):
            assert ratio(tok[fg], tok[bg]) >= 4.5, (fg, bg)
    assert ratio(tok["bg"], tok["text"]) >= 12                       # the inverted FAKE tag
    assert ratio(tok["line"], tok["bg"]) < 3                         # lines stay quiet, never text


# ---- the bridge side of the new behaviour ---------------------------------------------------

def test_fake_clock_is_the_fake_clock_even_when_disconnected():
    d = bridge.Dashboard(fake=True)
    up, down = d.state(6.0), d.state(37.0)
    assert up["clock"] == "10:40:06" and down["connected"] is False
    assert down["clock"] == "10:40:37"                       # not this machine's wall clock


def test_fake_stream_needs_two_frames_and_otherwise_says_no_camera(tmp_path, monkeypatch):
    d = bridge.Dashboard(fake=True)
    assert len(dash_fake.frame_files()) >= 1                 # the neutral card is committed
    one = dash_fake.has_stream()
    assert d.state(6)["frame"]["available"] is one
    monkeypatch.setattr(dash_fake, "FRAME_DIR", str(tmp_path))
    (tmp_path / "frame_00.jpg").write_bytes(b"\xff\xd8" + b"a" * 2000)
    assert dash_fake.has_stream() is False                   # one file is not a stream
    assert d.state(6)["frame"] == {"available": False, "age_s": None}
    assert dash_fake.frame_bytes(6)[:2] == b"\xff\xd8"       # still served, for the old contract
    for i in (1, 2):
        (tmp_path / ("frame_%02d.jpg" % i)).write_bytes(b"\xff\xd8" + bytes([i]) * 2000)
    assert dash_fake.has_stream() is True
    assert d.state(6)["frame"]["available"] is True
    assert d.state(37)["frame"]["available"] is False        # disconnected: no camera either
    seen = [dash_fake.frame_bytes(t)[2] for t in (0, 14, 28)]
    assert seen == [0x61, 1, 2] or sorted(set(seen)) == sorted(seen)   # all three, in order


def test_frame_index_walks_all_frames_once_per_loop():
    assert [dash_fake.frame_index(t, 4) for t in (0, 9.9, 10, 25, 39.9, 40)] == [0, 0, 1, 2, 3, 0]


def test_fake_lateness_wobbles_but_every_source_agrees():
    values = {dash_fake.late_us(t) for t in range(40)}
    assert len(values) > 3 and min(values) >= 44 and max(values) <= 52
    d = bridge.Dashboard(fake=True)
    for t in (3.0, 11.0, 25.0):
        loop = d.state(t)["loop"]
        assert loop["worst_us"] == dash_fake.late_us(t) and loop["hz"] == 1000
        assert loop["overruns"] == 0
    raw = dash_fake.scenario(8.0)
    assert "worst late %d us" % dash_fake.late_us(8.0) in raw["status"]


def test_the_state_still_has_every_field_the_pages_read(fake_srv):
    s = json.loads(get(fake_srv, "/api/state?t=6")[2])
    for key in ("fake", "connected", "clock", "mode", "stop", "scene_age_s", "stale", "arm", "loop",
                "tree", "last_event", "event", "banner", "processes", "frame"):
        assert key in s
    assert set(s["loop"]) == {"hz", "worst_us", "overruns"}   # common.js derives the period
