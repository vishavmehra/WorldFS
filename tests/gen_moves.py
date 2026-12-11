#!/usr/bin/env python3
"""Validate tests/moves.yaml and write tests/unit/moves_cases.gen.h (testing.md 7).

Run from the repository root:
    python tests/gen_moves.py            write the header (and print the counts)
    python tests/gen_moves.py --check    validate, and fail if the committed header is stale

moves.yaml is the data: 200 entries, each against a named scene (`warehouse`, or `scene_NN` from
tests/scenes), a command line as typed, and what must come back. This script reads the scenes'
ground truth (warehouse.yaml for the warehouse, scene_NN.truth.json for the rest), checks every entry
against testing.md 7 and filesystem-spec 8.1, and writes the C data that
tests/unit/test_moveset_referee.c runs through the real tree resolver, permission logic and
referee. Nothing is invented: objects, sizes, masses and poses are read from the scene files, the
class table of host/plant/scene.py and data/class_properties.csv.

The expected errno per check below is transcribed BY HAND from docs/filesystem-spec.md 8.1, not
read from qnx/common/errmap.h, so a wrong errmap cannot hide behind a copy of itself.

Entry fields:
  id        M-001 .. M-200 (testing.md 7), then M-201 on (EXTRA), in order
  scene     warehouse | scene_NN
  group     the testing.md 7 table row (see COMPOSITION)
  cmd       mv <src> <dst> | rm -r <path> | wfs rm <path>   (paths start with /world)
  expect    ok | an errno symbol
  check     refusals: the first failing check (design-doc 11.2 names)
  rule      optional: the site-rule line that must decide it
  as        optional: the caller, one of USERS (default vishav)
  no_motion refusals: true
  setup     optional state, the keys of SETUP_KEYS below
  note      optional text
"""
import argparse
import ast
import csv
import json
import math
import re
import sys
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parent.parent

# ---- testing.md 7 -------------------------------------------------------------------------------

COMPOSITION = {
    "succeed": {"shelf-to-tote": 40, "tote-to-tote": 15, "bench-to-shelf": 20,
                "into-containers": 15, "loaded-containers": 10, "relabel": 10, "discard": 10},
    "refuse": {"mode": 4, "existence": 5, "permission": 8, "freshness": 4, "busy": 5, "rules": 6,
               "payload": 6, "graspable": 5, "not-empty": 5, "capacity": 6, "load": 5, "fit": 5,
               "stability": 6, "reach": 5, "path": 5},
}
# Entries beyond testing.md 7's 200, each group added by a ruling that the table does not have:
# D-117 (a moved object whose height is unknown), D-119 and D-122 (a fragile object over the
# fragile mass cap). They are numbered after M-200 and counted here.
EXTRA = {
    "succeed": {"height-unknown-ok": 2, "fragile-mass-ok": 2},
    "refuse": {"height-unknown": 3, "fragile-mass": 2},
}
# the table's words for a refusal row -> the check of design-doc 11.2 that refuses it
GROUP_CHECK = {"mode": "mode", "existence": "existence", "permission": "permission",
               "freshness": "freshness", "busy": "availability", "rules": "rules",
               "payload": "payload", "graspable": "graspable", "not-empty": "clear",
               "capacity": "capacity", "load": "load", "fit": "fit", "stability": "stability",
               "reach": "reach", "path": "path", "height-unknown": "fit",
               "fragile-mass": "payload"}
# filesystem-spec 8.1, by hand. The mode check answers ECANCELED when the world is stopped (FS-105).
SPEC_ERRNO = {"mode": "EROFS", "existence": "ENOENT", "permission": "EACCES", "freshness": "ESTALE",
              "availability": "EBUSY", "rules": "EACCES", "payload": "EFBIG",
              "graspable": "ERANGE", "clear": "ENOTEMPTY", "capacity": "ENOSPC",
              "load": "ENOSPC", "fit": "ENOSPC", "stability": "ENOSPC", "reach": "ERANGE",
              "path": "EHOSTUNREACH"}
