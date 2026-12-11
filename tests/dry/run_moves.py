"""Runs the dry-run moves of the warehouse scene and prints the results table.

    python tests/dry/run_moves.py [--runs 3] [--out DIR] [--only gear]
        [--grip-extra 0.02] [--opt cone=1]
    python tests/dry/run_moves.py --script walkthrough [--runs 3] [--out DIR]
    python tests/dry/run_moves.py --noise 20 [--move gear orders/1043] [--out DIR]

Every move is rehearsed from a fresh plant, --runs times. In lock-step the runs must come out
identical; the last column says whether they did. One JSON file per run goes into --out (a
temporary folder unless given). Exit status 0 when every move succeeded in physics.

--script walkthrough rehearses every command of docs/walkthrough.md against what the script promises (see
dry_script.py). --noise N runs the move N times, each with every object's start pose moved by up
to 2 mm and 2 degrees from the seed 1..N, and counts the successes.
"""
import argparse
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dry_move as dm  # noqa: E402
import dry_script as ds  # noqa: E402

# (object, destination). The first is the warehouse's first move. All are moves the referee should
# accept in the warehouse scene: shelf to tote, tote to tote, bench to shelf.
MOVES = [
    ("gear", "orders/1042"),            # the walkthrough move
    ("gear.2", "orders/1043"),          # shelf to tote
    ("bracket", "orders/1043"),
    ("sensor-box", "orders/1044"),
    ("oil-bottle", "orders/1044"),
    ("vial", "orders/1043"),            # fragile: slow, soft grip
    ("gear", "inbox"),                  # shelf to the inbox on the bench
    ("gear.3", "orders/1043"),          # tote to tote
    ("gear.6", "orders/1044"),          # tote to tote, the long way
    ("ball-bearing", "shelf/lower"),    # bench to shelf
    ("ball-bearing", "shelf/upper"),    # bench to shelf
]


def signature(r):
    """What must be equal between lock-step runs of the same move."""
    ph = r.get("physics", {})
    return (r["stage"], r.get("fail"), r.get("sample_hash"), ph.get("state_hash"),
            ph.get("max_track_err_rad"), ph.get("n_slip"), ph.get("n_drop"))


def failed_stage(plan):
    """The stage the most grasps got to before the planner gave up on them."""
    stages = [g["failed_stage"] for g in plan.get("diag", {}).get("grasps", [])]
    return max(set(stages), key=stages.count) if stages else "no grasp"


def row(rs):
    r = rs[0]
    same = all(signature(x) == signature(r) for x in rs)
    ref, plan, ph = r["referee"], r.get("plan"), r.get("physics")
    cells = [f"{r['object']} -> {r['dest']}"]
    if ref["err"] != 0:
        cells += [f"refused by referee ({ref['check']})"] + ["-"] * 6
    elif ph is None:
        cells += [f"plan refused {plan['name'].replace('WFS_SEG_ERR_', '')} "
                  f"({failed_stage(plan)})"] + ["-"] * 6
    else:
        cells += [f"planned ({plan['n_samples']} ms)",
                  "yes" if r["success"] else f"NO ({r['fail']})",
                  f"{1000 * ph['pos_err_m']:.1f} mm", f"{ph['tilt_deg']:.1f} deg",
                  f"{ph['max_track_err_rad']:.4f} rad",
                  f"{r['duration_s']:.2f} s", f"{ph['n_slip']}/{ph['n_drop']}"]
    cells.append("identical" if same else "DIFFER")
    return "| " + " | ".join(cells) + " |"


# The walkthrough move: scene 3 of docs/walkthrough.md after the ruling of 2026-12-09, and the north-star line
# of CLAUDE.md. Tote 1042 has one cell left, so this gear is what makes scene 4b's "full" true.
NOISE_MOVES = [dm.WALKTHROUGH_MOVE]


