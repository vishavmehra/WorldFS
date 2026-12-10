"""Fits the grasp-quality model (P1-21) and writes what the target needs.

Reads data/grasp_labels.csv (made by grasp_sim.py), splits it BY OBJECT so that no object is in
both parts, fits a logistic regression on hand-built features with numpy, and writes
  qnx/plan/grasp_model.gen.h   the weights, for qnx/plan/grasp_score.c
  data/grasp_eval.json         every number the held-out part gives, and the baselines

The features are a function of what the target knows about a candidate: the fitted primitive, its
mass, the class's fill factor, the grip force, the position error, and the grasp's own width,
margin, depth and skew. qnx/plan/grasp_score.c computes the same list; tests/py/test_grasp_learn.py
checks the two agree.

CLI: python host/coproc/grasp_fit.py [--labels data/grasp_labels.csv] [--seed 7]
"""
import argparse
import json
import math
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import grasp_sim  # noqa: E402

G = 9.81
MU = 1.0                      # the pad's friction coefficient, the larger of pad and object
PAD_HALF_M = grasp_sim.PAD_HALF_Z_M
GRIP_MAX_M = grasp_sim.GRIP_MAX_M
FORCE_N = grasp_sim.FORCE_N
MODEL_VERSION = 1
# The ranges the labels cover. A value outside them is cut to the edge, so the scorer never
# extrapolates (the weights say nothing about a 10 kg object or a 5 cm position error).
SIGMA_MAX_M, LOAD_MAX, FILL_MIN = 0.010, 4.0, 0.10
NAMES = ["bias", "is_box", "is_cylinder", "width", "margin", "depth_frac", "depth_off_mid2",
         "pad_overlap", "ln_load", "fill", "hollow_wide", "tall", "skew", "pos_sd",
         "hollow_pos_sd", "force", "sphere_depth", "hollow_depth"]
NFEAT = len(NAMES)


def features(shape, sx, sz, mass, fill, force, sigma, width, margin, depth, skew):
    """The feature vector of one candidate. Mirrors graspq_features() in grasp_score.c."""
    h = 2 * sx if shape == 2 else sz
    fill = min(max(fill, FILL_MIN), 1.0)
    sigma = min(max(sigma, 0.0), SIGMA_MAX_M)
    frac = depth / h
    overlap = max(0.0, min(depth + PAD_HALF_M, h) - max(depth - PAD_HALF_M, 0.0)) / (2 * PAD_HALF_M)
    load = min(mass * G / (2 * MU * force), LOAD_MAX)
    hollow = 1.0 - fill
    return [1.0, float(shape == 0), float(shape == 1), width / GRIP_MAX_M, margin / 0.04, frac,
            4.0 * (frac - 0.5) ** 2, overlap, math.log1p(load), fill,
            hollow * width / GRIP_MAX_M, min(h / width, 6.0) / 6.0, skew, sigma / 0.01,
            hollow * sigma / 0.01, force / FORCE_N, float(shape == 2) * frac, hollow * frac]


def matrix(rows):
    x = np.array([features(r["shape"], r["sx"], r["sz"], r["mass"], r["fill"], r["force"],
                           r["sigma"], r["width"], r["margin"], r["depth"], r["skew"])
                  for r in rows])
    return x, np.array([r["label"] for r in rows], float)


def sigmoid(z):
    return 1.0 / (1.0 + np.exp(-np.clip(z, -35, 35)))


def fit_logistic(x, y, lam, iters=60):
    """L2-regularised logistic regression by Newton steps. The bias is not penalised."""
    w = np.zeros(x.shape[1])
    pen = lam * np.eye(x.shape[1])
    pen[0, 0] = 0.0
    for _ in range(iters):
        p = sigmoid(x @ w)
        grad = x.T @ (p - y) + pen @ w
        hess = (x * (p * (1 - p))[:, None]).T @ x + pen + 1e-9 * np.eye(x.shape[1])
        step = np.linalg.solve(hess, grad)
        w -= step
        if np.max(np.abs(step)) < 1e-10:
            break
    return w


def log_loss(p, y):
    p = np.clip(p, 1e-9, 1 - 1e-9)
    return float(-np.mean(y * np.log(p) + (1 - y) * np.log(1 - p)))


def auc(p, y):
    """Probability that a held candidate scores above a dropped one (ties count half)."""
    pos, neg = p[y == 1], p[y == 0]
    if len(pos) == 0 or len(neg) == 0:
        return float("nan")
    gt = (pos[:, None] > neg[None, :]).sum() + 0.5 * (pos[:, None] == neg[None, :]).sum()
    return float(gt / (len(pos) * len(neg)))


