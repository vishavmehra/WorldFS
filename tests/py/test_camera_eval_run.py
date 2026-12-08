"""eval_frames.py and eval_detect.py: layouts, truth against the renderer, call counting and capping,
scoring a recording, refusals. No network and no key: the model is a script, hosted.py is a stub."""
import hashlib
import json
import math
import sys
import types
from pathlib import Path

import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host" / "camera"))
import eval_detect as ed  # noqa: E402
import eval_frames as ef  # noqa: E402
import evalkit as ek  # noqa: E402
import scene  # noqa: E402  (host/plant, put on the path by conftest)

EVAL = ROOT / "data" / "camera" / "eval"


# ---- eval_frames: layouts and cameras -------------------------------------------------------

def test_desk_layout_is_deterministic_and_respects_its_rules():
    seen_counts = set()
    for seed in range(ef.SEED, ef.SEED + 40):
        a = ef.desk_layout(seed, scene.CLASSES)
        assert a == ef.desk_layout(seed, scene.CLASSES)
        assert 3 <= len(a) <= 6
        seen_counts.add(len(a))
        names = [o["name"] for o in a]
        assert len(set(names)) == len(names)
        for m in {o["model"] for o in a}:
            assert sum(o["model"] == m for o in a) <= 2
        (x0, x1), (y0, y1) = ef.DESK_REGION
        for i, o in enumerate(a):
            r = ef.footprint_radius(scene.CLASSES[o["model"]])
            assert x0 + r - 1e-3 <= o["pos"][0] <= x1 - r + 1e-3
            assert y0 + r - 1e-3 <= o["pos"][1] <= y1 - r + 1e-3
            assert o["at"] == "bench" and 0 <= o["yaw"] < 360
            for p in a[:i]:
                gap = math.hypot(o["pos"][0] - p["pos"][0], o["pos"][1] - p["pos"][1]) \
                    - r - ef.footprint_radius(scene.CLASSES[p["model"]])
                assert gap >= ef.DESK_CLEARANCE_M - 1e-3
    assert ef.desk_layout(1, scene.CLASSES) != ef.desk_layout(2, scene.CLASSES)
    assert len(seen_counts) > 1


def test_look_at_axes_put_the_target_in_the_middle_of_the_image():
    cam = ef.DESK_CAM
    right, up = np.array(ef.look_at_xyaxes(cam["pos"], cam["target"])).reshape(2, 3)
    assert np.linalg.norm(right) == pytest.approx(1) and np.linalg.norm(up) == pytest.approx(1)
    assert right @ up == pytest.approx(0, abs=1e-12)
    fwd = np.asarray(cam["target"]) - np.asarray(cam["pos"])
    fwd /= np.linalg.norm(fwd)
    assert np.cross(right, up) == pytest.approx(-fwd)             # MuJoCo looks along -z
    rot = np.column_stack([right, -up, fwd])                       # OpenCV: right, down, forward
    assert np.linalg.det(rot) == pytest.approx(1)
    q = _quat(rot)
    f = 240 / math.tan(math.radians(cam["fovy"] / 2))
    u, v, z = ek.project_points((f, f, 319.5, 239.5), (cam["pos"], q), [cam["target"]])[0]
    assert (u, v) == pytest.approx((319.5, 239.5), abs=1e-6)
    assert z == pytest.approx(np.linalg.norm(np.asarray(cam["target"]) - cam["pos"]))


def _quat(r):
    """w, x, y, z of a rotation matrix (trace form: the camera here is far from a half turn)."""
    w = math.sqrt(max(0.0, 1 + r[0, 0] + r[1, 1] + r[2, 2])) / 2
    if w < 1e-6:
        raise AssertionError("test helper does not cover this rotation")
    return (w, (r[2, 1] - r[1, 2]) / (4 * w), (r[0, 2] - r[2, 0]) / (4 * w),
            (r[1, 0] - r[0, 1]) / (4 * w))


