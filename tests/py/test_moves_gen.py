"""The move set (testing.md 7): moves.yaml is valid and moves_cases.gen.h is not stale."""
import importlib.util

import pytest

import cfg

spec = importlib.util.spec_from_file_location("gen_moves", cfg.REPO / "tests" / "gen_moves.py")
gen = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gen)

MOVES = cfg.REPO / "tests" / "moves.yaml"
HEADER = cfg.REPO / "tests" / "unit" / "moves_cases.gen.h"


@pytest.fixture(scope="module")
def entries():
    return gen.yaml.safe_load(MOVES.read_text())


def test_moves_follow_the_table_and_the_scenes(entries):
    assert gen.validate(gen.World(cfg.REPO), entries) == []


def test_generated_header_is_current(entries):
    text = gen.write_header(gen.World(cfg.REPO), entries)
    assert HEADER.read_text().replace("\r\n", "\n") == text, "run: python tests/gen_moves.py"


def test_every_refusal_is_a_motionless_refusal(entries):
    refusals = [e for e in entries if e["expect"] != "ok"]
    core = [e for e in refusals if e["group"] not in gen.EXTRA["refuse"]]
    assert len(core) == 80, "testing.md 7: 80 should-refuse"
    assert len(refusals) == 80 + sum(gen.EXTRA["refuse"].values())      # D-117 adds three
    assert all(e["no_motion"] is True for e in refusals)


def _errors_for(entries, entry_id, **changes):
    e = dict(next(x for x in entries if x["id"] == entry_id), **changes)
    errs = []
    gen.check_entry(gen.World(cfg.REPO), e, errs)
    return errs


def test_a_stacking_destination_is_rejected(entries):
    """FS-54: a destination that is an object, not a container, is ENOTDIR from the tree."""
    errs = _errors_for(entries, "M-001", cmd="mv /world/shelf/upper/gear /world/shelf/lower/vial")
    assert any("FS-54" in x for x in errs), errs


def test_a_stability_entry_must_be_tall_and_thin(entries):
    stab = next(e for e in entries if e["group"] == "stability")
    assert _errors_for(entries, stab["id"]) == []
    wide = dict(stab["setup"]["resize"], size=[0.05, 0.05, 0.05])
    errs = _errors_for(entries, stab["id"], setup={"resize": wide})
    assert any("would stand" in x for x in errs), errs
    errs = _errors_for(entries, stab["id"], setup={})
    assert any("resizes the object" in x for x in errs), errs
