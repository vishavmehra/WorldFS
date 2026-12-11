"""The walkthrough script of docs/walkthrough.md, rehearsed command by command on the host.

Every `mv`, `cp` and `rm` the script types becomes a Step with the outcome the script promises.
Three passes read it:

  paper     one world, the commands in script order, the real referee for each. An approved move
            is applied to the scene block at the referee's pose and nothing moves. This is what
            the script promises the audience, and it catches a script that contradicts itself.
  isolated  each approved move on its own, from a fresh plant: RUNS lock-step runs (the plant is
            deterministic, so they must be identical) and one run with small initial-pose noise.
  sequence  all the commands in order on ONE plant, as the video runs them; a move that did not
            work leaves the world as it fell. One run.

Commands the tree decides alone (cp, rm, ls) are listed with the reason they are not rehearsed.
"""
import fnmatch
import re
from collections import namedtuple

import dry_move as dm
from dry_native import errno_of

# kind: "mv" goes to the referee; "tree" is decided by wfs-tree alone and is not rehearsed here.
# src is a glob over `place/name`, as the shell expands it. expect: "ok" or an errno name.
# after: the move needs the world the earlier steps leave (room on a shelf, an object in a bin),
# so a fresh plant cannot run it on its own; only the sequence pass can judge it.
Step = namedtuple("Step", "id scene cmd kind user src dst expect age_s note after",
                  defaults=(0.05, "", False))

PACK = [("1043", "gear"), ("1043", "bracket"), ("1043", "sensor-box"),
        ("1044", "gear"), ("1044", "vial"), ("1044", "oil-bottle")]    # data/orders.csv, by class


def pack_cmd(order, cls):
    return f"pack.sh {order},{cls}: mv <first free {cls}> /world/orders/{order}/"


def _mv(id, scene, src, dst, expect, user="alex", **kw):
    return Step(id, scene, f"mv /world/{src} /world/{dst}/", "mv", user, src, dst, expect,
                kw.get("age_s", 0.05), kw.get("note", ""))


WALKTHROUGH = [
    _mv("3", "3 move the file", "shelf/upper/gear", "orders/1042", "ok"),
    _mv("4a", "4 physics", "shelf/lower/motor", "orders/1043", "EFBIG"),
    _mv("4b", "4 physics", "shelf/upper/gear.2", "orders/1042", "ENOSPC"),
    _mv("4c", "4 permissions", "shelf/lower/solvent", "orders/1043", "EACCES"),
    Step("4d", "4 permissions", "cp -r /world/shelf/upper/bracket /world/orders/1043/", "tree",
         "alex", "shelf/upper/bracket", "orders/1043", "EPERM", 0.05,
         "wfs-tree refuses to create a node in a tote; the referee is not asked"),
] + [
    Step(f"5.{i + 1}", "5 pack.sh", pack_cmd(order, item), "mv", "alex", f"class:{item}",
         f"orders/{order}", "ok", 0.05, f"pack.sh row: {order},{item}")
    for i, (order, item) in enumerate(PACK)
] + [
    _mv("6", "6 file manager", "bench/apple", "bin", "ok"),
    _mv("7f", "7 fallback", "shelf/lower/solvent", "orders/1043", "ok", user="sam",
        note="the fallback of scene 7: sam moves the solvent"),
    Step("8", "8 vision killed", "mv /world/bin/apple /world/shelf/upper/", "mv", "alex",
         "bin/apple", "shelf/upper", "ESTALE", 30.0,
         "docs/walkthrough.md does not say which file; scene 8 reads its .seen and moves it. Not gear.2: "
         "pack.sh has put it in tote 1043, 10 mm from the bracket and the sensor-box, and a finger "
         "does not fit that gap (BLOCKED at the descent for all 8 grasps). The apple, put in the "
         "bin by scene 6, has room all round. Eyes dead for 30 s."),
    Step("8b", "8 restarted", "mv /world/bin/apple /world/shelf/upper/", "mv", "alex",
         "bin/apple", "shelf/upper", "ok", 0.05, "the same move once eyes is back", True),
]
# pack.sh packs the first free instance of the class: the first name, in natural order (<class>,
# <class>.2, <class>.3, ... <class>.10), of the form <class> or <class>.<n> that is still on a
# shelf (Opus ruling, 2026-12-09; natural order, so gear.2 comes before gear.10).
# scene 7 types `wfs ask "pack order 1043"`: the three commands of pack.sh for order 1043 (5.1-5.3).


def first_free(names, cls):
    """pack.sh's pick among the names of the objects still on a shelf: <class> or <class>.<n>,
    the bare name first, then by the number n as a number (gear.2 before gear.10). None if
    there is none."""
    form = re.compile(re.escape(cls) + r"(?:\.(\d+))?")
    hits = [(int(m.group(1) or 0), n) for n in names if (m := form.fullmatch(n))]
    return min(hits)[1] if hits else None