DEFERRED = ("reach", "path")        # judged by wfs-plan, not by the referee

# ---- who calls, who owns (docs/env.template.md 4.3; the ids follow tests/unit/test_tree_perm.c) --

USERS = {   # name: (uid, gid, supplementary groups incl. the primary one)
    "root": (0, 0, [0]),
    "stock": (1001, 100, [100]),
    "vishav": (1002, 100, [100]),
    "lead": (1003, 100, [100, 101]),
    "agent": (1004, 100, [100]),
}
GROUP_IDS = {"root": 0, "stock": 100, "supervisor": 101, "operator": 102}
OPERATOR_GID = 102
DEFAULT_USER = "vishav"
DEFAULT_MODE = 0o664
PLACE_MODE = 0o775
NOW_S = 100.0
SHAPES = {"box": 0, "cylinder": 1, "sphere": 2}
STATES = {"held": 1, "moving": 2}
MASS_SRC = {"prior": 0, "vlm": 1, "measured": 2}

SETUP_KEYS = {"mode", "stopped", "hand_present", "scene_age_s", "unseen", "unsettled", "busy",
              "locked", "rules", "rules_add", "mass", "resize", "chmod", "limit", "on_top", "fell",
              "height_unknown"}
FAR_M = 1.0          # beyond the 0.85 m reach of content.md 4.3, with room to spare
STAB_K = 0.15        # an object needs this fraction of its height as support (WFS_STAB_HEIGHT_K)
NAME_RE = re.compile(r"^[a-z0-9][a-z0-9.-]{0,47}$")      # FS-6


def die(msg):
    sys.exit("gen_moves.py: " + msg)


# ---- the scene files -----------------------------------------------------------------------------

def scene_py_tables(path):
    """CLASSES and FLOOR_T from host/plant/scene.py, without importing it (it needs mujoco)."""
    tree = ast.parse(path.read_text())
    want, found = {"CLASSES", "FLOOR_T"}, {}
    names = {"math": math}                      # plain number constants CLASSES may name
    for node in tree.body:
        if (isinstance(node, ast.Assign) and len(node.targets) == 1
                and isinstance(node.targets[0], ast.Name) and isinstance(node.value, ast.Constant)
                and type(node.value.value) in (int, float)):
            names[node.targets[0].id] = node.value.value
    for node in tree.body:
        if (isinstance(node, ast.Assign) and len(node.targets) == 1
                and isinstance(node.targets[0], ast.Name) and node.targets[0].id in want):
            code = compile(ast.Expression(node.value), str(path), "eval")
            found[node.targets[0].id] = eval(code, {"__builtins__": {"dict": dict}}, names)
    if want - set(found):
        die(f"{path}: cannot find {sorted(want - set(found))}")
    return found["CLASSES"], found["FLOOR_T"]


def shm_size(cls):
    """The convention of wfs_object_t.size: box w,d,h; cylinder r,r,h; sphere r,r,r."""
    s = cls["size"]
    if cls["shape"] == "box":
        return list(s)
    return [s[0], s[0], s[1]] if cls["shape"] == "cylinder" else [s[0]] * 3


def owner_defaults(cls_name):
    """Owner, group, mode of an object the scene files do not describe: as the warehouse scene does."""
    if cls_name == "solvent":
        return "stock", "supervisor", 0o770
    if cls_name == "apple":
        return "root", "stock", DEFAULT_MODE
    return "stock", "stock", DEFAULT_MODE