def test_aim_camera_replaces_the_one_camera_and_refuses_a_scene_without():
    sc = {"version": 1, "places": [ef.BENCH], "objects": []}
    text = scene.build_mjcf(sc, "ARM")
    out = ef.aim_camera(text, ef.DESK_CAM)
    assert out.count("<camera") == 1 and 'fovy="50"' in out and 'pos="0.95 0 0.5"' in out
    assert 'xyaxes="0 -1 0 1 0 0"' not in out
    with pytest.raises(ValueError):
        ef.aim_camera("<mujoco/>", ef.DESK_CAM)


def test_truth_boxes_agree_with_the_renderers_own_segmentation():
    """The independent check: project the shapes through K and the pose (evalkit) and compare with
    the pixels the renderer says belong to each object."""
    ef.ensure_arm_model()
    plan = ef.frame_plan(scene.CLASSES)
    tag, group, _, build = next(p for p in plan if p[0] == "desk-03")
    world = build()
    try:
        jpeg, truth = world.render()
        seg = world.cam.geom_ids(world.data)
    finally:
        world.close()
    assert jpeg[:3] == b"\xff\xd8\xff" and group == "desk"
    scored = [o for o in truth["objects"] if not o["ignore"]]
    assert len(scored) >= 3 and all(o["on_desk"] for o in truth["objects"])
    for o in scored:
        ys, xs = np.nonzero(np.isin(seg, world._body_geoms(name=o["name"])[o["name"]]))
        vis = (xs.min() - 0.5, ys.min() - 0.5, xs.max() + 0.5, ys.max() + 0.5)
        x0, y0, x1, y1 = o["box"]
        # the truth box holds every visible pixel (a pixel of slack for the rasteriser)...
        assert x0 <= vis[0] + 1 and y0 <= vis[1] + 1 and x1 >= vis[2] - 1 and y1 >= vis[3] - 1, o
        # ...and is not much bigger than what shows
        assert ek.box_iou(o["box"], vis) > 0.85, o
    assert [f["name"] for f in truth["furniture"]] == ["place_bench"]      # the arm is hidden
    k = truth["K"]
    assert k[0] == k[1] and (k[2], k[3]) == (319.5, 239.5)


# ---- eval_detect: counting and capping --------------------------------------------------------

class FakeModelError(Exception):
    def __init__(self, provider, kind, status=None):
        super().__init__(f"{provider} {kind}" + (f" {status}" if status else ""))
        self.status = status


def fake_hosted(script):
    """A stand-in for hosted.py: post_json follows the script, one entry per HTTP attempt: a dict
    answers, an exception is raised."""
    calls = iter(script)

    def post_json(provider, url, headers, body, timeout, clock=None):
        step = next(calls)
        if isinstance(step, Exception):
            raise step
        return step

    return types.SimpleNamespace(post_json=post_json, ModelError=FakeModelError)


class ScriptedModel:
    """What hosted.Hosted.detect is to post_json: one HTTP attempt per call."""

    def __init__(self, hosted):
        self.hosted = hosted

    def detect(self, jpeg, w, h):
        self.hosted.post_json("gemini", "u", {}, {}, 1)
        return [{"label": "gear", "conf": 0.9, "box": [1, 2, 30, 40]}]


def doc_of(*names):
    return {"frames": [{"file": n, "w": 640, "h": 480} for n in names]}


def test_counter_counts_every_attempt_times_it_and_stops_at_the_cap():
    h = fake_hosted([{"ok": 1}, FakeModelError("gemini", "http", 500), {"ok": 2}, {"ok": 3}])
    real = h.post_json
    c = ed.CallCounter(h, 3)
    assert h.post_json is c
    assert c("gemini", "u", {}, {}, 1) == {"ok": 1}
    with pytest.raises(FakeModelError):
        c("gemini", "u", {}, {}, 1)                       # a failed attempt still counts
    assert c("gemini", "u", {}, {}, 1) == {"ok": 2}
    with pytest.raises(FakeModelError, match="call cap"):
        c("gemini", "u", {}, {}, 1)                       # the fourth is never sent
    assert c.n == 3 and len(c.times) == 3 and all(t >= 0 for t in c.times)
    c.restore()
    assert h.post_json is real


