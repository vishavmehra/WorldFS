"""The DETECT verb (server side): the pinned grammar, the parser that trusts nothing from the model,
the hosted call, the replay cache, and a golden exchange the C side's tests can pin. No network:
the hosted call goes through the faked transport of test_coproc_hosted_fakes.py."""
import base64
import hashlib
import json
import socket
import threading

import pytest

from test_coproc_hosted_fakes import (CLASSES, ROOT, VLM_KEY, block_network,  # noqa: F401
                                      gem_ok, http_error, hosted, make_cfg, net)
import detect  # noqa: E402
import prompts  # noqa: E402
import server as srv  # noqa: E402
from replay import CacheError  # noqa: E402

JPEG = detect.JPEG_MAGIC + b"\xe0\x00\x10JFIF-fake-frame"
W, H = 640, 480


def item(label="gear", box=(100, 200, 500, 600), conf=0.9, **extra):
    d = {"box_2d": list(box), "label": label, **extra}
    if conf is not None:
        d["conf"] = conf
    return d


def parse(items, w=W, h=H):
    return detect.parse_detections(json.dumps(items), w, h)


# ---- the model's reply: nothing in it is trusted ----------------------------------------------

def test_box_2d_is_ymin_xmin_ymax_xmax_over_1000_and_becomes_pixels():
    (d,) = parse([item("Gear", box=(100, 200, 500, 600), conf=0.9)])
    assert d == {"label": "gear", "conf": 0.9, "box": [128, 48, 384, 240]}   # x0 y0 x1 y1
    assert parse([item(box=(0, 0, 1000, 1000))], 1280, 960)[0]["box"] == [0, 0, 1280, 960]


def test_a_json_fence_around_the_list_is_accepted():
    text = "```json\n" + json.dumps([item()]) + "\n```"
    assert detect.parse_detections(text, W, H) == parse([item()])
    assert detect.parse_detections("```\n[]\n```", W, H) == []


def test_boxes_are_clamped_and_degenerate_ones_dropped():
    assert parse([item(box=(-50, -50, 1200, 1200))])[0]["box"] == [0, 0, 640, 480]
    for box in [(100, 100, 100, 200), (100, 100, 200, 100), (500, 600, 100, 200),   # empty, flipped
                (1000, 1000, 1000, 1000), (1200, 1200, 1300, 1300), (-9, -9, -1, -1)]:
        assert parse([item(box=box)]) == [], box


@pytest.mark.parametrize("box", [[1, 2, 3], [1, 2, 3, 4, 5], "1,2,3,4", None, [1, 2, 3, "4"],
                                 [True, 2, 3, 4], [[1], 2, 3, 4], {"ymin": 1}])
def test_a_box_that_is_not_four_numbers_is_dropped(box):
    assert parse([{"label": "gear", "box_2d": box}]) == []


def test_conf_is_asked_for_and_defaults_when_absent_but_never_out_of_range():
    assert parse([item(conf=None)])[0]["conf"] == detect.DEFAULT_CONF
    for conf in (1.5, -0.1, "0.9", True, [0.5], None):
        assert parse([{"box_2d": [100, 100, 200, 200], "label": "gear", "conf": conf}]) == [], conf


def test_the_sixteen_most_confident_are_kept_most_confident_first():
    items = [item(f"part-{i}", box=(0, 0, 100 + i, 100 + i), conf=i / 40) for i in range(20)]
    dets = parse(items)
    assert [d["label"] for d in dets] == [f"part-{i}" for i in range(19, 3, -1)]
    assert len(dets) == detect.MAX_DETS
    ties = parse([item(f"p-{i}", conf=0.5) for i in range(3)])
    assert [d["label"] for d in ties] == ["p-0", "p-1", "p-2"]          # equal: the model's order


@pytest.mark.parametrize("raw,clean", [
    ("Ball Bearing!", "ball-bearing"), ("../etc/passwd", "etc-passwd"), ("", "unknown"),
    ("!!!", "unknown"), ("Gear 2", "gear-2"), ("Gëar", "g-ar"), ("-x-", "x"),
    ("mv /world/a /world/b", "mv-world-a-world-b"), ("a" * 40, "a" * 32),
    ("ab-" * 20, "ab-" * 10 + "ab")])