class World:
    def __init__(self, root):
        self.root = root
        self.classes, self.floor_t = scene_py_tables(root / "host/plant/scene.py")
        self.props = {r["class"]: r for r in csv.DictReader(
            (root / "data/class_properties.csv").open(newline=""))}
        self.rules_text = (root / "data/site.rules").read_text().replace("\r\n", "\n")
        self.warehouse = yaml.safe_load((root / "tests/scenes/warehouse.yaml").read_text())
        self.places = self._places(self.warehouse["places"])
        self._scenes = {}

    def _places(self, specs):
        t = self.floor_t
        out, seen = [], set()

        def group(path):                       # "shelf" for "shelf/lower": a directory only
            if path not in seen:
                seen.add(path)
                out.append(dict(path=path, kind="group", p=[0.0, 0.0, 0.0], ext=[0.0, 0.0],
                                opening=[0.0, 0.0, 0.0]))
        for s in specs:
            path = s["name"]
            if "/" in path:
                group(path.rsplit("/", 1)[0])
            ox, oy, oz = s["origin"]
            sx, sy = s["size"][0], s["size"][1]
            seen.add(path)
            if s["kind"] == "container":
                h = s["size"][2]
                out.append(dict(path=path, kind="container", p=[ox, oy, oz + h], ext=[sx, sy],
                                opening=[sx - 2 * t, sy - 2 * t, h - t]))
            else:
                out.append(dict(path=path, kind=s["kind"], p=[ox, oy, oz], ext=[sx, sy],
                                opening=[0.0, 0.0, 0.0]))
        for i, p in enumerate(out):
            p["id"] = i + 1
        return out

    def place_top(self, path):
        """Height an object rests on in this place."""
        for p in self.places:
            if p["path"] == path:
                return p["p"][2] - p["opening"][2] if p["kind"] == "container" else p["p"][2]
        die(f"unknown place {path}")

    def _object(self, name, cls_name, shape, size, p, q, mass, parent, frag, owner=None):
        o_user, o_group, mode = owner or owner_defaults(cls_name)
        return dict(name=name, cls=cls_name, shape=SHAPES[shape], size=size, p=p, q=q,
                    mass=mass, parent=parent, fragile=frag, uid=USERS[o_user][0],
                    gid=GROUP_IDS[o_group], mode=mode)

    def scene(self, name):
        if name in self._scenes:
            return self._scenes[name]
        objs = []
        if name == "warehouse":
            for o in self.warehouse["objects"]:
                cls = self.classes[o["model"]]
                size = shm_size(cls)
                half = size[2] if cls["shape"] == "sphere" else size[2] / 2
                z = self.place_top(o["at"]) + half
                frag = bool(o.get("fragile", int(self.props[o["model"]]["fragile"])))
                owner = (o.get("owner", "stock"), o.get("group", "stock"),
                         int(str(o["mode"]), 8) if "mode" in o else DEFAULT_MODE)
                objs.append(self._object(o["name"], o["model"], cls["shape"], size,
                                         [o["pos"][0], o["pos"][1], z], [1.0, 0.0, 0.0, 0.0],
                                         cls["mass"], o["at"], frag, owner))
        else:
            f = self.root / "tests/scenes" / f"{name}.truth.json"
            if not f.exists():
                die(f"no such scene: {name}")
            for o in json.loads(f.read_text())["objects"]:
                frag = bool(int(self.props[o["class"]]["fragile"]))
                parent = "" if o["parent"] == "floor" else o["parent"]
                objs.append(self._object(o["name"], o["class"], o["shape"], o["size_m"],
                                         o["pose"]["p"], o["pose"]["q"], o["mass_kg"], parent,
                                         frag))
        self._scenes[name] = objs
        return objs


# ---- validating -------------------------------------------------------------------------------

def parse_cmd(cmd):
    t = cmd.split()
    if len(t) == 3 and t[0] == "mv":
        return "mv", t[1], t[2]
    if len(t) == 3 and t[:2] == ["rm", "-r"]:
        return "rm", t[2], None
    if len(t) == 3 and t[:2] == ["wfs", "rm"]:
        return "rm", t[2], None
    return None


def world_path(p):
    if p == "/world" or p.startswith("/world/"):
        return p[len("/world"):].strip("/")
    return None


