"""record.py: manifests, the recording loop, the cache writer and the command-line guards. The model
is a stub and the cache goes to a temp folder: nothing here calls a provider or touches data/cache."""
import datetime
import hashlib
import json

import pytest

from test_coproc_hosted_stubs import (LLM_KEY, PNG, ROOT, VLM_KEY, block_network,  # noqa: F401
                                      env, hosted, make_env)
import record as rec  # noqa: E402
from replay import Cache, CacheError, normalize_sentence  # noqa: E402
import detect  # noqa: E402

LABEL = {"label": "gear", "conf": 0.91, "fragile": False, "mass_kg": 0.31}
CMDS = {"cmds": ["mv /world/shelf/upper/gear /world/orders/1043/"]}
DET = {"label": "gear", "conf": 0.9, "box": [128, 48, 384, 240]}
JPEG = b"\xff\xd8\xff\xe0" + b"frame"
COLORS = ["grey", "pink", "silver"]          # silver is not one of the 11 colour words


class StubModel:
    def __init__(self, fail=()):
        self.calls, self.fail = [], set(fail)

    def label(self, png, shape, color, sizes):
        self.calls.append(("label", png, shape, color, tuple(sizes)))
        if "label" in self.fail:
            raise hosted.ModelError("gemini", "http", 500)
        return dict(LABEL)

    def detect(self, jpeg, w, h):
        self.calls.append(("detect", jpeg, w, h))
        if "detect" in self.fail:
            raise hosted.ModelError("gemini", "invalid")
        return [dict(DET)] if jpeg.endswith(b"\x00") else []

    def ask(self, sentence, user, groups, listing):
        self.calls.append(("ask", sentence, user, groups, listing))
        if sentence in self.fail:
            raise hosted.ModelError("anthropic", "timeout")
        return {"cmds": list(CMDS["cmds"])}


def scene(tmp_path, objects=2, asks=("Pack  order 1043", "list the shelf"), name="scene.json",
          **over):
    """A manifest in tmp_path with `objects` crops (distinct bytes) and the given asks."""
    objs = []
    for i in range(objects):
        (tmp_path / f"c{i}.png").write_bytes(PNG + bytes([i]))
        objs.append({"png": f"c{i}.png", "class": "cylinder", "size": [0.06, 0.06, 0.02],
                     "color": COLORS[i % len(COLORS)]})
    doc = {"v": 1, "listing": "/world/shelf/upper/gear/", "objects": objs,
           "asks": [{"sentence": s} for s in asks]}
    doc.update(over)
    path = tmp_path / name
    path.write_text(json.dumps(doc), encoding="utf-8")
    return path


# ---- manifests -------------------------------------------------------------------------------

def test_manifest_gives_objects_and_asks_with_the_listing(tmp_path):
    (tmp_path / "list.txt").write_text("/world/orders/1043/\n", encoding="utf-8")
    path = scene(tmp_path, listing_file="list.txt")          # the file wins over "listing"
    objects, asks = rec.load_manifests(path)
    assert [o["color"] for o in objects] == ["grey", "pink"]
    assert objects[0]["png"] == tmp_path / "c0.png" and objects[0]["size"] == ["0.06", "0.06", "0.02"]
    assert asks[0] == {"sentence": "Pack  order 1043", "user": "alex", "groups": "mover",
                       "listing": "/world/orders/1043/\n"}


def test_manifest_folder_is_read_in_name_order(tmp_path):
    scene(tmp_path, objects=0, asks=("second",), name="b.json")
    scene(tmp_path, objects=0, asks=("first",), name="a.json")
    _, asks = rec.load_manifests(tmp_path)
    assert [a["sentence"] for a in asks] == ["first", "second"]


def test_an_ask_can_name_its_own_user_groups_and_listing(tmp_path):
    path = scene(tmp_path, objects=0, asks=[], listing="shared")
    doc = json.loads(path.read_text())
    doc["asks"] = [{"sentence": "x", "user": "sam", "groups": "viewer,mover", "listing": "mine"}]
    path.write_text(json.dumps(doc), encoding="utf-8")
    (_, (ask,)) = rec.load_manifests(path)
    assert (ask["user"], ask["groups"], ask["listing"]) == ("sam", "viewer,mover", "mine")


