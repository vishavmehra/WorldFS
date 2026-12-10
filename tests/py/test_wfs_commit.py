"""`wfs commit` and `wfs restore` (P1-2, P1-4): qnx/tools/wfs-commit and its hook in qnx/tools/wfs.

What is checked, and where it ran:
  1. The tool as text: ASCII, Unix line ends, a POSIX shebang, no bash-only construct, no printf, no
     function named like a ksh alias, one default for each path.
  2. The tool run against plain directories: a plan file as the tree would serve it, and a stub for
     `wfs mv` that logs each call, can refuse or fail one, and lets the plan read "nothing to do"
     once the last step has run. The same cases run under each shell found: the sh on PATH, and dash
     inside WSL Ubuntu-24.04. A shell that is not there is skipped, with the reason.
  3. The hook: `wfs commit` and `wfs restore` hand over to wfs-commit, and say so when it is missing.

A pass here says the tool reads a plan, stops where it should and reports it. It says nothing about
QNX: nothing here ran on QNX, against wfs-tree, or under QNX's ksh, and the plan files are written
by this test, not by the tree.
"""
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
TOOLS = ROOT / "qnx" / "tools"
WIN = sys.platform == "win32"
TOOL = (TOOLS / "wfs-commit").read_text(encoding="utf-8")


# ---- 1. the tool as text ---------------------------------------------------------------------

def test_the_tool_is_plain_ascii_with_unix_line_ends_and_a_posix_shebang():
    raw = (TOOLS / "wfs-commit").read_bytes()
    assert raw.startswith(b"#!/bin/sh\n")
    assert b"\r" not in raw and b"\t" not in raw
    assert all(b < 128 for b in raw)


def test_the_tool_has_no_bash_only_construct_and_uses_only_the_allowed_utilities():
    own = set(re.findall(r"^\s*([A-Za-z_][A-Za-z_0-9]*)\(\)", TOOL, re.M))
    assert fsx.scan("wfs-commit", TOOL, own) == []


def test_the_tool_does_not_call_printf_and_names_no_function_like_a_ksh_alias():
    assert not re.search(r"\bprintf\b", fsx.code_view(TOOL, keep_dq=True))
    funcs = re.findall(r"^\s*([A-Za-z_][A-Za-z_0-9]*)\(\)", TOOL, re.M)
    assert funcs and not set(funcs) & set(base.KSH_PREDEFINED_ALIASES)


def test_each_path_has_one_default_and_the_user_words_are_plain():
    code = fsx.code_view(TOOL, keep_dq=True)
    assert len(re.findall(r"/whatif", code)) == 2        # its default, and the message that names it
    assert re.search(r"^WHATIF=\$\{WFS_WHATIF:-/whatif\}$", code, re.M)
    assert re.search(r"^PAST=\$\{WFS_PAST:-/past\}$", code, re.M)
    banned = "|".join(("fa" + "ke", "de" + "mo", "mo" + "ck", "dum" + "my"))   # the user wording rule
    assert not re.search(rf"\b({banned})\b", TOOL, re.I)
    assert TOOL.count("VERIFY IN QNX 8.0") >= 1


def test_the_hook_in_wfs_is_two_lines_and_a_function():
    wfs = (TOOLS / "wfs").read_text(encoding="utf-8")
    assert "    commit | restore) w_commit \"$w_cmd\" \"$@\" ;;\n" in wfs
    assert 'exec wfs-commit "$@"' in wfs


# ---- 2. the cases ----------------------------------------------------------------------------

# The stub of `wfs`: logs "mv <src> <dst>" in $B/calls, fails call number $FAIL_AT with $FAIL_RC,
# and, when it has run call number $LAST, puts $B/after in place of the plan (the tree catching up).
WFS_STUB = r"""#!/bin/sh
echo "$*" >> "$B/calls"
k=$(grep -c . "$B/calls")
if [ "$k" = "${FAIL_AT:-0}" ]; then
    echo "checking    REFUSED   File too large"
    echo "the solvent is for supervisors."
    exit ${FAIL_RC:-1}
fi
echo "checking    ok"
echo "moving      ok"
echo "done        $2 is in $3"
if [ "$k" = "${LAST:-0}" ] && [ -f "$B/after" ]; then cp "$B/after" "$PLAN_FILE"; fi
exit 0
"""

WRAPPER = '#!/bin/sh\nexec $SUT "$B/tools/%s" "$@"\n'