class Layout:
    """Where names are after the setup: just enough to check a command's words (the real
    resolution is done by qnx/tree/resolve.c in the C test)."""

    def __init__(self, world, scene, setup):
        self.places = {p["path"] for p in world.places} | {"lost+found", "by-class", "by-color",
                                                           ".wfs"}
        self.parent = {o["name"]: o["parent"] for o in world.scene(scene)}
        self.cls = {o["name"]: o["cls"] for o in world.scene(scene)}
        self.names = set(self.parent)
        if "fell" in setup:
            self.parent[setup["fell"]["object"]] = "lost+found"
        if "on_top" in setup:
            top = setup["on_top"]
            self.parent[top["object"]] = self.path_of_object(top["of"])

    def path_of_object(self, name):
        par = self.parent[name] or "lost+found"      # no known place: it shows in lost+found
        return f"{par}/{name}"

    def object_at(self, path):
        """The name of the object that path names, or None (a place, or nothing)."""
        leaf = path.rpartition("/")[2]
        return leaf if leaf in self.names and self.path_of_object(leaf) == path else None

    def exists(self, path):
        if path == "" or path in self.places:
            return True
        leaf = path.rpartition("/")[2]
        return leaf in self.names and self.path_of_object(leaf) == path


def check_entry(w, e, errs):
    def bad(msg):
        errs.append(f"{e.get('id', '?')}: {msg}")

    for k in ("id", "scene", "group", "cmd", "expect"):
        if k not in e:
            bad(f"missing {k}")
            return
    allowed = {"id", "scene", "group", "cmd", "expect", "check", "rule", "as", "no_motion", "setup",
               "note"}
    if set(e) - allowed:
        bad(f"unknown keys {sorted(set(e) - allowed)}")
    kind = "succeed" if e["group"] in {**COMPOSITION["succeed"], **EXTRA["succeed"]} else \
           "refuse" if e["group"] in {**COMPOSITION["refuse"], **EXTRA["refuse"]} else None
    if kind is None:
        bad(f"unknown group {e['group']}")
        return
    setup = e.get("setup") or {}
    if set(setup) - SETUP_KEYS:
        bad(f"unknown setup keys {sorted(set(setup) - SETUP_KEYS)}")
        return
    if e.get("as", DEFAULT_USER) not in USERS:
        bad(f"unknown user {e.get('as')}")
    if kind == "succeed":
        if e["expect"] != "ok" or "check" in e or "rule" in e:
            bad("a should-succeed entry says expect: ok and no check")
    else:
        chk = GROUP_CHECK[e["group"]]
        stopped = "stopped" in setup
        want = "ECANCELED" if (chk == "mode" and stopped) else SPEC_ERRNO[chk]
        if e.get("check") != chk:
            bad(f"check must be {chk}, not {e.get('check')}")
        if e["expect"] != want:
            bad(f"expect must be {want} (filesystem-spec 8.1), not {e['expect']}")
        if e.get("no_motion") is not True:
            bad("a refusal says no_motion: true")
    cmd = parse_cmd(e["cmd"])
    if cmd is None:
        bad(f"cannot read the command: {e['cmd']}")
        return
    try:
        lay = Layout(w, e["scene"], setup)
    except SystemExit as ex:
        bad(str(ex))
        return
    paths = [world_path(p) for p in cmd[1:] if p is not None]
    if None in paths:
        bad("paths start with /world")
        return
    src = paths[0]
    known = e["group"] != "existence"
    if known and not lay.exists(src):
        bad(f"source {src} is not in {e['scene']}")
    if e["group"] == "existence" and all(lay.exists(p) for p in paths):
        bad("an existence entry names something that exists")
    if len(paths) > 1 and known:
        dst = paths[1]
        head = dst.rpartition("/")[0] if not lay.exists(dst) else dst
        if not lay.exists(head):
            bad(f"destination {dst} is not in {e['scene']}")
        into = lay.object_at(dst)       # FS-54: only a place or a container object is a directory
        if cmd[0] == "mv" and into is not None and w.props[lay.cls[into]]["container"] != "1":
            bad(f"{dst} is an object, not a container: the tree answers ENOTDIR (FS-54) and the "
                f"referee never sees it, so this entry cannot test the referee")
    if e["group"] == "relabel":
        if cmd[0] != "mv" or src.rpartition("/")[0] != paths[1].rpartition("/")[0]:
            bad("a relabel is mv within one parent")
        elif not NAME_RE.match(paths[1].rpartition("/")[2]):
            bad("the new name breaks FS-6")
    if e["group"] == "discard" and cmd[0] != "rm":
        bad("a discard is rm -r or wfs rm")
    names = lay.names
    for key, field in (("unseen", "object"), ("busy", "object"), ("locked", "object"),
                       ("mass", "object"), ("resize", "object"), ("fell", "object"),
                       ("height_unknown", "object")):
        if key in setup and setup[key].get(field) not in names:
            bad(f"setup {key}: no object {setup[key].get(field)} in {e['scene']}")
    if "unsettled" in setup and setup["unsettled"] not in names:
        bad(f"setup unsettled: no object {setup['unsettled']}")
    if "on_top" in setup and not {setup["on_top"]["object"], setup["on_top"]["of"]} <= names:
        bad("setup on_top names an object that is not in the scene")
    for c in setup.get("chmod", []):
        if c["path"] not in lay.places and c["path"] not in names | {lay.path_of_object(n)
                                                                    for n in names}:
            bad(f"setup chmod: nothing at {c['path']}")
    if len(setup.get("chmod", [])) > 2:
        bad("at most two chmod entries")
    if "limit" in setup and setup["limit"]["place"] not in lay.places:
        bad(f"setup limit: no place {setup['limit']['place']}")
    for key, vals in (("busy", STATES),):
        if key in setup and setup[key].get("state") not in vals:
            bad(f"setup {key}: state is one of {sorted(vals)}")
    if "mass" in setup and setup["mass"].get("src") not in MASS_SRC:
        bad(f"setup mass: src is one of {sorted(MASS_SRC)}")
    if e["group"] == "stability":  # read tall and thin, put on a surface: it would topple
        mover = next((o for o in w.scene(e["scene"]) if o["name"] == src.rpartition("/")[2]), None)
        target = next((p for p in w.places if p["path"] == paths[-1]), None)
        rz = setup.get("resize")
        if mover is None or rz is None or rz.get("object") != mover["name"]:
            bad("a stability entry resizes the object it moves, tall and thin")
        elif target is None or target["kind"] != "surface":
            bad("a stability entry puts the object on a surface; a container's walls hold it")
        else:
            sz = rz["size"]
            if mover["shape"] == 0:                       # box w, d, h
                half, height = min(sz[0], sz[1]) / 2, sz[2]
            elif mover["shape"] == 1:                     # cylinder r, r, h
                half, height = sz[0], sz[2]
            else:                                         # sphere r, r, r
                half, height = sz[0], 2 * sz[0]
            if not half < STAB_K * height:
                bad(f"half-width {half} m is not below {STAB_K} x height {height} m: it would "
                    f"stand")
    if e["group"].startswith("height-unknown"):    # D-117: the camera gave no depth for the mover
        hu = setup.get("height_unknown", {}).get("object")
        if hu is None or hu != src.rpartition("/")[2]:
            bad("a height-unknown entry sets height_unknown on the object it moves")
    if e["group"] == "reach":      # the object lies on the floor, beyond the arm's reach
        far = setup.get("fell", {}).get("pos")
        if far is None or math.dist(far, (0.0, 0.0, 0.0)) < FAR_M:
            bad(f"a reach entry needs a fell setup at least {FAR_M} m from the arm's base")
    if e["group"] == "path":       # FS-45: a place without x for the caller is a keep-out volume
        if not any(int(str(c["mode"]), 8) & 0o111 == 0 and int(str(c["mode"]), 8) & 0o020
                   for c in setup.get("chmod", [])):
            bad("a path entry needs a chmod that leaves w for the group and no x for anyone")
    if "stopped" in setup and not re.match(r"^\d\d:\d\d:\d\d$", str(setup["stopped"])):
        bad("setup stopped is HH:MM:SS")