def test_labels_are_cut_to_a_z_0_9_and_hyphen(raw, clean):
    (d,) = parse([item(raw)])
    assert d["label"] == clean
    assert detect.LABEL_RE.match(d["label"]) and len(d["label"]) <= 32


@pytest.mark.parametrize("text", [
    "", "gear", "{}", '{"label": "gear"}', "null", "7", '"x"', "[", "[NaN]", '[{"conf": NaN}]',
    "[" * 5000, " " * 20000 + "[]", json.dumps([item(label="x" * 20000)])])
def test_text_that_is_not_a_detection_list_is_a_bad_reply(text):
    with pytest.raises(detect.BadReply):
        detect.parse_detections(text, W, H)


def test_entries_that_are_not_objects_are_skipped_and_only_64_are_read():
    assert parse(["x", 7, None, [1], item()]) == parse([item()])
    many = [item(f"p-{i}", conf=0.1) for i in range(64)] + [item("late", conf=1.0)]
    assert "late" not in [d["label"] for d in parse(many)]


# ---- the grammar ------------------------------------------------------------------------------

@pytest.mark.parametrize("line,expect", [
    ("DETECT 1 640 480 100", ("1", 640, 480, 100)),
    ("DETECT 999999999 4096 4096 1048576", ("999999999", 4096, 4096, 1048576)),
    ("DETECT 0 1 1 1", ("0", 1, 1, 1))])
def test_a_good_request_line(line, expect):
    assert srv.parse_detect(line.split()) == expect


@pytest.mark.parametrize("line", [
    "DETECT", "DETECT 1 640 480", "DETECT 1 640 480 100 7", "DETECT 1000000000 640 480 100",
    "DETECT 1 0 480 100", "DETECT 1 640 0 100", "DETECT 1 4097 480 100", "DETECT 1 640 4097 100",
    "DETECT 1 640 480 0", "DETECT x 640 480 100", "DETECT -1 640 480 100", "DETECT +1 640 480 100",
    "DETECT 1 6.4e2 480 100", "DETECT 1 640 480 1e3", "DETECT 1 640 480 0x10"])
def test_a_bad_request_line(line):
    assert srv.parse_detect(line.split()) is None


def test_fit_enforces_the_whole_grammar_on_whatever_is_about_to_be_sent():
    good = {"label": "gear", "conf": 0.5, "box": [0, 0, 640, 480]}
    bad = [{**good, "label": "Gear"}, {**good, "label": "a b"}, {**good, "label": ""},
           {**good, "label": "x" * 33}, {**good, "conf": 1.01}, {**good, "conf": -0.1},
           {**good, "conf": float("nan")}, {**good, "box": [0, 0, 641, 480]},
           {**good, "box": [5, 0, 5, 480]}, {**good, "box": [0, 0, 640]}, {**good, "box": [0.5, 0, 9, 9]},
           {**good, "box": [True, 0, 9, 9]}, {"label": "gear"}, "x", None]
    assert detect.fit([good] + bad + [good], W, H) == [good, good]
    assert len(detect.fit([good] * 30, W, H)) == 16


def test_format_reply_is_the_pinned_wire_text():
    dets = [{"label": "gear", "conf": 0.9, "box": [128, 48, 384, 240]},
            {"label": "tote", "conf": 0.7, "box": [0, 0, 640, 480]}]
    assert detect.format_reply("42", dets) == (
        "DETS 42 2\nDET 42 0 gear 0.90 128 48 384 240\nDET 42 1 tote 0.70 0 0 640 480")
    assert detect.format_reply("42", []) == "DETS 42 0"


# ---- the replay cache -------------------------------------------------------------------------

def write_detect(tmp_path, ents, **over):
    doc = {"v": 1, "stub": False, "_meta": {"prompt_version": detect.DETECT_VERSION},
           "entries": ents, **over}
    (tmp_path / "detect.json").write_text(json.dumps(doc), encoding="utf-8")


GEAR = {"label": "gear", "conf": 0.9, "box": [128, 48, 384, 240]}