def test_run_frames_retries_within_the_cap_and_sleeps_as_scripted():
    script = [{"a": 1},                                              # f1 answers
              FakeModelError("gemini", "http", 429), {"a": 2},       # f2: quota, then answers
              FakeModelError("gemini", "network"), {"never": 1}]     # f3: fails, cap reached
    h = fake_hosted(script)
    c = ed.CallCounter(h, 4)
    sleeps, logs = [], []
    dets, lat, failed = ed.run_frames(ScriptedModel(h), doc_of("f1", "f2", "f3"), {"f1": b"", "f2": b"",
                                      "f3": b""}, c, (FakeModelError,), sleeps.append, logs.append)
    assert sorted(dets) == ["f1", "f2"] and sorted(lat) == ["f1", "f2"]
    assert failed == {"f3": "call cap reached"}
    assert c.n == 4 and sleeps == [20.0, 5.0]
    assert not any("key" in m.lower() for m in logs)


def test_run_frames_never_exceeds_the_cap_even_when_everything_fails():
    h = fake_hosted([FakeModelError("gemini", "http", 503)] * 10)
    c = ed.CallCounter(h, 5)
    dets, lat, failed = ed.run_frames(ScriptedModel(h), doc_of(*"abcdefgh"), dict.fromkeys(
        "abcdefgh", b""), c, (FakeModelError,), lambda s: None, lambda m: None)
    assert dets == {} and c.n == 5 and len(failed) == 8


def test_cap_is_at_most_25_and_live_needs_a_key_file(tmp_path, capsys):
    assert ed.CALL_CAP == 25
    make_folder(tmp_path)
    assert ed.main(["--folder", str(tmp_path), "--max-calls", "26"]) == 2
    assert ed.main(["--folder", str(tmp_path), "--max-calls", "0"]) == 2
    assert ed.main(["--folder", str(tmp_path), "--live"]) == 2
    assert "--key-file" in capsys.readouterr().err


# ---- eval_detect: files, scoring, refusals ---------------------------------------------------

def make_folder(tmp, synthetic=True, tamper=False):
    """A one-frame folder: a JPEG, truth.json and a detect.json that finds the one object."""
    jpeg = b"\xff\xd8\xff" + b"synthetic frame, not a real photo" + b"\xff\xd9"
    (tmp / "frame_00_x.jpg").write_bytes(jpeg + (b"!" if tamper else b""))
    sha = hashlib.sha256(jpeg).hexdigest()
    obj = {"name": "gear", "class": "gear", "box": [100.0, 100.0, 140.0, 140.0], "ignore": False,
           "on_desk": False, "center": [0.3, 0.0]}
    frame = {"file": "frame_00_x.jpg", "sha256": sha, "group": "desk", "w": 640, "h": 480,
             "K": [500.0, 500.0, 319.5, 239.5],
             "pose": {"p": [0, 0, 1], "q": [0.7071, 0.7071, 0, 0]}, "desk_z": 0.0,
             "objects": [obj], "furniture": []}
    (tmp / "truth.json").write_text(json.dumps({"v": 1, "synthetic": synthetic, "image": [640, 480],
                                                "frames": [frame]}))
    rec = {"v": 1, "stub": False, "_meta": {"prompt_version": 1}, "entries": {
        sha: {"w": 640, "h": 480, "dets": [{"label": "gear", "conf": 0.9,
                                            "box": [101, 101, 141, 141]}]}}}
    (tmp / "detect.json").write_text(json.dumps(rec))
    return sha