def validate(w, entries):
    errs = []
    if not isinstance(entries, list):
        die("moves.yaml must be a list of entries")
    for i, e in enumerate(entries):
        if e.get("id") != f"M-{i + 1:03d}":
            errs.append(f"entry {i + 1}: id is {e.get('id')}, expected M-{i + 1:03d}")
        check_entry(w, e, errs)
    got = {}
    for e in entries:
        got[e.get("group")] = got.get(e.get("group"), 0) + 1
    for kind, table in COMPOSITION.items():
        for g, n in table.items():
            if got.get(g, 0) != n:
                errs.append(f"group {g}: {got.get(g, 0)} entries, testing.md 7 says {n}")
    for kind, table in EXTRA.items():
        for g, n in table.items():
            if got.get(g, 0) != n:
                errs.append(f"group {g}: {got.get(g, 0)} entries, EXTRA says {n}")
    want = 200 + sum(sum(t.values()) for t in EXTRA.values())
    if len(entries) != want:
        errs.append(f"{len(entries)} entries, testing.md 7 says 200 and EXTRA adds {want - 200}")
    return errs


# ---- writing the C data -----------------------------------------------------------------------

def cs(s):
    """A C string literal for a Python string: ASCII only."""
    s = str(s)
    if not s.isascii():
        die(f"non-ASCII text in the moves: {s!r}")
    return json.dumps(s)