PLAN_TWO = """commit: 2 moves
1. mv shelf/gear orders/1042
2. mv bench/bolt shelf/stud
would succeed
duration  about 21.4 s
"""
PLAN_THREE = """commit: 3 moves
1. mv a/one b
2. mv a/two b
3. mv a/three b/new
would succeed
"""
PLAN_REFUSED = """commit: 2 moves
1. mv shelf/gear orders/1042
2. mv bench/solvent orders/1042
would be refused: File too large
The solvent is for supervisors.
"""
PLAN_NONE = "commit: nothing to do\nwould succeed\n"
PLAN_SKIP = """restore 1530: 1 move
1. mv orders/1042/gear shelf/gear
skipped   1 object no longer in the world
would succeed
"""
PLAN_ODD = "commit: 1 move\n1. mv a b c\nwould succeed\n"
PLAN_NOT_A_MOVE = "commit: 1 move\n1. rm a\nwould succeed\n"

DRIVER = r"""#!/bin/sh
# runs every case under the shell in $SUT; each case leaves NAME.out, NAME.err and NAME.rc in $OUT
export B SUT
SHBIN=$(command -v "$SUT")
PATH=$B/bin:$PATH
export PATH
OUT=$B/out
WFS_WHATIF=$B/whatif
WFS_PAST=$B/past
WFS_BIN=$B/bin/wfs
export WFS_WHATIF WFS_PAST WFS_BIN
mkdir -p "$OUT"
chmod +x "$B/bin/wfs" "$B/bin/wfs-commit"
$SUT -n "$B/tools/wfs-commit"; echo $? > "$OUT/syntax.rc"

fresh() {   # fresh PLAN  -> a /whatif whose plan is PLAN, no calls logged, nothing after
    rm -rf "$B/whatif" "$B/past" "$B/calls" "$B/after"
    mkdir -p "$B/whatif/.wfs" "$B/past"
    : > "$B/calls"
    PLAN_FILE=$B/whatif/.wfs/commit; export PLAN_FILE
    cp "$B/plans/$1" "$PLAN_FILE"
}
past() {    # past TIME PLAN  -> /past/TIME/.wfs/restore holding PLAN
    mkdir -p "$B/past/$1/.wfs"
    PLAN_FILE=$B/past/$1/.wfs/restore; export PLAN_FILE
    cp "$B/plans/$2" "$PLAN_FILE"
}
run() { _n=$1; shift; "$@" > "$OUT/$_n.out" 2> "$OUT/$_n.err"; echo $? > "$OUT/$_n.rc"
        cp "$B/calls" "$OUT/$_n.calls" 2>/dev/null; }
tool() { $SHBIN "$B/tools/wfs-commit" "$@"; }
w() { $SHBIN "$B/tools/wfs" "$@"; }
done_after() { cp "$B/plans/none" "$B/after"; }

# ---- commit
fresh two; done_after; LAST=2; export LAST; run commit_ok tool commit; unset LAST
fresh refused; run commit_refused tool commit
fresh two; run commit_dry tool commit -n
fresh none; run commit_none tool commit
fresh three; done_after; FAIL_AT=2; export FAIL_AT; run commit_step_refused tool commit
fresh three; FAIL_RC=2; export FAIL_RC; FAIL_AT=1; run commit_step_failed tool commit
unset FAIL_AT FAIL_RC
fresh two; LAST=2; export LAST; run commit_not_landed tool commit; unset LAST
fresh odd; run commit_odd tool commit
fresh notmove; run commit_not_a_move tool commit
fresh two; run commit_args tool commit now
fresh two; run commit_dry_args tool commit -n now
( WFS_WHATIF=$B/nowhere; export WFS_WHATIF; run commit_nomount tool commit )
fresh two; rm -f "$B/whatif/.wfs/commit"; run commit_unreadable tool commit

# ---- restore
fresh none; past 1530 skip; done_after; LAST=1; export LAST; run restore_ok tool restore 15:30; unset LAST
fresh none; past 1530 skip; run restore_plain tool restore -n 1530
fresh none; past -90s skip; run restore_relative tool restore -n -90s
fresh none; past 20261214-102231 skip; run restore_name tool restore -n 20261214-102231
fresh none; past now two; run restore_now tool restore -n now
fresh none; run restore_none tool restore 0900
fresh none; run restore_noarg tool restore
fresh none; run restore_two tool restore 1530 1600
fresh none; run restore_dots tool restore ../x
fresh none; run restore_slash tool restore a/b
fresh none; run restore_upper tool restore NOW
fresh none; run restore_dash tool restore -
fresh none; rm -rf "$B/past"; run restore_nomount tool restore 1530
fresh none; past 1530 refused; run restore_refused tool restore 1530

# ---- the hook in wfs
fresh two; run hook_commit w commit -n
fresh none; past 1530 skip; run hook_restore w restore -n 1530
fresh two; ( PATH=$B/nobin; export PATH; run hook_missing w commit -n )
"""