def noise_report(moves, n, out, grip_extra=0.0, opts=None):
    """n seeded runs per move. Returns True when all of them succeeded."""
    all_ok = True
    for obj, dst in moves:
        print(f"\n{obj} -> {dst}: {n} runs, every object moved by up to "
              f"{1000 * dm.NOISE_POS_M:.0f} mm and {dm.NOISE_YAW_DEG:.0f} deg (seed = run number)")
        print("| seed | planner | physics | position error | tilt | slip/drop |")
        print("| --- | --- | --- | --- | --- | --- |")
        ok = 0
        for seed in range(1, n + 1):
            r = dm.run_move(obj, dst, grip_extra, out, f"__noise{seed}", opts, noise_seed=seed)
            ph = r.get("physics")
            ok += r["success"]
            print(f"| {seed} | {ds._plan(r)} | {'yes' if r['success'] else 'NO'} | "
                  + (f"{1000 * ph['pos_err_m']:.1f} mm | {ph['tilt_deg']:.1f} deg | "
                     f"{ph['n_slip']}/{ph['n_drop']} |" if ph else "- | - | - |"), flush=True)
        print(f"{ok}/{n} succeeded")
        all_ok = all_ok and ok == n
    return all_ok


def script_report(name, runs, out, paper_only=False, stub=False):
    rows = ds.run_script(ds.WALKTHROUGH, runs=runs, out_dir=out, paper_only=paper_only or stub,
                         stub=stub)
    print(ds.paper_table(rows) if paper_only or stub else ds.table(rows))
    bad = [r["step"].id for r in rows if not r["verdict"].startswith(("PASS", "NOT"))]
    print(f"\n{len(rows) - len(bad)}/{len(rows)} commands as the script promises"
          + (f"; not: {', '.join(bad)}" if bad else ""))
    return not bad


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--runs", type=int, default=3)
    ap.add_argument("--out", default=None)
    ap.add_argument("--only", default=None, help="run only moves of this object")
    ap.add_argument("--grip-extra", type=float, default=0.0,
                    help="experiment: command the closed gripper this much tighter (m)")
    ap.add_argument("--script", choices=["walkthrough"], help="rehearse the docs/walkthrough.md script")
    ap.add_argument("--paper", action="store_true",
                    help="--script: the referee pass only (no planning, no physics)")
    ap.add_argument("--stub-l7", action="store_true",
                    help="--script: ... on the scene L7 announced (3 gears, solvent 100 mm); "
                    "implies --paper")
    ap.add_argument("--noise", type=int, metavar="N", help="N seeded noise runs of the move")
    ap.add_argument("--move", nargs=2, action="append", metavar=("OBJ", "DST"),
                    help="the move for --noise (default: the walkthrough move, both totes)")
    ap.add_argument("--opt", action="append", default=[], metavar="NAME=VALUE",
                    help="experiment: set a MuJoCo option (e.g. cone=1) on the plant's model")
    a = ap.parse_args(argv)
    opts = {k: (int(v) if v.lstrip("-").isdigit() else float(v))
            for k, v in (kv.split("=", 1) for kv in a.opt)}
    out = Path(a.out) if a.out else Path(tempfile.mkdtemp(prefix="wfs_dry_"))
    print(f"results in {out}")
    if a.script:
        return 0 if script_report(a.script, a.runs, out, a.paper, a.stub_l7) else 1
    if a.noise:
        moves = [tuple(m) for m in a.move] if a.move else NOISE_MOVES
        return 0 if noise_report(moves, a.noise, out, a.grip_extra, opts) else 1
    moves = [m for m in MOVES if a.only in (None, m[0])]
    print("| move | planner | success in physics | final position error | tilt | max joint "
          "tracking error | simulated duration | slip/drop events | 3 runs |")
    print("| --- | --- | --- | --- | --- | --- | --- | --- | --- |")
    ok = True
    for obj, dst in moves:
        rs = [dm.run_move(obj, dst, a.grip_extra, out / f"run{k + 1}", model_opts=opts)
              for k in range(a.runs)]
        ok = ok and all(r["success"] for r in rs)
        print(row(rs), flush=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