def cd(x):
    return repr(float(x))


def rules_literal(text):
    lines = text.splitlines(keepends=True)
    return "\n".join("    " + cs(ln) for ln in lines) if lines else '    ""'


def entry_c(e, w):
    s = e.get("setup") or {}
    f = [f".id = {cs(e['id'])}", f".scene = {cs(e['scene'])}", f".group = {cs(e['group'])}",
         f".cmd = {cs(e['cmd'])}", f".expect = {cs(e['expect'])}",
         f".check = {cs(e.get('check', ''))}"]
    if e.get("rule"):
        f.append(f".rule = {int(e['rule'])}")
    if e.get("check") in DEFERRED:
        f.append(".deferred = 1")
    f.append(f".user = {list(USERS).index(e.get('as', DEFAULT_USER))}")
    if s.get("mode") == "observe":
        f.append(".observe = 1")
    if s.get("hand_present"):
        f.append(".hand_present = 1")
    if "stopped" in s:
        f.append(f".stopped_at = {cs(s['stopped'])}")
    if "scene_age_s" in s:
        f.append(f".scene_age_s = {cd(s['scene_age_s'])}")
    if "unseen" in s:
        f.append(f".unseen_obj = {cs(s['unseen']['object'])}, "
                 f".unseen_age_s = {cd(s['unseen']['age_s'])}")
    if "unsettled" in s:
        f.append(f".unsettled_obj = {cs(s['unsettled'])}")
    if "busy" in s:
        b = s["busy"]
        f.append(f".busy_obj = {cs(b['object'])}, .busy_state = {STATES[b['state']]}, "
                 f".busy_job = {int(b.get('job', 1))}")
    if "locked" in s:
        lk = s["locked"]
        f.append(f".locked_obj = {cs(lk['object'])}, .locked_pid = {int(lk['pid'])}")
    if "rules" in s or "rules_add" in s:
        base = "" if s.get("rules", "warehouse") in ("none", "") else (
            w.rules_text if s.get("rules", "warehouse") == "warehouse" else "\n".join(s["rules"]) + "\n")
        text = base + "".join(ln + "\n" for ln in s.get("rules_add", []))
        f.append(".rules = " + cs(text) if text else '.rules = ""')
    if "mass" in s:
        m = s["mass"]
        f.append(f".mass_obj = {cs(m['object'])}, .mass_kg = {cd(m['kg'])}, "
                 f".mass_src = {MASS_SRC[m['src']]}")
    if "height_unknown" in s:
        f.append(f".hu_obj = {cs(s['height_unknown']['object'])}")
    if "resize" in s:
        r = s["resize"]
        sz = ", ".join(cd(x) for x in r["size"])
        f.append(f".size_obj = {cs(r['object'])}, .size = {{{sz}}}")
    for i, c in enumerate(s.get("chmod", [])):
        f.append(f".chmod_path[{i}] = {cs(c['path'])}, .chmod_mode[{i}] = {int(str(c['mode']), 8)}")
    if "limit" in s:
        f.append(f".limit_place = {cs(s['limit']['place'])}, .limit_kg = {cd(s['limit']['kg'])}")
    if "on_top" in s:
        f.append(f".top_obj = {cs(s['on_top']['object'])}, .top_of = {cs(s['on_top']['of'])}")
    if "fell" in s:
        f.append(f".fell_obj = {cs(s['fell']['object'])}, "
                 f".fell_pos = {{{', '.join(cd(x) for x in s['fell']['pos'])}}}")
    return "    {" + ", ".join(f) + "},"


