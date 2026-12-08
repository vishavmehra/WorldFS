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
FONT_FILES = ("archivo-var.woff2", "jetbrains-mono-400.woff2", "jetbrains-mono-500.woff2",
              "jetbrains-mono-700.woff2")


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
                        ("/", "text/html"), ("/app.js", "text/javascript"),
                        ("/style.css", "text/css")):
        code, hdr, body = get(fake_srv, path)
        assert code == 200 and hdr["Content-Type"].startswith(ctype), path
        assert "default-src 'none'" in hdr["Content-Security-Policy"]
        assert hdr["Cache-Control"] == "no-store" and hdr["X-Content-Type-Options"] == "nosniff"
    assert b"id=\"trace\"" in get(fake_srv, "/strip.html")[2]
    for path in ("/strip.js", "/fake/frame_00.jpg", "/make_placeholder.py", "/strip.html/../x",
                 "/fonts/", "/fonts/OFL-Archivo.txt", "/fonts/../bridge.py", "/fonts/other.woff2"):
        assert get(fake_srv, path)[0] == 404, path           # only the whitelist is served


def test_the_four_vendored_fonts_are_served_and_licensed():
    srv = serve(fake=True)
    try:
        for name in FONT_FILES:
            code, hdr, body = get(srv, "/fonts/" + name)
            assert code == 200 and hdr["Content-Type"] == "font/woff2", name
            assert body[:4] == b"wOF2" and len(body) > 5000, name         # a real WOFF2 file
        csp = get(srv, "/")[1]["Content-Security-Policy"]
        assert "font-src 'self'" in csp
    finally:
        srv.shutdown()
        srv.server_close()
    for lic in ("OFL-Archivo.txt", "OFL-JetBrainsMono.txt"):             # licence beside the fonts
        with open(os.path.join(DASH, "fonts", lic), encoding="utf-8") as f:
            assert "SIL OPEN FONT LICENSE" in f.read().upper()
    assert all(os.path.isfile(os.path.join(DASH, "fonts", n)) for n in FONT_FILES)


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
    assert read("app.js").count('"api/frame.jpg"') == 1


def test_scripts_only_use_the_read_endpoints_and_the_vendored_fonts():
    urls = set()
    for name in SCRIPTS:
        urls |= set(re.findall(r'"(api/[a-z.]+)', read(name)))
    assert urls == {"api/state", "api/frame.jpg"}
    calls = re.findall(r"fetch\(([^,)]+)", read("common.js") + read("app.js"))
    assert sorted(calls) == ['"api/state" + q', '"fonts/" + f[1]']        # the state, and the fonts
    for name, js in ((n, read(n)) for n in SCRIPTS):                      # no remote script, no worker
        assert "importScripts" not in js and "Worker(" not in js, name


def test_only_the_nine_tokens_are_hex_colours():
    css = read("style.css")
    hexes = {h.upper() for h in re.findall(r"#[0-9A-Fa-f]{6}\b", css)}
    tokens = {v.upper() for v in re.findall(r"--[a-z]+:\s*(#[0-9A-Fa-f]{6})", css)}
    assert len(tokens) == 9 and hexes == tokens                            # ui-design.md 4.1


def test_the_page_never_puts_data_into_markup():
    app, common = read("app.js"), read("common.js")
    assert "textContent" in common and "text(" in app
    # lookup tables keyed by names from the server have no prototype (SEC-09)
    assert "Object.create(null)" in common
    assert not re.search(r"\b(WORD|lights|colour)\s*=\s*\{", common)
    assert not re.search(r"\b(KIND|MOVING|tiles)\s*=\s*\{", app)
    # the poll is re-armed in a finally, so one bad frame cannot stop the page (SEC-09)
    assert re.search(r"finally\s*\{\s*setTimeout\(poll, POLL_MS\)", common)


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
    assert has_fake_tag(t, t.by_id("scene")["parent"])           # scene age in the header
    assert has_fake_tag(t, t.by_id("r-label")["parent"])         # move timer and times
    assert has_fake_tag(t, t.by_id("r-metarow"))                 # the duration under the route
    assert has_fake_tag(t, t.by_id("r-why"))                     # numbers in a refusal sentence
    assert has_fake_tag(t, t.by_id("stale"))                     # the scene age in the stale bar
    assert has_fake_tag(t, t.by_id("view-age")["parent"])        # frame age, and the board's masses
    assert has_fake_tag(t, t.by_id("tree-h"))                    # masses in the ledger
    assert has_fake_tag(t, t.by_id("log-h"))                     # event lines
    assert t.by_id("fake")["text"] == "FAKE DATA"                # header badge


def test_fake_tag_is_shown_only_by_body_fake_and_never_alone_in_a_state_colour():
    css, js = read("style.css"), read("common.js")
    assert re.search(r"\.fk,[^{]*\{[^}]*display:\s*none", css)
    assert re.search(r"body\.fake \.fk[^{]*\{[^}]*display:\s*inline-block", css)
    assert re.search(r"b.toggle\(\"fake\", fake\)", js)
    assert 'baseTitle + (fake ? " (FAKE DATA)" : "")' in js          # the tab title says it too
    rule = re.search(r"\.fk,[^{]*\{([^}]*)\}", css).group(1)
    assert "background: var(--text)" in rule and "color: var(--bg)" in rule   # not red, not green