@pytest.mark.parametrize("change", [
    {"v": 2},
    {"objects": [{"png": "c0.png", "class": "cube", "size": [1, 1, 1], "color": "grey"}]},
    {"objects": [{"png": "c0.png", "class": "box", "size": [1, 1], "color": "grey"}]},
    {"objects": ["c0.png"]},
    {"asks": [{"sentence": "x", "user": "Alex"}]},
    {"asks": [{"sentence": 7}]},
    {"asks": ["x"]},
    {"listing_file": "missing.txt"},
    {"listing": 5},
])
def test_a_bad_manifest_is_refused(tmp_path, change):
    path = scene(tmp_path, objects=1)
    doc = json.loads(path.read_text())
    doc.update(change)
    path.write_text(json.dumps(doc), encoding="utf-8")
    with pytest.raises(rec.ManifestError):
        rec.load_manifests(path)


def test_not_json_and_empty_folder_are_refused(tmp_path):
    bad = tmp_path / "bad.json"
    bad.write_text("{nope", encoding="utf-8")
    with pytest.raises(rec.ManifestError):
        rec.load_manifests(bad)
    empty = tmp_path / "empty"
    empty.mkdir()
    with pytest.raises(rec.ManifestError):
        rec.load_manifests(empty)


def test_the_walkthrough_manifest_asks_what_the_stub_cache_answers():
    objects, asks = rec.load_manifests(ROOT / "host" / "coproc" / "record_warehouse.json")
    assert objects == [] and len(asks) >= 1 and asks[0]["listing"].strip()
    stub = Cache(ROOT / "data" / "cache").agent
    assert {normalize_sentence(a["sentence"]) for a in asks} <= set(stub)


# ---- the recording loop ----------------------------------------------------------------------

def test_record_keys_labels_by_crop_hash_and_by_class_and_colour(tmp_path):
    objects, asks = rec.load_manifests(scene(tmp_path, objects=3))
    model = StubModel()
    labels, agent, bad_labels, bad_asks = rec.record(model, objects, asks)
    crop0 = hashlib.sha256(PNG + bytes([0])).hexdigest()
    assert crop0 in labels and "cylinder grey" in labels and "cylinder pink" in labels
    assert "cylinder silver" not in labels and len(labels) == 5       # 3 hashes + 2 colour keys
    assert list(agent) == ["pack order 1043", "list the shelf"]      # lower-cased, one space
    assert (bad_labels, bad_asks) == (0, 0)
    assert model.calls[0] == ("label", PNG + bytes([0]), "cylinder", "grey",
                              ("0.06", "0.06", "0.02"))
    assert model.calls[3][:4] == ("ask", "Pack  order 1043", "alex", "mover")


def test_record_the_first_answer_for_a_class_and_colour_wins(tmp_path):
    objects, _ = rec.load_manifests(scene(tmp_path, objects=2))
    objects[1]["color"] = "grey"
    answers = iter([dict(LABEL), {**LABEL, "label": "bracket"}])
    model = StubModel()
    model.label = lambda *a: next(answers)
    notes = []
    labels, _, _, _ = rec.record(model, objects, [], log=notes.append)
    assert labels["cylinder grey"]["label"] == "gear"
    assert any("two different answers" in n for n in notes)


def test_record_counts_failures_and_logs_one_line_each(tmp_path, capsys):
    objects, asks = rec.load_manifests(scene(tmp_path))
    (tmp_path / "c1.png").unlink()                      # a missing crop
    notes = []
    labels, agent, bad_labels, bad_asks = rec.record(StubModel(fail={"list the shelf"}),
                                                     objects, asks, log=notes.append)
    assert (bad_labels, bad_asks) == (1, 1)
    assert notes == ["skipped: crop file missing: c1.png"]
    assert capsys.readouterr().err.splitlines() == ["hosted: anthropic timeout"]
    assert len(labels) == 2 and list(agent) == ["pack order 1043"]


def test_record_limit_takes_the_first_n_of_each_kind(tmp_path):
    objects, asks = rec.load_manifests(scene(tmp_path))
    model = StubModel()
    labels, agent, _, _ = rec.record(model, objects, asks, limit=1)
    assert len(model.calls) == 2 and list(agent) == ["pack order 1043"]


def frames(tmp_path, n=2):
    """`n` JPEG files in tmp_path (the first answers with one detection, the rest with none) and
    the manifest entries for them."""
    out = []
    for i in range(n):
        (tmp_path / f"f{i}.jpg").write_bytes(JPEG + bytes([i]))
        out.append({"jpg": f"f{i}.jpg", "w": 640, "h": 480})
    return out


