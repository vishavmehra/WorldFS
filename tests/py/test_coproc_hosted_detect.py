"""The DETECT verb (server side): the pinned grammar, the parser that trusts nothing from the model,
the hosted call, the replay cache, and a golden exchange the C side's tests can pin. No network:
the hosted call goes through the stubbed transport of test_coproc_hosted_stubs.py."""
import base64
import hashlib
import json
import re
import shutil
import socket
import threading
from pathlib import Path

import pytest

from test_coproc_hosted_stubs import (CLASSES, ROOT, VLM_KEY, block_network,  # noqa: F401
                                      gem_ok, http_error, hosted, make_cfg, net)
import detect  # noqa: E402
import prompts  # noqa: E402
import server as srv  # noqa: E402
from replay import CacheError  # noqa: E402

FRAMES = ROOT / "data" / "camera" / "eval"                  # the 20 frames L19 evaluated
RECORDING = ROOT / "host" / "coproc" / "recordings"         # the model's answers to them
JPEG = detect.JPEG_MAGIC + b"\xe0\x00\x10JFIF-stub-frame"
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
    assert parts[1]["text"] == prompts.DETECT_USER.format(classes=hosted.class_lines(CLASSES))
    assert "- gear: flat round medium grey metal disc" in parts[1]["text"]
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
def test_a_malformed_detect_line_is_an_err_and_the_connection_closes(serve, line):
    c = serve("replay")
    assert c.call(line + "\n") == "ERR malformed request\n"
    assert c.f.readline() == b""                    # SEC-70: its payload cannot be skipped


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

    class StubServer:
        def __init__(self, addr, cache, mode, answers=None, detects=None):
            seen.append((mode, answers, detects))
            self.server_address = ("127.0.0.1", 1)

        def __enter__(self):
            return self

        def __exit__(self, *_):
            return False

        def serve_forever(self):
            raise KeyboardInterrupt

    monkeypatch.setattr(srv, "Server", StubServer)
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

def sent_classes(net):
    """{name: look or None} from the "- name: look" lines of the user turn that went out."""
    text = net.seen[0].body["contents"][0]["parts"][1]["text"]
    head, _, rest = text.partition("\n")
    assert head == "Classes (name: description):"
    lines = rest.split("\n\n")[0].split("\n")
    assert all(ln.startswith("- ") for ln in lines)
    return {n: look or None for n, _, look in (ln[2:].partition(": ") for ln in lines)}


def test_the_allowed_labels_in_the_prompt_are_the_table_without_unknown_each_with_a_look(net):
    net.push(gem_ok("[]"))
    table = hosted.load_classes()
    hosted.Hosted(make_cfg(), table).detect(JPEG, W, H)
    sent = sent_classes(net)
    assert list(sent) == [n for n in table if n != "unknown"]         # table order, no unknown
    assert {"gear", "tote", "solvent", "oil-bottle", "ball-bearing"} <= set(sent)
    assert all(sent.values())                                          # no class without a look


def test_every_class_of_the_table_has_a_look_and_every_look_a_class():
    table = hosted.load_classes()
    assert set(prompts.DETECT_LOOKS) == {n for n in table if n != "unknown"}
    for name, look in prompts.DETECT_LOOKS.items():
        assert look.isascii() and look.isprintable() and 3 <= len(look) <= 90, name
        assert not set("{}\n") & set(look) and look == look.strip(), name


def test_the_looks_in_the_document_are_the_ones_the_code_sends():
    text = (ROOT / "docs" / "prompts.md").read_text(encoding="utf-8")
    sec = text[text.index("## 1.4.1 RP-5"):text.index("## 1.5 Runtime prompt rules")]
    rows = re.findall(r"^\| `([a-z0-9-]+)` \| (.+?) \|$", sec, re.M)
    assert dict(rows) == prompts.DETECT_LOOKS and len(rows) == len(prompts.DETECT_LOOKS)


def test_the_looks_tell_the_confused_classes_apart():
    """L19's eval: 12 of 16 gears came back as ball-bearing and 7 of 9 solvent bottles as
    oil-bottle, with the names alone. Each pair now differs in shape or colour in the text."""
    looks = prompts.DETECT_LOOKS
    assert "disc" in looks["gear"] and "wider than it is tall" in looks["gear"]
    assert "ball" in looks["ball-bearing"] and "disc" not in looks["ball-bearing"]
    assert "medium grey" in looks["gear"] and "dark grey" in looks["ball-bearing"]
    assert "orange" in looks["solvent"] and "yellow" not in looks["solvent"]
    assert "yellow" in looks["oil-bottle"] and "orange" not in looks["oil-bottle"]
    assert len(set(looks.values())) == len(looks)