HEADER = r'''/* tests/unit/moves_cases.gen.h -- GENERATED by tests/gen_moves.py (from moves.yaml).
 * Do not edit: change moves.yaml and run `python tests/gen_moves.py`.
 *
 * The scenes below are ground truth read from tests/scenes (warehouse.yaml, scene_NN.truth.json), the
 * class table of host/plant/scene.py and data/class_properties.csv. Poses are in the bench frame
 * (metres, origin on the bench top under the arm base), sizes in the wfs_object_t convention. */
#ifndef WFS_MOVES_CASES_GEN_H
#define WFS_MOVES_CASES_GEN_H

#include <stdint.h>

typedef struct {
    const char *name, *cls, *parent;   /* parent: a place path, or "" (on the floor) */
    uint32_t shape;                    /* wfs_shape_e */
    double size[3], p[3], q[4], mass_kg;
    int fragile;
    uint32_t uid, gid, mode;
} mv_obj_t;

typedef struct {
    const char *path;                  /* "shelf/lower" */
    int kind;                          /* 0 group directory, 1 surface, 2 container, 3 zone */
    double p[3], extent[2], opening[3];
} mv_place_t;

typedef struct { const char *name; uint32_t n; const mv_obj_t *obj; } mv_scene_t;
typedef struct { const char *name; uint32_t uid, gid; uint32_t ngroups, groups[2]; } mv_user_t;

typedef struct {
    const char *id, *scene, *group, *cmd, *expect, *check;
    uint32_t rule;                     /* the site-rule line that must decide it, 0 = any */
    int deferred;                      /* reach, path: wfs-plan's; the referee must approve */
    int user;                          /* index into MV_USERS */
    int observe, hand_present;
    const char *stopped_at;
    double scene_age_s;
    const char *unseen_obj;  double unseen_age_s;
    const char *unsettled_obj;
    const char *busy_obj;    int busy_state, busy_job;      /* 1 held, 2 moving */
    const char *locked_obj;  int locked_pid;
    const char *rules;                 /* NULL: the site rules */
    const char *mass_obj;    double mass_kg; int mass_src;  /* wfs_mass_src_e */
    const char *size_obj;    double size[3];
    const char *hu_obj;                /* the camera has no depth for it: height_unknown (D-117) */
    const char *chmod_path[2]; uint32_t chmod_mode[2];
    const char *limit_place; double limit_kg;
    const char *top_obj, *top_of;
    const char *fell_obj;    double fell_pos[3];
} mv_entry_t;
'''


