"""Learned grasping (P1-21): the labeller, the fit, the numbers it reports, and the C scorer.

Four things are pinned:
  * the rollout hand uses the plant's gripper law and force limits, and the labels agree with
    physics on cases that can be worked out (a light cylinder at 20 N holds; the same at 0.5 N
    does not; a box pinched on its diagonal turns out of the pads);
  * data/grasp_labels.csv is what the fit reads, and re-running the fit reproduces
    data/grasp_eval.json and qnx/plan/grasp_model.gen.h exactly (no number in the report is
    hand-typed);
  * the held-out claims: the model beats accepting every candidate and beats the best single
    rule, on objects the fit never saw, and its top choice beats the planner's current order;
  * qnx/plan/grasp_score.c gives the same probability as the Python reference, on 200 held-out
    candidates, to 1e-9.
"""
import json
import re
import shutil
import subprocess
import sys

import numpy as np
import pytest

import cfg
import plant

sys.path.insert(0, str(cfg.REPO / "host" / "coproc"))
import grasp_fit  # noqa: E402
import grasp_sim  # noqa: E402

ROOT = cfg.REPO
LABELS = ROOT / "data" / "grasp_labels.csv"
REPORT = ROOT / "data" / "grasp_eval.json"
HEADER = ROOT / "qnx" / "plan" / "grasp_model.gen.h"


# ---- the labeller ------------------------------------------------------------------------------

def test_the_rollout_hand_is_the_plants_hand():
    assert (grasp_sim.GRIP_KP, grasp_sim.GRIP_KD, grasp_sim.GRIP_V_MAX) == (
        plant.GRIP_KP, plant.GRIP_KD, plant.GRIP_V_MAX)
    assert grasp_sim.PAD_CONDIM == plant.PAD_CONDIM
    from scene import FRICTION, IMPRATIO, SOLIMP
    assert (grasp_sim.FRICTION, grasp_sim.SOLIMP, grasp_sim.IMPRATIO) == (
        FRICTION, SOLIMP, IMPRATIO)


def cylinder(r=0.03, h=0.05, mass=0.3):
    o = grasp_sim.Obj("cylinder", "cylinder", (r, r, h), mass, 1.0, sigma=0.0)
    o.geoms = [("cylinder", (r, h / 2), (0, 0, 0), None, np.pi * r * r * h)]
    return o


def pinch(o, force=20.0, frac=0.5, yaw=0.0):
    h = grasp_sim.height(o)
    return grasp_sim.Cand(yaw=yaw, tool_z=h - frac * h, force=force, dx=0.0, dy=0.0)


def test_a_light_cylinder_held_at_the_planners_force_is_held():
    label, met = grasp_sim.rollout(cylinder(), pinch(cylinder()))
    assert label == 1 and met["rise"] > 0.9 * grasp_sim.LIFT_M and met["slip"] < 0.005


def test_the_same_cylinder_at_a_force_friction_cannot_hold_is_dropped():
    # 2 x mu x F = 1 N of friction against 2.9 N of weight
    label, met = grasp_sim.rollout(cylinder(), pinch(cylinder(), force=0.5))
    assert label == 0 and met["slip"] > grasp_sim.SLIP_MAX_M


def test_a_box_pinched_on_its_diagonal_is_not_held():
    # long thin block: 0.07 m across its length, 0.0707 m across the diagonal. A near-square
    # block rotates square to the pads and is held, so the case needs an elongated one
    o = grasp_sim.Obj("box", "box", (0.07, 0.03, 0.06), 0.2, 1.0, sigma=0.0)
    o.geoms = [("box", (0.035, 0.015, 0.03), (0, 0, 0), None, 0.07 * 0.03 * 0.06)]
    aligned, _ = grasp_sim.rollout(o, pinch(o, yaw=0.0))
    diagonal, _ = grasp_sim.rollout(o, pinch(o, yaw=np.pi / 4))
    assert (aligned, diagonal) == (1, 0)


def test_a_rollout_is_repeatable():
    o = cylinder()
    assert grasp_sim.rollout(o, pinch(o)) == grasp_sim.rollout(o, pinch(o))


def test_every_family_makes_an_object_the_scene_can_hold():
    rng = np.random.default_rng(3)
    for fam in grasp_sim.FAMILIES:
        o = grasp_sim.make_object(rng, fam)
        assert o.shape in ("box", "cylinder", "sphere") and 0 < o.fill <= 1.0 and o.mass > 0
        narrowest = min(o.size[:2]) if o.shape == "box" else 2 * o.size[0]
        assert grasp_sim.GRIP_MIN_M <= narrowest <= grasp_sim.GRIP_MAX_M and o.size[2] > 0


# ---- the data and the fit ----------------------------------------------------------------------

@pytest.fixture(scope="module")
def rows():
    return grasp_sim.read_csv(LABELS)


@pytest.fixture(scope="module")
def fitted(rows):
    return grasp_fit.evaluate(rows, seed=7)


def test_the_label_file_has_both_outcomes_in_every_family(rows):
    assert len(rows) >= 3000
    for fam in grasp_sim.FAMILIES:
        labels = {r["label"] for r in rows if r["family"] == fam}
        assert labels == {0, 1}, fam
    assert 0.4 < np.mean([r["label"] for r in rows]) < 0.7