# ---- the cache writer ------------------------------------------------------------------------

def docs(**over):
    entries = over.pop("entries", {"cylinder grey": LABEL})
    return {"labels.json": rec.build_doc("labels.json", entries, "gemini: m", "cmd", "2026-12-09"),
            **over}


def test_write_cache_output_loads_through_the_replay_reader(tmp_path):
    agent = rec.build_doc("agent.json", {"pack order 1043": CMDS}, "anthropic: m", "cmd",
                          "2026-12-09")
    rec.write_cache(tmp_path / "out", docs(**{"agent.json": agent}), [VLM_KEY])
    cache = Cache(tmp_path / "out")
    assert cache.labels["cylinder grey"] == LABEL and cache.agent["pack order 1043"] == CMDS
    doc = json.loads((tmp_path / "out" / "labels.json").read_text())
    assert doc["stub"] is False and doc["_meta"]["model"] == "gemini: m"
    assert not list((tmp_path / "out").glob("*.part"))


def test_write_cache_with_one_kind_leaves_the_other_file_alone(tmp_path):
    rec.write_cache(tmp_path, docs(), [])
    before = (tmp_path / "labels.json").read_text()
    agent = rec.build_doc("agent.json", {"x": CMDS}, "anthropic: m", "cmd", "2026-12-09")
    rec.write_cache(tmp_path, {"agent.json": agent}, [])
    assert (tmp_path / "labels.json").read_text() == before
    assert Cache(tmp_path).agent["x"] == CMDS


def test_write_cache_refuses_text_that_holds_a_key_and_writes_nothing(tmp_path):
    poisoned = docs()
    poisoned["labels.json"]["_meta"]["note"] = f"oops {VLM_KEY}"
    with pytest.raises(CacheError, match="key would have been written"):
        rec.write_cache(tmp_path / "out", poisoned, [VLM_KEY, LLM_KEY])
    assert not (tmp_path / "out" / "labels.json").exists()


def test_write_cache_keeps_the_old_files_when_replay_would_refuse_the_new_ones(tmp_path):
    rec.write_cache(tmp_path, docs(), [])
    before = (tmp_path / "labels.json").read_text()
    good = rec.build_doc("agent.json", {"x": CMDS}, "m", "cmd", "2026-12-09")
    bad = docs(entries={"a": {"label": "g"}})["labels.json"]          # no conf, fragile or mass
    with pytest.raises(CacheError):
        rec.write_cache(tmp_path, {"labels.json": bad, "agent.json": good}, [])
    assert (tmp_path / "labels.json").read_text() == before
    assert not (tmp_path / "agent.json").exists() and not list(tmp_path.glob("*.part"))


# ---- main ------------------------------------------------------------------------------------

@pytest.fixture
def go(env, monkeypatch, tmp_path, capsys):
    """Runs record.main with a stub model, a private environment and a fixed commit."""
    monkeypatch.setattr(rec, "ROOT", tmp_path / "no-repo")
    monkeypatch.setattr(rec, "_commit", lambda: "abc1234")
    env.update(make_env(WFS_CACHE_WRITE="1", WFS_CACHE_DIR=str(tmp_path / "default-cache")))
    model = StubModel()

    def run(*argv, fail=(), keep_model=True):
        model.fail = set(fail)
        code = rec.main([str(a) for a in argv], make_model=(lambda cfg: model) if keep_model else None)
        return code, capsys.readouterr().out
    run.model, run.env = model, env
    return run


def test_main_refuses_unless_cache_write_is_set(go, tmp_path):
    go.env.pop("WFS_CACHE_WRITE")
    code, out = go("--scenes", scene(tmp_path), "--out-dir", tmp_path / "o")
    assert code == 2 and "WFS_CACHE_WRITE=1" in out and go.model.calls == []
    go.env["WFS_CACHE_WRITE"] = "yes"
    assert go("--scenes", scene(tmp_path))[0] == 2 and go.model.calls == []


def test_main_never_runs_a_real_model_inside_pytest(go, tmp_path):
    go.env["PYTEST_CURRENT_TEST"] = "x"
    code, out = go("--scenes", scene(tmp_path), keep_model=False)
    assert code == 2 and "never runs inside a test" in out


def test_main_refuses_a_bad_limit(go, tmp_path):
    code, out = go("--scenes", scene(tmp_path), "--limit", "0")
    assert code == 2 and "--limit must be 1 or more" in out and go.model.calls == []