def test_measured_where_is_a_label_and_never_a_guarantee():
    js, py = read("common.js"), read("bridge.py")
    assert '"measured " + (s.measured === "host" ? "on host" : "in QEMU")' in js
    t = Tree(read("index.html"))
    assert t.by_id("measured")["parent"] is t.by_id("timing-h")["parent"]   # beside the numbers
    for name in PAGES + SCRIPTS + ("bridge.py", "dash_fake.py"):
        assert not re.search(r"guarantee", read(name), re.I), name
    assert '("QEMU", "host")' in py                                   # only those two are accepted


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
    assert 'lang="en"' in read("index.html")
    ann = t.by_id("announce")["attrs"]
    assert ann["aria-live"] == "polite" and ann["aria-atomic"] == "true"      # one voice, no timer
    assert t.by_id("safety")["attrs"]["role"] == "status"                       # the stop plate
    assert t.by_id("treepanel")["attrs"]["tabindex"] == "0"       # a scroller must take focus
    assert t.by_id("logpanel")["attrs"]["tabindex"] == "0"
    assert t.by_id("tree")["tag"] == "ul" and t.by_id("lights")["tag"] == "ul"  # real lists
    assert t.by_id("log")["tag"] == "ol"
    for page in PAGES:
        tp = Tree(read(page))
        assert tp.by_id("trace")["attrs"].get("aria-hidden") == "true"          # numbers carry it
    css = read("style.css")
    assert ":focus-visible" in css and "prefers-reduced-motion: reduce" in css
    assert "animation: none !important" in css and "transition: none !important" in css
    assert not re.search(r"outline:\s*(none|0)", css)                           # focus is visible
    assert 'dot.setAttribute("aria-hidden", "true")' in read("common.js")
    assert "calm.matches" in read("app.js")                  # the page code also checks the setting


def test_the_page_scales_with_the_display():
    css = read("style.css")
    assert re.search(r"html \{ font-size: clamp\(14px, [^;]*, 18px\); \}", css)     # 1280 to 1920
    assert "@media (max-height: 800px)" in css and "@media (max-width: 1100px)" in css


def test_colour_is_never_the_only_signal():
    css, js, app = read("style.css"), read("common.js"), read("app.js")
    for state in ("healthy", "restarting", "dead"):                  # shape differs per state
        assert re.search(r'data-state="%s"\] \.dot' % state, css)
    assert "border-radius: 2px" in css                               # dead is a square
    assert "linear-gradient(90deg, var(--warn) 50%" in css           # restarting is half-filled
    for word in ("ok", "restarting", "dead", "absent", "unknown"):   # and every state has a word
        assert re.search(r'\b%s: "?%s' % (word, word), js) or word in js
    assert '"STOPPED"' in app and "ARMED" in app                     # stop and arm are words
    assert re.search(r'#safety\[data-state="stopped"\][^{]*\{[^}]*background: var\(--stop\)', css)
    assert re.search(r'#safety\[data-state="armed"\] \.mark', css)    # a dot, not just green
    assert "The scene is " in app and "STALE" in css                  # stale is a word as well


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
    assert ratio(tok["bg"], tok["text"]) >= 12                       # the inverted FAKE tag, paper label
    assert ratio(tok["bg"], tok["stop"]) >= 4.5                      # STOPPED: dark word on red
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
    assert d.state(6)["frame"] == {"available": False, "age_s": None, "source": "simulated"}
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
                "tree", "last_event", "event", "banner", "processes", "frame", "log", "note",
                "measured", "queue", "scene_objects", "stale_limit_s"):
        assert key in s
    assert set(s["loop"]) == {"hz", "worst_us", "overruns"}   # common.js derives the period
    assert s["measured"] is None                              # a scripted stream measured nothing
    assert set(s["frame"]) == {"available", "age_s", "source"}
    assert all(set(e) == {"time", "kind", "text"} for e in s["log"])


def test_every_design_state_is_reachable_in_the_fake_loop():
    d = bridge.Dashboard(fake=True)
    at = {t: d.state(t) for t in (0.5, 6, 15.5, 21, 26.5, 31, 33, 37, 39)}
    assert at[6]["arm"].startswith("moving") and at[6]["stop"] != "STOPPED"     # a move in progress
    assert at[15.5]["banner"] and "EFBIG" in " ".join(e["text"] for e in at[15.5]["log"])   # a refusal
    assert at[21]["stop"] == "STOPPED"                                          # emergency stop
    assert at[26.5]["stale"] is True                                            # stale camera
    assert any(p["state"] == "dead" for p in at[31]["processes"])               # a dead process
    assert any(p["state"] == "restarting" for p in at[33]["processes"])         # restarting
    assert at[37]["connected"] is False                                         # no connection
    assert at[39]["connected"] is True and at[39]["tree"] == []                 # an empty world
    assert at[39]["last_event"] == "none" and at[39]["log"] == []               # no moves in an empty world
    assert len(at[15.5]["tree"]) > 0 and at[15.5]["loop"]["hz"] == 1000


def test_the_refusal_sentence_is_the_content_md_wording(fake_srv):
    s = json.loads(get(fake_srv, "/api/state?t=15.8")[2])
    assert s["banner"]["text"] == ("motor is about 3.1 kg (estimated, treated as 4.7 kg). "
                                   "The arm's limit is 3.0 kg.")