CASES = ["syntax"]


def plan_files():
    return {"two": PLAN_TWO, "three": PLAN_THREE, "refused": PLAN_REFUSED, "none": PLAN_NONE,
            "skip": PLAN_SKIP, "odd": PLAN_ODD, "notmove": PLAN_NOT_A_MOVE}


def write_kit(d):
    (d / "bin").mkdir(parents=True)
    (d / "nobin").mkdir()
    (d / "tools").mkdir()
    (d / "plans").mkdir()
    (d / "out").mkdir()
    for name in ("wfs", "wfs-commit"):
        (d / "tools" / name).write_bytes((TOOLS / name).read_bytes())
    (d / "bin" / "wfs").write_bytes(WFS_STUB.encode())
    (d / "bin" / "wfs-commit").write_bytes((WRAPPER % "wfs-commit").encode())
    for name, text in plan_files().items():
        (d / "plans" / name).write_bytes(text.encode())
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
        if not WIN:
            if not shutil.which("dash"):
                return "no dash on PATH"
            write_kit(d)
            p = base.run_local(d, ["dash"], "dash")
        else:
            wsl = base.have_wsl()
            if not wsl:
                return f"no WSL distro {base.WSL_DISTRO} with dash and bash (this is the dash run)"
            write_kit(d)
            p = base.run_wsl(d, wsl, "dash")
    assert (d / "out" / "syntax.rc").exists(), f"the driver stopped early: {p.stderr[-2000:]}"
    return base.Result(d / "out")


FLAVOURS = ["sh", "dash"]


@pytest.fixture(scope="module")
def runs(tmp_path_factory):
    root = tmp_path_factory.mktemp("wfs_commit")
    with ThreadPoolExecutor(max_workers=len(FLAVOURS)) as ex:
        yield {fl: ex.submit(run_flavour, fl, root / fl / "kit") for fl in FLAVOURS}


@pytest.fixture(scope="module", params=FLAVOURS)
def res(request, runs):
    r = runs[request.param].result()
    if isinstance(r, str):
        pytest.skip(r)
    return r


def calls(res, case):
    p = res.dir / f"{case}.calls"
    return [ln for ln in p.read_text().splitlines() if ln] if p.exists() else []


def test_the_tool_passes_the_syntax_check_of_the_shell(res):
    assert res.rc("syntax") == 0


# ---- wfs commit

def test_commit_runs_every_step_in_order_as_wfs_mv_and_says_the_world_matches(res):
    assert res.rc("commit_ok") == 0
    assert calls(res, "commit_ok") == ["mv shelf/gear orders/1042", "mv bench/bolt shelf/stud"]
    out = res.out("commit_ok")
    assert out.startswith(PLAN_TWO)                       # the plan first, as the tree wrote it
    assert "step 1 of 2   mv shelf/gear orders/1042\n" in out
    assert "step 2 of 2   mv bench/bolt shelf/stud\n" in out
    assert "done        shelf/gear is in orders/1042\n" in out
    assert out.endswith("commit: done. /world matches.\n")


def test_commit_shows_only_the_last_line_of_each_move_not_its_whole_progress(res):
    out = res.out("commit_ok")
    assert "checking    ok" not in out and "moving      ok" not in out
    assert out.count("done        ") == 2


def test_commit_of_a_refused_plan_moves_nothing_and_shows_why(res):
    assert res.rc("commit_refused") == 1
    assert calls(res, "commit_refused") == []
    out = res.out("commit_refused")
    assert "would be refused: File too large\nThe solvent is for supervisors.\n" in out
    assert out.endswith("commit: nothing was moved\n")


def test_commit_dash_n_prints_the_plan_and_moves_nothing(res):
    assert res.rc("commit_dry") == 0
    assert calls(res, "commit_dry") == []
    assert res.out("commit_dry") == PLAN_TWO


def test_commit_with_nothing_to_do_says_so_and_moves_nothing(res):
    assert res.rc("commit_none") == 0
    assert calls(res, "commit_none") == []
    assert res.out("commit_none") == PLAN_NONE


def test_commit_stops_at_the_first_refused_step_and_says_how_far_it_got(res):
    assert res.rc("commit_step_refused") == 1
    assert calls(res, "commit_step_refused") == ["mv a/one b", "mv a/two b"]     # not the third
    out = res.out("commit_step_refused")
    assert "REFUSED   File too large\nthe solvent is for supervisors.\n" in out
    assert out.endswith("commit: stopped at step 2 of 3. 1 moved, the rest were left.\n")