def test_a_class_without_a_look_is_listed_by_name_only(net):
    net.push(gem_ok("[]"))
    table = {**CLASSES, "widget": hosted.ClassRow(1000, 0.5, False)}
    hosted.Hosted(make_cfg(), table).detect(JPEG, W, H)
    sent = sent_classes(net)
    assert sent["widget"] is None and sent["gear"] and "unknown" not in sent


def test_the_system_prompt_names_the_one_way_to_answer(net):
    s = prompts.DETECT_SYSTEM
    assert "written exactly as listed" in s and '"unknown"' in s and "Never invent a class" in s
    assert prompts.DETECT_VERSION == 2 and detect.DETECT_VERSION == 2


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
    by_x = {d["box"][0]: d for d in dets}              # x0 says which reply entry it was
    assert [by_x[x]["label"] for x in range(0, 512, 64)] == [
        "gear", "unknown", "unknown", "ball-bearing", "tote", "unknown", "unknown", "unknown"]
    assert all(d["label"] in table for d in dets)      # so the table's fragile flag applies to all
    assert table["unknown"].fragile                      # and an unknown thing is handled gently


def test_a_label_the_table_does_not_know_keeps_little_confidence_and_sorts_last(net):
    """Anything that is "unknown" on the wire, whether the model said it outright or the table
    remapped its label, is at most UNKNOWN_CONF, so the QNX side (which applies a label from conf
    0.5) does not name an object after a guess. A class the model did pick keeps its conf, and so
    does an unknown it was already unsure of."""
    net.push(gem_ok(json.dumps([
        item("blue-bin", box=(0, 0, 100, 100), conf=0.95), item("gear", box=(0, 100, 100, 200), conf=0.8),
        item("unknown", box=(0, 200, 100, 300), conf=0.6), item("red-ball", box=(0, 300, 100, 400),
                                                                 conf=0.2)])))
    dets = hosted.Hosted(make_cfg(), hosted.load_classes()).detect(JPEG, W, H)
    assert [(d["label"], d["conf"]) for d in dets] == [
        ("gear", 0.8), ("unknown", detect.UNKNOWN_CONF), ("unknown", detect.UNKNOWN_CONF),
        ("unknown", 0.2)]
    cfg = (ROOT / "qnx" / "common" / "config.h").read_text(encoding="utf-8")
    floor = float(re.search(r"^#define\s+WFS_LABEL_CONF_MIN\s+([0-9.]+)", cfg, re.M).group(1))
    assert detect.UNKNOWN_CONF < floor              # the QNX side would not apply such a label


def test_a_model_that_says_unknown_at_0_8_is_capped_on_the_wire(serve, net):
    """L19's live eval: the model answered the literal label "unknown" at 0.8 for the ball-bearing
    on 3 of 4 desk frames, and a remap-only cap let that through."""
    net.push(gem_ok(json.dumps([item("unknown", conf=0.8), item("gear", box=(0, 600, 100, 700), conf=0.8)])))
    lines = serve().detect(lines=3)
    assert lines[0] == "DETS 42 2\n"
    assert lines[1].startswith("DET 42 0 gear 0.80 ")
    assert lines[2].startswith("DET 42 1 unknown 0.30 ")


def test_fit_caps_unknown_on_a_copy_whatever_the_source_and_never_edits_the_entry():
    unsure = {"label": "unknown", "conf": 0.8, "box": [1, 2, 30, 40]}
    sure = {"label": "gear", "conf": 0.9, "box": [1, 2, 30, 40]}
    low = {"label": "unknown", "conf": 0.1, "box": [1, 2, 30, 40]}
    entry = [unsure, sure, low]
    out = detect.fit(entry, 100, 100)
    assert [(d["label"], d["conf"]) for d in out] == [
        ("unknown", detect.UNKNOWN_CONF), ("gear", 0.9), ("unknown", 0.1)]
    assert unsure["conf"] == 0.8 and out[1] is sure and out[2] is low    # the entry is not edited


