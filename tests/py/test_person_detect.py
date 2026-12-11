"""Hand and body detection (P1-19): qnx/eyes/person.c on renders of the project's own scenes.

Pinned here:
  * the person the evaluation puts into a scene is made from a name and a seed alone, is built of
    static geoms that cannot touch the arm or the objects, and is written as well-formed MJCF;
  * the C code, compiled by gcc and run on a MuJoCo render, names no person in a scene without one
    (every object tracked, and also with the biggest object left unnamed) and finds the person in
    a scene that has one; the old blob rule is measured on the same frames for comparison;
  * the committed numbers (data/person_eval.json) are internally consistent and the first scenes
    of them reproduce when run again, row for row;
  * the verdict helpers (hit, kind, distance) do what their names say on small hand-made input.

The numbers are host numbers: MuJoCo on the laptop, C by gcc. Nothing here ran on QNX. The unit
test of the C functions is tests/unit/test_person.c.
"""
import json
import math
import shutil
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
import pytest

import cfg

ROOT = cfg.REPO
sys.path.insert(0, str(ROOT / "host" / "coproc"))
import person_eval as pe  # noqa: E402

needs_gcc = pytest.mark.skipif(shutil.which("gcc") is None, reason="needs gcc for the C shim")
COMMITTED = ROOT / "data" / "person_eval.json"
SUBSET = 12                       # the first scenes, three of each scenario


@pytest.fixture(scope="module")
def exe(tmp_path_factory):
    return pe.build_shim(tmp_path_factory.mktemp("person_shim"))


@pytest.fixture(scope="module")
def subset(exe):
    return pe.evaluate(pe.scene_ids()[:SUBSET], exe=exe)


# ---- 1. the person --------------------------------------------------------------------------------

@pytest.mark.parametrize("scenario", pe.SCENARIOS)
def test_a_person_comes_from_a_name_and_a_seed_alone(scenario):
    a, b = pe.person(scenario, 11), pe.person(scenario, 11)
    assert a == b
    assert pe.person(scenario, 12) != a
    geoms, poly = a
    assert geoms and len(poly) >= 2
    for g in geoms:
        assert g["type"] in ("capsule", "box")


def test_a_hand_is_two_geoms_and_two_hands_four_and_a_body_one_or_more():
    assert len(pe.person("hand", 3)[0]) == 2
    assert len(pe.person("two_hands", 3)[0]) == 4
    body = pe.person("body", 3)[0]
    hand_too = pe.person("body_hand", 3)[0]
    assert len(hand_too) == len(body) + 2


@pytest.mark.parametrize("seed", range(40))
def test_every_hand_comes_in_over_the_edge_of_the_picture(seed):
    """The detector counts a component only when it reaches the image border; a hand that never
    gets there would be a hand of nobody, so the generator must start every one outside the view."""
    geoms, poly = pe.person("hand", seed)
    start = geoms[0]["from"]
    z = start[2]
    outside = (abs(start[1]) > pe.half_y(z) or start[0] > 0.32 + pe.half_x(z)
               or start[0] < 0.32 - pe.half_x(z))
    assert outside


def test_the_forearm_goes_over_a_tote_not_through_its_wall():
    rects = pe.raised_places()
    assert rects, "the warehouse layout has shelves and totes"
    x0, x1, y0, y1, top = rects[0]
    a, b = ((x0 + x1) / 2, y0 - 0.5), ((x0 + x1) / 2, y1 + 0.5)
    z = pe.clear_height(0.02, a, b)
    assert z >= top + 0.035 + 0.015 - 1e-9
    assert pe.clear_height(0.02, (5.0, 5.0), (6.0, 6.0)) == 0.02       # far from everything: unchanged


def test_the_geoms_are_well_formed_static_and_without_contact():
    for scenario in pe.SCENARIOS:
        geoms, _ = pe.person(scenario, 5)
        root = ET.fromstring("<worldbody>" + pe.geoms_xml(geoms) + "</worldbody>")
        found = root.findall("geom")
        assert len(found) == len(geoms)
        for g in found:
            assert g.get("contype") == "0" and g.get("conaffinity") == "0"
            assert g.get("name").startswith("person_")


