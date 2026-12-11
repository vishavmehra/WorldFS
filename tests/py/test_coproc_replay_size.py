"""Replay: a size key tells two objects of the same shape and colour word apart.

The bench's grey bracket and its grey motor are both "box grey" to a stub keyed by shape and colour,
and a stub can name only one of them. The live model is given the measured sizes with the crop; so
the replay cache is too, when the caller hands them over: a key "<class> <color> <a> <b> <c>"
(metres) is found by the nearest sizes, ahead of the plain stub key and after the crop's hash.
"""
import hashlib
import json
import shutil
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host" / "coproc"))

import replay  # noqa: E402
from replay import Cache, SIZE_TOL_M, parse_size_key, size_key  # noqa: E402


def entry(label, fragile=False):
    return {"label": label, "conf": 0.9, "fragile": fragile, "mass_kg": None}


def make_cache(tmp_path, labels):
    doc = {"v": 1, "stub": True, "_meta": {"prompt_version": 1}, "entries": labels}
    (tmp_path / "labels.json").write_text(json.dumps(doc), encoding="utf-8")
    shutil.copy(ROOT / "data" / "cache" / "agent.json", tmp_path / "agent.json")
    return Cache(tmp_path)


BRACKET = ("0.0584", "0.0392", "0.0499")
MOTOR = ("0.0932", "0.0782", "0.0799")


@pytest.fixture
def cache(tmp_path):
    return make_cache(tmp_path, {
        "box grey": entry("bracket"),
        size_key("box", "grey", BRACKET): entry("bracket"),
        size_key("box", "grey", MOTOR): entry("motor"),
        size_key("cylinder", "grey", ("0.0221", "0.0221", "0.0190")): entry("gear"),
        size_key("cylinder", "blue", ("0.0120", "0.0120", "0.0600")): entry("vial", True),
    })


def test_same_shape_and_colour_word_are_told_apart_by_size(cache):
    assert cache.label(b"x", "box", "grey", BRACKET)["label"] == "bracket"
    assert cache.label(b"x", "box", "grey", MOTOR)["label"] == "motor"
    assert cache.label(b"x", "box", "grey")["label"] == "bracket"      # no sizes: the stub key


def test_the_order_of_the_axes_does_not_matter(cache):
    assert cache.label(b"x", "box", "grey", ("0.0499", "0.0584", "0.0392"))["label"] == "bracket"
    assert cache.label(b"x", "box", "grey", ("0.0799", "0.0932", "0.0782"))["label"] == "motor"


def test_a_measurement_a_little_off_still_finds_its_key(cache):
    off = SIZE_TOL_M * 0.9
    assert cache.label(b"x", "box", "grey", [float(v) + off for v in MOTOR])["label"] == "motor"
    assert cache.label(b"x", "box", "grey", [float(v) - off for v in BRACKET])["label"] == "bracket"


def test_sizes_beyond_the_tolerance_fall_back_to_the_stub_key(cache):
    far = ("0.2000", "0.2000", "0.2000")
    assert cache.label(b"x", "box", "grey", far)["label"] == "bracket"      # the stub key
    assert cache.label(b"x", "box", "black", far) is None                   # nothing at all
    assert cache.label(b"x", "sphere", "grey", ("0.0163",) * 3) is None


def test_a_shaded_colour_word_does_not_hide_a_gear(cache):
    """The gears in the totes read blue, and a blue cylinder is the vial: size decides."""
    gear = ("0.0221", "0.0221", "0.0190")
    assert cache.label(b"x", "cylinder", "blue", gear)["label"] == "gear"
    assert cache.label(b"x", "cylinder", "grey", gear)["label"] == "gear"
    assert cache.label(b"x", "cylinder", "blue", ("0.0121", "0.0121", "0.0605"))["label"] == "vial"


def test_the_same_colour_word_wins_when_two_sizes_are_both_in_reach(tmp_path):
    c = make_cache(tmp_path, {
        size_key("cylinder", "grey", ("0.0300", "0.0300", "0.0300")): entry("grey-one"),
        size_key("cylinder", "blue", ("0.0300", "0.0300", "0.0300")): entry("blue-one"),
    })
    assert c.label(b"x", "cylinder", "blue", ("0.03",) * 3)["label"] == "blue-one"
    assert c.label(b"x", "cylinder", "grey", ("0.03",) * 3)["label"] == "grey-one"


def test_the_nearer_size_beats_the_same_colour_word(tmp_path):
    """A sensor-box (black) and a bracket (grey) are 10 mm apart in length. A sensor-box that
    reads grey in a shaded spot is still nearer its own key."""
    c = make_cache(tmp_path, {
        size_key("box", "black", ("0.0688", "0.0496", "0.0399")): entry("sensor-box"),
        size_key("box", "grey", BRACKET): entry("bracket"),
    })
    assert c.label(b"x", "box", "grey", ("0.0690", "0.0494", "0.0401"))["label"] == "sensor-box"
    assert c.label(b"x", "box", "black", ("0.0586", "0.0390", "0.0500"))["label"] == "bracket"


def test_the_crop_hash_still_wins_over_every_size_key(cache, tmp_path):
    png = b"\x89PNG\r\n\x1a\nthe crop"
    c = make_cache(tmp_path, {
        hashlib.sha256(png).hexdigest(): entry("recorded"),
        size_key("box", "grey", MOTOR): entry("motor"),
    })
    assert c.label(png, "box", "grey", MOTOR)["label"] == "recorded"


@pytest.mark.parametrize("sizes", [("a", "b", "c"), ("0.1", "0.1"), ("nan", "0.1", "0.1"),
                                   ("inf", "0.1", "0.1"), None, 3.0])
def test_bad_sizes_never_match_and_never_raise(cache, sizes):
    assert cache.label(b"x", "box", "grey", sizes) == cache.labels["box grey"]    # the stub key


def test_only_five_word_keys_with_numbers_are_size_keys():
    assert parse_size_key("box grey 0.0932 0.0782 0.0799") == ("box", "grey", (0.0782, 0.0799, 0.0932))
    for key in ("box grey", "box grey 0.1 0.1", "thing grey 0.1 0.1 0.1", "box grey a b c",
                "box grey nan 0.1 0.1", "box grey -0.1 0.1 0.1", "x" * 64):
        assert parse_size_key(key) is None


def test_the_stub_table_of_the_repo_still_loads_and_has_no_size_keys():
    c = Cache(ROOT / "data" / "cache")
    assert c.by_size == []
    assert c.label(b"x", "cylinder", "grey", ("0.0221", "0.0221", "0.0190"))["label"] == "gear"


def test_the_label_module_exposes_a_tolerance_in_metres():
    assert 0.0 < replay.SIZE_TOL_M < 0.05
