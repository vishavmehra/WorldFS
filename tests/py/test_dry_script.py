"""The demo script of docs/demo.md against the real referee, command by command, and the demo move
under small start-pose noise. See tests/dry/dry_script.py for what each pass does and
tests/dry/run_moves.py (--script demo, --noise N) for the full tables.

Skipped, with the reason, when gcc or mujoco is missing. A red test here is a finding about the
script, the scene or the planner, not about the harness; do not loosen it.
"""
import sys
from pathlib import Path

import pytest

pytest.importorskip("mujoco", reason="MuJoCo is not installed: the plant cannot run")

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "dry"))

import dry_native  # noqa: E402

if not dry_native.have_gcc():
    pytest.skip("gcc is not on PATH: the planner cannot be built as a shared library",
                allow_module_level=True)

import dry_move  # noqa: E402
import dry_script  # noqa: E402

REHEARSED = [s for s in dry_script.DEMO if s.kind == "mv"]     # cp and rm are the tree's alone
NOISE_RUNS = 3          # run_moves.py --noise 20 is the full test


@pytest.fixture(scope="module")
def paper():
    dry_native.native()
    return {r["id"]: r for r in dry_script.paper_pass(dry_script.DEMO)}


@pytest.mark.parametrize("step", REHEARSED, ids=lambda s: s.id)
def test_the_script_gets_the_outcome_it_promises(step, paper):
    """The referee, asked in script order, says what the script says (an errno name, or ok)."""
    got = paper[step.id]
    said = "ok" if got["state"] == "approved" else got["err"]
    why = got.get("why") or (got.get("referee") or {}).get("why", "")
    assert said == step.expect, (
        f"`{step.cmd}`: script says {step.expect}, referee says {said} {why}")


@pytest.mark.parametrize("seed", range(1, NOISE_RUNS + 1))
def test_demo_move_survives_start_pose_noise(seed):
    """Scene 3 with every object moved by up to 2 mm and 2 degrees (seeded) still works."""
    obj, dst = "gear", "orders/1043"
    r = dry_move.run_move(obj, dst, noise_seed=seed)
    assert r["stage"] == "physics", f"seed {seed}: stopped at {r['stage']}: {r['fail']}"
    ph = r["physics"]
    assert r["success"], f"seed {seed}: {ph['checks']}, final {ph['final_xyz']}"