def test_commit_passes_on_the_status_of_a_step_that_failed_after_the_arm_started(res):
    assert res.rc("commit_step_failed") == 2
    assert calls(res, "commit_step_failed") == ["mv a/one b"]
    assert res.out("commit_step_failed").endswith(
        "commit: stopped at step 1 of 3. 0 moved, the rest were left.\n")


def test_commit_that_ran_but_left_the_world_different_says_so_and_exits_1(res):
    assert res.rc("commit_not_landed") == 1
    assert len(calls(res, "commit_not_landed")) == 2
    assert "the moves ran, but /world still differs" in res.err("commit_not_landed")
    assert "1. mv shelf/gear orders/1042" in res.err("commit_not_landed")


@pytest.mark.parametrize("case", ["commit_odd", "commit_not_a_move"])
def test_commit_does_not_guess_at_a_line_that_is_not_a_move(res, case):
    assert res.rc(case) == 1
    assert calls(res, case) == []
    assert "a line of the plan is not a move; nothing was moved" in res.err(case)


@pytest.mark.parametrize("case,usage", [("commit_args", "wfs commit [-n]"),
                                        ("commit_dry_args", "wfs commit [-n]")])
def test_commit_with_arguments_is_a_usage_error(res, case, usage):
    assert res.rc(case) == 3
    assert res.err(case) == f"usage: {usage}\n"
    assert calls(res, case) == []


def test_commit_without_whatif_says_so_and_exits_4(res):
    assert res.rc("commit_nomount") == 4
    assert "/whatif is not there" in res.err("commit_nomount")


def test_commit_that_cannot_read_the_plan_exits_4(res):
    assert res.rc("commit_unreadable") == 4
    assert "commit: cannot read" in res.err("commit_unreadable")


# ---- wfs restore

def test_restore_takes_a_time_with_a_colon_and_reads_the_name_without_it(res):
    assert res.rc("restore_ok") == 0
    assert calls(res, "restore_ok") == ["mv orders/1042/gear shelf/gear"]
    out = res.out("restore_ok")
    assert out.startswith(PLAN_SKIP)                      # the skipped line is shown, not hidden
    assert out.endswith("restore: done. /world matches.\n")


def test_restore_reads_the_other_time_words(res):
    for case in ("restore_plain", "restore_relative", "restore_name"):
        assert res.rc(case) == 0, case
    assert calls(res, "restore_relative") == []           # -n
    assert res.out("restore_plain") == PLAN_SKIP           # a name without a colon, as it is
    assert res.out("restore_relative") == PLAN_SKIP
    assert res.out("restore_name") == PLAN_SKIP
    assert res.out("restore_now") == PLAN_TWO


def test_restore_with_no_snapshot_that_old_says_so_and_exits_1(res):
    assert res.rc("restore_none") == 1
    assert res.err("restore_none") == "wfs: restore: no snapshot at or before 0900\n"
    assert calls(res, "restore_none") == []


@pytest.mark.parametrize("case", ["restore_noarg", "restore_two", "restore_dash"])
def test_restore_takes_exactly_one_time(res, case):
    assert res.rc(case) == 3
    assert res.err(case).startswith("usage: wfs restore [-n] <time>")


@pytest.mark.parametrize("case,word", [("restore_dots", "../x"), ("restore_slash", "a/b"),
                                       ("restore_upper", "NOW")])
def test_restore_refuses_a_word_that_is_not_a_time_before_it_looks_anywhere(res, case, word):
    assert res.rc(case) == 3
    assert res.err(case) == f"usage: wfs restore [-n] <time>: {word} is not a time\n"


def test_restore_without_past_says_so_and_exits_4(res):
    assert res.rc("restore_nomount") == 4
    assert "/past is not there" in res.err("restore_nomount")


def test_restore_of_a_refused_plan_moves_nothing(res):
    assert res.rc("restore_refused") == 1
    assert calls(res, "restore_refused") == []
    assert res.out("restore_refused").endswith("restore: nothing was moved\n")


# ---- the hook in wfs

def test_wfs_commit_and_wfs_restore_hand_over_to_wfs_commit(res):
    assert res.rc("hook_commit") == 0 and res.out("hook_commit") == PLAN_TWO
    assert res.rc("hook_restore") == 0 and res.out("hook_restore") == PLAN_SKIP


def test_wfs_commit_says_so_when_wfs_commit_is_not_installed(res):
    assert res.rc("hook_missing") == 1
    assert res.err("hook_missing") == "wfs: commit: wfs-commit is not installed on this system\n"
