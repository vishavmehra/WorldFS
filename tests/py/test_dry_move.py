"""Dry run of the walkthrough's first move, `mv /world/shelf/gear /world/orders/1042/`, on the host.

The real planner and referee (C, built with gcc into a temporary folder) plan the move from a
scene block filled with the plant's truth; a Python stand-in for the 1 kHz controller streams the
trajectory to the MuJoCo plant in lock-step. The success criteria are fixed in tests/dry/dry_move.py
and are applied to the truth MuJoCo holds after the move. See tests/dry/run_moves.py for the table.
Skipped, with the reason, when gcc or mujoco is missing.
"""
import sys
import time
from pathlib import Path

import pytest

pytest.importorskip("mujoco", reason="MuJoCo is not installed: the plant cannot run")

DRY = Path(__file__).resolve().parents[1] / "dry"
sys.path.insert(0, str(DRY))

import dry_native  # noqa: E402

if not dry_native.have_gcc():
    pytest.skip("gcc is not on PATH: the planner cannot be built as a shared library",
                allow_module_level=True)

import dry_move  # noqa: E402

WALKTHROUGH_OBJ, WALKTHROUGH_DST = dry_move.WALKTHROUGH_MOVE
LOCKSTEP_BUDGET_S = 60.0


@pytest.fixture(scope="module")
def native():
    """Builds (or finds) the library outside any timed test; checks every struct size."""
    return dry_native.native()


def test_struct_mirrors_match_the_headers(native):
    """The ctypes mirrors are the sizes shm.h pins with _Static_assert, and the library agrees
    about the rest. A mismatch raises LayoutError in native(); this makes it a visible test."""
    for name, size in dry_native.SHM_SIZES.items():
        assert getattr(dry_native, name) is not None
        assert dry_native.sizeof(getattr(dry_native, name)) == size, name
    assert native.dry_size_of(b"wfs_move_req_t") == dry_native.sizeof(dry_native.MoveReq)


def test_referee_approves_the_walkthrough_move(native):
    p = dry_move.plant_mod.Plant(dry_move.SCENE_XML)
    verdict = dry_move.referee_verdict(dry_move.World(p), WALKTHROUGH_OBJ, WALKTHROUGH_DST)
    assert verdict["err"] == 0, f"{verdict['check']}: {verdict['why']}"


def test_walkthrough_move_in_physics(native, tmp_path):
    """The whole move, planner to MuJoCo truth, within the lock-step budget. Plan and physics
    criteria are the fixed ones: centre inside the tote's inner footprint, within 5 mm of the
    expected height, tilt under 10 degrees, no other object moved more than 5 mm."""
    t0 = time.perf_counter()
    r = dry_move.run_move(WALKTHROUGH_OBJ, WALKTHROUGH_DST, out_dir=tmp_path)
    wall = time.perf_counter() - t0
    assert wall < LOCKSTEP_BUDGET_S, f"{wall:.1f} s wall"
    assert list(tmp_path.glob("*.json")), "no JSON result written"
    stopped = sorted({(g["failed_stage"], *[(n["obstacle"], round(1000 * n["clearance_m"], 1))
                                            for n in g.get("nearest", [])[:1]])
                      for g in r["plan"].get("diag", {}).get("grasps", [])})
    assert r["stage"] == "physics", (
        f"stopped at {r['stage']}: planner said {r['plan']['name']}; per grasp candidate "
        f"(stage, nearest obstacle, clearance mm): {stopped}")
    ph = r["physics"]
    assert ph["checks"] == {"inside_footprint": True, "rests_on_floor": True, "tilt_ok": True,
                            "others_still": True}, (
        f"final {ph['final_xyz']}, rest z {ph['rest_z']}, tilt {ph['tilt_deg']:.1f} deg, "
        f"slip/drop {ph['n_slip']}/{ph['n_drop']}, others moved {ph['others_moved_max_m']:.4f} m")
    assert r["success"]


def test_lockstep_runs_are_identical(native):
    """Two runs of a move that the planner does plan end in the same trajectory and the same
    MuJoCo state, bit for bit (the plant is deterministic in lock-step, and so is the planner)."""
    a = dry_move.run_move("oil-bottle", "orders/1044")
    b = dry_move.run_move("oil-bottle", "orders/1044")
    assert a["stage"] == b["stage"] == "physics", (a["stage"], b["stage"])
    assert a["sample_hash"] == b["sample_hash"]
    assert a["physics"]["state_hash"] == b["physics"]["state_hash"]
    assert a["physics"]["max_track_err_rad"] == b["physics"]["max_track_err_rad"]