def resolve(world, step):
    """The object the shell would find for step.src: its name, or None (ENOENT). "class:<c>" is
    pack.sh's choice, described above."""
    if step.src.startswith("class:"):
        return first_free([n for n in world.object_def if world.place_of(n).startswith("shelf/")],
                          step.src[6:])
    hits = [n for n in world.object_def
            if fnmatch.fnmatchcase(f"{world.place_of(n)}/{n}", step.src)]
    return hits[0] if hits else None


def errno_name(err):
    for n in ("EPERM", "ENOENT", "EACCES", "EBUSY", "EFBIG", "ENOSPC", "ESTALE", "EINVAL",
              "EROFS", "EIO"):
        if errno_of(n) == err:
            return n
    return str(err)


def stub_l7(yaml):
    """dm.World's edit hook: the scene as L7 announced it, on paper only. Three gears on the
    shelf (gear, gear.2 and a gear.3 where the plant has none; the five that fill tote 1042 are
    called filler.n), and the solvent 100 mm tall (see shorten_solvent). It does nothing to a
    scene that already has them. Returns the pose aliases for dm.World."""
    alias = {}
    obs = yaml["objects"]
    if any(o["name"] == "gear.3" and o["at"] == "orders/1042" for o in obs):
        n = 0
        for o in obs:
            if o["at"] == "orders/1042" and o["model"] == "gear":
                n += 1
                alias[f"filler.{n}"] = (o["name"], (0, 0, 0))
                o["name"] = f"filler.{n}"
        src = next(o for o in obs if o["name"] == "gear.2")
        new = dict(src, name="gear.3")
        obs.append(new)
        alias["gear.3"] = ("gear.2", (0.0, -0.20, 0.0))       # a free spot; its pose matters little
    return alias


def shorten_solvent(world, height_m=0.10):
    ob = world.obj("solvent")
    ob.size[2] = min(ob.size[2], height_m)


def paper_pass(steps, stub=False):
    """[{id, object, state, ...}] in script order, on a scene block that only the moves the script
    expects to work change (so one wrong step does not spoil the ones after it)."""
    world = dm.World(dm.fresh_plant(), edit=stub_l7 if stub else None)
    if stub:
        shorten_solvent(world)
    out = []
    for st in steps:
        r = {"id": st.id}
        out.append(r)
        if st.kind != "mv":
            r["state"] = "tree"
            continue
        obj = resolve(world, st)
        r["object"] = obj
        if obj is None:
            r["state"], r["err"], r["why"] = "refused", "ENOENT", (
                f"no {st.src[6:]} left on a shelf" if st.src.startswith("class:")
                else "no such file: " + st.src)
            continue
        ref = dm.referee_verdict(world, obj, st.dst, st.user, st.age_s)
        r["referee"] = ref
        if ref["err"]:
            r["state"], r["err"], r["why"] = "refused", errno_name(ref["err"]), ref["why"]
        else:
            r["state"], r["err"] = "approved", None
            if st.expect == "ok":              # the world goes on as the script means it to
                world.move_on_paper(obj, st.dst, ref["placement"])
    return out


def isolated(st, obj, runs, noise_seed, out_dir):
    """RUNS identical-by-design runs from a fresh plant, and one with noise."""
    kw = dict(user=st.user, age_s=st.age_s)
    rs = [dm.run_move(obj, st.dst, out_dir=out_dir, tag=f"__{st.id}_run{k + 1}", **kw)
          for k in range(runs)]
    noisy = dm.run_move(obj, st.dst, out_dir=out_dir, tag=f"__{st.id}_noise{noise_seed}",
                        noise_seed=noise_seed, **kw)
    return rs, noisy


def sequence(steps, out_dir=None):
    """All the steps in order on one plant. Returns {id: result dict or refusal}."""
    p = dm.fresh_plant()
    at, out = {}, {}
    for st in steps:
        if st.kind != "mv":
            continue
        world = dm.World(p, at)
        obj = resolve(world, st)
        if obj is None:
            out[st.id] = {"success": False, "fail": "ENOENT", "stage": "tree"}
            continue
        ref = dm.referee_verdict(world, obj, st.dst, st.user, st.age_s)
        if ref["err"]:
            out[st.id] = {"success": False, "stage": "referee", "referee": ref,
                          "fail": errno_name(ref["err"])}
            continue
        res = dm.execute(p, world, obj, st.dst, ref)
        out[st.id] = res
        if res["success"]:
            at[obj] = st.dst
        elif res["stage"] == "physics":
            at.pop(obj, None)              # it fell somewhere; the scene block keeps its old place
    if out_dir:
        dm.save(out, out_dir, "sequence.json")
    return out


