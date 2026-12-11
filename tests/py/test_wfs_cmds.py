"""The rest of the wfs helper (dry, undo, inventory, report) and the cookbook recipes for H2 and H7.

What is checked, and where it ran:
  1. The four commands run against a stub /world made of plain directories, with a sample audit log
     (and, for undo, the objects' .history files).
     The same cases run under each shell found: the sh on PATH (MinGW or Git), bash --posix and dash
     inside WSL Ubuntu-24.04 (the harness of test_wfs_tools.py). A shell that is not there is skipped.
  2. The three H2 examples (shell, Python, C) and the H7 recipe run on the same kind of directory tree.
  3. The recipes as text: no bash-only construct, and the H2 examples use file calls and nothing else.

A pass here says the commands behave on a plain directory tree. It says nothing about QNX: nothing
here ran on QNX, against wfs-tree, or under QNX's ksh (none is installed here). Where the tree would
give a different answer (a real refusal, the log line and the .history line it really writes, who may
read the log) the test uses a stand-in and says so.
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import pytest

import test_fs_scripts as fsx
import test_wfs_tools as base

ROOT = Path(__file__).resolve().parents[2]
COOK = ROOT / "qnx" / "tools" / "cookbook"
COOK_FILES = ["any_language.sh", "any_language.py", "any_language.c", "snapshot_compare.sh"]
HEADER = "place,name,class,mass_g,state,x_m,y_m,z_m"

# What the tree answers to a dry run (content.md 6.5): a read of .wfs/plan, by cat or by grep, is
# answered from a canned file when the case has one. Anything else goes to the real tool.
READ_STUB = r"""#!/bin/sh
n=$#
for a in "$@"; do
    case $a in */.wfs/plan) if [ -f "$B/plan.answer" ]; then a=$B/plan.answer; fi ;; esac
    set -- "$@" "$a"
done
shift $n
case ${0##*/} in
    cat) exec "$REAL_CAT" "$@" ;;
    grep) exec "$REAL_GREP" "$@" ;;
esac
"""

DRIVER = r"""#!/bin/sh
# runs every case under the shell in $SUT; each case leaves NAME.out, NAME.err and NAME.rc in $OUT
REAL_MV=$(command -v mv)
REAL_CAT=$(command -v cat)
REAL_GREP=$(command -v grep)
export REAL_MV REAL_CAT REAL_GREP B SUT
PATH=$B/bin:$PATH
export PATH
W=$B/world
OUT=$B/out
WFS_ROOT=$W
WFS_SETTLE_S=1
TMPDIR=$B/tmp
export WFS_ROOT WFS_SETTLE_S TMPDIR
mkdir -p "$OUT" "$TMPDIR"
TODAY=$(date +%Y-%m-%d)
echo "$TODAY" > "$OUT/today"
for f in wfs any_language.sh snapshot_compare.sh; do
    if [ -f "$B/tools/$f" ]; then $SUT -n "$B/tools/$f"; echo $? > "$OUT/syntax_$f.rc"; fi
done

obj() {   # obj PLACE NAME CLASS KG POS STATE   (an empty value leaves the property out)
    mkdir -p "$W/$1/$2"
    echo "$3" > "$W/$1/$2/.class"
    if [ -n "$4" ]; then echo "$4 kg (estimated)" > "$W/$1/$2/.mass"; fi
    if [ -n "$5" ]; then echo "$5" > "$W/$1/$2/.pos"; fi
    if [ -n "$6" ]; then echo "$6" > "$W/$1/$2/.state"; fi
    echo "0.1 s" > "$W/$1/$2/.seen"
    echo "0.91" > "$W/$1/$2/.conf"
}
mkworld() {
    rm -rf "$W" "$B/plan.answer"
    mkdir -p "$W/.wfs/decoy" "$W/shelf/upper" "$W/shelf/lower" "$W/bench" "$W/orders/1042" "$W/orders/1043" "$W/bin"
    echo gear > "$W/.wfs/decoy/.class"
    obj shelf/upper gear gear 0.310 "0.412 -0.180 0.335" visible
    obj shelf/upper gear.2 gear 0.310 "0.440 -0.180 0.335" visible
    obj shelf/lower vial vial 0.018 "0.300 -0.050 unknown" visible
    for f in why plan events refuse; do : > "$W/.wfs/$f"; done
    echo act > "$W/.wfs/mode"
}
mkinv() {
    obj bench "my part" part 0.100 "0.500 0.100 0.020" visible
    obj bench bare bare "" "" ""
    obj bench odd "=1+1" 0.050 "0.100 0.200 0.300" held
    obj bench dash "-x" 0.145 "0.100 0.200 0.300" visible
    obj bench commas 'a,"b' 0.200 "0.100 0.200 0.300" visible
    obj "" loose loose 0.001 "0.100 0.200 0.300" visible
    case $(uname) in Linux) ln -s ../../shelf "$W/shelf/upper/loop" ;; esac
}
rule() { echo "$1" >> "$W/.wfs/refuse"; }
snap() {
    ls "$W/shelf/upper" "$W/shelf/lower" "$W/bench" "$W/orders/1042" "$W/orders/1043" "$W/bin" > "$OUT/$1.tree"
}
run() { _n=$1; shift; "$@" > "$OUT/$_n.out" 2> "$OUT/$_n.err"; echo $? > "$OUT/$_n.rc"; }
w() { $SUT "$B/tools/wfs" "$@"; }
ex() { _s=$1; shift; $SUT "$B/tools/$_s" "$@"; }

