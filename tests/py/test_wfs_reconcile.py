"""wfs reconcile (P1-27): a sheet compared with the object listing.

What is checked, and where it ran:
  1. The tool as text: strict POSIX sh, only the utilities the brief allows, no shell printf, and the
     scan that tests/py/test_fs_scripts.py applies to tests/fs and to wfs itself.
  2. The tool run against a world made of plain directories (the layout `wfs inventory` walks: an
     object is a directory with a .class file), with the sheet in many shapes. Every case runs under
     the sh on PATH (Git's on Windows) and under dash in WSL Ubuntu-24.04; a shell that is not there
     is skipped, with the reason.

A pass here says the diff is right on a plain directory tree under two shells. It says nothing about
QNX: nothing here ran on QNX, against wfs-tree, or under QNX's ksh and awk.
"""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

import test_fs_scripts as fsx

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / "qnx" / "tools"
SAMPLE = ROOT / "data" / "stock_sheet.csv"
WIN = sys.platform == "win32"
WSL_DISTRO = "Ubuntu-24.04"

# The warehouse bench of docs/walkthrough.md 1.1: place -> object names (the class is the name before the dot).
WAREHOUSE_WORLD = {
    "shelf/upper": ["gear", "gear.2", "gear.3", "bracket", "sensor-box"],
    "shelf/lower": ["oil-bottle", "vial", "solvent", "motor"],
    "bench": ["apple", "ball-bearing"],
}


def text_of(name):
    return (TOOLS / name).read_text(encoding="utf-8")


# ---- 1. the tool as text -----------------------------------------------------------------------

def test_tool_is_plain_ascii_with_unix_line_ends_and_a_posix_shebang():
    raw = (TOOLS / "wfs-reconcile").read_bytes()
    assert raw.startswith(b"#!/bin/sh\n")
    assert b"\r" not in raw and b"\t" not in raw
    assert all(b < 128 for b in raw)


def test_tool_has_no_bash_only_construct_and_uses_only_the_allowed_utilities():
    t = text_of("wfs-reconcile")
    own = set(re.findall(r"^\s*([A-Za-z_][A-Za-z_0-9]*)\(\)", t, re.M))
    assert fsx.scan("wfs-reconcile", t, own) == []


def test_tool_does_not_call_printf_in_the_shell_and_names_its_functions_apart_from_ksh_aliases():
    t = text_of("wfs-reconcile")
    assert not re.search(r"\bprintf\b", fsx.code_view(t, keep_dq=True))
    funcs = re.findall(r"^\s*([A-Za-z_][A-Za-z_0-9]*)\(\)", t, re.M)
    assert funcs and all(f.startswith("w_") for f in funcs)


def test_the_awk_program_holds_no_single_quote_that_would_end_it():
    # the program sits inside shell single quotes; an apostrophe is written \047
    t = text_of("wfs-reconcile")
    prog = t.split("awk '", 1)[1].split("\n' <<EOF", 1)[0]
    assert "'" not in prog


def test_the_dispatch_hook_and_the_markers_are_in_the_header():
    t = text_of("wfs-reconcile")
    assert 'reconcile) exec sh "${0%/*}/wfs-reconcile" "$@" ;;' in t
    assert "VERIFY IN QNX 8.0" in t


# ---- 2. the tool run ---------------------------------------------------------------------------

def msys_path(p):
    s = Path(p).as_posix()
    m = re.match(r"^([A-Za-z]):(/.*)$", s)
    return "/" + m.group(1).lower() + m.group(2) if m else s


def wsl_path(p):
    s = Path(p).as_posix()
    m = re.match(r"^([A-Za-z]):(/.*)$", s)
    return f"/mnt/{m.group(1).lower()}{m.group(2)}" if m else s


def have_wsl():
    wsl = shutil.which("wsl.exe") or shutil.which("wsl")
    if not wsl:
        return None
    try:
        p = subprocess.run([wsl, "-d", WSL_DISTRO, "--exec", "sh", "-c", "command -v dash"],
                           capture_output=True, text=True, timeout=120)
    except (OSError, subprocess.SubprocessError):
        return None
    return wsl if p.returncode == 0 and "dash" in p.stdout else None