def split_by_object(rows, seed, held_frac=0.3):
    ids = sorted({r["obj"] for r in rows})
    rng = np.random.default_rng(seed)
    held = set(rng.permutation(ids)[: int(round(held_frac * len(ids)))].tolist())
    tr = [r for r in rows if r["obj"] not in held]
    te = [r for r in rows if r["obj"] in held]
    return tr, te


def choose_lambda(rows, seed, lams=(0.01, 0.1, 1.0, 10.0), folds=5):
    """Cross-validated log loss on the training objects, folds cut by object."""
    ids = sorted({r["obj"] for r in rows})
    fold_of = {o: i % folds for i, o in enumerate(np.random.default_rng(seed).permutation(ids))}
    best = (None, 1e9)
    for lam in lams:
        losses = []
        for k in range(folds):
            a = [r for r in rows if fold_of[r["obj"]] != k]
            b = [r for r in rows if fold_of[r["obj"]] == k]
            xa, ya = matrix(a)
            xb, yb = matrix(b)
            losses.append(log_loss(sigmoid(xb @ fit_logistic(xa, ya, lam)), yb))
        m = float(np.mean(losses))
        if m < best[1]:
            best = (lam, m)
    return best


def best_stump(x, y):
    """The best single-feature threshold rule on the training part: (accuracy, feature, thr, sign)."""
    best = (max(y.mean(), 1 - y.mean()), None, None, 1)
    for j in range(1, x.shape[1]):
        for t in np.unique(np.quantile(x[:, j], np.linspace(0.02, 0.98, 49))):
            for sign in (1, -1):
                pred = (sign * (x[:, j] - t) >= 0).astype(float)
                acc = float(np.mean(pred == y))
                if acc > best[0]:
                    best = (acc, NAMES[j], float(t), sign)
    return best


def top1(rows, score_of):
    """For each object with at least two candidates, one of them held and one dropped, the
    fraction whose top-ranked candidate (by score_of, ties: first) is held."""
    by = {}
    for r in rows:
        by.setdefault(r["obj"], []).append(r)
    hit = n = 0
    for cands in by.values():
        labels = [c["label"] for c in cands]
        if len(cands) < 2 or sum(labels) == 0 or sum(labels) == len(labels):
            continue
        n += 1
        hit += max(cands, key=score_of)["label"]      # the first of equal scores wins
    return hit, n


def heuristic_score(r):
    """The planner's current order: widest margin first, then the yaw nearest the wrist (0)."""
    return (r["margin"], -abs(r["yaw"]))


def header_text(w, lam, meta):
    nums = ",\n".join("    " + ", ".join(f"{v:.17g}" for v in w[i:i + 3]) for i in range(0, len(w), 3))
    names = " ".join(NAMES)
    return f"""/* qnx/plan/grasp_model.gen.h -- GENERATED by host/coproc/grasp_fit.py, do not edit.
 *
 * Logistic-regression weights of the grasp-quality model (P1-21): the probability that a top-down
 * pinch holds the object through a lift and a carry. Trained on {meta['n_train']} MuJoCo rollouts
 * of {meta['n_train_objects']} objects, checked on {meta['n_test']} rollouts of {meta['n_test_objects']} objects the fit
 * never saw (data/grasp_eval.json). L2 strength {lam}. Feature order:
 *   {names}
 * The features are defined in grasp_score.c and in grasp_fit.py:features(); the two must agree.
 */
#ifndef WFS_GRASP_MODEL_GEN_H
#define WFS_GRASP_MODEL_GEN_H

#define WFS_GRASPQ_MODEL_VERSION {MODEL_VERSION}
#define WFS_GRASPQ_NFEAT {NFEAT}

/* What the features were defined with (grasp_fit.py): the pad's half height, the friction
 * coefficient and gravity of the load feature, and the edges that inputs are cut to. */
#define WFS_GRASPQ_PAD_HALF_M {PAD_HALF_M!r}
#define WFS_GRASPQ_MU {MU!r}
#define WFS_GRASPQ_G {G!r}
#define WFS_GRASPQ_GRIP_MAX_M {GRIP_MAX_M!r}
#define WFS_GRASPQ_FORCE_REF_N {FORCE_N!r}
#define WFS_GRASPQ_SIGMA_MAX_M {SIGMA_MAX_M!r}
#define WFS_GRASPQ_LOAD_MAX {LOAD_MAX!r}
#define WFS_GRASPQ_FILL_MIN {FILL_MIN!r}

static const double WFS_GRASPQ_W[WFS_GRASPQ_NFEAT] = {{
{nums}
}};

#endif /* WFS_GRASP_MODEL_GEN_H */
"""