# ---- wfs dry
mkworld; run dry_mv w dry mv shelf/upper/gear orders/1043; cp "$W/.wfs/plan" "$OUT/dry_mv.plan"
mkworld; run dry_rm w dry rm shelf/upper/gear; cp "$W/.wfs/plan" "$OUT/dry_rm.plan"
mkworld; run dry_abs w dry mv "$W/shelf/upper/gear" "$W/orders/1043"; cp "$W/.wfs/plan" "$OUT/dry_abs.plan"
mkworld; run dry_space w dry mv "shelf/upper/my part" orders/1043; cp "$W/.wfs/plan" "$OUT/dry_space.plan"
mkworld; rm "$W/.wfs/plan"; mkdir "$W/.wfs/plan"; echo "solvent is for supervisors." > "$W/.wfs/why"
run dry_refused w dry mv shelf/lower/solvent orders/1043
mkworld
{ echo "gear: shelf/upper -> orders/1043"; echo "would succeed"; echo "duration  about 7.9 s"; } > "$B/plan.answer"
run dry_verdict_ok w dry mv shelf/upper/gear orders/1043
mkworld
{ echo "motor: bench -> shelf/top"; echo "would be refused: File too large"; } > "$B/plan.answer"
run dry_verdict_no w dry mv bench/motor shelf/top
mkworld; { echo "would be refused: Permission denied"; } > "$B/plan.answer"; run dry_verdict_no_rm w dry rm shelf/lower/solvent
mkworld; run dry_noargs w dry
mkworld; run dry_mv_one w dry mv shelf/upper/gear
mkworld; run dry_mv_three w dry mv a b c
mkworld; run dry_rm_none w dry rm
mkworld; run dry_rm_two w dry rm a b
mkworld; run dry_other w dry cp a b
( WFS_ROOT=$B/nomount; export WFS_ROOT; run dry_nomount w dry mv a b )

# ---- wfs inventory
mkworld; mkinv; run inv w inventory
mkworld; run inv_plain w inventory
mkworld; rm -r "$W/shelf" "$W/orders"; run inv_empty w inventory
mkworld; mkinv; ( WFS_ROOT=$W/; export WFS_ROOT; run inv_slash w inventory )
mkworld; run inv_args w inventory now
( WFS_ROOT=$B/nomount; export WFS_ROOT; run inv_nomount w inventory )

# ---- wfs report today
mklog() {
cat > "$W/.wfs/log" <<EOT
2020-01-01T09:00:00+05:30 old    ok      mv bench/apple -> orders/1043 3.1 s
${TODAY}T10:41:07+05:30 vishav ok      mv shelf/upper/gear -> orders/1042 8.2 s
${TODAY}T10:42:19+05:30 vishav refused mv bench/motor -> shelf/top EFBIG
${TODAY}T10:43:02+05:30 vishav refused mv shelf/lower/solvent -> orders/1042 EACCES
${TODAY}T10:44:00+05:30 alex   ok      mv shelf/upper/gear.2 -> orders/1043/gear.2 7.9 s
${TODAY}T10:45:00+05:30 alex   ok      mv shelf/lower/vial -> orders/1043 8.0 s
${TODAY}T10:46:00+05:30 alex   ok      mv bench/my part -> orders/1043/my part 8.0 s
${TODAY}T10:47:31+05:30 agent  failed  mv bench/apple -> inbox 3.1 s ECANCELED
${TODAY}T10:48:00+05:30 vishav ok      chmod bench/apple
${TODAY}T10:49:00+05:30 alex   ok      rm bench/apple
EOT
}
mkworld; mklog; echo complete > "$W/orders/1042/.status"; echo short > "$W/orders/1043/.status"
run rep w report today
mkworld; mklog; echo complete > "$W/orders/1042/.status"; echo complete > "$W/orders/1043/.status"
run rep_two w report today
mkworld; mklog; run rep_nostatus w report today
mkworld; echo "2020-01-01T09:00:00+05:30 old    ok      mv bench/apple -> inbox 3.1 s" > "$W/.wfs/log"
run rep_old_only w report today
mkworld; : > "$W/.wfs/log"; run rep_empty_log w report today
mkworld; run rep_nolog w report today
mkworld; mklog
echo complete > "$W/orders/1042/.status"; echo short > "$W/orders/1043/.status"
echo "this is not a log line" >> "$W/.wfs/log"; echo "${TODAY}T10:00:00+05:30 alex ok" >> "$W/.wfs/log"; echo >> "$W/.wfs/log"
run rep_garbage w report today
mkworld; mklog; run rep_noarg w report
mkworld; mklog; run rep_week w report week
mkworld; mklog; run rep_extra w report today now
mkworld; mklog; ( WFS_ROOT=$B/nomount; export WFS_ROOT; run rep_nomount w report today )