def test_replay_scores_the_recording_without_the_network(tmp_path, monkeypatch, capsys):
    make_folder(tmp_path)
    monkeypatch.setattr(ed, "live", lambda *a: pytest.fail("replay must not call the model"))
    monkeypatch.setattr(ed, "import_hosted", lambda *a: pytest.fail("replay needs no hosted.py"))
    assert ed.main(["--folder", str(tmp_path)]) == 0
    res = json.loads((tmp_path / "results.json").read_text())
    assert res["label"] == "measured on host against rendered frames"
    assert res["run"] == {"mode": "replay"} and res["unanswered"] == []
    a = res["all"]
    assert (a["recall"], a["precision"], a["label_accuracy"]) == (1.0, 1.0, 1.0)
    # truth [100, 140] in centre coordinates is edges [100.5, 140.5]; the recording says [101, 141]
    assert a["centre_error_px"]["max"] == pytest.approx(math.hypot(0.5, 0.5))
    assert res["by_group"]["desk"]["frames"] == 1
    assert "measured on host against rendered frames" in capsys.readouterr().out


def test_replay_keeps_the_latencies_of_the_live_run(tmp_path):
    make_folder(tmp_path)
    ed.main(["--folder", str(tmp_path)])
    first = json.loads((tmp_path / "results.json").read_text())
    first["frames"][0]["latency_s"] = 4.5
    (tmp_path / "results.json").write_text(json.dumps(first))
    ed.main(["--folder", str(tmp_path)])
    again = json.loads((tmp_path / "results.json").read_text())
    assert again["all"]["latency_s"] == {"n": 1, "median": 4.5, "max": 4.5}


def test_a_frame_the_recording_does_not_know_is_unanswered_not_empty(tmp_path):
    make_folder(tmp_path)
    (tmp_path / "detect.json").write_text(json.dumps({"v": 1, "stub": False, "entries": {}}))
    assert ed.main(["--folder", str(tmp_path)]) == 0
    res = json.loads((tmp_path / "results.json").read_text())
    assert res["unanswered"] == ["frame_00_x.jpg"] and res["all"]["frames"] == 0


@pytest.mark.parametrize("kw,text", [({"synthetic": False}, "synthetic"),
                                     ({"tamper": True}, "digest")])
def test_nothing_is_sent_unless_the_frames_are_the_synthetic_ones(tmp_path, capsys, monkeypatch,
                                                                  kw, text):
    make_folder(tmp_path, **kw)
    monkeypatch.setattr(ed, "import_hosted", lambda *a: pytest.fail("must refuse before this"))
    assert ed.main(["--folder", str(tmp_path), "--live", "--key-file", "k.env"]) == 2
    assert text in capsys.readouterr().err


class FakeDetect:
    DETECT_VERSION = 1
    loaded = []

    class DetectCache:
        def __init__(self, folder):
            FakeDetect.loaded.append(json.loads((Path(folder) / "detect.json").read_text()))


def test_the_recording_is_in_l17s_format_and_checked_by_its_reader(tmp_path):
    sha = make_folder(tmp_path)
    doc = ed.load_truth(tmp_path)
    dets = {"frame_00_x.jpg": [{"label": "gear", "conf": 0.9, "box": [1, 2, 3, 4]}]}
    out = tmp_path / "rec.json"
    n = ed.write_recording({"detect": FakeDetect}, out, {}, doc, dets, "gemini-x",
                           "host/camera/eval_detect.py --live")
    assert n == 1
    rec = json.loads(out.read_text())
    assert rec["v"] == 1 and rec["stub"] is False and list(rec["entries"]) == [sha]
    assert rec["entries"][sha] == {"w": 640, "h": 480, "dets": dets["frame_00_x.jpg"]}
    meta = rec["_meta"]
    assert meta["kind"] == "detect-cache" and meta["prompt_version"] == 1
    assert meta["model"] == "gemini: gemini-x" and "--key" not in meta["command"]
    assert FakeDetect.loaded[-1] == rec                        # the reader saw exactly this text