def evaluate(rows, seed):
    tr, te = split_by_object(rows, seed)
    lam, cv = choose_lambda(tr, seed)
    xtr, ytr = matrix(tr)
    xte, yte = matrix(te)
    w = fit_logistic(xtr, ytr, lam)
    pte = sigmoid(xte @ w)
    acc = float(np.mean((pte >= 0.5) == (yte == 1)))
    pos = float(yte.mean())
    stump = best_stump(xtr, ytr)
    sp = (stump[1] is not None)
    if sp:
        j = NAMES.index(stump[1])
        stump_acc = float(np.mean((stump[3] * (xte[:, j] - stump[2]) >= 0) == (yte == 1)))
    else:
        stump_acc = max(pos, 1 - pos)
    idx = {id(r): i for i, r in enumerate(te)}
    model_hit, n_rank = top1(te, lambda r: pte[idx[id(r)]])
    heur_hit, _ = top1(te, heuristic_score)
    first_hit, _ = top1(te, lambda r: -idx[id(r)])
    fam = {}
    for f in sorted({r["family"] for r in te}):
        sel = [i for i, r in enumerate(te) if r["family"] == f]
        fam[f] = dict(n=len(sel), held_rate=float(yte[sel].mean()),
                      model_accuracy=float(np.mean((pte[sel] >= 0.5) == (yte[sel] == 1))),
                      all_held_accuracy=float(yte[sel].mean()))
    odd = [i for i, r in enumerate(te) if r["family"] in ("taper", "stepped", "ell", "egg")]
    meta = dict(n_train=len(tr), n_test=len(te),
                n_train_objects=len({r["obj"] for r in tr}),
                n_test_objects=len({r["obj"] for r in te}))
    report = dict(
        model_version=MODEL_VERSION, seed=seed, features=NAMES, lambda_l2=lam, cv_log_loss=cv,
        **meta,
        held_out=dict(
            held_rate=pos, accuracy_model=acc, accuracy_all_held=max(pos, 0.0),
            accuracy_best_single_rule=stump_acc,
            best_single_rule=dict(feature=stump[1], threshold=stump[2], sign=stump[3]),
            auc_model=auc(pte, yte), log_loss_model=log_loss(pte, yte),
            log_loss_constant=log_loss(np.full_like(yte, float(ytr.mean())), yte),
            odd_shapes=dict(n=len(odd), accuracy_model=float(np.mean((pte[odd] >= 0.5) == (yte[odd] == 1))),
                            accuracy_all_held=float(yte[odd].mean())),
            ranking=dict(objects=n_rank, top1_model=model_hit / n_rank,
                         top1_current_order=heur_hit / n_rank, top1_first_listed=first_hit / n_rank),
            by_family=fam),
        weights=dict(zip(NAMES, [float(v) for v in w])))
    return w, lam, meta, report


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--labels", type=Path, default=ROOT / "data" / "grasp_labels.csv")
    ap.add_argument("--seed", type=int, default=7)
    ap.add_argument("--header", type=Path, default=ROOT / "qnx" / "plan" / "grasp_model.gen.h")
    ap.add_argument("--report", type=Path, default=ROOT / "data" / "grasp_eval.json")
    a = ap.parse_args(argv)
    rows = grasp_sim.read_csv(a.labels)
    w, lam, meta, report = evaluate(rows, a.seed)
    # The shipped weights are the ones the report measures: fitted on the training objects only.
    a.header.write_text(header_text(w, lam, meta), newline="\n")
    a.report.write_text(json.dumps(report, indent=1) + "\n", newline="\n")
    ho = report["held_out"]
    print(f"held out {meta['n_test']} rollouts of {meta['n_test_objects']} objects")
    print(f"accuracy: model {ho['accuracy_model']:.3f}  all-held {ho['accuracy_all_held']:.3f}  "
          f"best single rule {ho['accuracy_best_single_rule']:.3f}")
    print(f"auc {ho['auc_model']:.3f}  top-1: model {ho['ranking']['top1_model']:.3f}  "
          f"current order {ho['ranking']['top1_current_order']:.3f}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