def write_header(w, entries):
    out = [HEADER]
    out.append(f"#define MV_OPERATOR_GID {OPERATOR_GID}u\n")
    out.append("static const mv_user_t MV_USERS[] = {")
    for n, (uid, gid, gs) in USERS.items():
        gl = ", ".join(str(g) + "u" for g in gs)
        out.append(f'    {{"{n}", {uid}u, {gid}u, {len(gs)}u, {{{gl}}}}},')
    out.append("};\n")
    out.append("static const char MV_SITE_RULES[] =\n" + rules_literal(w.rules_text) + ";\n")
    out.append("static const mv_place_t MV_PLACES[] = {")
    kinds = {"group": 0, "surface": 1, "container": 2, "zone": 3}
    for p in w.places:
        v3 = ", ".join(cd(x) for x in p["p"])
        v2 = ", ".join(cd(x) for x in p["ext"])
        vo = ", ".join(cd(x) for x in p["opening"])
        out.append(f'    {{{cs(p["path"])}, {kinds[p["kind"]]}, {{{v3}}}, {{{v2}}}, {{{vo}}}}},')
    out.append("};\n")
    used = sorted({e["scene"] for e in entries}, key=lambda s: (s != "warehouse", s))
    for sc in used:
        out.append(f"static const mv_obj_t MV_OBJ_{sc}[] = {{")
        for o in w.scene(sc):
            out.append(f'    {{{cs(o["name"])}, {cs(o["cls"])}, {cs(o["parent"])}, {o["shape"]}u, '
                       f'{{{", ".join(cd(x) for x in o["size"])}}}, '
                       f'{{{", ".join(cd(x) for x in o["p"])}}}, '
                       f'{{{", ".join(cd(x) for x in o["q"])}}}, {cd(o["mass"])}, '
                       f'{int(o["fragile"])}, {o["uid"]}u, {o["gid"]}u, {o["mode"]}u}},')
        out.append("};\n")
    out.append("static const mv_scene_t MV_SCENES[] = {")
    for sc in used:
        out.append(f'    {{{cs(sc)}, {len(w.scene(sc))}u, MV_OBJ_{sc}}},')
    out.append("};\n")
    out.append("static const mv_entry_t MV_ENTRIES[] = {")
    out.extend(entry_c(e, w) for e in entries)
    out.append("};\n")
    out.append("#endif /* WFS_MOVES_CASES_GEN_H */\n")
    return "\n".join(out)


def summary(entries):
    print(f"{len(entries)} entries")
    for kind, table in list(COMPOSITION.items()) + [("extra " + k, t) for k, t in EXTRA.items()]:
        n = sum(1 for e in entries if e["group"] in table)
        print(f"  {kind}: {n}  " + "  ".join(f"{g} {sum(1 for e in entries if e['group'] == g)}"
                                              for g in table))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--root", type=Path, default=ROOT, help="repository root (default: this one)")
    ap.add_argument("--moves", type=Path, help="moves.yaml (default: <root>/tests/moves.yaml)")
    ap.add_argument("--out", type=Path, help="header (default: tests/unit/moves_cases.gen.h)")
    ap.add_argument("--check", action="store_true", help="fail if the header on disk is stale")
    a = ap.parse_args()
    moves = a.moves or a.root / "tests/moves.yaml"
    out = a.out or a.root / "tests/unit/moves_cases.gen.h"
    w = World(a.root)
    entries = yaml.safe_load(moves.read_text())
    errs = validate(w, entries)
    if errs:
        print("\n".join(errs[:60]), file=sys.stderr)
        die(f"{len(errs)} problem(s) in {moves}")
    text = write_header(w, entries)
    if a.check:
        if not out.exists() or out.read_text().replace("\r\n", "\n") != text:
            die(f"{out} is stale: run python tests/gen_moves.py")
        print(f"{out}: up to date")
    else:
        out.write_text(text, newline="\n")
        print(f"wrote {out}")
    summary(entries)


if __name__ == "__main__":
    main()