def test_the_cache_answers_by_the_sha256_of_the_jpeg_and_the_announced_size(tmp_path):
    key = hashlib.sha256(JPEG).hexdigest()
    write_detect(tmp_path, {key: {"w": W, "h": H, "dets": [GEAR]}})
    cache = detect.DetectCache(tmp_path)
    assert cache.detect(JPEG, W, H) == [GEAR]
    assert cache.detect(JPEG + b"x", W, H) is None             # another frame
    assert cache.detect(JPEG, W * 2, H * 2) is None            # the same bytes, another size
    write_detect(tmp_path, {key: {"w": W, "h": H, "dets": []}})
    assert detect.DetectCache(tmp_path).detect(JPEG, W, H) == []   # known, and nothing in it


def test_no_cache_file_or_no_folder_means_every_frame_is_unknown(tmp_path):
    assert detect.DetectCache(tmp_path).detect(JPEG, W, H) is None
    assert detect.DetectCache().detect(JPEG, W, H) is None


KEY = "a" * 64


@pytest.mark.parametrize("doc", [
    {"v": 2}, {"stub": "no"}, {"_meta": {"prompt_version": 9}}, {"_meta": None}, {"entries": []},
    {"entries": {"short": {"w": 1, "h": 1, "dets": []}}},
    {"entries": {KEY: {"w": 640, "h": 480}}},
    {"entries": {KEY: {"w": 640, "h": 480, "dets": [], "extra": 1}}},
    {"entries": {KEY: {"w": 0, "h": 480, "dets": []}}},
    {"entries": {KEY: {"w": 640, "h": 480, "dets": [{**GEAR, "box": [0, 0, 641, 10]}]}}},
    {"entries": {KEY: {"w": 640, "h": 480, "dets": [GEAR] * 17}}},
    {"entries": {KEY: {"w": 640, "h": 480, "dets": [{**GEAR, "label": "hand"}]}}}])
def test_a_malformed_cache_file_is_an_error_not_a_silent_miss(tmp_path, doc):
    write_detect(tmp_path, {}, **doc)
    with pytest.raises(CacheError):
        detect.DetectCache(tmp_path)


def test_unreadable_cache_text_is_an_error(tmp_path):
    (tmp_path / "detect.json").write_text("{nope", encoding="utf-8")
    with pytest.raises(CacheError):
        detect.DetectCache(tmp_path)


# ---- the hosted call --------------------------------------------------------------------------

def test_the_hosted_request_is_one_inline_jpeg_and_the_detection_prompt(net):
    net.push(gem_ok(json.dumps([item()])))
    dets = hosted.Hosted(make_cfg(), CLASSES).detect(JPEG, W, H)
    assert dets == [{"label": "gear", "conf": 0.9, "box": [128, 48, 384, 240]}]
    (seen,) = net.seen
    assert seen.url.endswith("/v1beta/models/gemini-test-1:generateContent")
    assert seen.headers["x-goog-api-key"] == VLM_KEY and VLM_KEY not in json.dumps(seen.body)
    parts = seen.body["contents"][0]["parts"]
    assert parts[0]["inlineData"]["mimeType"] == "image/jpeg"
    assert parts[0]["inlineData"]["data"] == base64.b64encode(JPEG).decode()
    assert parts[1]["text"] == prompts.DETECT_USER.format(
        classes="gear, bracket, ball-bearing, vial, tote")
    assert seen.body["systemInstruction"]["parts"][0]["text"] == prompts.DETECT_SYSTEM
    cfg = seen.body["generationConfig"]
    assert cfg["responseMimeType"] == "application/json" and cfg["temperature"] == 0


def test_a_fenced_reply_and_an_empty_list_are_answers(net):
    net.push(gem_ok("```json\n" + json.dumps([item()]) + "\n```"))
    assert len(hosted.Hosted(make_cfg(), CLASSES).detect(JPEG, W, H)) == 1
    net.push(gem_ok("[]"))
    assert hosted.Hosted(make_cfg(), CLASSES).detect(JPEG, W, H) == []


@pytest.mark.parametrize("jpeg,w,h", [(b"\x89PNG....", W, H), (b"", W, H),
                                      (JPEG + b"x" * (1 << 20), W, H), (JPEG, 0, H),
                                      (JPEG, W, 4097)])
def test_a_request_that_is_not_a_jpeg_of_a_sane_size_makes_no_call(net, jpeg, w, h):
    with pytest.raises(hosted.ModelError) as e:
        hosted.Hosted(make_cfg(), CLASSES).detect(jpeg, w, h)
    assert e.value.kind == "invalid" and net.seen == []