def test_main_limit_is_a_trial_that_writes_nothing(go, tmp_path):
    code, out = go("--scenes", scene(tmp_path), "--limit", "1")
    assert code == 0 and "trial run" in out and len(go.model.calls) == 2
    assert not (tmp_path / "default-cache").exists()


def test_main_full_run_writes_both_files_with_provenance(go, tmp_path):
    out_dir = tmp_path / "out"
    code, out = go("--scenes", scene(tmp_path), "--out-dir", out_dir)
    assert code == 0 and "wrote agent.json, labels.json in out" in out
    assert "gemini: key: loaded from environment" in out
    labels = json.loads((out_dir / "labels.json").read_text())
    meta = labels["_meta"]
    assert labels["stub"] is False and meta["kind"] == "label-cache"
    assert meta["model"] == "gemini: gemini-test-1" and meta["commit"] == "abc1234"
    assert meta["created"] == datetime.date.today().isoformat()
    assert meta["command"] == "record.py --scenes scene.json"
    agent = json.loads((out_dir / "agent.json").read_text())
    assert agent["_meta"]["model"] == "anthropic: claude-opus-5-5"
    cache = Cache(out_dir)
    assert cache.agent["pack order 1043"] == CMDS and "cylinder grey" in cache.labels
    text = (out_dir / "labels.json").read_text() + (out_dir / "agent.json").read_text()
    assert VLM_KEY not in text + out and LLM_KEY not in text + out
    assert not (tmp_path / "default-cache").exists()


def test_main_a_kind_with_a_failed_call_is_not_written_and_exits_1(go, tmp_path):
    out_dir = tmp_path / "out"
    code, out = go("--scenes", scene(tmp_path), "--out-dir", out_dir, fail={"list the shelf"})
    assert code == 1 and "not written: agent.json: 1 call(s) gave no answer" in out
    assert (out_dir / "labels.json").is_file() and not (out_dir / "agent.json").exists()


def test_main_refuses_when_a_needed_provider_has_no_key(go, tmp_path):
    go.env.pop("WFS_LLM_API_KEY")
    code, out = go("--scenes", scene(tmp_path), "--out-dir", tmp_path / "o")
    assert code == 2 and "refused: anthropic: no Claude credential" in out
    assert go.model.calls == []
    only_objects = scene(tmp_path, asks=(), name="objects.json")
    assert go("--scenes", only_objects, "--out-dir", tmp_path / "o")[0] == 0


def test_main_refuses_a_bad_manifest(go, tmp_path):
    bad = tmp_path / "bad.json"
    bad.write_text("[]", encoding="utf-8")
    code, out = go("--scenes", bad)
    assert code == 2 and out.splitlines()[-1].startswith("refused: bad.json")


# ---- frames (DETECT) -------------------------------------------------------------------------

def test_load_frames_reads_each_jpeg_with_its_size(tmp_path):
    path = scene(tmp_path, frames=frames(tmp_path))
    got = rec.load_frames(path)
    assert [(f["jpg"].name, f["w"], f["h"]) for f in got] == [("f0.jpg", 640, 480),
                                                               ("f1.jpg", 640, 480)]
    assert rec.load_frames(scene(tmp_path, name="none.json")) == []


@pytest.mark.parametrize("frame", [
    {"jpg": "f0.jpg"}, {"jpg": "f0.jpg", "w": 640}, {"jpg": "f0.jpg", "w": 0, "h": 480},
    {"jpg": "f0.jpg", "w": 640, "h": 4097}, {"jpg": "f0.jpg", "w": True, "h": 480},
    {"jpg": "f0.jpg", "w": "640", "h": 480}, {"jpg": 7, "w": 640, "h": 480}, "f0.jpg"])
def test_load_frames_refuses_a_malformed_frame(tmp_path, frame):
    frames(tmp_path)
    with pytest.raises(rec.ManifestError, match="frame needs jpg, w and h"):
        rec.load_frames(scene(tmp_path, frames=[frame]))


def test_load_frames_keeps_the_jpeg_inside_the_manifest_folder(tmp_path):
    (tmp_path / "secret.jpg").write_bytes(JPEG)
    sub = tmp_path / "sub"
    sub.mkdir()
    for bad in ("../secret.jpg", str((tmp_path / "secret.jpg").resolve())):
        path = scene(sub, frames=[{"jpg": bad, "w": 640, "h": 480}])
        with pytest.raises(rec.ManifestError, match="jpg must stay inside"):
            rec.load_frames(path)


