"""The scoring rules of tests/scoring/score_scenes.py, on made-up numbers (no simulator, no C)."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scoring"))
import score_scenes as ss  # noqa: E402


def test_nearest_rank_is_ceil_n_p():
    v = list(range(1, 101))
    assert ss.nearest_rank(v, 0.5) == 50
    assert ss.nearest_rank(v, 0.95) == 95
    assert ss.nearest_rank([7], 0.99) == 7
    assert ss.nearest_rank([], 0.5) is None


def test_half_extent_follows_the_shm_size_convention():
    assert ss.largest_half_extent("sphere", [0.04, 0.04, 0.04]) == 0.04
    assert ss.largest_half_extent("cylinder", [0.0125, 0.0125, 0.06]) == 0.03   # half the height
    assert ss.largest_half_extent("box", [0.10, 0.06, 0.04]) == 0.05


def test_match_is_nearest_first_one_detection_per_object():
    truth = [{"centre": [0, 0, 0], "radius": 0.02}, {"centre": [0.04, 0, 0], "radius": 0.02}]
    dets = [[0.035, 0, 0], [0.5, 0, 0]]
    # both objects reach the first detection; the nearer one (object 1) gets it, object 0 is missed
    assert ss.match(truth, dets) == {1: 0}


def test_match_refuses_a_detection_beyond_the_radius():
    truth = [{"centre": [0, 0, 0], "radius": 0.01}]
    assert ss.match(truth, [[0.05, 0, 0]]) == {}
    assert ss.match(truth, [[0.039, 0, 0]]) == {0: 0}


def test_box_size_error_ignores_a_swapped_footprint():
    assert ss.size_errors_mm("box", [0.10, 0.06, 0.04], [0.06, 0.10, 0.04]) == [0.0, 0.0, 0.0]
    e = ss.size_errors_mm("cylinder", [0.0125, 0.0125, 0.06], [0.0135, 0.0125, 0.058])
    assert [round(x, 3) for x in e] == [1.0, 0.0, 2.0]


def test_summary_counts_and_verdict():
    rows = [
        {"scene": "a", "status": "matched", "pos_err_mm": 2.0, "size_err_mm": [1, 2, 3], "shape_ok": True},
        {"scene": "a", "status": "matched", "pos_err_mm": 20.0, "size_err_mm": [4, 5, 6], "shape_ok": False},
        {"scene": "a", "status": "missed"},
        {"scene": "b", "status": "false"},
    ]
    s = ss.summarise(rows)
    assert (s["truth_objects"], s["matched"], s["detections"], s["false_objects"]) == (3, 2, 3, 1)
    assert abs(s["detection_rate"] - 2 / 3) < 1e-9
    assert s["pos_median_mm"] == 2.0 and s["pos_p95_mm"] == 20.0
    assert s["shape_rate"] == 0.5
    v = ss.verdict(s)
    assert v["detection"] is False and v["shape"] is False and all(isinstance(x, bool) for x in v.values())