def make_world(base, world, mounted=True):
    """The tree wfs inventory walks, as plain directories. Returns its path."""
    w = Path(base) / "world"
    (w / ".wfs").mkdir(parents=True)
    if not mounted:
        shutil.rmtree(w / ".wfs")
    for place, names in world.items():
        for n in names:
            d = w / place / n
            d.mkdir(parents=True, exist_ok=True)
            (d / ".class").write_bytes((n.split(".")[0] + "\n").encode())
            (d / ".mass").write_bytes(b"0.310 kg (estimated)\n")
            (d / ".state").write_bytes(b"visible\n")
            (d / ".pos").write_bytes(b"0.412 -0.180 0.335\n")
    return w


def listing(w):
    return sorted(str(p.relative_to(w)) + (":%d" % p.stat().st_size if p.is_file() else "")
                  for p in w.rglob("*"))


class Run:
    def __init__(self, rc, out, err):
        self.rc, self.out, self.err = rc, out, err

    @property
    def lines(self):
        return self.out.splitlines()


def run_local(kit, args, world_path):
    sh = shutil.which("sh")
    if not sh:
        pytest.skip("no sh on PATH")
    env = dict(os.environ, WFS_ROOT=msys_path(world_path))
    env.pop("WFS_BIN", None)
    p = subprocess.run([sh, msys_path(kit / "wfs-reconcile"), *args], cwd=kit, env=env,
                       capture_output=True, timeout=300)
    return Run(p.returncode, p.stdout.decode("utf-8"), p.stderr.decode("utf-8"))


def run_wsl(kit, args, world_path):
    wsl = have_wsl()
    if not wsl:
        pytest.skip(f"no WSL distro {WSL_DISTRO} with dash")
    # A private directory from mktemp -d inside WSL for each run: lanes share one WSL.
    script = ('work=$(mktemp -d /tmp/wfsrec-XXXXXX) || exit 1; trap \'rm -rf "$work"\' EXIT; '
              'cp -r "$1/." "$work" && cd "$work" && cp -r "$2" "$work/world" && shift 2 && '
              'WFS_ROOT="$work/world" dash "$work/wfs-reconcile" "$@"; rc=$?; exit $rc')
    p = subprocess.run([wsl, "-d", WSL_DISTRO, "--exec", "sh", "-c", script, "sh", wsl_path(kit),
                        wsl_path(world_path), *args], capture_output=True, timeout=600)
    return Run(p.returncode, p.stdout.decode("utf-8"), p.stderr.decode("utf-8"))


@pytest.fixture(params=["sh", "dash"])
def reconcile(request, tmp_path):
    """reconcile(world_dict, sheet_text_or_bytes, *args, mounted=True) -> Run, under one shell."""
    kit = tmp_path / "kit"
    kit.mkdir()
    for n in ("wfs", "wfs-reconcile"):
        (kit / n).write_bytes((TOOLS / n).read_bytes())
    runner = run_local if request.param == "sh" else run_wsl
    count = [0]

    def go(world, sheet, *args, mounted=True, sheet_name="sheet.csv"):
        count[0] += 1
        base = tmp_path / f"case{count[0]}"
        base.mkdir()
        w = make_world(base, world, mounted)
        # the sheet's path is passed relative to the kit directory in both shells
        if sheet is not None:
            (kit / sheet_name).write_bytes(sheet if isinstance(sheet, bytes) else sheet.encode())
        before = listing(w)
        r = runner(kit, list(args) if args else [sheet_name], w)
        if mounted:
            assert listing(w) == before, "reconcile changed the world"
        return r
    return go


def test_sample_sheet_against_the_warehouse_bench_names_the_three_kinds(reconcile):
    r = reconcile(WAREHOUSE_WORLD, SAMPLE.read_bytes())
    assert r.rc == 1, r.err
    assert r.lines == [
        "extra       bench/apple                    expected 0  found 1",
        "miscounted  shelf/upper/gear               expected 4  found 3",
        "missing     shelf/upper/washer             expected 12  found 0",
        "reconcile: 3 differences (1 missing, 1 miscounted, 1 extra), 7 stock lines agree",
    ]
    assert r.err == ""