def test_no_gemini_key_is_not_configured(net):
    with pytest.raises(hosted.ModelError) as e:
        hosted.Hosted(make_cfg(WFS_VLM_API_KEY=""), CLASSES).detect(JPEG, W, H)
    assert str(e.value) == "gemini not configured" and net.seen == []


def test_a_refusal_a_bad_reply_and_an_http_error_are_model_errors(net):
    for reply, text in [({"promptFeedback": {"blockReason": "SAFETY"}}, "gemini refusal"),
                        (gem_ok("not a list"), "gemini invalid"), (gem_ok('{"a": 1}'), "gemini invalid"),
                        (http_error(500), "gemini http 500")]:
        net.push(reply)
        with pytest.raises(hosted.ModelError) as e:
            hosted.Hosted(make_cfg(), CLASSES).detect(JPEG, W, H)
        assert str(e.value) == text


# ---- through the server -----------------------------------------------------------------------

@pytest.fixture
def serve(tmp_path):
    started = []

    def start(mode="hosted", entries=None, hosted_detect=True):
        if entries is not None:
            write_detect(tmp_path, entries)
        cache = detect.DetectCache(tmp_path)
        answers = detects = None
        if mode == "hosted":
            model = hosted.Hosted(make_cfg(), CLASSES)
            answers = hosted.HostedAnswers(model, srv.Cache(ROOT / "data" / "cache"))
            detects = hosted.HostedDetect(model, cache) if hosted_detect else cache
        else:
            detects = cache
        server = srv.Server(("127.0.0.1", 0), srv.Cache(ROOT / "data" / "cache"), mode, answers,
                            detects)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        started.append((server, thread))
        sock = socket.create_connection(server.server_address, timeout=8)
        return Client(sock)
    yield start
    for server, thread in started:
        server.shutdown()
        server.server_close()
        thread.join(5)


class Client:
    def __init__(self, sock):
        self.sock, self.f = sock, sock.makefile("rb")

    def detect(self, ident=42, w=W, h=H, jpeg=JPEG, lines=1, n=None):
        head = f"DETECT {ident} {w} {h} {len(jpeg) if n is None else n}\n".encode()
        self.sock.sendall(head + jpeg)
        return [self.f.readline().decode() for _ in range(lines)]

    def call(self, text):
        self.sock.sendall(text.encode())
        return self.f.readline().decode()


def test_golden_exchange_hosted(serve, net):
    """The exchange L4's C tests pin: request bytes in, reply bytes out."""
    net.push(gem_ok(json.dumps([
        item("Tote", box=(0, 0, 1000, 1000), conf=0.7),
        item("Gear", box=(100, 200, 500, 600), conf=0.9),
        item("Sticker", box=(300, 300, 300, 400), conf=0.99)])))          # empty box: dropped
    c = serve()
    assert c.detect(lines=3) == ["DETS 42 2\n", "DET 42 0 gear 0.90 128 48 384 240\n",
                                 "DET 42 1 tote 0.70 0 0 640 480\n"]
    assert c.call("PING\n").startswith("PONG hosted rp1=1,rp3=1,rp4=1")


def test_the_announced_frame_size_is_what_the_boxes_scale_to(serve, net):
    net.push(gem_ok(json.dumps([item()])))
    assert serve().detect(w=1280, h=960, lines=2)[1] == "DET 42 0 gear 0.90 256 96 768 480\n"


def test_zero_detections_is_dets_0_not_none(serve, net):
    net.push(gem_ok("[]"))
    assert serve().detect() == ["DETS 42 0\n"]


def test_never_more_than_sixteen_det_lines(serve, net):
    net.push(gem_ok(json.dumps([item(f"p-{i}", conf=i / 100) for i in range(30)])))
    c = serve()
    lines = c.detect(lines=17)
    assert lines[0] == "DETS 42 16\n" and lines[1].startswith("DET 42 0 unknown 0.29 ")
    assert lines[16].startswith("DET 42 15 unknown 0.14 ") and c.call("PING\n").startswith("PONG")