def test_record_frames_keys_each_answer_by_the_sha256_of_the_jpeg(tmp_path):
    model = StubModel()
    entries, bad = rec.record_frames(model, rec.load_frames(scene(tmp_path, frames=frames(tmp_path))))
    assert bad == 0 and [c[0] for c in model.calls] == ["detect", "detect"]
    first = hashlib.sha256(JPEG + b"\x00").hexdigest()
    assert entries[first] == {"w": 640, "h": 480, "dets": [DET]}
    # an answer of "nothing here" is an answer: the cache will say NONE for that frame on purpose
    assert entries[hashlib.sha256(JPEG + b"\x01").hexdigest()]["dets"] == []


def test_record_frames_counts_failures_and_missing_files_and_honours_limit(tmp_path):
    fr = rec.load_frames(scene(tmp_path, frames=frames(tmp_path, 3)))
    notes = []
    (tmp_path / "f1.jpg").unlink()
    entries, bad = rec.record_frames(StubModel(), fr, log=notes.append)
    assert len(entries) == 2 and bad == 1 and notes == ["skipped: frame file missing: f1.jpg"]
    entries, bad = rec.record_frames(StubModel(fail={"detect"}), fr[:1])
    assert entries == {} and bad == 1
    entries, bad = rec.record_frames(StubModel(), fr, limit=1)
    assert len(entries) == 1 and bad == 0


def test_write_cache_detect_json_loads_through_the_detect_reader(tmp_path):
    entries = {hashlib.sha256(JPEG).hexdigest(): {"w": 640, "h": 480, "dets": [DET]}}
    doc = rec.build_doc("detect.json", entries, "gemini: m", "cmd", "2026-12-09")
    rec.write_cache(tmp_path / "out", {"detect.json": doc}, [VLM_KEY])
    assert detect.DetectCache(tmp_path / "out").detect(JPEG, 640, 480) == [DET]
    written = json.loads((tmp_path / "out" / "detect.json").read_text())
    assert written["stub"] is False and written["_meta"]["kind"] == "detect-cache"
    assert written["_meta"]["prompt_version"] == detect.DETECT_VERSION
    assert not list((tmp_path / "out").glob("*.part"))


def test_write_cache_without_frames_does_not_invent_a_detect_file(tmp_path):
    rec.write_cache(tmp_path, docs(), [])
    assert not (tmp_path / "detect.json").exists()


def test_write_cache_refuses_a_detect_file_the_reader_would_refuse(tmp_path):
    bad = rec.build_doc("detect.json", {"short": {"w": 1, "h": 1, "dets": []}}, "m", "cmd", "d")
    with pytest.raises(CacheError):
        rec.write_cache(tmp_path, {"detect.json": bad, "labels.json": docs()["labels.json"]}, [])
    assert not list(tmp_path.glob("*.json"))


def test_main_records_frames_into_detect_json_and_needs_only_the_gemini_key(go, tmp_path):
    go.env.pop("WFS_LLM_API_KEY")
    path = scene(tmp_path, objects=0, asks=(), frames=frames(tmp_path))
    out_dir = tmp_path / "out"
    code, out = go("--scenes", path, "--out-dir", out_dir)
    assert code == 0 and "2 detect entries" in out and "wrote detect.json in out" in out
    assert detect.DetectCache(out_dir).detect(JPEG + b"\x00", 640, 480) == [DET]
    assert VLM_KEY not in (out_dir / "detect.json").read_text() + out
    assert not (out_dir / "labels.json").exists() and not (tmp_path / "default-cache").exists()


def test_main_a_failed_frame_keeps_detect_json_unwritten_and_exits_1(go, tmp_path):
    path = scene(tmp_path, objects=0, asks=(), frames=frames(tmp_path))
    code, out = go("--scenes", path, "--out-dir", tmp_path / "out", fail={"detect"})
    assert code == 1 and "not written: detect.json: 2 call(s) gave no answer" in out
    assert not (tmp_path / "out" / "detect.json").exists()


def test_main_refuses_frames_when_the_gemini_key_is_missing(go, tmp_path):
    go.env.pop("WFS_VLM_API_KEY")
    path = scene(tmp_path, objects=0, asks=(), frames=frames(tmp_path))
    code, out = go("--scenes", path, "--out-dir", tmp_path / "out")
    assert code == 2 and "refused: gemini:" in out and go.model.calls == []