def test_no_object_is_on_both_sides_of_the_split(rows):
    tr, te = grasp_fit.split_by_object(rows, 7)
    assert not {r["obj"] for r in tr} & {r["obj"] for r in te}
    assert abs(len({r["obj"] for r in te}) / len({r["obj"] for r in rows}) - 0.3) < 0.02


def close(a, b, path="report"):
    """Equal as JSON, floats to 1e-9: another machine's linear algebra may differ in the last bit."""
    if isinstance(a, dict):
        assert a.keys() == b.keys(), path
        for k in a:
            close(a[k], b[k], f"{path}.{k}")
    elif isinstance(a, list):
        assert len(a) == len(b), path
        for i, (x, y) in enumerate(zip(a, b)):
            close(x, y, f"{path}[{i}]")
    elif isinstance(a, float) or isinstance(b, float):
        assert a == pytest.approx(b, rel=1e-9, abs=1e-9), path
    else:
        assert a == b, path


def test_the_report_is_what_the_fit_gives(fitted):
    _w, _lam, _meta, report = fitted
    close(json.loads(json.dumps(report)), json.loads(REPORT.read_text()))


def test_the_header_holds_the_weights_of_the_report(fitted):
    w, *_ = fitted
    text = HEADER.read_text()
    body = text[text.index("WFS_GRASPQ_W["):]
    nums = [float(v) for v in re.findall(r"-?\d+\.\d+(?:e[+-]?\d+)?|-?\d+e[+-]?\d+", body)]
    assert len(nums) == grasp_fit.NFEAT
    np.testing.assert_allclose(nums, w, rtol=1e-15, atol=0)
    assert f"WFS_GRASPQ_NFEAT {grasp_fit.NFEAT}" in text


def test_the_model_beats_every_baseline_on_objects_it_never_saw(fitted):
    ho = fitted[3]["held_out"]
    assert ho["accuracy_model"] >= 0.75
    assert ho["accuracy_model"] >= ho["accuracy_all_held"] + 0.15     # the planner's "every fit is good"
    assert ho["accuracy_model"] >= ho["accuracy_best_single_rule"] + 0.08
    assert ho["auc_model"] >= 0.80
    assert ho["log_loss_model"] < ho["log_loss_constant"] - 0.1


def test_the_models_first_choice_holds_more_often_than_the_current_order(fitted):
    rank = fitted[3]["held_out"]["ranking"]
    assert rank["objects"] >= 80
    assert rank["top1_model"] >= rank["top1_current_order"] + 0.10
    assert rank["top1_model"] >= rank["top1_first_listed"]


def test_the_model_helps_on_the_odd_shapes_too(fitted):
    odd = fitted[3]["held_out"]["odd_shapes"]
    assert odd["accuracy_model"] >= odd["accuracy_all_held"] + 0.15


# ---- the C scorer agrees -----------------------------------------------------------------------

SHIM = r"""
#include <stdio.h>
#include "grasp_score.h"
int main(void) {
    wfs_graspq_in_t in = {0};
    unsigned shape;
    double s0, s2;
    while (scanf("%u %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf", &shape, &s0, &s2, &in.mass_kg,
                 &in.fill, &in.force_n, &in.pos_sd_m, &in.width_m, &in.margin_m, &in.depth_m,
                 &in.skew) == 11) {
        in.shape = shape;
        in.size[0] = in.size[1] = s0;
        in.size[2] = s2;
        printf("%.17g\n", graspq_prob_in(&in));
    }
    return 0;
}
"""


@pytest.mark.skipif(shutil.which("gcc") is None, reason="needs gcc")
def test_the_c_scorer_gives_the_python_probability(rows, fitted, tmp_path):
    w = fitted[0]
    _tr, te = grasp_fit.split_by_object(rows, 7)
    te = te[:: max(1, len(te) // 200)][:200]
    src = tmp_path / "shim.c"
    src.write_text(SHIM)
    exe = tmp_path / ("shim.exe" if sys.platform == "win32" else "shim")
    cmd = ["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-I", "qnx/common",
           "-I", "qnx/plan", "-o", str(exe), str(src), "qnx/plan/grasp_score.c",
           "qnx/plan/grasp.c", "-lm"]
    r = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
    assert r.returncode == 0, r.stderr
    lines = "\n".join(
        f"{r_['shape']} {r_['sx']!r} {r_['sz']!r} {r_['mass']!r} {r_['fill']!r} {r_['force']!r} "
        f"{r_['sigma']!r} {r_['width']!r} {r_['margin']!r} {r_['depth']!r} {r_['skew']!r}"
        for r_ in te)
    out = subprocess.run([str(exe)], input=lines + "\n", capture_output=True, text=True, check=True)
    got = np.array([float(v) for v in out.stdout.split()])
    x, _y = grasp_fit.matrix(te)
    want = grasp_fit.sigmoid(x @ w)
    assert len(got) == len(te) >= 150
    np.testing.assert_allclose(got, want, rtol=0, atol=1e-9)