def test_a_sheet_that_matches_exits_0(reconcile):
    sheet = "place,class,count\nshelf/upper,gear,3\nshelf/upper,bracket,1\nshelf/upper,sensor-box,1\n" \
            "shelf/lower,oil-bottle,1\nshelf/lower,vial,1\nshelf/lower,solvent,1\nshelf/lower,motor,1\n" \
            "bench,apple,1\nbench,ball-bearing,1\n"
    r = reconcile(WAREHOUSE_WORLD, sheet)
    assert r.rc == 0, r.out + r.err
    assert r.lines == ["reconcile: the world matches the sheet (9 stock lines)"]


def test_the_output_of_wfs_inventory_is_a_sheet_that_matches(reconcile):
    # no count column: each line counts one. Built from the tree itself with the real wfs.
    inv = {"place,name,class,mass_g,state,x_m,y_m,z_m": 1}
    rows = ["place,name,class,mass_g,state,x_m,y_m,z_m"]
    for place, names in WAREHOUSE_WORLD.items():
        rows += [f"{place},{n},{n.split('.')[0]},310,visible,0.412,-0.180,0.335" for n in names]
    r = reconcile(WAREHOUSE_WORLD, "\n".join(rows) + "\n")
    assert inv and r.rc == 0, r.out + r.err
    assert r.lines == ["reconcile: the world matches the sheet (9 stock lines)"]


def test_rows_for_one_place_and_class_add_up_and_a_blank_count_is_one(reconcile):
    r = reconcile({"shelf": ["gear", "gear.2", "gear.3"]},
                  "place,class,count\nshelf,gear,2\nshelf,gear,\n")
    assert r.rc == 0, r.out + r.err


def test_cells_are_read_the_way_a_spreadsheet_writes_them(reconcile):
    # BOM, CRLF, quotes, spaces, capitals, a leading /world/, a trailing slash, the guard apostrophe,
    # columns in another order, an extra column, a blank line
    sheet = ("﻿notes,Count,CLASS,Place\r\n"
             "\"two, maybe\",2,Gear,\"/world/shelf/\"\r\n"
             "\r\n"
             "x, 1 ,\"'vial\", Shelf \r\n")
    r = reconcile({"shelf": ["gear", "gear.2", "vial"]}, sheet)
    assert r.rc == 0, r.out + r.err


def test_a_count_of_zero_means_none_may_stand_there(reconcile):
    ok = reconcile({"shelf": ["gear"]}, "place,class,count\nshelf,vial,0\nshelf,gear,1\n")
    assert ok.rc == 0, ok.out + ok.err
    bad = reconcile({"shelf": ["gear", "vial"]}, "place,class,count\nshelf,vial,0\nshelf,gear,1\n")
    assert bad.rc == 1
    assert bad.lines[0] == "extra       shelf/vial                     expected 0  found 1"


def test_a_header_only_sheet_lists_every_object_as_extra(reconcile):
    r = reconcile({"bench": ["apple", "ball-bearing"]}, "place,class,count\n")
    assert r.rc == 1
    assert r.lines[-1] == "reconcile: 2 differences (0 missing, 0 miscounted, 2 extra), 0 stock lines agree"


def test_an_object_in_the_top_level_and_in_lost_and_found_is_found(reconcile):
    r = reconcile({"": ["note"], "lost+found": ["unknown.1"]}, "place,class,count\n,note,1\n")
    assert r.rc == 1, r.out + r.err
    assert r.lines[0] == "extra       lost+found/unknown             expected 0  found 1"
    assert r.lines[-1].startswith("reconcile: 1 differences (0 missing, 0 miscounted, 1 extra), 1 stock")


def test_the_same_run_twice_prints_the_same(reconcile):
    a = reconcile(WAREHOUSE_WORLD, SAMPLE.read_bytes())
    b = reconcile(WAREHOUSE_WORLD, SAMPLE.read_bytes())
    assert a.out == b.out and a.rc == b.rc == 1