def test_a_cached_unknown_at_0_8_is_capped_when_replay_answers(serve, tmp_path):
    key = hashlib.sha256(JPEG).hexdigest()
    entries = {key: {"w": W, "h": H, "dets": [{**GEAR, "label": "unknown", "conf": 0.8}]}}
    lines = serve("replay", entries=entries).detect(lines=2)
    assert lines[1].startswith("DET 42 0 unknown 0.30 ")
    stored = json.loads((tmp_path / "detect.json").read_text(encoding="utf-8"))
    assert stored["entries"][key]["dets"][0]["conf"] == 0.8             # the file keeps what was said


@pytest.mark.skipif(not (RECORDING / "detect.json").is_file(), reason="no recording")
def test_the_recording_keeps_its_unknown_at_0_8_but_nothing_leaves_above_the_cap():
    doc = json.loads((RECORDING / "detect.json").read_text(encoding="utf-8"))
    sent = [d for e in doc["entries"].values() for d in detect.fit(e["dets"], e["w"], e["h"])]
    recorded = [d for e in doc["entries"].values() for d in e["dets"] if d["label"] == "unknown"]
    assert recorded and any(d["conf"] > detect.UNKNOWN_CONF for d in recorded)    # as the model said
    assert all(d["conf"] <= detect.UNKNOWN_CONF for d in sent if d["label"] == "unknown")


def test_detect_dir_help_names_the_recordings_folder_not_the_old_eval_folder(capsys):
    with pytest.raises(SystemExit):
        srv.main(["--help"])
    out = " ".join(capsys.readouterr().out.split())
    assert "host/coproc/recordings" in out and "data/camera/eval" not in out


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
    """A stubbed reply with robot-arm and hand among a real gear: only the gear is a file."""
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


# ---- replaying the recording: 20 rendered frames in data/camera/eval, answers in recordings/ ---

needs_eval = pytest.mark.skipif(
    not ((RECORDING / "detect.json").is_file() and any(FRAMES.glob("frame_*.jpg"))),
    reason="no recording or no frames in this checkout")


def eval_folder():
    """The recording's folder and its parsed detect.json. Replay reads it whatever prompt version
    it was recorded with (docs/prompts.md R-7), so a v1 recording is replayed as it is."""
    return RECORDING, json.loads((RECORDING / "detect.json").read_text(encoding="utf-8"))


@needs_eval
def test_a_folder_of_recorded_answers_replays_offline_by_the_sha256_of_each_frame(monkeypatch):
    def refuse(*_a, **_k):
        raise AssertionError("replay must not build a hosted client or make a call")
    monkeypatch.setattr(hosted, "Hosted", refuse)
    monkeypatch.setattr(hosted, "post_json", refuse)         # and block_network is on for urllib
    folder, doc = eval_folder()
    frames = sorted(FRAMES.glob("frame_*.jpg"))
    entries = doc["entries"]
    assert len(frames) == len(entries) == 20
    cache = detect.DetectCache(folder)
    classes = hosted.load_classes()
    server = srv.Server(("127.0.0.1", 0), srv.Cache(ROOT / "data" / "cache"), "replay", None, cache)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        c = Client(socket.create_connection(server.server_address, timeout=8))
        for ident, path in enumerate(frames, 1):
            jpeg = path.read_bytes()
            e = entries[hashlib.sha256(jpeg).hexdigest()]      # every frame was recorded
            assert cache.detect(jpeg, e["w"], e["h"]) == e["dets"]
            assert cache.detect(jpeg, e["w"] + 1, e["h"]) is None    # another size: not this answer
            assert all(d["label"] in classes for d in e["dets"]), path.name
            want = detect.format_reply(ident, detect.fit(e["dets"], e["w"], e["h"])).split("\n")
            got = c.detect(ident=ident, w=e["w"], h=e["h"], jpeg=jpeg, lines=len(want))
            assert [ln.rstrip("\n") for ln in got] == want, path.name
        assert c.detect(ident=99, jpeg=JPEG + b"never recorded") == ["NONE 99\n"]
        assert c.call("PING\n").startswith("PONG replay")
    finally:
        server.shutdown()
        server.server_close()
        thread.join(5)


@needs_eval
def test_the_eval_answers_hold_no_arm_and_no_hand():
    doc = json.loads((RECORDING / "detect.json").read_text(encoding="utf-8"))
    labels = {d["label"] for e in doc["entries"].values() for d in e["dets"]}
    assert labels and not any(detect.is_non_object(lb) for lb in labels)