def test_a_recording_the_reader_refuses_does_not_replace_the_old_one(tmp_path):
    make_folder(tmp_path)
    doc = ed.load_truth(tmp_path)
    out = tmp_path / "rec.json"
    out.write_text("old")

    class Refuses:
        DETECT_VERSION = 1

        class DetectCache:
            def __init__(self, folder):
                raise ValueError("no")

    with pytest.raises(ValueError):
        ed.write_recording({"detect": Refuses}, out, {}, doc, {"frame_00_x.jpg": []}, "m", "c")
    assert out.read_text() == "old"


def test_import_hosted_refuses_a_folder_without_detect(tmp_path):
    with pytest.raises(SystemExit, match="no hosted.py"):
        ed.import_hosted(tmp_path)


# ---- the frames and the recording that are checked in ---------------------------------------

@pytest.mark.skipif(not (EVAL / "truth.json").is_file(), reason="eval frames not rendered")
def test_the_checked_in_frames_match_their_truth_file():
    doc = ed.load_truth(EVAL)
    assert doc["synthetic"] is True and len(doc["frames"]) == 20
    jpegs = ed.read_frames(EVAL, doc)                          # raises on any digest mismatch
    assert sum(len(v) for v in jpegs.values()) < 600_000       # small enough to commit
    groups = {f["group"] for f in doc["frames"]}
    assert groups == {"overhead", "oblique", "desk"}
    for f in doc["frames"]:
        assert (f["w"], f["h"]) == (640, 480) and f["objects"]
        for o in f["objects"]:
            assert o["class"] in scene.CLASSES
            if not o["ignore"]:
                x0, y0, x1, y1 = o["box"]
                assert -0.5 <= x0 < x1 <= 639.5 and -0.5 <= y0 < y1 <= 479.5
    desk = [f for f in doc["frames"] if f["group"] == "desk"]
    assert len(desk) == 12 and len({json.dumps([f["K"], f["pose"]]) for f in desk}) == 1


@pytest.mark.skipif(not (EVAL / "desk_cal.json").is_file(), reason="eval frames not rendered")
def test_the_desk_frames_have_a_calibration_realcam_accepts():
    import realcam
    cal = realcam.load_cal(EVAL / "desk_cal.json")
    doc = ed.load_truth(EVAL)
    desk = next(f for f in doc["frames"] if f["group"] == "desk")
    assert cal.intrinsics == pytest.approx(desk["K"]) and (cal.width, cal.height) == (640, 480)
    assert list(cal.pose[0]) == pytest.approx(desk["pose"]["p"])


@pytest.mark.skipif(not (EVAL / "detect.json").is_file(), reason="no recording yet")
def test_the_checked_in_recording_is_well_formed_and_for_these_frames():
    rec = json.loads((EVAL / "detect.json").read_text())
    doc = ed.load_truth(EVAL)
    assert rec["v"] == 1 and rec["stub"] is False and rec["_meta"]["kind"] == "detect-cache"
    assert (EVAL / "detect.json").stat().st_size < 60_000       # small and text only
    shas = {f["sha256"] for f in doc["frames"]}
    assert set(rec["entries"]) <= shas and len(rec["entries"]) >= 1
    for e in rec["entries"].values():
        assert set(e) == {"w", "h", "dets"} and len(e["dets"]) <= 16
        for d in e["dets"]:
            x0, y0, x1, y1 = d["box"]
            assert 0 <= x0 < x1 <= e["w"] and 0 <= y0 < y1 <= e["h"]
            assert d["label"] in scene.CLASSES or d["label"] in ("unknown", "tote")
    assert "AIza" not in (EVAL / "detect.json").read_text()    # no key text, ever
    coproc = ROOT / "host" / "coproc" / "detect.py"
    if coproc.is_file():                                       # L17's own reader, once merged
        sys.path.insert(0, str(coproc.parent))
        import detect
        assert len(detect.DetectCache(EVAL).entries) == len(rec["entries"])