def judge_step(st, paper, rs, noisy, seq=None):
    """PASS, FAIL or a note, from what the script promises and what the three passes found."""
    if st.kind != "mv":
        return "NOT REHEARSED (tree-side)"
    if st.expect != "ok":
        return "PASS" if paper["state"] == "refused" and paper["err"] == st.expect else (
            f"FAIL (script says {st.expect}, referee says "
            f"{'approved' if paper['state'] == 'approved' else paper['err']})")
    if paper["state"] != "approved":
        return f"FAIL (script says ok, the move is refused: {paper['err']})"
    if st.after and seq is not None:
        return "PASS (in sequence only)" if seq["success"] else (
            f"FAIL (in sequence: {seq['fail']})")
    if not rs:
        return "PASS (referee only)"
    if any(r["stage"] == "plan" for r in rs):
        return "FAIL (the planner refuses it)"
    if not all(r["success"] for r in rs):
        return "FAIL (physics)"
    return "PASS" if noisy["success"] else "FRAGILE (3 runs pass, the noise run fails)"


def run_script(steps, runs=3, noise_seed=1, out_dir=None, do_sequence=True, paper_only=False,
               stub=False):
    """The rows of the report, one per step. paper_only runs the referee pass alone (stub: on
    the scene as L7 announced it; the plant does not have that scene, so nothing else can run)."""
    paper = paper_pass(steps, stub)
    seq = sequence(steps, out_dir) if do_sequence and not paper_only else {}
    rows = []
    for st, pp in zip(steps, paper):
        row = {"step": st, "paper": pp, "runs": [], "noisy": None, "seq": seq.get(st.id)}
        if pp["state"] == "approved" and not paper_only and not st.after:
            row["runs"], row["noisy"] = isolated(st, pp["object"], runs, noise_seed, out_dir)
        row["verdict"] = judge_step(st, pp, row["runs"], row["noisy"], row["seq"])
        rows.append(row)
    return rows


# ---- the report ------------------------------------------------------------------------------

def _same(rs):
    sig = [(r["stage"], r.get("sample_hash"), r.get("physics", {}).get("state_hash")) for r in rs]
    return "identical" if len(set(sig)) == 1 else "DIFFER"


def _plan(r):
    if r["stage"] == "referee":
        return "refused by referee"
    if r["stage"] == "plan":
        return "BLOCKED " + _first_stage(r["plan"])
    return f"planned ({r['plan']['n_samples']} ms)"


def _first_stage(plan):
    stages = [g["failed_stage"] for g in plan.get("diag", {}).get("grasps", [])]
    return f"({max(set(stages), key=stages.count)})" if stages else ""


def _phys(r):
    if r["stage"] != "physics":
        return "-"
    ph = r["physics"]
    return (f"{'yes' if r['success'] else 'NO'} {1000 * ph['pos_err_m']:.1f} mm "
            f"{ph['tilt_deg']:.1f} deg slip/drop {ph['n_slip']}/{ph['n_drop']}")


def _seq(r):
    if r is None:
        return "-"
    if r["stage"] in ("referee", "tree"):
        return f"refused {r['fail']}"
    return "ok" if r["success"] else f"NO ({r['fail']})"


def paper_table(rows):
    out = ["| id | command | script says | object | referee | because | verdict |",
           "|" + " --- |" * 7]
    for rw in rows:
        st, pp = rw["step"], rw["paper"]
        ref = ("tree-side" if pp["state"] == "tree" else
               "approved" if pp["state"] == "approved" else f"refused {pp['err']}")
        why = pp.get("why") or (pp.get("referee") or {}).get("why", "")
        out.append(f"| {st.id} | `{st.cmd}` | {st.expect} | {pp.get('object') or '-'} | {ref} | "
                   f"{why or '-'} | {rw['verdict']} |".replace("| |", "|"))
    return "\n".join(out)


def table(rows):
    head = ("| id | command | script says | referee, script order | plan | physics, 3 runs | "
            "joint tracking error | sim time | wall (s) | noise run | in sequence | verdict |")
    out = [head, "|" + " --- |" * 12]
    for rw in rows:
        st, pp, rs, ny = rw["step"], rw["paper"], rw["runs"], rw["noisy"]
        ref = ("tree-side" if pp["state"] == "tree" else
               "approved" if pp["state"] == "approved" else f"refused {pp['err']}")
        if rs:
            r = rs[0]
            cells = [_plan(r), f"{_phys(r)}; {_same(rs)}",
                     f"{r['physics']['max_track_err_rad']:.3f} rad" if r["stage"] == "physics"
                     else "-", f"{r['duration_s']:.2f} s" if r["stage"] == "physics" else "-",
                     f"{sum(x['wall_s'] for x in rs) / len(rs):.1f}",
                     f"{_plan(ny)}; {_phys(ny)}" if ny["stage"] != "physics" else _phys(ny)]
        else:
            cells = ["-"] * 6
        out.append("| " + " | ".join([st.id, f"`{st.cmd}`", st.expect, ref, *cells,
                                      _seq(rw["seq"]), rw["verdict"]]) + " |")
    return "\n".join(out)