def test_a_failed_hosted_call_answers_from_the_cache_then_none(serve, net, tmp_path, capsys):
    key = hashlib.sha256(JPEG).hexdigest()
    c = serve(entries={key: {"w": W, "h": H, "dets": [GEAR]}})
    net.push(http_error(503))
    assert c.detect(lines=2) == ["DETS 42 1\n", "DET 42 0 gear 0.90 128 48 384 240\n"]
    net.push(TimeoutError())
    assert c.detect(ident=43, jpeg=JPEG + b"other") == ["NONE 43\n"]            # not in the cache
    net.push(gem_ok("garbage"))
    assert c.detect(ident=44, jpeg=JPEG + b"other") == ["NONE 44\n"]
    assert capsys.readouterr().err.splitlines() == [
        "hosted: gemini http 503", "hosted: gemini timeout", "hosted: gemini invalid"]


def test_replay_mode_answers_from_the_cache_and_an_unknown_frame_is_none(serve, tmp_path):
    key = hashlib.sha256(JPEG).hexdigest()
    c = serve("replay", entries={key: {"w": W, "h": H, "dets": [GEAR]}})
    assert c.detect(lines=2) == ["DETS 42 1\n", "DET 42 0 gear 0.90 128 48 384 240\n"]
    assert c.detect(ident=7, jpeg=JPEG + b"?") == ["NONE 7\n"]


def test_replay_mode_with_no_detect_file_says_none(serve):
    assert serve("replay").detect() == ["NONE 42\n"]


def test_a_cache_entry_that_does_not_fit_the_announced_frame_is_trimmed_by_fit(tmp_path):
    cache = detect.DetectCache(tmp_path)
    cache.entries = {hashlib.sha256(JPEG).hexdigest(): {"w": W, "h": H, "dets": [GEAR]}}
    assert cache.detect(JPEG, W, H) == [GEAR]
    assert detect.fit(cache.detect(JPEG, W, H), 100, 100) == []


@pytest.mark.parametrize("line", ["DETECT 1 0 480 10", "DETECT 1 4097 480 10", "DETECT 1 640 480 0",
                                  "DETECT 1000000000 640 480 10", "DETECT 1 640 480", "DETECT"])
def test_a_malformed_detect_line_is_an_err_and_the_connection_stays_open(serve, line):
    c = serve("replay")
    assert c.call(line + "\n") == "ERR malformed request\n"
    assert c.call("PING\n").startswith("PONG replay")


def test_a_payload_over_the_cap_is_refused_before_it_is_read(serve):
    c = serve("replay")
    assert c.call("DETECT 1 640 480 1048577\n") == "ERR payload too large\n"


def test_a_peer_that_goes_away_mid_payload_is_just_dropped(serve):
    c = serve("replay")
    c.sock.sendall(b"DETECT 1 640 480 100\nonly a few bytes")
    c.sock.shutdown(socket.SHUT_WR)
    assert c.f.readline() == b""


def test_the_key_is_never_on_the_wire_or_in_the_log(serve, net, capsys):
    net.push(http_error(401))
    reply = serve().detect()
    err = capsys.readouterr().err
    assert reply == ["NONE 42\n"] and VLM_KEY not in err and err == "hosted: gemini http 401\n"


# ---- start-up ---------------------------------------------------------------------------------

def test_main_gives_the_server_a_detect_source_for_each_mode(tmp_path, monkeypatch, capsys):
    seen = []
    monkeypatch.delenv("WFS_COPROC_MODE", raising=False)

    class FakeServer:
        def __init__(self, addr, cache, mode, answers=None, detects=None):
            seen.append((mode, answers, detects))
            self.server_address = ("127.0.0.1", 1)

        def __enter__(self):
            return self

        def __exit__(self, *_):
            return False

        def serve_forever(self):
            raise KeyboardInterrupt

    monkeypatch.setattr(srv, "Server", FakeServer)
    write_detect(tmp_path, {})
    for name in ("labels.json", "agent.json"):
        (tmp_path / name).write_text((ROOT / "data" / "cache" / name).read_text(encoding="utf-8"),
                                     encoding="utf-8")
    assert srv.main(["--cache-dir", str(tmp_path), "--port", "0"]) == 0
    assert isinstance(seen[0][2], detect.DetectCache) and seen[0][1] is None
    (tmp_path / "detect.json").write_text("{bad", encoding="utf-8")
    assert srv.main(["--cache-dir", str(tmp_path), "--port", "0"]) == 1
    assert "cache error: detect.json" in capsys.readouterr().out


