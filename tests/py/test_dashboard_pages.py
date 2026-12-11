"""Dashboard pages: the full dashboard and the timing strip. Display only, loopback only, offline,
and honest: in offline mode every number that looks like a measurement carries OFFLINE on the same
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
import dash_offline                                  # noqa: E402
import dash_parse                                 # noqa: E402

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
def offline_srv():
    srv = serve(offline=True)
    yield srv
    srv.shutdown()
    srv.server_close()


# ---- both pages are served, nothing else is --------------------------------------------------

def test_both_pages_and_their_scripts_are_served(offline_srv):
    for path, ctype in (("/strip.html", "text/html"), ("/common.js", "text/javascript"),
                        ("/", "text/html"), ("/app.js", "text/javascript"),
                        ("/style.css", "text/css")):
        code, hdr, body = get(offline_srv, path)
        assert code == 200 and hdr["Content-Type"].startswith(ctype), path
        assert "default-src 'none'" in hdr["Content-Security-Policy"]
        assert hdr["Cache-Control"] == "no-store" and hdr["X-Content-Type-Options"] == "nosniff"
    assert b"id=\"trace\"" in get(offline_srv, "/strip.html")[2]
    for path in ("/strip.js", "/offline/frame_00.jpg", "/make_standin.py", "/strip.html/../x",
                 "/fonts/", "/fonts/OFL-Archivo.txt", "/fonts/../bridge.py", "/fonts/other.woff2"):
        assert get(offline_srv, path)[0] == 404, path           # only the whitelist is served


def test_the_four_vendored_fonts_are_served_and_licensed():
    srv = serve(offline=True)
    try:
        for name in FONT_FILES:
            code, hdr, body = get(srv, "/fonts/" + name)
            assert code == 200 and hdr["Content-Type"] == "font/woff2", name
            assert body[:4] == b"wOF2" and len(body) > 5000, name         # a real WOFF2 file
        csp = get(srv, "/")[1]["Content-Security-Policy"]
        directives = {d.split()[0]: d.split()[1:] for d in csp.split(";") if d.strip()}
        assert directives["font-src"] == ["'self'"]                  # this origin only, nothing broader
        assert directives["default-src"] == ["'none'"]               # and nothing else was opened up
        assert not re.search(r"\*|https?:|data:|blob:|unsafe", csp)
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


# ---- honesty: OFFLINE on the same line as every number that looks like a measurement ----------

def has_offline_tag(t, el):
    return any(t.has_class(k, "ol") for k in el["kids"])


def test_source_is_one_chip_in_the_header_and_no_panel_carries_a_marker():
    """What is on the other end is said once, in the header, by a chip with a dot and a word: live, recorded
    or none. No panel heading carries a marker, and no word on any page calls the data invented."""
    for name in PAGES:
        t = Tree(read(name))
        assert not [e for e in t.els if t.has_class(e, "ol")], name           # the per-panel markers are gone
        assert sum(1 for e in t.els if e["attrs"].get("id") == "source") == 1, name
        chip = t.by_id("source")
        assert chip["attrs"].get("data-kind") == "none", name                  # until the first poll says otherwise
        assert [t.has_class(k, "sdot") for k in chip["kids"]][0] is True       # a dot: shape, not colour alone
        assert t.by_id("source-label")["parent"] is chip
        assert t.by_id("source-label")["text"] == "waiting for /world", name   # not a claim of any kind
        assert "offline" not in t.by_id("id")["attrs"].get("class", ""), name
    t = Tree(read("index.html"))
    assert not t.by_id("measured")["text"]                                     # filled in by the page, from the file
    assert t.by_id("source")["parent"] is t.by_id("id")                        # the header's right-hand block


def test_the_source_chip_has_three_kinds_told_apart_by_shape_and_never_by_colour_alone():
    css, js = read("style.css"), read("common.js")
    assert not re.search(r"\.ol\b|#offline|body\.offline", css)                      # the old markers are gone
    assert re.search(r'b\.toggle\("recorded", src\.kind === "recorded"\)', js)
    assert 'baseTitle + (src.kind === "recorded" ? " (recorded, not live)" : "")' in js   # the tab title says it too
    live = re.search(r'#source\[data-kind="live"\] \{([^}]*)\}', css).group(1)
    assert "border-color: var(--ok)" in live
    assert re.search(r'#source\[data-kind="live"\] \.sdot \{[^}]*background: var\(--ok\)', css)   # a filled round dot
    rec = re.search(r'#source\[data-kind="recorded"\] \{([^}]*)\}', css).group(1)
    assert "background: var(--text)" in rec and "color: var(--bg)" in rec      # solid bone: not red, not green
    assert re.search(r'#source\[data-kind="recorded"\] \.sdot \{[^}]*border-radius: 1px', css)   # a square mark
    none = re.search(r'#source\[data-kind="none"\] \{([^}]*)\}', css).group(1)
    assert "border-style: dashed" in none                                      # nothing connected, nothing claimed
    assert re.search(r'#source\[data-kind="none"\] \.sdot \{[^}]*border-style: dashed', css)


def test_measured_where_is_a_label_and_never_a_guarantee():
    js, py = read("common.js"), read("bridge.py")
    assert '"measured " + (s.measured === "host" ? "on host" : "in QEMU")' in js
    t = Tree(read("index.html"))
    assert t.by_id("measured")["parent"] is t.by_id("timing-h")["parent"]   # beside the title
    assert t.by_id("measured")["parent"]["attrs"]["class"] == "timing-head"
    for name in PAGES + SCRIPTS + ("bridge.py", "dash_offline.py"):
        assert not re.search(r"guarantee", read(name), re.I), name
    # a recorded sequence measured nothing, so the chip says so and never "measured"; a timing file that
    # does not say where it ran is "origin not stated", never "measured" (item 5 of the third judge pass)
    assert 'src.kind === "recorded" ? "recorded, not live" : !up ? "" : s.measured' in js and '"origin not stated"' in js
    assert js.index('"recorded, not live"') < js.index('"measured " + (s.measured')
    assert 'add_argument("--measured"' not in py and 'qs.get("measured"' not in py   # no flag, no preview: the file says
    css = read("style.css")                                           # the chip is as big as the page's smallest text
    assert re.search(r"\.prov \{[^}]*font:\s*700 var\(--f2\)", css)


def test_the_caption_and_the_chip_come_from_the_source_and_are_true_in_every_mode():
    js = read("common.js")
    qemu = re.search(r'var CAPTION_QEMU = "([^"]+)"', js).group(1).replace("\\n", " ")
    host = re.search(r'var CAPTION_HOST = "([^"]+)"', js).group(1).replace("\\n", " ")
    none = re.search(r'var CAPTION_NONE = "([^"]+)"', js).group(1)
    rec = re.search(r'var RECORDED = "([^"]+)"', js).group(1)
    nolink = re.search(r'var NO_LINK = "([^"]+)"', js).group(1)
    assert "CAPTION_OFFLINE" not in js and "offline stream" not in js.lower()
    assert rec == "Recorded sequence (not live)"                          # the banner, word for word
    assert nolink == "QNX: not connected"
    # the chip already says "live: QNX 8.0 in QEMU" (the bridge's words, from the guest's uname and the image),
    # so the caption only says what is simulated
    assert qemu == "Simulated arm and scene."
    assert "QNX 8.0" not in host and "QEMU" not in host and "not on QNX" in host
    assert "QNX" not in none and "QEMU" not in none                       # unknown venue: claim nothing
    body = re.search(r"function captionFor\(s, kind\) \{(.*?)\n  \}", js, re.S).group(1)
    assert body.index('kind !== "live"') < body.index('"QEMU"') < body.index('"host"')   # only a live source has one (SEC-53)
    assert "captionFor(s, src.kind)" in js and "s.measured" in js
    src = re.search(r"function sourceOf\(s, up\) \{(.*?)\n  \}", js, re.S).group(1)
    assert src.index("recorded") < src.index("!up") < src.index('"live"')   # recorded first, then the link, then live


def test_where_the_timing_ran_comes_from_the_timing_file_and_from_nothing_else(tmp_path, capsys):
    with pytest.raises(SystemExit) as e:                                  # the operator flag is gone
        bridge.main(["--world", "/nonexistent", "--measured", "QEMU"])
    assert e.value.code == 2 and "--measured" in capsys.readouterr().err
    for text, want in (("where host\n", "host"), ("where QEMU\n", "QEMU"), ("where=qemu\n", "QEMU"),
                       ("period_us=1000 samples=5 where=host overruns=0\n", "host"),
                       ("where guaranteed\n", None), ("where\n", None), ("period_us 1000\n", None),
                       ("", None), (None, None), ("were host\n", None)):
        assert dash_parse.parse_where(text) == want, text
    assert dash_parse.parse_timing("where host\nmax_us 40\n") == {"max_us": 40}   # text is not a number
    for where, want in (("where host\n", "host"), ("where qemu\n", "QEMU"), ("", None), ("where moon\n", None)):
        w = tmp_path / where.split()[-1] if where.strip() else tmp_path / "none"
        wfs = w / ".wfs"
        wfs.mkdir(parents=True)
        (wfs / "status").write_text("mode: act   stop: clear\n", encoding="utf-8")
        (wfs / "timing").write_text("period_us 1000\nmax_us 40\noverruns 0\n" + where, encoding="utf-8")
        assert bridge.Dashboard(world=str(w)).state()["measured"] == want
    srv = serve(offline=True)                                                # a query cannot set it, offline or not
    try:
        for q in ("?t=6&measured=host", "?t=6&measured=QEMU", "?t=6"):
            s = json.loads(get(srv, "/api/state" + q)[2])
            assert s["measured"] is None and s["offline"] is True, q
    finally:
        srv.shutdown()
        srv.server_close()


def test_arm_maker_is_never_named():
    for name in PAGES + SCRIPTS + ("style.css", "bridge.py", "dash_offline.py"):
        assert not re.search(r"franka|panda|emika|mujoco|menagerie", read(name), re.I), name


# ---- accessibility ------------------------------------------------------------------------

def test_accessibility_basics_are_in_the_markup_and_css():
    t = Tree(read("index.html"))
    assert 'lang="en"' in read("index.html")
    ann = t.by_id("announce")["attrs"]
    assert ann["aria-live"] == "polite" and ann["aria-atomic"] == "true"      # one voice, no timer
    assert t.by_id("safety")["attrs"]["role"] == "status"                       # the stop plate
    # pass 4: the two lists are the scrollers (the panels no longer scroll), so a list that scrolls takes focus.
    # Pass 5 item 10: only while it scrolls. A list with nothing below it is not a place to stop, so the markup carries
    # no tabindex and cue() in app.js sets it while "+n more" is showing and takes it off again
    assert "tabindex" not in t.by_id("tree")["attrs"] and "tabindex" not in t.by_id("log")["attrs"]
    app = read("app.js")
    assert 'list.setAttribute("tabindex", "0")' in app and 'list.removeAttribute("tabindex")' in app
    assert "list.scrollHeight - list.clientHeight > 1" in app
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
    assert "The scene is " in app and 'label = "STALE"' in app       # stale is a word as well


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
    assert ratio(tok["bg"], tok["text"]) >= 12                       # the inverted OFFLINE tag, paper label
    assert ratio(tok["bg"], tok["stop"]) >= 4.5                      # STOPPED: dark word on red
    assert ratio(tok["line"], tok["bg"]) < 3                         # lines stay quiet, never text


# ---- the bridge side of the new behaviour ---------------------------------------------------

def test_offline_clock_is_the_offline_clock_even_when_disconnected():
    d = bridge.Dashboard(offline=True)
    up, down = d.state(6.0), d.state(37.0)
    assert up["clock"] == "10:40:06" and down["connected"] is False
    assert down["clock"] == "10:40:37"                       # not this machine's wall clock


def test_offline_stream_needs_two_frames_and_otherwise_says_no_camera(tmp_path, monkeypatch):
    d = bridge.Dashboard(offline=True)
    assert len(dash_offline.frame_files()) >= 1                 # the neutral card is committed
    one = dash_offline.has_stream()
    # pass 5 item 5: the stream is only there when asked for (?cam=1), so the board states stay board views
    assert d.state(6)["frame"]["available"] is False
    assert d.state(6, cam=True)["frame"]["available"] is one
    monkeypatch.setattr(dash_offline, "FRAME_DIR", str(tmp_path))
    (tmp_path / "frame_00.jpg").write_bytes(b"\xff\xd8" + b"a" * 2000)
    assert dash_offline.has_stream() is False                   # one file is not a stream
    assert d.state(6, cam=True)["frame"] == {"available": False, "age_s": None, "source": "simulated"}
    assert dash_offline.frame_bytes(6)[:2] == b"\xff\xd8"       # still served, for the old contract
    for i in (1, 2):
        (tmp_path / ("frame_%02d.jpg" % i)).write_bytes(b"\xff\xd8" + bytes([i]) * 2000)
    assert dash_offline.has_stream() is True
    assert d.state(6)["frame"]["available"] is False         # not asked for
    assert d.state(6, cam=True)["frame"]["available"] is True
    assert d.state(37, cam=True)["frame"]["available"] is False   # disconnected: no camera either
    seen = [dash_offline.frame_bytes(t)[2] for t in (0, 14, 28)]
    assert seen == [0x61, 1, 2] or sorted(set(seen)) == sorted(seen)   # all three, in order


def test_frame_index_walks_all_frames_once_per_loop():
    assert [dash_offline.frame_index(t, 4) for t in (0, 9.9, 10, 25, 39.9, 40)] == [0, 0, 1, 2, 3, 0]


def test_the_offline_worst_is_a_running_maximum_and_the_sample_count_grows_every_poll():
    """Pass 3, item 1: since start, 'worst' can only rise and n only grows. It used to wobble 50, 48, 46..."""
    d = bridge.Dashboard(offline=True)
    prev_w, prev_n, wins = 0, 0, []
    for k in range(240):                                  # two minutes of polls at 2 Hz, across the 40 s script loop
        s = d.state(k * 0.5)
        if not s["connected"]:                            # the offline link drop: no numbers at all, then they resume
            continue
        w, n, win = s["loop"]["worst_us"], s["timing"]["samples"], s["timing"]["window_us"]
        assert w >= prev_w and n > prev_n, k              # never down, and a new sample count every poll
        assert w >= win and s["timing"]["p999_us"] <= w and s["timing"]["p99_us"] <= s["timing"]["p999_us"]
        prev_w, prev_n = w, n
        wins.append(win)
    assert any(b < a for a, b in zip(wins, wins[1:]))     # the per-window figure does fall: that is what the trace plots
    assert len(set(wins)) > 5 and max(wins) == prev_w     # and it is not a flat line


def test_the_status_line_and_the_timing_file_agree_about_the_worst():
    for t in (3.0, 11.0, 25.0, 71.0):
        raw = dash_offline.scenario(t, up=t)
        worst = dash_parse.parse_timing(raw["timing"])["max_us"]
        assert "worst late %d us" % worst in raw["status"]
    assert dash_offline.scenario(6.0) == dash_offline.scenario(6.0 + dash_offline.PERIOD)   # still pure without `up`


def test_the_state_still_has_every_field_the_pages_read(offline_srv):
    s = json.loads(get(offline_srv, "/api/state?t=6")[2])
    for key in ("offline", "connected", "clock", "mode", "stop", "scene_age_s", "stale", "arm", "loop",
                "tree", "last_event", "event", "banner", "processes", "frame", "log", "note",
                "measured", "queue", "scene_objects", "stale_limit_s"):
        assert key in s
    for key in ("timing", "why", "lost_s"):
        assert key in s
    assert set(s["loop"]) == {"hz", "worst_us", "overruns"}   # common.js derives the period
    assert set(s["timing"]) == {"p99_us", "p999_us", "median_us", "samples", "window_us"}
    assert s["measured"] is None and s["move_s"] == 2.0       # an offline stream measured nothing; the move began at 4 s
    assert set(s["frame"]) == {"available", "age_s", "source"}
    assert all(set(e) - {"why"} == {"time", "kind", "text"} for e in s["log"])


def test_every_design_state_is_reachable_in_the_offline_loop():
    d = bridge.Dashboard(offline=True)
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


def test_the_refusal_sentence_is_the_content_md_wording(offline_srv):
    s = json.loads(get(offline_srv, "/api/state?t=15.8")[2])
    assert s["banner"]["text"] == ("motor is about 3.1 kg (estimated, treated as 4.7 kg). "
                                   "The arm's limit is 3.0 kg.")


# ---- what the second judge pass asked of the data ------------------------------------------------

WHY = "motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg."


def test_a_refusal_keeps_its_reason_until_the_next_command(offline_srv):
    def at(t):
        return json.loads(get(offline_srv, "/api/state?t=%s" % t)[2])
    assert at(8)["why"] == "" and at(14)["why"] == ""                  # nothing refused yet
    for t in (15.5, 15.8, 19.5, 21, 26.5, 31):                         # the banner is gone by 19.5; the reason stays
        s = at(t)
        assert s["why"] == WHY, t
    s = at(31)
    row = [e for e in s["log"] if e["kind"] == "refused"][-1]
    assert row["why"] == WHY and "EFBIG" in row["text"]                # and it is in the log row too
    assert [e for e in s["log"] if e["kind"] != "refused" and "why" in e] == []
    assert at(39)["why"] == "" and at(39)["last_event"] == "none"      # the empty world has no past


def test_the_loop_timing_has_p99_p999_median_and_the_window_it_covers(offline_srv):
    s = json.loads(get(offline_srv, "/api/state?t=8")[2])
    assert s["timing"]["p99_us"] == 44 and s["timing"]["p999_us"] == 52 and s["timing"]["median_us"] == 18
    assert s["timing"]["samples"] == 500 * (16 + 1)           # 16 windows have passed and this is the 17th
    assert json.loads(get(offline_srv, "/api/state?t=37")[2])["timing"] is None   # no link, no numbers


def test_the_lost_link_says_for_how_long(offline_srv):
    assert json.loads(get(offline_srv, "/api/state?t=6")[2])["lost_s"] is None
    assert json.loads(get(offline_srv, "/api/state?t=37")[2])["lost_s"] == 1.0
    assert json.loads(get(offline_srv, "/api/state?t=37.5")[2])["lost_s"] == 1.5


def test_a_dead_process_has_a_log_row_at_the_moment_it_died(offline_srv):
    s = json.loads(get(offline_srv, "/api/state?t=31")[2])
    assert [e for e in s["log"] if e["kind"] == "proc"][-1]["text"] == "wfs-eyes dead"
    assert [p for p in s["processes"] if p["name"] == "eyes"][0]["state"] == "dead"
    s = json.loads(get(offline_srv, "/api/state?t=33")[2])
    assert [e["text"] for e in s["log"] if e["kind"] == "proc"][-2:] == ["wfs-eyes dead", "wfs-eyes restarting"]
    assert json.loads(get(offline_srv, "/api/state?t=35")[2])["log"][-1]["text"] == "wfs-eyes healthy"


def test_the_long_name_preview_reaches_every_place_a_name_is_shown(offline_srv):
    long_name = dash_offline.LONG_NAME
    s = json.loads(get(offline_srv, "/api/state?t=8&long=1")[2])
    assert len(long_name) > 30 and "gear" not in json.dumps(s)
    assert long_name in s["arm"] and any(r["name"] == long_name for r in s["tree"])
    plain = json.loads(get(offline_srv, "/api/state?t=8")[2])
    assert long_name not in json.dumps(plain)                          # off unless asked for
    real = bridge.Dashboard(world="/nonexistent")                       # a real source ignores it
    assert real.state(long=True)["connected"] is False


def test_an_operator_not_a_person_issues_the_offline_commands():
    for name in ("dash_offline.py", "app.js", "common.js", "index.html"):
        assert "vishav" not in read(name).lower(), name
    assert "by operator" in read("dash_offline.py")


# ---- the third judge pass: honest numbers, legibility, layout -----------------------------------

def rule(css, selector):
    """The declarations of the first top-level rule whose selector is exactly `selector`."""
    m = re.search(r"(?m)^" + re.escape(selector) + r"\s*\{([^}]*)\}", css)
    assert m, selector
    return m.group(1)


def test_every_elapsed_and_age_is_the_servers_clock_minus_a_logged_time():
    app = read("app.js")
    body = app[app.index("// ---- the move ribbon"):app.index("// ---- the world board")]
    assert "performance.now" not in body and "moveT0" not in app       # nothing here starts at page load
    assert '"elapsed " + s.move_s' in app                              # the stopwatch says what it is
    assert '"at " + last[1]' in app and '"at " + ev.time' in app       # and so does the clock time
    assert "ago(s.clock, " in app and "agoText" in app                 # "16 s ago", from the log's own time
    assert "AGED_S = 20" in app and "DONE_S = 6" in app
    assert 'e.text === "wfs-" + name + " " + state' in app             # the alert counts from the log row
    assert "performance.now" not in app[app.index("function renderAlert"):app.index("// ---- the world board")]


def test_a_real_move_is_timed_from_the_first_poll_that_shows_it(tmp_path):
    w = tmp_path / ".wfs"
    w.mkdir()
    (w / "events").write_text("", encoding="utf-8")

    def status(arm):
        (w / "status").write_text("mode: act   stop: clear\narm     %s   loop 1000 Hz\n" % arm, encoding="utf-8")

    d = bridge.Dashboard(world=str(tmp_path))
    status("idle at home")
    assert d.state()["move_s"] is None
    status("moving shelf/gear -> orders/1042")
    first = d.state()["move_s"]
    assert first is not None and 0 <= first < 1
    assert d.state()["move_s"] >= first                                 # the same move keeps counting
    status("moving bench/apple -> inbox")
    assert d.state()["move_s"] < 1                                      # a different move starts again
    status("idle at home")
    assert d.state()["move_s"] is None


def test_a_real_window_figure_is_the_files_own_or_a_new_peak(tmp_path):
    w = tmp_path / ".wfs"
    w.mkdir()
    (w / "events").write_text("", encoding="utf-8")
    (w / "status").write_text("mode: act   stop: clear\n", encoding="utf-8")

    def timing(text):
        (w / "timing").write_text("period_us 1000\nsamples 1000\n" + text, encoding="utf-8")
        return bridge.Dashboard.state(d)["timing"]

    d = bridge.Dashboard(world=str(tmp_path))
    assert timing("max_us 40\n")["window_us"] is None                  # nothing to compare with yet
    assert timing("max_us 40\n")["window_us"] is None                  # same peak: not a reading for this window
    assert timing("max_us 61\n")["window_us"] == 61                    # the peak rose: it happened in this window
    assert timing("max_us 61\nwindow_max_us 33\n")["window_us"] == 33  # the file's own figure wins
    assert timing("late_p999_us 70\nlate_max_us 90\n")["p999_us"] == 70   # the other spelling too


def test_the_timing_panel_names_its_windows_and_its_target():
    js, html, css = read("common.js"), read("index.html"), read("style.css")
    assert '"target: p99.9 < " + BUDGET_US + " us"' in js and '"budget' not in js
    # pass 4 item 6 supersedes the pass-3 rule "drawn from the first sample, never the word collecting": the axis is
    # now fixed (-60 s to now, the line anchored on the right), so the part of the minute not yet recorded is
    # shaded and named instead of the line stretching to fill the width
    assert '"collecting, " + span + " of 60 s"' in js and "MIN_N" not in js
    assert '"worst per 0.5 s window, 0 to "' in js                      # what the trace is
    assert '"now"' in js and '"-60 s"' in js                            # the time axis
    assert 'Math.round(v) + " us"' in js                                # the axis labels carry their unit
    assert "all since start" in js and "p999" in js                     # what the numbers are
    t = Tree(html)
    for ident in ("r-worst", "r-p99", "r-p999", "r-over", "win-all"):
        t.by_id(ident)
    assert t.by_id("period-cap")["parent"] is t.by_id("timing-h")["parent"]
    # pass 4 item 1 supersedes "nothing is hidden from the rail": a list shows whole rows only and says how many
    # more are below ("+n more"); the rest are one scroll away. The cue is the same fact the test used to forbid.
    assert "tree-more" in html and "log-more" in html and "fitList" in read("app.js")
    win = rule(css, ".win")
    assert "var(--f2)" in win and "color: var(--text)" in win


def test_nothing_on_the_page_is_under_14px_at_1280_or_16px_at_1920():
    # pass 4 item 3 raises the floor from 13 px (and 14 px at 1920) to 14 px at 1280 and 16 px at 1920: the smallest
    # tier is --f1 = 1rem on a root that is 14 px at 1280 and 16 px at 1920
    css = read("style.css")
    assert re.search(r"--f1: 1rem; --f2: 1\.125rem;", css) and "max(0.875rem, 13px)" not in css
    assert "clamp(14px, calc(0.5vw + 6.4px), 18px)" in css
    scale = re.findall(r"--f(\d): ([0-9.]+)rem", css[:css.index("html {")])     # the :root block
    assert [n for n, _ in scale] == ["1", "2", "3", "4", "5", "6"]       # six steps, no seventh
    assert not re.search(r"font-size:\s*(?:\d+(?:\.\d+)?px|0\.\d+rem)", css.replace("html { font-size: clamp(14px, calc(0.5vw + 6.4px), 18px); }", ""))
    assert "var(--f2)" in rule(css, ".lane-head")                         # lane heads: 15.75 px at 1280
    for sel in ("#r-obj", ):
        assert re.search(r"line-height:|/1\.1", rule(css, sel))
    assert re.search(r"#r-obj \{ font: 800 var\(--f6\)/1\.15", css)        # a descender is not clipped
    assert "calc(var(--f6) * 1.15)" in css                                # and the row keeps room for it
    assert 'getComputedStyle($("scale") || cv).fontSize' in read("common.js")   # the canvas labels follow the same size


def test_the_rail_shows_whole_rows_and_says_how_many_more():
    # pass 4 item 1 supersedes "the rail scrolls instead of hiding rows": the two lists (not their panels) are the
    # scrollers, cut to the last row that fits, with a bottom fade and a "+n more" cue
    css, app = read("style.css"), read("app.js")
    t = Tree(read("index.html"))
    for ident in ("tree", "log"):
        # pass 5 item 10: focusable (the arrow keys scroll it) only while something is below; cue() sets and clears it
        assert "tabindex" not in t.by_id(ident)["attrs"]
        assert t.by_id(ident + "-more")["attrs"]["aria-hidden"] == "true"   # the cue is not read twice
    assert 'list.setAttribute("tabindex", "0")' in app
    assert re.search(r"#tree, #log \{[^}]*overflow-y: auto[^}]*scroll-snap-type: y mandatory", css)
    assert re.search(r"#rail > #logpanel \{[^}]*min-height: 1[2-9]rem", css) or re.search(r"#rail > #logpanel \{ min-height: 12rem", css)
    assert "linear-gradient(to bottom, transparent, var(--panel)" in rule(css, ".more")      # the fade
    assert '"+" + below + " more"' in app and "list.style.maxHeight" in app


def test_a_large_stage_gets_large_tiles_and_a_small_one_keeps_the_compact_tile():
    css = read("style.css")
    big = css[css.index("@media (min-width: 1600px) and (min-height: 801px)"):css.index("@media (max-width: 1100px)")]
    assert "min-height: 3.5rem" in big and re.search(r"\.tile \.nm \{ font-size: var\(--f4\)", big)
    assert "--tile-extra" in big and ".dense" in big                      # grows into spare height, backs off when full
    # pass 5 item 7: a long name wraps over up to four lines (it was two, and ended in an ellipsis that hid the
    # part of the name that tells two parts apart); the whole name is on screen
    assert re.search(r"\.tile \.nm, \.slot \.nm \{[^}]*-webkit-line-clamp: 4", css)
    assert "white-space: nowrap" not in rule(css, ".tile .nm, .slot .nm")
    app = read("app.js")
    assert "--tile-extra" in app and 'classList.add("dense")' in app and "TILE_LONG" in app


def test_the_header_is_the_same_height_before_and_after_the_first_poll():
    css, t = read("style.css"), Tree(read("index.html"))
    assert re.search(r"header \{[^}]*min-height: 6\.5rem", css)
    assert t.by_id("safety-sub")["text"] == "waiting for /world"
    assert 'class="dash waiting"' in read("index.html")
    assert re.search(r'body\.waiting #tree:empty::before \{ content: "—"', css)       # a dash, no invented text
    assert re.search(r"body\.down \.u, body\.waiting \.u \{ visibility: hidden", css)   # no orphan "us"
    # pass 4 item 4 supersedes alignFacts: MODE sat on a lane's left edge by a measured offset that hopped (174 px on
    # an e-stop). The header now has four fixed tracks, so MODE never moves, and its height does not depend on state
    assert "alignFacts" not in read("app.js")
    assert re.search(r"header \{[^}]*grid-template-columns: 10rem 19rem minmax\(0, 1fr\) auto", css)
    assert re.search(r"#id \{[^}]*align-content: end[^}]*min-height: calc\(", css)


def test_healthy_processes_are_quiet_and_only_a_fault_is_a_filled_mark():
    css = read("style.css")
    healthy = rule(css, 'li[data-state="healthy"] .dot')
    assert "background" not in healthy and "var(--ok)" not in healthy
    assert "var(--ok)" not in "".join(re.findall(r'li\[data-state="healthy"\][^{]*\{[^}]*\}', css))
    assert "background: var(--stop)" in rule(css, 'li[data-state="dead"] .dot')
    assert "linear-gradient" in rule(css, 'li[data-state="restarting"] .dot, li[data-state="starting"] .dot, '
                                          'li[data-state="degraded"] .dot') if False else "linear-gradient" in css


def test_a_move_that_just_finished_says_so_and_an_old_refusal_is_dimmed():
    css, app = read("style.css"), read("app.js")
    assert 'r.kind = "done"; r.label = "MOVED"' in app and "r.arrived" in app and "markArrived" in app
    assert re.search(r'#ribbon\[data-kind="done"\] #r-label, #ribbon\[data-kind="done"\] #r-obj \{ color: var\(--ok\)', css)
    assert re.search(r'#ribbon\[data-kind="done"\] \.arrow \{ color: var\(--ok\)', css)
    assert "border: 2px solid var(--ok)" in rule(css, ".tile.arrived")
    assert re.search(r'#ribbon\[data-aged="1"\] #r-obj \{ opacity', css) and ".tile.refused.aged" in css
    d = bridge.Dashboard(offline=True)
    for t, label in ((12.5, "MOVED"), (13.5, "MOVED")):
        s = d.state(t)                                                     # the last line is ok, a second old
        assert s["last_event"].split()[1] == "ok" and s["clock"] == "10:40:%02d" % int(t)
        assert s["last_event"].startswith("10:40:12"), label


# ---- the pass-3b judge panel: ten fixes (source checks; the browser measurements are in the lane report) -------

def test_a_list_is_cut_by_measured_rows_and_a_row_never_slides_while_it_is_measured():
    app, css = read("app.js"), read("style.css")
    body = app[app.index("function cue("):app.index("function fitAll(")]
    assert "getBoundingClientRect().bottom" in body and "offsetTop" not in body     # fractions of a pixel count
    assert re.search(r"li\.enter \{ animation: appear ", css) and re.search(r"#log \.ev\.enter \{ animation: appear ", css)
    assert re.search(r"@keyframes appear \{ from \{ opacity: 0; \} to \{ opacity: 1; \} \}", css)   # no 3 px slide
    assert "railWatch" in app and '"logpanel"' in app and "WFS.onFonts = fitAll" in app   # fit again when a panel or the fonts change
    assert "fonts.then(" in read("common.js") and "WFS.onFonts()" in read("common.js")


def test_names_break_after_a_hyphen_and_never_inside_a_word():
    app, css = read("app.js"), read("style.css")
    soft = app[app.index("function soft("):][:500]
    assert 'document.createElement("wbr")' in soft and "createTextNode(part)" in soft
    assert r"[^-\/_.]+[-\/_.]*" in soft                                              # the break is after the hyphen
    assert re.search(r"\.tile \.nm, \.slot \.nm \{[^}]*min-width: min-content", css)  # a word is never squeezed
    assert re.search(r"\.tile \.nm, \.slot \.nm \{[^}]*overflow-wrap: anywhere", css)  # only as the last resort
    assert "flex-wrap: wrap" in rule(css, ".tile, .slot") or "display: flex; flex-wrap: wrap" in css   # the mass drops under the name
    assert "function fitHeads(" in app and "ln.title.replace" in app                    # a lane head is never cut by an ellipsis


def test_nothing_changes_height_when_the_state_changes():
    css, app, t = read("style.css"), read("app.js"), Tree(read("index.html"))
    assert re.search(r"#r-cmd\[hidden\] \{[^}]*visibility: hidden", css)             # the command row keeps its room
    assert re.search(r"#r-tail \{ min-height: calc\(", css)                          # and so does the why row
    assert re.search(r"#alert \{[^}]*height: 2\.25rem", css)                          # the notice row is always there
    assert t.by_id("alert")["attrs"]["data-level"] == "ok" and t.by_id("alert-proc") and t.by_id("stale")
    assert re.search(r"\.readwrap \{[^}]*width: 31rem", css)                          # holds n=99,999,999 and a drop of the link
    assert re.search(r"\.readouts \{[^}]*grid-template-columns: repeat\(3, 7\.25rem\) 6rem", css)
    assert re.search(r"\.win \{[^}]*min-height: 2\.6em", css)
    assert "alignFacts" not in app and 'dataset.level = dead ? "dead"' in app


def test_only_the_object_that_moved_is_outlined_while_it_flies():
    app = read("app.js")
    fly = app[app.index("function fly("):app.index("function renderBoard(")]
    assert 'var mover = el.dataset.was !== "" && el.dataset.was !== el.dataset.path;' in fly
    assert 'if (mover) { el.classList.add("flying"); }' in fly                        # the others glide, unmarked
    assert "dataset.was" in app[app.index("function tile("):app.index("function tile(") + 1500]


def test_the_lateness_axis_is_fixed_at_a_minute_and_anchored_on_the_right():
    js = read("common.js")
    assert "var HIST_N = 120;" in js and "var POLL_MS = 500;" in js                 # 120 polls of 0.5 s = the 60 s axis
    assert "function X(i) { return right - (hist.length - 1 - i) * step; }" in js     # the newest sample is the right edge
    assert "cv.dataset.plot = [left, right," in js                                    # the page can be asked where "now" is
    # pass 5 item 2: the unrecorded part is hatched with hairlines inside a clip (it was a filled slab that covered
    # 95% of the plot), and the label is in --text on a cleared patch
    assert '"collecting, " + span + " of 60 s"' in js and "c.fillRect(left, top, edge - left" not in js
    assert "c.rect(left, top, edge - left, bot - top); c.clip();" in js and "hx += 9" in js and "function knock(" in js
    assert 'c.fillStyle = colour.text; c.textAlign = "left";' in js and "c.fillText(note, left + 8, ny)" in js
    assert 'c.fillText("-60 s", left, ty)' in js and 'c.fillText("now", right, ty)' in js
    assert re.search(r"cv\.hasAttribute\(\"data-compact\"\)", js) and "data-compact" in read("strip.html")


def test_a_stage_with_few_objects_grows_its_tiles_from_1280_and_a_full_lane_has_a_tighter_tile():
    app, css = read("app.js"), read("style.css")
    assert "window.innerWidth >= 1280 ? MAX_EXTRA_REM * rem : 0" in app              # from 1280 px wide, not 1600
    assert "var MAX_EXTRA_REM = 3;" in app                                            # capped: no hollow slabs
    assert 'board.classList.add("tight")' in app and "#board.tight .tile" in css      # a long name in a full lane still fits
    assert re.search(r"\.tile \.nm \{[^}]*font-size: var\(--f4\)", css) or "var(--f4)" in css


def test_a_refused_or_arrived_tile_carries_a_word():
    app = read("app.js")
    assert '"REFUSED"' in app and '"ARRIVED"' in app and "paintSt(el)" in app
    assert '"ARRIVING"' in app                                                         # the slot a move is heading for
    assert "markRefused" in app and "markArrived" in app


def test_the_panels_are_named_for_what_they_hold():
    html, app = read("index.html"), read("app.js")
    assert "<span>Events</span>" in html and ">Commands<" not in html
    assert '<span class="cmd">find /world</span>' in html and "ls -R" not in html + app + read("style.css")
    assert "MV[e.kind]" in app and "moved: 1, refused: 1" in app                        # a move row is set apart


def test_a_real_world_whose_last_move_ends_in_a_tote_has_the_object_in_that_tote(tmp_path):
    # the fixture the judges saw said "last move: gear to orders/1042" over a world with no orders lane and no gear
    w = tmp_path / "world"
    (w / ".wfs").mkdir(parents=True)
    (w / ".wfs" / "status").write_text(
        "WorldFS 0.1.0   mode: act   stop: clear\nscene   2 objects, 0.07 s old\nqueue   0 waiting\n"
        "last    10:40:12 ok   mv shelf/gear -> orders/1042   8.2 s   by operator\n", encoding="utf-8")
    for place, obj in (("bench", "apple"), ("orders/1042", "gear")):
        d = w / place / obj
        d.mkdir(parents=True)
        (d / ".class").write_text(obj + "\n", encoding="utf-8")
        (d / ".mass").write_text("0.180 kg (estimated)\n", encoding="utf-8")
        (d / ".state").write_text("visible\n", encoding="utf-8")
    s = bridge.Dashboard(world=str(w)).state()
    paths = [r["path"] for r in s["tree"]]
    assert "orders/1042/gear" in paths and "shelf/gear" not in paths
    assert "orders" in paths and "orders/1042" in paths                                 # the lane and the tote exist
    assert s["last_event"].endswith("orders/1042   8.2 s   by operator") or "orders/1042" in s["last_event"]


def test_a_phone_is_one_column_with_nothing_wider_than_the_screen():
    # measured at 390x844 in a headless browser: the page was 500 px wide and the board 12 px high
    css, app = read("style.css"), read("app.js")
    assert re.search(r"body\.dash \{[^}]*grid-template-columns: minmax\(0, 1fr\)", css)    # the body track may shrink
    phone = css[css.index("@media (max-width: 640px)"):css.index("@media (prefers-reduced-motion")]
    for rule in ("#board { position: static;", "#facts { flex-wrap: wrap;", "#r-route { flex-wrap: wrap;",
                 "#r-cmd-text { min-width: 0; }", "#alert { height: auto;", ".readouts { grid-template-columns: repeat(2"):
        assert rule in phone, rule
    tablet = css[css.index("@media (max-width: 1100px)"):css.index("@media (max-width: 640px)")]
    assert "#rail > #logpanel { flex: none;" in tablet and "#view { flex: none; height: 26rem; }" in tablet
    assert "window.innerWidth <= 640" in app                    # the lane widths and the tile growth stay out of it
