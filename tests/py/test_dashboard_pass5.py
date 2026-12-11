"""Dashboard pass 5 (polish for the 1080p video): one test per item of the fixes list. No browser here: the
rendering itself is measured by the lane's headless-Chrome runs (see the lane report); these pin the code and the
offline stream so a later edit cannot quietly undo an item. Display only, no network."""
import json
import os
import re
import sys

DASH = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..",
                                    "host", "dashboard"))
sys.path.insert(0, DASH)
import bridge                                     # noqa: E402
import dash_offline                                  # noqa: E402


def read(name):
    with open(os.path.join(DASH, name), encoding="utf-8") as f:
        return f.read()


def rule(css, sel):
    m = re.search(re.escape(sel) + r"\s*\{([^}]*)\}", css)
    assert m, sel
    return m.group(1)


def test_item1_the_window_line_is_two_blocks_so_no_unit_sits_alone():
    html, js, css = read("index.html"), read("common.js"), read("style.css")
    assert re.search(r'<p class="win" id="win-all"><span id="win-a"></span><span id="win-b"></span></p>', html)
    assert "display: block" in rule(css, ".win span") and "white-space: nowrap" in rule(css, ".win span")
    # below 1400 px "all" is dropped ("since start, n=..." is the same fact in less room)
    assert "var NARROW_PX = 1400;" in js and 'window.innerWidth < NARROW_PX ? "" : "all "' in js
    assert '"median " + med + " us"' in js            # the unit stays with its number, on a line of its own


def test_item3_the_ribbon_band_holds_the_arm_line_and_the_board_never_moves():
    html, app, css = read("index.html"), read("app.js"), read("style.css")
    assert '<p id="r-armrow" hidden><span class="k">arm</span><span id="r-arm"></span></p>' in html
    assert html.index('id="r-armrow"') < html.index('id="r-metarow"')       # the arm line comes first in the tail
    assert "r.arm = s.arm; r.meta = " in app and 'r.arm = s.arm || "unknown"' in app and "STOP_LONG" in app
    assert 'r.line = s.scene_objects != null ? "scene "' in app and 'r.line = stopEv ? "stop " + stopEv.text' in app
    assert '$("r-cmd").dataset.mode = r.cmd ? "cmd" : "info"' in app          # a state with no command shows a line instead
    assert "min-height: calc(0.75rem + 1.5rem + var(--f3) * 2.8)" in rule(css, "#r-tail")    # the reserved height held
    # the arm line is one line on a board view, and wraps on a phone, where nothing is held still
    assert "white-space: nowrap" in rule(css, "#r-arm")
    assert re.search(r"@media \(max-width: 640px\) \{.*#r-arm \{ white-space: normal", css, re.S)
    assert re.search(r"@media \(max-width: 640px\) \{.*#ribbon \{ grid-template-columns: minmax\(0, 1fr\)", css, re.S)


def test_item4_only_the_stale_word_is_amber_the_process_text_keeps_its_colour():
    app, css = read("app.js"), read("style.css")
    assert "dataset.stale" in app and "dataset.level" in app
    assert 'data-stale="1"' in css and '#alert[data-stale="1"] #stale' in css
    stale = rule(css, '#alert[data-stale="1"]')
    assert "var(--amber)" in stale                                          # the band tint stays
    assert "color:" not in stale.replace("border-top-color", "")             # the process text is not recoloured
    assert "color: var(--warn)" in rule(css, '#alert[data-stale="1"] #stale')
    assert "color: inherit" in rule(css, '#alert[data-level="dead"] #stale, #alert[data-level="warn"] #stale')


def test_item5_the_camera_is_only_there_when_asked_for_and_its_boxes_come_from_the_renders():
    d = bridge.Dashboard(offline=True)
    off, on = d.state(8), d.state(8, cam=True)
    assert off["frame"]["available"] is False and on["frame"]["available"] is True
    assert on["frame"]["source"] == "simulated"                       # the chip says "simulated camera"
    assert all("box" not in r for r in off["tree"])
    boxed = [r for r in on["tree"] if "box" in r]
    assert boxed and all(r["kind"] == "object" for r in boxed)
    for r in boxed:
        x, y, w, h = r["box"]
        assert 0 <= x and 0 <= y and w > 0 and h > 0 and x + w <= 1 and y + h <= 1, r
    # the picture is as old as the scene is: fresh, then 2.4 s old while the offline scene is stale
    assert d.state(2, cam=True)["frame"]["age_s"] == 0.1
    assert d.state(27, cam=True)["frame"]["age_s"] == dash_offline.frame_age_s(27) == 2.4
    # the two frames are real files and of a sensible size, not a stand-in
    files = dash_offline.frame_files()
    assert len(files) == 2 and all(os.path.getsize(f) > 10000 for f in files)
    assert not os.path.exists(os.path.join(DASH, "offline", "make_standin.py"))