# ---- follow-ups from the first live run: class labels and things that are not objects ---------

def test_the_class_names_in_the_prompt_are_the_table_without_unknown(net):
    net.push(gem_ok("[]"))
    hosted.Hosted(make_cfg(), hosted.load_classes()).detect(JPEG, W, H)
    text = net.seen[0].body["contents"][0]["parts"][1]["text"]
    line = text.splitlines()[0]
    names = hosted.load_classes()
    assert line == "Classes: " + ", ".join(n for n in names if n != "unknown")
    assert "gear" in line and "tote" in line and "unknown" not in line


def test_the_default_class_table_is_the_one_in_data():
    table = hosted.load_classes()
    assert {"gear", "tote", "unknown"} <= set(table) and table["unknown"].fragile
    assert table["gear"].density == 7800 and table["vial"].fragile


def test_labels_outside_the_table_become_unknown_as_label_does(net):
    net.push(gem_ok(json.dumps([
        item("gear", box=(0, 0, 100, 100)), item("blue-bin", box=(0, 100, 100, 200)),
        item("Orange Cylinder", box=(0, 200, 100, 300)), item("ball bearing", box=(0, 300, 100, 400)),
        item("Tote", box=(0, 400, 100, 500)), item("unknown", box=(0, 500, 100, 600)),
        item("../etc/passwd", box=(0, 600, 100, 700)), item("red-ball", box=(0, 700, 100, 800))])))
    table = hosted.load_classes()
    dets = hosted.Hosted(make_cfg(), table).detect(JPEG, W, H)
    assert [d["label"] for d in dets] == ["gear", "unknown", "unknown", "ball-bearing", "tote",
                                          "unknown", "unknown", "unknown"]
    assert all(d["label"] in table for d in dets)      # so the table's fragile flag applies to all
    assert table["unknown"].fragile                      # and an unknown thing is handled gently


@pytest.mark.parametrize("label", [
    "robot-arm", "Robot Arm", "robotic arm", "arm", "hand", "left hand", "Hands", "human-hand",
    "gripper", "gripper-finger", "fingers", "person", "people", "human", "face"])
def test_things_that_are_not_stock_are_dropped(label):
    assert parse([item(label), item("gear")]) == [
        {"label": "gear", "conf": 0.9, "box": [128, 48, 384, 240]}]
    assert detect.fit([{"label": label, "conf": 0.9, "box": [1, 1, 5, 5]}], W, H) == []


def test_a_word_that_only_contains_a_non_object_word_is_kept():
    assert [d["label"] for d in parse([item("harmless"), item("carmine-vial"), item("facet")])] == [
        "harmless", "carmine-vial", "facet"]


def test_a_dropped_non_object_does_not_take_one_of_the_sixteen_places():
    items = [item("hand", conf=1.0)] * 5 + [item(f"p-{i}", conf=0.5) for i in range(16)]
    assert len(parse(items)) == 16 and not any(d["label"] == "hand" for d in parse(items))


def test_the_server_never_sends_an_arm_or_a_hand(serve, net):
    """A mocked reply with robot-arm and hand among a real gear: only the gear is a file."""
    net.push(gem_ok(json.dumps([
        item("robot-arm", box=(0, 0, 1000, 400), conf=0.99),
        item("hand", box=(500, 500, 900, 900), conf=0.98),
        item("Gear", box=(100, 200, 500, 600), conf=0.9)])))
    c = serve()
    assert c.detect(lines=2) == ["DETS 42 1\n", "DET 42 0 gear 0.90 128 48 384 240\n"]
    assert c.call("PING\n").startswith("PONG")


def test_a_reply_of_only_non_objects_is_dets_0(serve, net):
    net.push(gem_ok(json.dumps([item("person"), item("face")])))
    assert serve().detect() == ["DETS 42 0\n"]


def test_a_cached_entry_with_a_hand_is_refused_when_the_file_loads(tmp_path):
    key = hashlib.sha256(JPEG).hexdigest()
    write_detect(tmp_path, {key: {"w": W, "h": H, "dets": [{**GEAR, "label": "person"}]}})
    with pytest.raises(CacheError):
        detect.DetectCache(tmp_path)
