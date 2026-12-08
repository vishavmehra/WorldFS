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
    assert len(refusals) == 80 and all(e["no_motion"] is True for e in refusals)
