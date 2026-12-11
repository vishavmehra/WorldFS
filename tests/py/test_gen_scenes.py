"""The scene-set generator (testing.md 6): same seed, same bytes; the committed set is sane."""
import hashlib
import importlib.util
import json
import math
import re

import mujoco
import pytest

import cfg
import scene

SCENES = cfg.REPO / "tests" / "scenes"
FLOOR_Z = -1.0
KEYS = {"v", "set_version", "seed", "scene", "skipped", "objects"}
OBJ_KEYS = {"name", "class", "shape", "size_m", "pose", "mass_kg", "parent"}


def _load_gen():
    path = cfg.REPO / "tests" / "gen_scenes.py"
    spec = importlib.util.spec_from_file_location("gen_scenes", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


gen = _load_gen()
PLACES = {p["name"]: p for p in scene.load_yaml(gen.WAREHOUSE)["places"]}


def _truths():
    return [json.loads(p.read_text()) for p in sorted(SCENES.glob("scene_*.truth.json"))]


def _digests(folder):
    return {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(folder.iterdir())}


def test_defaults_are_the_frozen_ones():
    a = gen.build_parser().parse_args([])
    assert a.seed == 20261208
    assert a.count == 50
    assert a.out == SCENES


def test_committed_set_is_fifty_scenes_and_nothing_else():
    names = sorted(p.name for p in SCENES.iterdir())
    want = sorted(["warehouse.yaml"] + [f"scene_{i:02d}.{ext}" for i in range(1, 51)
                                   for ext in ("xml", "truth.json")])
    assert names == want


def test_schema_and_object_counts():
    truths = _truths()
    assert len(truths) == 50
    for t in truths:
        assert set(t) == KEYS, t["scene"]
        assert (t["v"], t["set_version"], t["seed"]) == (1, gen.SET_VERSION, 20261208)
        assert re.fullmatch(r"scene_\d\d", t["scene"])
        assert 4 <= len(t["objects"]) <= 12, t["scene"]
        assert t["skipped"] >= 0
        names = [o["name"] for o in t["objects"]]
        assert len(set(names)) == len(names), f"{t['scene']}: duplicate object names"
        for o in t["objects"]:
            assert set(o) == OBJ_KEYS
            assert set(o["pose"]) == {"p", "q"}
            assert len(o["pose"]["p"]) == 3 and len(o["pose"]["q"]) == 4
            assert len(o["size_m"]) == 3


def test_truth_matches_the_class_table():
    for t in _truths():
        for o in t["objects"]:
            cls = scene.CLASSES[o["class"]]
            assert o["shape"] == cls["shape"]
            assert o["mass_kg"] == cls["mass"]
            assert o["size_m"] == pytest.approx(scene.shm_size(o["class"]), abs=1e-6)
            assert math.sqrt(sum(c * c for c in o["pose"]["q"])) == pytest.approx(1.0, abs=1e-5)


def test_every_object_is_above_the_floor_and_over_its_parent():
    for t in _truths():
        for o in t["objects"]:
            x, y, z = o["pose"]["p"]
            assert z > FLOOR_Z, f"{t['scene']}/{o['name']} is below the floor"
            if o["parent"] == "floor":
                continue
            pl = PLACES[o["parent"]]
            dx, dy = pl["size"][:2]
            ox, oy = pl["origin"][:2]
            assert abs(x - ox) <= dx / 2 and abs(y - oy) <= dy / 2, \
                f"{t['scene']}/{o['name']} is not over {o['parent']}"
            assert z >= scene.place_top(pl), f"{t['scene']}/{o['name']} is below {o['parent']}"


def test_every_xml_loads_and_matches_truth():
    for p in sorted(SCENES.glob("scene_*.xml")):
        m = scene.load_model(p)
        t = json.loads(p.with_suffix(".truth.json").read_text())
        free = [j for j in range(m.njnt) if m.jnt_type[j] == mujoco.mjtJoint.mjJNT_FREE]
        assert len(free) == len(t["objects"]), p.name
        for o in t["objects"]:
            assert mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_BODY, o["name"]) >= 0, p.name


def test_same_seed_gives_identical_bytes(tmp_path):
    a, b = tmp_path / "a", tmp_path / "b"
    assert gen.main(["--count", "3", "--out", str(a)]) == 0
    assert gen.main(["--count", "3", "--out", str(b)]) == 0
    assert _digests(a) == _digests(b)
    assert len(_digests(a)) == 6


def test_regeneration_matches_the_committed_prefix(tmp_path):
    # One stream, consumed in order, so the first three scenes of a short run are the first
    # three of the full set.
    assert gen.main(["--count", "3", "--out", str(tmp_path)]) == 0
    # .gitattributes has no eol rule for *.json, so a Windows checkout may hold CRLF; compare
    # with line ends normalised. The two-run test above stays strictly byte for byte.
    for p in sorted(tmp_path.iterdir()):
        committed = (SCENES / p.name).read_bytes().replace(b"\r\n", b"\n")
        assert p.read_bytes() == committed, p.name


def test_different_seed_gives_a_different_set(tmp_path):
    assert gen.main(["--count", "1", "--seed", "1", "--out", str(tmp_path)]) == 0
    assert (tmp_path / "scene_01.truth.json").read_bytes() != \
        (SCENES / "scene_01.truth.json").read_bytes()