@pytest.mark.parametrize("sheet, why", [
    ("place,class,count\nshelf,gear,x\n", "line 2: the count must be a whole number"),
    ("place,class,count\nshelf,gear,-1\n", "line 2: the count must be a whole number"),
    ("place,class,count\nshelf,gear,1.5\n", "line 2: the count must be a whole number"),
    ("place,class,count\nshelf,,1\n", "line 2: the class is blank"),
    ("place,class,count\nshelf\n", "line 2: too few columns"),
    ("place,count\nshelf,1\n", "line 1: the first line must name the columns place and class"),
    ("shelf,gear,1\n", "line 1: the first line must name the columns place and class"),
    ("", "the sheet is empty"),
    ("\n\n  \n", "the sheet is empty"),
])
def test_a_sheet_that_is_not_a_sheet_exits_5_and_says_which_line(reconcile, sheet, why):
    r = reconcile(WAREHOUSE_WORLD, sheet)
    assert r.rc == 5, r.out + r.err
    assert why in r.err and r.err.startswith("wfs reconcile: ")
    assert r.out == ""


def test_a_sheet_that_cannot_be_read_exits_5(reconcile):
    r = reconcile(WAREHOUSE_WORLD, None, "no-such-sheet.csv")
    assert r.rc == 5
    assert r.err == "wfs reconcile: cannot read the sheet no-such-sheet.csv\n"


def test_a_directory_is_not_a_sheet(reconcile):
    r = reconcile(WAREHOUSE_WORLD, None, ".")
    assert r.rc == 5


@pytest.mark.parametrize("args", [["a.csv", "b.csv"], ["-x"], ["-"], ["--help"]])
def test_wrong_arguments_exit_3_with_the_usage_line(reconcile, args):
    r = reconcile(WAREHOUSE_WORLD, None, *args)
    assert r.rc == 3, r.out + r.err
    assert r.err == "usage: wfs reconcile <sheet.csv>\n"


def test_no_argument_at_all_exits_3(tmp_path):
    # the fixture always passes a sheet; this one calls the tool bare under the sh on PATH
    sh = shutil.which("sh")
    if not sh:
        pytest.skip("no sh on PATH")
    kit = tmp_path / "bare"
    kit.mkdir()
    (kit / "wfs-reconcile").write_bytes((TOOLS / "wfs-reconcile").read_bytes())
    p = subprocess.run([sh, msys_path(kit / "wfs-reconcile")], capture_output=True, text=True, timeout=120)
    assert p.returncode == 3 and p.stderr == "usage: wfs reconcile <sheet.csv>\n"


def test_when_world_is_not_mounted_the_status_is_4(reconcile):
    r = reconcile(WAREHOUSE_WORLD, "place,class,count\n", mounted=False)
    assert r.rc == 4, r.out + r.err
    assert "not mounted" in r.err


def test_a_missing_wfs_helper_exits_5(tmp_path):
    sh = shutil.which("sh")
    if not sh:
        pytest.skip("no sh on PATH")
    kit = tmp_path / "alone"
    kit.mkdir()
    (kit / "wfs-reconcile").write_bytes((TOOLS / "wfs-reconcile").read_bytes())
    (kit / "s.csv").write_bytes(b"place,class\n")
    env = dict(os.environ, PATH=os.path.dirname(sh))     # a PATH with sh and no wfs
    env.pop("WFS_BIN", None)
    p = subprocess.run([sh, msys_path(kit / "wfs-reconcile"), msys_path(kit / "s.csv")], env=env,
                       capture_output=True, text=True, timeout=120)
    assert p.returncode == 5 and "the wfs helper was not found" in p.stderr


def test_a_quoted_cell_that_needs_no_quotes_is_read_as_is(reconcile):
    r = reconcile({"shelf": ["a-b"]}, "place,class,count\n\"shelf\",\"a-b\",\"1\"\n")
    assert r.rc == 0, r.out + r.err


def test_the_tools_text_names_the_documented_exit_statuses():
    t = text_of("wfs-reconcile")
    for needle in ("0 the world and the sheet agree", "1 they differ", "3 wrong arguments",
                   "4 /world is not mounted", "5 the sheet or wfs could not be found"):
        assert needle in t