# ---- wfs undo (it reads the objects' .history files; there is no audit log in any of these worlds)
T1=2026-12-14T10:22:31Z
T0=2026-12-14T09:00:00Z
hist() {   # hist OBJDIR TIME SRC DST UID: one more line at the end of that object's .history
    echo "$2 $3 -> $4 uid=$5" >> "$W/$1/.history"
}
# gear moves from shelf/upper to the tote at T1; vial had moved earlier; gear had moved once before
older() {
    hist shelf/lower/vial $T0 bench shelf/lower 1002
    hist shelf/upper/gear.2 2026-12-14T08:00:00Z bench shelf/upper 1002
}
mkworld; older; hist shelf/upper/gear 2026-12-14T09:30:00Z bench shelf/upper 1001
hist shelf/upper/gear $T1 shelf/upper orders/1042 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
run undo_place w undo; snap undo_place
mkworld; older; hist shelf/upper/gear $T1 shelf/upper/gear orders/1042/gear 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
run undo_fullpath w undo; snap undo_fullpath
mkworld; older; hist shelf/upper/gear $T1 shelf/upper/gear shelf/upper/cog 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/shelf/upper/cog"
run undo_relabel w undo; snap undo_relabel
mkworld; obj bench "my part" part 0.100 "" ""; hist "bench/my part" $T1 bench orders/1042 1001
"$REAL_MV" "$W/bench/my part" "$W/orders/1042/"
run undo_space w undo; snap undo_space
mkworld; obj bench "my part" part 0.100 "" ""; hist "bench/my part" $T1 "bench/my?part" "orders/1042/my?part" 1001
"$REAL_MV" "$W/bench/my part" "$W/orders/1042/"
run undo_space_full w undo; snap undo_space_full
mkworld; obj "" loose loose 0.001 "" ""; hist loose $T1 loose orders/1042/loose 1001
"$REAL_MV" "$W/loose" "$W/orders/1042/"
run undo_toplevel w undo; ls "$W" > "$OUT/undo_toplevel.root"
mkworld; older; hist shelf/upper/gear $T1 shelf/upper orders/1042 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1043/"
run undo_moved w undo; snap undo_moved
mkworld; older; hist shelf/upper/gear $T1 shelf/upper orders/1042 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
run undo_twice_1 w undo
hist shelf/upper/gear 2026-12-14T10:30:00Z orders/1042 shelf/upper 1001      # what the tree would add
run undo_twice_2 w undo; snap undo_twice
mkworld; run undo_none w undo; snap undo_none
mkworld; : > "$W/shelf/upper/gear/.history"; run undo_empty w undo; snap undo_empty
mkworld; hist shelf/upper/gear $T1 shelf/upper orders/1042 1001; hist shelf/lower/vial $T1 shelf/lower bench 1002
run undo_tie w undo; snap undo_tie
mkworld; hist shelf/upper/gear $T1 shelf/upper orders/1042 1001; echo "gear went for a walk" >> "$W/shelf/lower/vial/.history"
run undo_bad w undo; snap undo_bad
mkworld; hist shelf/upper/gear $T1 shelf/upper orders/1042 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
echo "this line is not a move" >> "$W/orders/1042/gear/.history"
run undo_bad_last w undo; snap undo_bad_last
mkworld; hist shelf/upper/gear $T1 ...pper/gear-with-a-name-that-was-too-long orders/1042 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
run undo_cut_src w undo; snap undo_cut_src
mkworld; hist shelf/upper/gear $T1 shelf/upper ...ers/1042 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
run undo_cut_dst w undo; snap undo_cut_dst
mkworld; hist shelf/upper/gear $T1 shelf/upper ...ers/1043 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
run undo_cut_dst_wrong w undo; snap undo_cut_dst_wrong
mkworld; hist shelf/upper/gear $T1 shelf/upper/gear orders/1042/gear 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"; obj shelf/upper gear gear 0.300 "" ""
run undo_taken w undo; snap undo_taken
mkworld; hist shelf/upper/gear $T1 shelf/gone/gear orders/1042/gear 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
run undo_noplace w undo; snap undo_noplace
mkworld; hist shelf/upper/gear $T1 shelf/upper orders/1042 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
rule 'gear|refused|EEXIST|File exists|gear is already in shelf/upper.'
run undo_refused w undo; snap undo_refused
mkworld; hist shelf/upper/gear $T1 shelf/upper orders/1042 1001
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
ls -a "$W/.wfs" > "$OUT/undo_nolog.ls"; run undo_nolog w undo; snap undo_nolog
mkworld; hist shelf/upper/gear $T1 shelf/upper orders/1042 1001; run undo_args w undo now
mkworld; hist shelf/upper/gear $T1 shelf/upper orders/1042 1001
( WFS_ROOT=$B/nomount; export WFS_ROOT; run undo_nomount w undo )