def test_item5_boxes_are_labelled_and_the_labels_never_overlap():
    app, css = read("app.js"), read("style.css")
    assert "function placeLabels()" in app and "new ResizeObserver(placeLabels)" in app
    assert app.count("placeLabels();") >= 2                            # after every redraw and on every fit
    assert "color: var(--text)" in rule(css, ".bl") and "background: var(--panel)" in rule(css, ".bl")
    assert "border-style: dashed" in rule(css, "body.stale .box")      # stale: the boxes say so with a shape too
    assert "aspect-ratio: var(--ar" in css and '"--ar"' in app


def test_item6_a_tile_keeps_its_size_when_the_news_word_arrives():
    app, css = read("app.js"), read("style.css")
    assert 'classList.toggle("news"' in app and "display: none" in rule(css, ".tile.news .ms")   # the word takes the mass's place
    assert "var SHARE = 2 / 3;" in app and "Math.ceil(tiles.size * SHARE)" in app    # the size follows the count


def test_item7_a_long_name_is_never_cut_with_an_ellipsis():
    css = read("style.css")
    assert re.search(r"-webkit-line-clamp: 4", rule(css, ".tile .nm, .slot .nm"))
    assert re.search(r"-webkit-line-clamp: 4", rule(css, "#tree .path"))


def test_item8_the_last_move_agrees_with_the_tree_in_every_early_frame():
    for t in (0, 1, 3.5, 6, 11.9, 12, 14.9):
        m = re.search(r"mv (\S+) -> (\S+)", dash_offline._last(t))
        src, dst = m.groups()
        path = dst + "/" + src.rsplit("/", 1)[-1]
        objects = [r["path"] for r in dash_offline._tree(t) if r["kind"] == "object"]
        assert path in objects, (t, path, objects)       # the object LAST MOVE names sits in the lane it went to
    assert "unsorted/vial" in dash_offline._last(0) and "shelf/vial" in [r["path"] for r in dash_offline._tree(0)]


def test_item9_the_strip_gives_way_at_1280_instead_of_running_the_heading_into_the_readouts():
    css = read("style.css")
    m = re.search(r"@media \(max-width: 1500px\) \{\s*body\.strip > \*.*?\n\}", css, re.S)
    assert m, "no narrow strip block"
    block = m.group(0)
    assert "body.strip .readouts > div:last-child" in block and "body.strip #scale" in block   # period and note give way
    assert "grid-template-columns: repeat(3, 4.75rem) 5.5rem" in block                       # "since start" wraps
    assert "overflow: hidden" in block                                                        # clipped in its own column
    assert "body.strip #caption" not in block         # the sentence saying where the numbers were measured stays


def test_item10_a_list_takes_focus_only_while_there_is_something_to_scroll_to():
    html, app = read("index.html"), read("app.js")
    assert 'id="tree"' in html and 'id="log"' in html
    assert not re.search(r'<(?:ul|ol)[^>]*id="(?:tree|log)"[^>]*tabindex', html)
    cue = app[app.index("function cue("):app.index("function fitList(")]
    assert 'setAttribute("tabindex", "0")' in cue and 'removeAttribute("tabindex")' in cue


def test_item11_the_smallest_text_is_18px_from_1900_wide_and_the_1280_floor_stays_14():
    css = read("style.css")
    assert "@media (min-width: 1900px) { :root { --f1: 1.125rem; } body.strip { --f1: 1rem; } }" in css
    assert "clamp(14px, calc(0.5vw + 6.4px), 18px)" in css                       # 14 px at 1280
    root = css[:css.index("html {")]
    assert "--f1: 1rem;" in root                                                 # the base step: 14 px at 1280, 16 at 1600
    # at 18 px the state word goes under its dot ("restarting" is wider than the room beside it) and the readouts widen
    assert re.search(r"@media \(min-width: 1900px\) \{[^@]*#lights li \{ grid-template-areas: \"d n\" \"w w\"", css)
    assert re.search(r"@media \(min-width: 1900px\) \{[^@]*\.readouts \{ grid-template-columns: repeat\(3, 7\.25rem\) 6\.75rem", css)


def test_item12_a_dead_link_counts_the_seconds_even_on_a_page_opened_on_it():
    app = read("app.js")
    assert "var lastUp = 0, downT0 = 0;" in app
    assert "n = (now - (lastUp || downT0 || now)) / 1000" in app             # from the last poll that worked, else the first that failed
    assert "downT0 = downT0 || now" in app and "downT0 = 0" in app
    assert '"no link for " + lost + " s"' in app                              # the plate sub and the note both say it
    assert app.count('"no link for "') == 2
    assert "link lost" not in app
    # a bridge that has never heard from /world reports no count; the page counts for it
    d = bridge.Dashboard(offline=False)
    s = d.state()
    assert s["connected"] is False and s["lost_s"] is None
    assert json.loads(json.dumps(s))["lost_s"] is None