def test_detect_dir_names_the_folder_whose_detect_json_answers(tmp_path, monkeypatch, capsys):
    seen = []
    monkeypatch.delenv("WFS_COPROC_MODE", raising=False)

    class StubServer:
        def __init__(self, addr, cache, mode, answers=None, detects=None):
            seen.append(detects)
            self.server_address = ("127.0.0.1", 1)

        def __enter__(self):
            return self

        def __exit__(self, *_):
            return False

        def serve_forever(self):
            raise KeyboardInterrupt

    monkeypatch.setattr(srv, "Server", StubServer)
    cache_dir, other = tmp_path / "cache", tmp_path / "other"
    cache_dir.mkdir()
    other.mkdir()
    for name in ("labels.json", "agent.json"):
        (cache_dir / name).write_text((ROOT / "data" / "cache" / name).read_text(encoding="utf-8"),
                                      encoding="utf-8")
    key = hashlib.sha256(JPEG).hexdigest()
    write_detect(other, {key: {"w": W, "h": H, "dets": [GEAR]}})
    assert srv.main(["--cache-dir", str(cache_dir), "--port", "0"]) == 0
    assert seen[0].entries == {}                          # no detect.json beside the others
    assert srv.main(["--cache-dir", str(cache_dir), "--detect-dir", str(other), "--port", "0"]) == 0
    assert seen[1].detect(JPEG, W, H) == [GEAR]
    (other / "detect.json").write_text("{bad", encoding="utf-8")
    assert srv.main(["--cache-dir", str(cache_dir), "--detect-dir", str(other), "--port", "0"]) == 1
    assert "cache error: detect.json" in capsys.readouterr().out


def test_a_recording_made_with_an_older_prompt_replays_and_says_so_once_on_stderr(
        tmp_path, serve, capsys):
    """Replay is a lookup of recorded answers: a v1 detect.json (made before the looks were added to
    the prompt) gives the same objects through the v2 code, and the only difference is one stderr
    line. docs/prompts.md R-7."""
    key = hashlib.sha256(JPEG).hexdigest()
    ents = {key: {"w": W, "h": H, "dets": [GEAR]}}
    write_detect(tmp_path, ents, _meta={"prompt_version": 1})
    assert detect.DetectCache(tmp_path).detect(JPEG, W, H) == [GEAR]
    assert capsys.readouterr().err == (
        f"replay: recording made with prompt v1, current prompts v{detect.DETECT_VERSION}\n")
    old = serve("replay").detect(lines=2)
    assert capsys.readouterr().err.count("replay: recording made with prompt v1") == 1
    assert old == ["DETS 42 1\n", "DET 42 0 gear 0.90 128 48 384 240\n"]
    write_detect(tmp_path, ents)                              # the same answers, current version
    new = serve("replay").detect(lines=2)
    assert capsys.readouterr().err == ""
    assert old == new


@pytest.mark.parametrize("version", [99, detect.DETECT_VERSION + 1])
def test_a_recording_from_a_newer_prompt_is_refused_with_a_clear_message(tmp_path, version,
                                                                         monkeypatch, capsys):
    write_detect(tmp_path, {}, _meta={"prompt_version": version})
    want = (rf"detect\.json: recorded with prompt v{version}, which is newer than this code's "
            rf"v{detect.DETECT_VERSION}")
    with pytest.raises(CacheError, match=want):
        detect.DetectCache(tmp_path)
    monkeypatch.delenv("WFS_COPROC_MODE", raising=False)
    cache_dir = ROOT / "data" / "cache"
    assert srv.main(["--cache-dir", str(cache_dir), "--detect-dir", str(tmp_path),
                     "--port", "0"]) == 1
    assert f"cache error: detect.json: recorded with prompt v{version}" in capsys.readouterr().out


@pytest.mark.parametrize("version", [0, -1, "1", True, 1.0, 1.5, None, [1]])
def test_a_prompt_version_that_is_not_a_whole_number_from_1_is_refused(tmp_path, version):
    write_detect(tmp_path, {}, _meta={"prompt_version": version})
    with pytest.raises(CacheError, match='"prompt_version" must be a whole number from 1'):
        detect.DetectCache(tmp_path)


def test_check_recording_version_is_silent_when_equal_and_one_line_when_older(capsys):
    from replay import check_recording_version
    check_recording_version("x.json", 2, 2)
    assert capsys.readouterr().err == ""
    check_recording_version("x.json", 1, 3)
    assert capsys.readouterr().err == "replay: recording made with prompt v1, current prompts v3\n"
    with pytest.raises(CacheError, match="newer"):
        check_recording_version("x.json", 4, 3)