# ---- cookbook: any language (shell) and snapshot_compare
mkworld; run ex_sh ex any_language.sh shelf/upper/gear orders/1042; snap ex_sh
mkworld; rule 'gear|refused|EFBIG|File too large|The tote is full.'
run ex_sh_refused ex any_language.sh shelf/upper/gear orders/1042; snap ex_sh_refused
mkworld; run ex_sh_usage ex any_language.sh shelf/upper/gear
mkworld
run snap_a ex snapshot_compare.sh snap "$B/s1"
echo "9.9 s" > "$W/shelf/upper/gear/.seen"; echo "0.55" > "$W/shelf/upper/gear/.conf"
run snap_b ex snapshot_compare.sh snap "$B/s2"
run snap_same ex snapshot_compare.sh diff "$B/s1" "$B/s2"
"$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
run snap_c ex snapshot_compare.sh snap "$B/s3"
run snap_moved ex snapshot_compare.sh diff "$B/s2" "$B/s3"
echo gearbox > "$W/orders/1042/gear/.class"
run snap_d ex snapshot_compare.sh snap "$B/s4"
run snap_prop ex snapshot_compare.sh diff "$B/s3" "$B/s4"
ls -a "$B/s1" > "$OUT/snap_a.top"; ls -a "$B/s1/shelf/upper/gear" > "$OUT/snap_a.gear"
run snap_exists ex snapshot_compare.sh snap "$B/s1"
run snap_usage ex snapshot_compare.sh frob
run snap_diff_usage ex snapshot_compare.sh diff "$B/s1"
ls "$TMPDIR" > "$OUT/tmp.left"
echo done > "$OUT/done"
"""


def write_kit(d):
    (d / "tools").mkdir(parents=True)
    for sub in ("bin", "out"):
        (d / sub).mkdir()
    (d / "tools" / "wfs").write_bytes((ROOT / "qnx" / "tools" / "wfs").read_bytes())
    for name in ("any_language.sh", "snapshot_compare.sh"):
        (d / "tools" / name).write_bytes((COOK / name).read_bytes())
    (d / "bin" / "mv").write_bytes(base.MV_STUB.encode())
    for name in ("cat", "grep"):
        (d / "bin" / name).write_bytes(READ_STUB.encode())
    (d / "driver.sh").write_bytes(DRIVER.encode())


def run_flavour(flavour, d):
    """Run the driver under one shell. A Result, or the text of why that shell is not there."""
    if flavour == "sh":
        sh = shutil.which("sh")
        if not sh:
            return "no sh on PATH"
        write_kit(d)
        p = base.run_local(d, [sh], "sh")
    else:
        sut = {"dash": "dash", "bash-posix": "bash --posix"}[flavour]
        if base.WIN:
            wsl = base.have_wsl()
            if not wsl:
                return f"no WSL distro {base.WSL_DISTRO} with dash and bash (this is the {flavour} run)"
            write_kit(d)
            p = base.run_wsl(d, wsl, sut)
        else:
            if not shutil.which(sut.split()[0]):
                return f"no {sut.split()[0]} on PATH"
            write_kit(d)
            p = base.run_local(d, sut.split(), sut)
    assert (d / "out" / "done").exists(), f"the driver stopped early: {p.stderr[-2000:]}"
    r = base.Result(d / "out")
    r.driver_stderr = p.stderr
    return r


@pytest.fixture(scope="module")
def runs(tmp_path_factory):
    base_dir = tmp_path_factory.mktemp("cmdkits")
    with ThreadPoolExecutor(max_workers=len(base.FLAVOURS)) as ex:
        yield {fl: ex.submit(run_flavour, fl, base_dir / fl.replace(" ", "_") / "kit") for fl in base.FLAVOURS}


@pytest.fixture(scope="module", params=base.FLAVOURS)
def res(request, runs):
    got = runs[request.param].result()
    if isinstance(got, str):
        pytest.skip(got)
    return got


def today(res):
    return res.text("today").strip()


# ---- 1. the scripts as text --------------------------------------------------------------------

def test_the_driver_syntax_check_passes_under_every_shell(res):
    for f in ("wfs", "any_language.sh", "snapshot_compare.sh"):
        assert res.text(f"syntax_{f}.rc").strip() == "0", f


@pytest.mark.parametrize("name,extra", [("any_language.sh", set()),
                                        ("snapshot_compare.sh", {"tar", "diff", "find"})])
def test_cookbook_shell_recipes_have_no_bash_only_construct(name, extra):
    text = (COOK / name).read_text(encoding="utf-8")
    assert fsx.scan(name, text, extra) == []                  # tar, diff and find are the point of H7
    raw = (COOK / name).read_bytes()
    assert b"\r" not in raw and all(b < 128 for b in raw) and b"\t" not in raw


def test_the_h2_shell_example_uses_file_calls_and_no_helper():
    code = fsx.code_view((COOK / "any_language.sh").read_text(encoding="utf-8"), keep_dq=True)
    assert not re.search(r"\bwfs\s", code)                  # the paths hold ".wfs/", the command is absent
    assert not re.search(r"\b(find|ls|stat)\s", code)


def test_the_h2_python_and_c_examples_make_no_process_and_no_shell_call():
    py = (COOK / "any_language.py").read_text(encoding="utf-8")
    c = (COOK / "any_language.c").read_text(encoding="utf-8")
    assert not re.search(r"subprocess|os\.system|popen|\bexec[a-z]*\(|import shutil", py)
    assert not re.search(r"\b(system|popen|exec[lv][pe]?|fork)\s*\(", c)
    for src in (py, c):
        assert src.count("/world") == 1                       # only the default of WFS_ROOT


# ---- 2. wfs dry --------------------------------------------------------------------------------

def test_dry_mv_writes_the_command_and_prints_what_the_file_holds(res):
    assert res.rc("dry_mv") == 0
    assert res.text("dry_mv.plan") == "mv shelf/upper/gear orders/1043\n"
    assert res.out("dry_mv") == "mv shelf/upper/gear orders/1043\n"


def test_dry_rm_writes_an_rm_line(res):
    assert res.rc("dry_rm") == 0
    assert res.text("dry_rm.plan") == "rm shelf/upper/gear\n"


def test_dry_takes_paths_with_the_prefix_and_writes_them_without_it(res):
    assert res.text("dry_abs.plan") == "mv shelf/upper/gear orders/1043\n"


def test_dry_passes_a_name_with_a_space_on_unchanged_for_the_tree_to_judge(res):
    # The tree splits the line at spaces, so it will refuse this one (EINVAL, with a sentence); the
    # helper must not guess, quote or cut. The tree's answer is not tested here.
    assert res.rc("dry_space") == 0
    assert res.text("dry_space.plan") == "mv shelf/upper/my part orders/1043\n"


def test_dry_that_was_refused_exits_1_with_the_reason(res):
    assert res.rc("dry_refused") == 1
    assert res.out("dry_refused") == "solvent is for supervisors.\n"
    assert "the plan was refused" in res.err("dry_refused")


def test_dry_prints_the_verdict_and_exits_0_when_it_would_succeed(res):
    # The tree is a stand-in: a cat that answers for .wfs/plan with the text of content.md 6.5.
    assert res.rc("dry_verdict_ok") == 0
    assert res.out("dry_verdict_ok").splitlines()[1] == "would succeed"


@pytest.mark.parametrize("case", ["dry_verdict_no", "dry_verdict_no_rm"])
def test_dry_exits_1_when_the_verdict_says_it_would_be_refused(res, case):
    assert res.rc(case) == 1
    assert "would be refused: " in res.out(case)


@pytest.mark.parametrize("case,usage", [
    ("dry_noargs", "wfs dry mv <object> <place> | wfs dry rm <object>"),
    ("dry_other", "wfs dry mv <object> <place> | wfs dry rm <object>"),
    ("dry_mv_one", "wfs dry mv <object> <place>"),
    ("dry_mv_three", "wfs dry mv <object> <place>"),
    ("dry_rm_none", "wfs dry rm <object>"),
    ("dry_rm_two", "wfs dry rm <object>"),
])
def test_dry_with_the_wrong_arguments_is_a_usage_error(res, case, usage):
    assert res.rc(case) == 3
    assert res.err(case) == f"usage: {usage}\n"
    assert res.out(case) == ""


def test_dry_says_it_is_not_mounted_and_exits_4(res):
    assert res.rc("dry_nomount") == 4
    assert re.fullmatch(r"wfs: WorldFS is not mounted at \S+/nomount\n", res.err("dry_nomount"))


# ---- 2b. the plan lines the cookbook and wfs write parse the way the tree parses them -----------

def _c_define(path, name):
    m = re.search(rf"^#define\s+{name}\s+(.+?)\s*(?:/\*.*)?$", path.read_text(encoding="utf-8"), re.M)
    assert m, f"{name} is not defined in {path}"
    return m.group(1)


def _plan_limits():
    """The two limits parse_plan uses, read from the C source so that a change there is seen here."""
    path_max = int(_c_define(ROOT / "qnx" / "common" / "config.h", "WFS_CTL_PATH_MAX"))
    line_max = _c_define(ROOT / "qnx" / "tree" / "control_logic.c", "LINE_MAX_BYTES")
    assert line_max == "(2 * WFS_CTL_PATH_MAX + 8)", "parse_plan's line limit changed: update the mirror"
    return path_max, 2 * path_max + 8


def parse_plan(buf):
    """The rules of parse_plan in qnx/tree/control_logic.c, written again (nothing here links C).

    buf is the bytes of one write. Returns ("mv", src, dst), ("rm", src), or None for EINVAL.
    """
    path_max, line_max = _plan_limits()
    if not buf or len(buf) > line_max:
        return None
    while buf and buf[-1:] in (b" ", b"\t", b"\r", b"\n"):
        buf = buf[:-1]                                    # the newline echo adds, or CR LF
    toks, i = [], 0
    while i < len(buf):
        if buf[i:i + 1] in (b" ", b"\t"):
            i += 1
            continue
        if len(toks) == 3:
            return None                                   # a fourth token
        j = i
        while j < len(buf) and buf[j:j + 1] not in (b" ", b"\t"):
            if buf[j] < 0x20 or buf[j] == 0x7F:
                return None                               # a control byte, a newline included
            j += 1
        if j - i >= path_max:
            return None                                   # too long for a path
        toks.append(buf[i:j].decode("latin-1"))
        i = j
    if len(toks) == 3 and toks[0] == "mv":
        return ("mv", toks[1], toks[2])
    if len(toks) == 2 and toks[0] == "rm":
        return ("rm", toks[1])
    return None


@pytest.mark.parametrize("line,want", [
    (b"mv shelf/upper/gear orders/1042\n", ("mv", "shelf/upper/gear", "orders/1042")),
    (b"rm shelf/upper/gear\n", ("rm", "shelf/upper/gear")),
    (b"mv  a\tb \r\n", ("mv", "a", "b")),
    (b"mv a b", ("mv", "a", "b")),                        # no newline: a write that is not echo's
    (b"shelf/gear orders/1042\n", None),                  # the old cookbook line: no verb
    (b"mv a\n", None),
    (b"mv a b c\n", None),
    (b"rm a b\n", None),
    (b"cp a b\n", None),
    (b"MV a b\n", None),
    (b"mv a b\nmv c d\n", None),                          # one line only
    (b"mv a\x01 b\n", None),
    (b"mv a b c d\n", None),
    (b"\n", None),
    (b"", None),
    (b"mv " + b"a" * 255 + b" b\n", ("mv", "a" * 255, "b")),
    (b"mv " + b"a" * 256 + b" b\n", None),                # a path of 256 bytes does not fit with its NUL
    (b"mv a b" + b" " * 600, None),                       # longer than a command line may be
])
def test_the_plan_parser_mirror_follows_the_rules_of_parse_plan(line, want):
    assert parse_plan(line) == want


def _plan_writes(text):
    """The plan lines a shell script writes: the string of each echo ... > .../.wfs/plan."""
    return re.findall(r'^\s*echo\s+"([^"]*)"\s*>\s*\S*/\.wfs/plan\b', text, re.M)


def test_the_dry_run_recipe_writes_a_plan_line_the_tree_would_accept():
    text = (COOK / "dry_run.sh").read_text(encoding="utf-8")
    writes = _plan_writes(text)
    assert len(writes) == 1
    got = parse_plan((writes[0] + "\n").encode())
    assert got == ("mv", "shelf/upper/gear", "orders/1042")
    raw = (COOK / "dry_run.sh").read_bytes()
    assert b"\r" not in raw and all(b < 128 for b in raw) and b"\t" not in raw
    assert fsx.scan("dry_run.sh", text, {"cat"}) == []


@pytest.mark.parametrize("case,want", [
    ("dry_mv", ("mv", "shelf/upper/gear", "orders/1043")),
    ("dry_rm", ("rm", "shelf/upper/gear")),
    ("dry_abs", ("mv", "shelf/upper/gear", "orders/1043")),
])
def test_the_plan_lines_wfs_writes_parse_the_same_way(res, case, want):
    assert parse_plan(res.text(f"{case}.plan").encode()) == want


def test_no_cookbook_script_writes_a_plan_line_in_the_old_form():
    for f in sorted(COOK.glob("*.sh")):
        for w in _plan_writes(f.read_text(encoding="utf-8")):
            assert parse_plan((w + "\n").encode()) is not None, f"{f.name}: {w!r}"


# ---- 3. wfs inventory --------------------------------------------------------------------------

INV_ROWS = [
    "shelf/upper,gear,gear,310,visible,0.412,-0.180,0.335",
    "shelf/upper,gear.2,gear,310,visible,0.440,-0.180,0.335",
    "shelf/lower,vial,vial,18,visible,0.300,-0.050,unknown",
    "bench,my part,part,100,visible,0.500,0.100,0.020",
    "bench,bare,bare,,,,,",
    "bench,odd,'=1+1,50,held,0.100,0.200,0.300",
    "bench,dash,'-x,145,visible,0.100,0.200,0.300",
    'bench,commas,"a,""b",200,visible,0.100,0.200,0.300',
    ",loose,loose,1,visible,0.100,0.200,0.300",
]


def test_inventory_prints_the_header_then_one_sorted_row_per_object(res):
    lines = res.lines("inv")
    assert res.rc("inv") == 0
    assert lines[0] == HEADER
    assert lines[1:] == sorted(INV_ROWS)
    assert res.err("inv") == ""


def test_inventory_gives_mass_in_whole_grams_and_keeps_unknown_height(res):
    rows = {r.split(",")[1]: r for r in res.lines("inv_plain")[1:]}
    assert rows["gear"].split(",")[3] == "310"
    assert rows["vial"].endswith(",unknown")


def test_inventory_neither_lists_the_control_folder_nor_follows_a_link(res):
    out = res.out("inv")
    assert "decoy" not in out and ".wfs" not in out
    assert len(res.lines("inv")) == 1 + len(INV_ROWS)          # a link loop would add rows or hang


def test_inventory_marks_a_text_that_a_spreadsheet_could_run_and_quotes_commas_and_quotes(res):
    out = res.out("inv")
    assert ",'=1+1," in out and ",'-x," in out
    assert '"a,""b"' in out
    assert ",-0.180," in out                                    # a negative number is not a formula


def test_inventory_with_no_objects_prints_the_header_alone(res):
    assert res.rc("inv_empty") == 0
    assert res.out("inv_empty") == HEADER + "\n"


def test_inventory_gives_the_same_rows_when_the_root_ends_with_a_slash(res):
    assert res.out("inv_slash") == res.out("inv")


def test_inventory_with_an_argument_is_a_usage_error(res):
    assert res.rc("inv_args") == 3
    assert res.err("inv_args") == "usage: wfs inventory\n"
    assert res.out("inv_args") == ""


def test_inventory_says_it_is_not_mounted_and_exits_4(res):
    assert res.rc("inv_nomount") == 4
    assert res.out("inv_nomount") == ""


# ---- 4. wfs report today -----------------------------------------------------------------------

COLS = "user     moves  refused  failed  orders"


def report(day, rows, total, note=""):
    return (f"WorldFS report for {day}\n{COLS}\n" + "".join(f"{r}\n" for r in rows) + f"{total}\n" + note)


def test_report_counts_the_log_lines_of_today_per_user(res):
    # alex: ok mv x2 (gear.2, vial) + ok mv with a space in the name + ok rm = 4 moves. vishav: 1 ok mv
    # (the chmod is not a move), 2 refused. agent: 1 failed. The 2020 line is another day. Order 1042
    # reads complete and vishav put its last part in; 1043 reads short.
    expect = report(today(res), [
        "agent        0        0       1       0",
        "alex         4        0       0       0",
        "vishav       1        2       0       1",
    ], "total        5        2       1       1")
    assert res.rc("rep") == 0
    assert res.out("rep") == expect
    assert res.err("rep") == ""


def test_report_gives_a_finished_order_to_the_user_who_put_in_the_last_part(res):
    out = res.lines("rep_two")
    rows = {ln.split()[0]: ln.split()[1:] for ln in out[2:]}
    assert rows["alex"] == ["4", "0", "0", "1"]
    assert rows["vishav"] == ["1", "2", "0", "1"]
    assert rows["total"] == ["5", "2", "1", "2"]


def test_report_counts_no_order_when_it_cannot_read_its_status(res):
    rows = {ln.split()[0]: ln.split()[1:] for ln in res.lines("rep_nostatus")[2:]}
    assert rows["total"][3] == "0"


@pytest.mark.parametrize("case", ["rep_old_only", "rep_empty_log"])
def test_report_with_nothing_for_today_says_so(res, case):
    assert res.rc(case) == 0
    assert res.out(case) == f"WorldFS report for {today(res)}\nno entries in the log for this day\n"


def test_report_without_the_log_says_so_and_exits_4(res):
    assert res.rc("rep_nolog") == 4
    assert re.fullmatch(r"wfs: cannot read \S+/\.wfs/log\n", res.err("rep_nolog"))
    assert res.out("rep_nolog") == ""


def test_report_counts_lines_it_could_not_read_and_still_reports_the_rest(res):
    out = res.lines("rep_garbage")
    assert res.rc("rep_garbage") == 0
    assert out[-1] == "note: 2 line(s) of the log were not understood"
    assert out[:-1] == res.lines("rep")                          # blank lines are not counted


@pytest.mark.parametrize("case", ["rep_noarg", "rep_week", "rep_extra"])
def test_report_takes_exactly_today(res, case):
    assert res.rc(case) == 3
    assert res.err(case) == "usage: wfs report today\n"
    assert res.out(case) == ""


def test_report_says_it_is_not_mounted_and_exits_4(res):
    assert res.rc("rep_nomount") == 4
    assert res.out("rep_nomount") == ""


# ---- 5. wfs undo -------------------------------------------------------------------------------
# The world has no audit log in any of these cases: undo reads the objects' .history files
# (filesystem-spec 5.2, features C3). The lines are the spec's format, and where the tree has not
# been seen writing one (places or full paths) both forms are given.

REVERSES_PLACE = "reverses    2026-12-14T10:22:31Z shelf/upper -> orders/1042 uid=1001"


def test_undo_moves_the_last_object_back_using_its_history(res):
    assert res.rc("undo_place") == 0
    lines = res.lines("undo_place")
    assert lines[0] == "undo        orders/1042/gear -> shelf/upper"
    assert lines[1] == REVERSES_PLACE                        # the last line, not the older bench move
    assert lines[-1] == "done        gear is in shelf/upper"
    t = res.tree("undo_place")
    assert "gear" in t["shelf/upper"] and "gear" not in t["orders/1042"]
    assert t["shelf/lower"] == ["vial"] and t["bench"] == []  # nothing else moved


def test_undo_reads_a_destination_given_as_a_full_path_too(res):
    assert res.rc("undo_fullpath") == 0
    lines = res.lines("undo_fullpath")
    assert lines[0] == "undo        orders/1042/gear -> shelf/upper"
    assert lines[1] == "reverses    2026-12-14T10:22:31Z shelf/upper/gear -> orders/1042/gear uid=1001"
    t = res.tree("undo_fullpath")
    assert "gear" in t["shelf/upper"] and "gear" not in t["orders/1042"]


def test_undo_picks_the_newest_line_across_all_objects_whoever_moved_it(res):
    # gear.2 and vial moved earlier (uid 1002); gear's line is the newest of all and says uid 1001.
    # No uid is asked for: the spec's undo has no "my own moves only" rule.
    assert res.rc("undo_place") == 0
    assert "gear.2" in res.tree("undo_place")["shelf/upper"]
    assert res.lines("undo_place")[1].endswith("uid=1001")


def test_undo_puts_a_renamed_object_back_under_its_old_name(res):
    assert res.rc("undo_relabel") == 0
    assert res.lines("undo_relabel")[0] == "undo        shelf/upper/cog -> shelf/upper/gear"
    t = res.tree("undo_relabel")
    assert "gear" in t["shelf/upper"] and "cog" not in t["shelf/upper"]


def test_undo_keeps_a_name_with_a_space_whole_when_the_line_names_places(res):
    assert res.rc("undo_space") == 0
    assert res.lines("undo_space")[0] == "undo        orders/1042/my part -> bench"
    t = res.tree("undo_space")
    assert "my part" in t["bench"] and "my part" not in t["orders/1042"]


def test_undo_will_not_guess_a_path_the_history_wrote_with_a_question_mark(res):
    # The tree writes a space in a path as ?, so a full path with a space cannot be told from a
    # name that holds a question mark: the old place is not trusted and nothing is moved.
    assert res.rc("undo_space_full") == 1
    assert res.err("undo_space_full") == (
        "wfs: undo: the old place bench/my?part was cut short or had a character the history cannot keep\n")
    assert "my part" in res.tree("undo_space_full")["orders/1042"]


def test_undo_puts_a_top_level_object_back_at_the_top(res):
    assert res.rc("undo_toplevel") == 0
    assert res.lines("undo_toplevel")[0] == "undo        orders/1042/loose -> the top level"
    assert "loose" in res.text("undo_toplevel.root").split()


def test_undo_goes_forward_again_when_the_history_records_the_undo(res):
    # The tree adds a line for every move, an undo included; the test adds it by hand (stand-in).
    assert res.rc("undo_twice_1") == 0 and res.rc("undo_twice_2") == 0
    assert res.lines("undo_twice_2")[0] == "undo        shelf/upper/gear -> orders/1042"
    t = res.tree("undo_twice")
    assert "gear" in t["orders/1042"] and "gear" not in t["shelf/upper"]


def test_undo_does_not_touch_the_audit_log_and_works_without_one(res):
    assert res.rc("undo_nolog") == 0
    assert res.err("undo_nolog") == ""
    assert "log" not in res.text("undo_nolog.ls").split()
    assert "gear" in res.tree("undo_nolog")["shelf/upper"]


@pytest.mark.parametrize("case", ["undo_none", "undo_empty"])
def test_undo_with_no_object_that_has_moved_does_nothing(res, case):
    assert res.rc(case) == 1
    assert res.err(case) == "wfs: undo: no object has a move in its .history\n"
    assert res.out(case) == ""
    assert "gear" in res.tree(case)["shelf/upper"]


def test_undo_will_not_choose_between_two_moves_in_the_same_second(res):
    assert res.rc("undo_tie") == 1
    assert res.err("undo_tie") == "wfs: undo: two objects moved at 2026-12-14T10:22:31Z; the last one cannot be told\n"
    t = res.tree("undo_tie")
    assert "gear" in t["shelf/upper"] and "vial" in t["shelf/lower"]


def test_undo_stops_when_an_objects_history_ends_in_something_that_is_not_a_move(res):
    assert res.rc("undo_bad") == 1
    assert res.err("undo_bad") == "wfs: undo: the .history of shelf/lower/vial ends in a line that is not a move\n"
    assert "gear" in res.tree("undo_bad")["shelf/upper"]
    # Only the last line counts: an older good line behind a bad last one is not used.
    assert res.rc("undo_bad_last") == 1
    assert res.err("undo_bad_last") == "wfs: undo: the .history of orders/1042/gear ends in a line that is not a move\n"
    assert "gear" in res.tree("undo_bad_last")["orders/1042"]


def test_undo_stops_when_the_object_is_not_where_its_history_says(res):
    assert res.rc("undo_moved") == 1
    assert res.err("undo_moved") == "wfs: undo: gear was last moved to orders/1042 but is in orders/1043; nothing is changed\n"
    assert "gear" in res.tree("undo_moved")["orders/1043"]


def test_undo_reads_a_path_the_tree_cut_short_only_where_it_can_check_it(res):
    # A destination cut to "...ers/1042" still matches where the object is; a source cut short is
    # not a place to move anything to.
    assert res.rc("undo_cut_dst") == 0
    assert "gear" in res.tree("undo_cut_dst")["shelf/upper"]
    assert res.rc("undo_cut_dst_wrong") == 1
    assert res.err("undo_cut_dst_wrong") == (
        "wfs: undo: gear was last moved to ...ers/1043 but is in orders/1042; nothing is changed\n")
    assert res.rc("undo_cut_src") == 1
    assert res.err("undo_cut_src") == (
        "wfs: undo: the old place ...pper/gear-with-a-name-that-was-too-long was cut short or had a character the history cannot keep\n")
    assert "gear" in res.tree("undo_cut_src")["orders/1042"]


def test_undo_will_not_move_an_object_onto_the_path_of_another(res):
    assert res.rc("undo_taken") == 1
    assert res.err("undo_taken") == (
        "wfs: undo: shelf/upper/gear is taken by something that is not a place; nothing is changed\n")
    t = res.tree("undo_taken")
    assert "gear" in t["orders/1042"] and "gear" in t["shelf/upper"]


def test_undo_says_so_when_the_old_place_is_gone(res):
    assert res.rc("undo_noplace") == 1
    assert res.err("undo_noplace") == "wfs: undo: there is no place shelf/gone to put gear back in; nothing is changed\n"
    assert "gear" in res.tree("undo_noplace")["orders/1042"]


def test_undo_that_the_tree_refuses_is_reported_like_any_refused_move(res):
    # The refusal is the stub mv's: a rule for gear. The tree's real answer is not tested here.
    assert res.rc("undo_refused") == 1
    out = res.lines("undo_refused")
    assert out[0] == "undo        orders/1042/gear -> shelf/upper"
    assert out[1] == REVERSES_PLACE
    assert out[2].startswith("checking    REFUSED   File exists")
    assert out[3] == "gear is already in shelf/upper."
    assert "gear" in res.tree("undo_refused")["orders/1042"]


def test_undo_takes_no_argument(res):
    assert res.rc("undo_args") == 3
    assert res.err("undo_args") == "usage: wfs undo\n"


def test_undo_says_it_is_not_mounted_and_exits_4(res):
    assert res.rc("undo_nomount") == 4
    assert res.out("undo_nomount") == ""


def test_the_undo_code_reads_history_and_neither_the_log_nor_the_login_name():
    t = (ROOT / "qnx" / "tools" / "wfs").read_text(encoding="utf-8")
    body = t[t.index("w_hist_newest() {"):t.index("# wfs inventory (H4)")]
    code = fsx.code_view(body, keep_dq=True)
    assert ".history" in body
    assert "$LOG" not in code and "w_need_log" not in code
    assert not re.search(r"\bid\b\s+-", code)


def test_no_scratch_file_is_left_behind(res):
    assert res.text("tmp.left") == ""


# ---- 6. cookbook: H2 shell example and H7 --------------------------------------------------------

SAME_STORY = "class: gear\nmass:  0.310 kg (estimated)\nmoved to orders/1042\n"


def test_the_shell_example_reads_two_properties_and_moves_the_object(res):
    assert res.rc("ex_sh") == 0
    assert res.out("ex_sh") == SAME_STORY
    t = res.tree("ex_sh")
    assert "gear" in t["orders/1042"] and "gear" not in t["shelf/upper"]


def test_the_shell_example_prints_the_reason_when_the_move_fails(res):
    assert res.rc("ex_sh_refused") == 1
    assert res.out("ex_sh_refused") == "class: gear\nmass:  0.310 kg (estimated)\nnot moved: The tote is full.\n"
    assert "gear" in res.tree("ex_sh_refused")["shelf/upper"]


def test_the_shell_example_without_a_place_is_a_usage_error(res):
    assert res.rc("ex_sh_usage") == 3
    assert res.err("ex_sh_usage") == "usage: any_language.sh OBJECT PLACE\n"


def test_a_snapshot_holds_the_properties_but_not_the_control_folder_or_the_camera_noise(res):
    assert res.rc("snap_a") == 0
    assert ".wfs" not in res.text("snap_a.top").split()
    gear = res.text("snap_a.gear").split()
    assert ".class" in gear and ".mass" in gear and ".pos" in gear
    assert ".seen" not in gear and ".conf" not in gear


def test_two_snapshots_that_differ_only_in_camera_noise_compare_equal(res):
    assert res.rc("snap_same") == 0
    assert res.out("snap_same") == ""


def test_diff_shows_that_an_object_moved(res):
    assert res.rc("snap_moved") == 1
    out = res.out("snap_moved")
    assert re.search(r"Only in \S+/s2/shelf/upper: gear\n", out)
    assert re.search(r"Only in \S+/s3/orders/1042: gear\n", out)


def test_diff_shows_a_property_that_changed(res):
    assert res.rc("snap_prop") == 1
    assert re.search(r"^diff -r .*/s3/orders/1042/gear/\.class .*/s4/orders/1042/gear/\.class$", res.out("snap_prop"), re.M)
    assert "gearbox" in res.out("snap_prop")


@pytest.mark.parametrize("case,usage", [
    ("snap_exists", "snapshot_compare.sh snap NEWDIR"),
    ("snap_usage", "snapshot_compare.sh snap NEWDIR | diff DIR1 DIR2"),
    ("snap_diff_usage", "snapshot_compare.sh diff DIR1 DIR2"),
])
def test_snapshot_compare_with_the_wrong_arguments_is_a_usage_error(res, case, usage):
    assert res.rc(case) == 3
    assert res.err(case).endswith(f"usage: {usage}\n")


# ---- 7. cookbook: H2 Python and C examples -------------------------------------------------------

def make_world(root):
    for p in (".wfs", "shelf/upper/gear", "orders/1042"):
        (root / p).mkdir(parents=True)
    (root / ".wfs" / "why").write_text("The tote is not there.\n")
    (root / "shelf/upper/gear/.class").write_text("gear\n")
    (root / "shelf/upper/gear/.mass").write_text("0.310 kg (estimated)\n")
    return root


@pytest.fixture(scope="module")
def c_example(tmp_path_factory):
    cc = shutil.which("gcc") or shutil.which("cc")
    if not cc:
        pytest.skip("no C compiler on PATH")
    exe = tmp_path_factory.mktemp("cexample") / ("any_language" + (".exe" if sys.platform == "win32" else ""))
    p = subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-o", str(exe),
                        str(COOK / "any_language.c")], capture_output=True, text=True)
    assert p.returncode == 0, p.stderr
    return exe


def run_example(kind, c_exe, root, *args):
    cmd = {"python": [sys.executable, "-I", str(COOK / "any_language.py")], "c": [str(c_exe)]}[kind]
    env = dict(os.environ, WFS_ROOT=str(root))
    return subprocess.run([*cmd, *args], env=env, capture_output=True, text=True, timeout=60)


@pytest.mark.parametrize("kind", ["python", "c"])
def test_the_python_and_c_examples_tell_the_same_story_as_the_shell_one(kind, tmp_path, request):
    exe = request.getfixturevalue("c_example") if kind == "c" else None
    root = make_world(tmp_path / "world")
    p = run_example(kind, exe, root, "shelf/upper/gear", "orders/1042")
    assert (p.returncode, p.stdout, p.stderr) == (0, SAME_STORY, "")
    assert (root / "orders/1042/gear/.class").read_text() == "gear\n"
    assert not (root / "shelf/upper/gear").exists()


@pytest.mark.parametrize("kind", ["python", "c"])
def test_the_python_and_c_examples_say_why_when_the_rename_fails(kind, tmp_path, request):
    exe = request.getfixturevalue("c_example") if kind == "c" else None
    root = make_world(tmp_path / "world")
    p = run_example(kind, exe, root, "shelf/upper/gear", "orders/9999")
    assert p.returncode == 1
    assert "not moved: " in p.stderr and "The tote is not there." in p.stderr
    assert (root / "shelf/upper/gear/.class").exists()


@pytest.mark.parametrize("kind", ["python", "c"])
def test_the_python_and_c_examples_refuse_what_is_not_an_object_and_a_missing_argument(kind, tmp_path, request):
    exe = request.getfixturevalue("c_example") if kind == "c" else None
    root = make_world(tmp_path / "world")
    assert run_example(kind, exe, root, "shelf/upper/nosuch", "orders/1042").returncode != 0
    assert run_example(kind, exe, root, "shelf/upper/gear").returncode != 0
    assert (root / "shelf/upper/gear/.class").exists()