def test_a_person_changes_the_picture_and_not_the_arm_or_the_scene():
    sid = pe.scene_ids()[0]
    path = pe.SCENES / f"scene_{sid:02d}.xml"
    depth0, q0, _, _ = pe.render(path)
    geoms, _ = pe.person("hand", 7 * 1000 + sid)
    depth1, q1, _, _ = pe.render(path, geoms)
    assert np.allclose(q0, q1, atol=1e-9)                      # no contact: the arm did not notice
    changed = depth0 != depth1
    assert 200 < int(changed.sum()) < depth0.size // 3


def test_a_scene_without_a_worldbody_is_refused(tmp_path):
    bad = tmp_path / "bad.xml"
    bad.write_text("<mujoco/>")
    with pytest.raises(ValueError, match="no worldbody"):
        pe.render(bad, pe.person("hand", 1)[0])


# ---- 2. the shim and the verdicts ------------------------------------------------------------------

def test_the_spec_is_the_format_the_shim_reads():
    text = pe.spec_text(((0.3, 0.0, 1.1), (0.0, 0.7071, -0.7071, 0.0)), (500.0, 500.0, 320.0, 240.0),
                        [0.0] * 7, ["place 0 0 0 1 1 0 0"], ["obj 0 1 1 1 0 0 0 0"])
    lines = text.splitlines()
    assert lines[0].startswith("cam ") and lines[1] == "k 500.0 500.0 320.0 240.0"
    assert "seed 5" in lines and lines[-1].startswith("arm ")
    assert text.endswith("\n")
    assert not pe.spec_text(((0, 0, 1), (1, 0, 0, 0)), (1, 1, 0, 0), None, [], []).count("arm ")


@needs_gcc
def test_the_shim_refuses_a_picture_of_the_wrong_size(exe):
    with pytest.raises(RuntimeError, match="person_shim failed"):
        pe.run_shim(exe, np.zeros((4, 4), dtype=np.uint16), "seed 1\n")


@needs_gcc
def test_the_shim_finds_nothing_in_an_empty_picture(exe):
    flat = np.zeros((480, 640), dtype=np.uint16)
    out = pe.run_shim(exe, flat, "cam 0.32 0 1.1 0 0.7071 -0.7071 0\nk 500 500 320 240\nseed 5\n")
    assert out["n"] == 0 and out["comps"] == []


def test_distance_to_a_polyline():
    poly = [(0.0, 0.0), (1.0, 0.0)]
    assert pe._dist_to_polyline((0.5, 0.3), poly) == pytest.approx(0.3)
    assert pe._dist_to_polyline((-0.4, 0.3), poly) == pytest.approx(0.5)        # past the end: the end
    assert pe._dist_to_polyline((2.0, 0.0), [(0.0, 0.0), (0.0, 0.0)]) == pytest.approx(2.0)


def comp(kind, cx, cy, pts=100):
    return {"kind": kind, "cx": cx, "cy": cy, "pts": pts}


def test_a_hit_needs_a_person_component_near_the_footprint():
    poly = [(0.0, 0.0), (0.4, 0.0)]
    assert pe.is_hit([comp(pe.KIND_HAND, 0.2, 0.1)], poly)
    assert not pe.is_hit([comp(pe.KIND_HAND, 0.2, 0.9)], poly)             # far away
    assert not pe.is_hit([comp(pe.KIND_NONE, 0.2, 0.0, pts=9000)], poly)   # near but not a person
    assert pe.is_hit([comp(pe.KIND_NONE, 0.2, 0.0, pts=1500)], poly, 1500)   # the old rule: size alone
    assert not pe.is_hit([comp(pe.KIND_NONE, 0.2, 0.0, pts=1499)], poly, 1500)


def test_the_kind_must_match_the_scenario():
    poly = [(0.0, 0.0), (0.4, 0.0)]
    hand, body = comp(pe.KIND_HAND, 0.1, 0.0), comp(pe.KIND_BODY, 0.2, 0.1)
    assert pe.kind_right("hand", [hand], poly)
    assert not pe.kind_right("hand", [hand, hand], poly)
    assert pe.kind_right("two_hands", [hand, hand], poly)
    assert pe.kind_right("body", [body], poly)
    assert not pe.kind_right("body", [hand], poly)
    assert pe.kind_right("body_hand", [hand, body], poly)
    assert pe.kind_right("hand", [hand, comp(pe.KIND_NONE, 0.0, 0.0)], poly)     # a leftover is not a person
    assert not pe.kind_right("hand", [], poly)


def test_summarise_counts_what_the_rows_say():
    row = {"scene": 1, "scenario": "hand", "unknown": "x", "fa_person_known": False,
           "fa_blob_known": False, "fa_person_unknown": False, "fa_blob_unknown": True,
           "hit_person": True, "hit_blob": True, "kind_right": True, "ms": [10.0, 20.0, 30.0]}
    miss = dict(row, scene=2, scenario="body", hit_person=False, kind_right=False,
                fa_person_unknown=True, ms=[40.0, 50.0, 60.0])
    s = pe.summarise([row, miss], 1500)
    assert s["scenes"] == 2 and s["blob_min_pts"] == 1500
    assert s["no_person_all_tracked"] == {"frames": 2, "false_alarms": 0, "blob_false_alarms": 0}
    assert s["no_person_biggest_untracked"] == {"frames": 2, "false_alarms": 1, "blob_false_alarms": 2}
    assert s["with_person"]["hits"] == 1 and s["with_person"]["kind_right"] == 1
    assert s["with_person"]["by_scenario"]["hand"] == {"scenes": 1, "hits": 1, "kind_right": 1, "blob_hits": 1}
    assert s["with_person"]["by_scenario"]["body"]["hits"] == 0
    assert s["person_find_ms"] == {"mean": 35.0, "max": 60.0}


# ---- 3. the C code on MuJoCo renders ---------------------------------------------------------------

@needs_gcc
def test_no_person_is_named_in_a_scene_without_one(subset):
    """Every object tracked: nothing left over that could be a person. With the biggest object
    left unnamed, the old blob rule fires on it; the shape test must not."""
    assert subset["scenes"] == SUBSET
    assert subset["no_person_all_tracked"]["false_alarms"] == 0
    assert subset["no_person_biggest_untracked"]["false_alarms"] == 0
    assert subset["no_person_biggest_untracked"]["blob_false_alarms"] > 0       # the comparison is not vacuous


@needs_gcc
def test_the_person_is_found_in_every_scene_that_has_one(subset):
    w = subset["with_person"]
    assert w["hits"] == SUBSET
    assert w["kind_right"] >= SUBSET - 1
    for s in pe.SCENARIOS:
        assert w["by_scenario"][s]["scenes"] == SUBSET // len(pe.SCENARIOS)


@needs_gcc
def test_the_first_scenes_reproduce_the_committed_rows(subset):
    committed = json.loads(COMMITTED.read_text())["rows"][:SUBSET]
    strip = lambda r: {k: v for k, v in r.items() if k != "ms"}          # timing is the machine's  # noqa: E731
    assert [strip(r) for r in subset["rows"]] == [strip(r) for r in committed]


@needs_gcc
def test_a_frame_costs_the_host_a_few_hundred_milliseconds_at_most(subset):
    assert subset["person_find_ms"]["max"] < 1000.0         # a loose bound for a loaded laptop, not a QNX number


# ---- 4. the committed numbers ----------------------------------------------------------------------

def committed():
    return json.loads(COMMITTED.read_text())


def test_the_committed_file_is_small_and_has_the_shape_of_a_run():
    assert COMMITTED.stat().st_size < 100_000
    d = committed()
    assert d["v"] == 1 and d["scenes"] == len(d["rows"]) == 50
    assert [r["scene"] for r in d["rows"]] == pe.scene_ids()[:50]


def test_the_committed_summary_is_what_the_committed_rows_add_up_to():
    d = committed()
    assert pe.summarise(d["rows"], d["blob_min_pts"]) == d


def test_the_committed_run_names_no_person_where_there_is_none_and_finds_them_where_there_is():
    d = committed()
    assert d["no_person_all_tracked"]["false_alarms"] == 0
    assert d["no_person_biggest_untracked"]["false_alarms"] == 0
    assert d["with_person"]["hits"] == d["with_person"]["frames"]
    assert d["with_person"]["kind_right"] >= d["with_person"]["frames"] - 2
    assert d["no_person_biggest_untracked"]["blob_false_alarms"] > 0


def test_the_committed_file_holds_no_path_or_key_text():
    text = COMMITTED.read_text()
    for needle in ("C:\\", "/home/", "api_key", "API_KEY", "AIza", "sk-"):
        assert needle not in text
    assert math.isfinite(committed()["person_find_ms"]["mean"])
