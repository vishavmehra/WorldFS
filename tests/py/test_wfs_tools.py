"""The two user-facing shell tools in qnx/tools: wfs and pack.sh.

What is checked, and where it ran:
  1. The tools as text: strict POSIX sh, no printf, no function name that is a ksh alias, only the
     utilities the brief allows (the scan is the one tests/py/test_fs_scripts.py uses on tests/fs).
  2. The tools run against a stub /world made of plain directories, with a stub mv that plays the
     tree's rules (refuse, fail mid-motion, succeed). The same cases run under each shell found:
     the sh on PATH (MinGW or Git), bash --posix, and dash inside WSL Ubuntu-24.04. A shell that is
     not there is skipped, with the reason.
  3. pack.sh's pick rule against the rule in lane L16's tests/dry/dry_script.py, copied below.

A pass here says the tools behave on a plain directory tree under three shells. It says nothing
about QNX: nothing here ran on QNX, against wfs-tree, or under QNX's ksh.
"""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

import test_fs_scripts as fsx   # the forbidden-construct scan and the shell-text view

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / "qnx" / "tools"
UI_DESIGN = ROOT / "docs" / "ui-design.md"
WIN = sys.platform == "win32"
WSL_DISTRO = "Ubuntu-24.04"
SETTLE_S = 2


def text_of(name):
    return (TOOLS / name).read_text(encoding="utf-8")


# ---- 1. the tools as text ----------------------------------------------------------------------

@pytest.mark.parametrize("name", ["wfs", "pack.sh"])
def test_tool_is_plain_ascii_with_unix_line_ends_and_a_posix_shebang(name):
    raw = (TOOLS / name).read_bytes()
    assert raw.startswith(b"#!/bin/sh\n")
    assert b"\r" not in raw
    assert all(b < 128 for b in raw)
    assert b"\t" not in raw


# The brief's list of utilities has no date, and wfs needs it: "report today" asks the clock for the
# day. Nothing else is added (undo reads .history and needs no id), and pack.sh gets nothing.
EXTRA_UTILITIES = {"wfs": {"date"}}


@pytest.mark.parametrize("name", ["wfs", "pack.sh"])
def test_tool_has_no_bash_only_construct_and_uses_only_the_allowed_utilities(name):
    own = set(re.findall(r"^\s*([A-Za-z_][A-Za-z_0-9]*)\(\)", text_of(name), re.M))
    assert fsx.scan(name, text_of(name), own | EXTRA_UTILITIES.get(name, set())) == []


@pytest.mark.parametrize("name", ["wfs", "pack.sh"])
def test_tool_does_not_call_printf(name):
    # printf is not certain to exist in the QNX shell or its utilities; the brief says to avoid it.
    assert not re.search(r"\bprintf\b", fsx.code_view(text_of(name), keep_dq=True))


KSH_PREDEFINED_ALIASES = ("r stop suspend type hash history integer float functions nohup autoload "
                          "command redirect time").split()


@pytest.mark.parametrize("name", ["wfs", "pack.sh"])
def test_no_function_is_named_like_a_ksh_alias(name):
    funcs = re.findall(r"^\s*([A-Za-z_][A-Za-z_0-9]*)\(\)", text_of(name), re.M)
    assert funcs, "the tool defines no function"
    assert not set(funcs) & set(KSH_PREDEFINED_ALIASES)


def test_wfs_takes_every_path_from_one_variable():
    body = re.sub(r"<<'EOF'\n.*?\nEOF\n", "", text_of("wfs"), flags=re.S)       # the help text names /world
    code = fsx.code_view(body, keep_dq=True)
    assert len(re.findall(r"/world", code)) == 1                 # only the default of WFS_ROOT
    assert re.search(r"^ROOT=\$\{WFS_ROOT:-/world\}$", code, re.M)
    assert not re.search(r"(?<![$A-Za-z_{])/(?:tmp|proc|etc|usr|bin)\b", code.replace("${TMPDIR:-/tmp}", ""))


def test_pack_takes_every_path_from_one_variable_and_stays_short():
    code = fsx.code_view(text_of("pack.sh"), keep_dq=True)
    assert len(re.findall(r"/world", code)) == 1
    assert len(text_of("pack.sh").splitlines()) <= 60


def test_wfs_help_is_the_text_of_ui_design_2_6():
    md = UI_DESIGN.read_text(encoding="utf-8")
    m = re.search(r"## 2\.6 Help text\s+```\n(.*?)```", md, re.S)
    assert m, "docs/ui-design.md has no section 2.6 with a code block"
    mine = re.search(r"<<'EOF'\n(.*?)\nEOF\n", text_of("wfs"), re.S)
    assert mine
    # The whole help text, every line: docs/ui-design.md 2.6 is the same text as wfs help.
    assert mine.group(1) + "\n" == m.group(1)
    for line in ("  rm <object>            discard an object: a move to the bin",
                 "  ask <sentence>         ask in plain words; the same rules apply",
                 "  dry mv|rm <args>       the same, as a command: dry mv <object> <place>, dry rm <object>",
                 "  undo                   move the last object back, from its .history",
                 "  inventory              every object as CSV, mass in grams",
                 "  report today           moves, refusals and finished orders per user, from the log",
                 "  commit [-n]            make /world match /whatif; -n prints the plan and moves nothing",
                 "  restore [-n] <time>    make /world match what /past/<time> shows",
                 "  lint rules [file]      check a site rules file before it is loaded",
                 "  audit verify [file]    check the audit chain of the log; with a key, the signatures too"):
        assert line in mine.group(1).split("\n")


def test_every_marker_for_an_unchecked_qnx_call_is_present():
    # CLAUDE.md 5.5: what is not checked on QNX carries the marker.
    t = text_of("wfs")
    assert t.count("VERIFY IN QNX 8.0") >= 2
    assert "tail -n 0 -f" in t and "strerror" in t
    assert "PLACEHOLDER: docs/content.md 4.2 has no reason for a missing bin" in t
    assert "that /proc/boot is on the PATH" in t


# ---- 2. the stub /world and the stubs ----------------------------------------------------------

MV_STUB = r"""#!/bin/sh
# stub mv for the tests: the tree's rename rules from $WFS_ROOT/.wfs/refuse, else a real mv.
# A rule is: name|kind|errno|text|why   kind: refused, failed or silent
W=$WFS_ROOT
src=$1
dst=$2
name=${src##*/}
rel=${src#"$W"/}
now=2026-12-09T00:00:00+05:30
if [ -f "$W/.wfs/refuse" ]; then
    while IFS='|' read -r n kind en text why; do
        [ "$n" = "$name" ] || continue
        case $kind in
            refused) echo "$now REFUSED $rel $en" >> "$W/.wfs/events" ;;
            failed) sleep 1; echo "$now LEAVE ${rel%/*} $name" >> "$W/.wfs/events"; sleep 1 ;;
            silent) ;;
        esac
        echo "$why" > "$W/.wfs/why"
        echo "mv: cannot move '$src' to '$dst': $text" >&2
        exit 1
    done < "$W/.wfs/refuse"
fi
if "$REAL_MV" "$@"; then
    : > "$W/.wfs/why"
    echo "$now LEAVE ${rel%/*} $name" >> "$W/.wfs/events"
    exit 0
fi
exit 1
"""

WFS_WRAPPER = """#!/bin/sh
# runs the real wfs under the shell being tested
exec $SUT "$B/tools/wfs" "$@"
"""

# stub wfs-ask: says exactly what it was given, copies stdin, leaves with $ASK_RC. It lives in its own
# directory that only the ask cases put on PATH, so the "not found" case is a plain PATH without it.
ASK_STUB = r"""#!/bin/sh
printf 'argc=%s\n' "$#"
for a in "$@"; do printf 'arg=<%s>\n' "$a"; done
while IFS= read -r l; do printf 'stdin=<%s>\n' "$l"; done
echo "to stderr" >&2
exit ${ASK_RC:-0}
"""

# One sentence with spaces at both ends, doubled spaces, both kinds of quote, a glob, a variable, a
# backslash, a command substitution and a semicolon: nothing in it may be touched on the way through.
ASK_SENTENCE = r'''  pack "order 1044"; it's   *  $HOME \n \\ `x` $(y) ?  '''

# The rule of lane L16 (tests/dry/dry_script.py, resolve()): a name of the form <class> or
# <class>.<n> that is still on a shelf. The order is the coordinator's ruling (2026-12-09), which
# L16 follows too: the lowest number first, the bare name counting as 0, so gear.2 before gear.10.
REPLICA_WORLD = {
    "upper": ["gear", "gear.2", "gear.10", "gear.3", "gearbox", "gear.x", "gear-2", "bracket"],
    "lower": ["gear.1", "gear.20", "gear.9a", "xgear", "gear.007", "vial"],
}


def natural_key(name):
    return (int(name.partition(".")[2] or 0), name)


def l16_picks(world, cls):
    """What L16's model packs, one row after another, until nothing is free."""
    form = re.compile(re.escape(cls) + r"(\.\d+)?")
    where = {n: "shelf/" + p for p, names in world.items() for n in names}
    picks = []
    while True:
        free = sorted((n for n in where if form.fullmatch(n) and where[n].startswith("shelf/")), key=natural_key)
        if not free:
            return picks
        picks.append((free[0], where.pop(free[0]).split("/")[1]))


DRIVER = r"""#!/bin/sh
# runs every case under the shell in $SUT; each case leaves NAME.out, NAME.err and NAME.rc in $OUT
REAL_MV=$(command -v mv)
export REAL_MV B SUT
PATH=$B/bin:$PATH
export PATH
W=$B/world
OUT=$B/out
WFS_ROOT=$W
WFS_SETTLE_S=@SETTLE@
TMPDIR=$B/tmp
export WFS_ROOT WFS_SETTLE_S TMPDIR
mkdir -p "$OUT" "$TMPDIR"

for f in wfs pack.sh; do $SUT -n "$B/tools/$f"; echo $? > "$OUT/syntax_$f.rc"; done

mkworld0() {
    rm -rf "$W"
    mkdir -p "$W/.wfs" "$W/shelf/upper" "$W/shelf/lower" "$W/bench" "$W/orders/1042" "$W/orders/1043" "$W/orders/1044" "$W/bin"
    for o in gear gear.2 bracket sensor-box; do mkdir "$W/shelf/upper/$o"; echo "${o%%.*}" > "$W/shelf/upper/$o/.class"; done
    for o in oil-bottle vial solvent motor; do mkdir "$W/shelf/lower/$o"; echo "$o" > "$W/shelf/lower/$o/.class"; done
    for o in apple ball-bearing; do mkdir "$W/bench/$o"; echo "$o" > "$W/bench/$o/.class"; done
    for f in why plan events refuse; do : > "$W/.wfs/$f"; done
    echo act > "$W/.wfs/mode"
    echo 0 > "$W/.wfs/estop"
    echo "period_us 1000" > "$W/.wfs/timing"
    echo "mode=act safety=armed queue=0 scene_age_ms=42 spec=1" > "$W/.wfs/status"
    echo "tree=healthy referee=healthy plan=healthy ctrl=healthy armdrv=healthy" >> "$W/.wfs/status"
    echo "safety=healthy scene=healthy eyes=healthy ask=absent" >> "$W/.wfs/status"
}
mkworld0
"$REAL_MV" "$W" "$B/world0"
mkworld() { rm -rf "$W"; cp -R "$B/world0" "$W"; }
rule() { echo "$1" >> "$W/.wfs/refuse"; }
snap() {
    ls "$W/shelf/upper" "$W/shelf/lower" "$W/bench" "$W/orders/1042" "$W/orders/1043" "$W/orders/1044" "$W/bin" > "$OUT/$1.tree"
}
run() { _n=$1; shift; "$@" > "$OUT/$_n.out" 2> "$OUT/$_n.err"; echo $? > "$OUT/$_n.rc"; }
w() { $SUT "$B/tools/wfs" "$@"; }
pk() { $SUT "$B/tools/pack.sh" "$@"; }

# ---- wfs: the small commands
mkworld; run w_noargs w
mkworld; run w_help w help
mkworld; run w_unknown w frob
( WFS_ROOT=$B/nomount; export WFS_ROOT
  run w_nomount_status w status
  run w_nomount_why w why
  run w_nomount_mv w mv shelf/upper/gear orders/1043
  run w_nomount_mode w mode
  run w_nomount_stop w stop
  run w_nomount_errno_still_works w errno "Permission denied" )
mkworld; run w_status w status
mkworld
echo "WorldFS 0.1.0   mode: act   stop: clear" > "$W/.wfs/status"
echo "queue   0 waiting" >> "$W/.wfs/status"
run w_status_human w status
mkworld; run w_why_empty w why
mkworld; echo "motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg." > "$W/.wfs/why"
run w_why_text w why
mkworld; run w_stop w stop; cp "$W/.wfs/estop" "$OUT/w_stop.estop"
mkworld; echo 1 > "$W/.wfs/estop"; run w_clear w clear; cp "$W/.wfs/estop" "$OUT/w_clear.estop"
mkworld; rm "$W/.wfs/estop"; mkdir "$W/.wfs/estop"; run w_stop_fail w stop
mkworld; rm "$W/.wfs/estop"; mkdir "$W/.wfs/estop"; echo "Only an operator may re-arm." > "$W/.wfs/why"; run w_clear_fail w clear
mkworld; run w_mode_show w mode
mkworld; run w_mode_set w mode simulate; cp "$W/.wfs/mode" "$OUT/w_mode_set.mode"
mkworld; run w_mode_bad w mode fly
mkworld; rm "$W/.wfs/mode"; mkdir "$W/.wfs/mode"; echo "Stopped." > "$W/.wfs/why"; run w_mode_fail w mode act
mkworld; run w_timing w timing
mkworld; run w_ls w ls shelf/upper
mkworld; run w_ls_abs w ls "$W/shelf/lower"
mkworld; run w_plan w plan shelf/upper/gear orders/1043; cp "$W/.wfs/plan" "$OUT/w_plan.plan"
mkworld; rm "$W/.wfs/plan"; mkdir "$W/.wfs/plan"; echo "solvent is for supervisors." > "$W/.wfs/why"; run w_plan_refused w plan shelf/lower/solvent orders/1043
mkworld; run w_plan_usage w plan one

# ---- wfs ask
IFS= read -r ASKS <<'EOT'
@ASK_SENTENCE@
EOT
export ASKS
(  PATH=$B/askbin:$PATH; export PATH
   mkworld; run w_ask_plain w ask "pack order 1044" < /dev/null
   mkworld; run w_ask_quoting w ask "$ASKS" < /dev/null
   mkworld; run w_ask_words w ask pack order 1044 < /dev/null
   mkworld; printf 'first line\n  second   line  \n' | run w_ask_stdin w ask "pack order 1044"
   mkworld; ( ASK_RC=7; export ASK_RC; run w_ask_rc w ask "pack order 1044" < /dev/null )
   ( WFS_ROOT=$B/nomount; export WFS_ROOT; run w_ask_nomount w ask "pack order 1044" < /dev/null )
   run w_ask_usage w ask < /dev/null
   run w_ask_empty w ask "" < /dev/null )
mkworld; run w_ask_missing w ask "pack order 1044" < /dev/null

# ---- wfs errno
mkworld
while IFS='|' read -r text; do
    [ -n "$text" ] || continue
    echo "$text|$(w errno "$text")" >> "$OUT/errno.table"
done <<'EOT'
Operation not permitted
No such file or directory
Input/output error
Permission denied
Device or resource busy
File exists
Not a directory
Invalid argument
File too large
No space left on device
Read-only file system
Numerical result out of range
Directory not empty
Stale file handle
Operation canceled
No route to host
mv: cannot move 'shelf/lower/motor' to 'orders/1043/': File too large
EOT
run w_errno_unknown w errno "Something nobody wrote"
run w_errno_noargs w errno

# ---- wfs mv
mkworld; run w_mv_ok w mv shelf/upper/gear orders/1043; snap w_mv_ok
mkworld; run w_mv_abs w mv "$W/shelf/upper/bracket" "$W/orders/1043/"; snap w_mv_abs
mkworld; run w_mv_relabel w mv shelf/upper/gear orders/1043/cog; snap w_mv_relabel
mkworld; echo simulate > "$W/.wfs/mode"; run w_mv_sim w mv shelf/upper/gear orders/1043
mkworld; rule 'motor|refused|EFBIG|File too large|motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm limit is 3.0 kg.'
run w_mv_refused w mv shelf/lower/motor orders/1043; snap w_mv_refused
mkworld; rule 'solvent|silent|EACCES|Permission denied|solvent belongs to stock:supervisor with mode 0770. You are alex (groups: stock).'
run w_mv_refused_silent w mv shelf/lower/solvent orders/1043; snap w_mv_refused_silent
mkworld; rule 'bracket|failed|ECANCELED|Operation canceled|The emergency stop was set at 10:41. Clear it to continue.'
run w_mv_failed w mv shelf/upper/bracket orders/1043; snap w_mv_failed
mkworld; rule 'vial|silent|EIO|Input/output error|vial was not seen after the move. Check the bench.'
run w_mv_failed_eio w mv shelf/lower/vial orders/1043; snap w_mv_failed_eio
mkworld; run w_mv_nosuch w mv shelf/upper/nosuch orders/1043
mkworld; run w_mv_usage w mv shelf/upper/gear

# ---- wfs rm
mkworld; run w_rm_noargs w rm
mkworld; run w_rm_two w rm shelf/upper/gear shelf/upper/bracket
mkworld; run w_rm_option w rm -r shelf/upper/gear; snap w_rm_option
mkworld; run w_rm_ok w rm shelf/upper/bracket; snap w_rm_ok
mkworld; run w_rm_abs w rm "$W/shelf/upper/gear"; snap w_rm_abs
mkworld; run w_rm_outside w rm /etc/passwd
mkworld; run w_rm_dotdot w rm shelf/upper/../../../etc; snap w_rm_dotdot
mkworld; run w_rm_property w rm shelf/upper/gear/.class; ls -a "$W/shelf/upper/gear" > "$OUT/w_rm_property.gear"
mkworld; run w_rm_control w rm .wfs/status; snap w_rm_control
mkworld; run w_rm_place w rm shelf/upper; snap w_rm_place
mkworld; run w_rm_missing w rm shelf/upper/nosuch
mkworld; run w_rm_pattern w rm 'shelf/upper/*'; snap w_rm_pattern
mkworld; rm -r "$W/bin"; run w_rm_nobin w rm shelf/upper/bracket; snap w_rm_nobin
mkworld; rule 'motor|refused|EFBIG|File too large|motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm limit is 3.0 kg.'
run w_rm_refused w rm shelf/lower/motor; snap w_rm_refused
ls "$TMPDIR" > "$OUT/tmp.left"

# ---- pack.sh
CSV=$B/orders.csv
mkworld; mkdir "$W/shelf/upper/gear.3"
cat > "$CSV" <<'EOT'
order,part
1043,gear
1043,gear
1044,gear
EOT
run pk_order pk "$CSV"; snap pk_order

mkworld; mkdir "$W/shelf/upper/gear.3"; "$REAL_MV" "$W/shelf/upper/gear" "$W/orders/1042/"
cat > "$CSV" <<'EOT'
1043,gear
1043,gear
1044,gear
EOT
run pk_gone pk "$CSV"; snap pk_gone

mkworld; rm -r "$W/shelf/upper/gear"; mkdir "$W/shelf/upper/gear.10"
cat > "$CSV" <<'EOT'
1043,gear
1043,gear
EOT
run pk_lex pk "$CSV"; snap pk_lex

mkworld; rm -r "$W/shelf/upper/gear" "$W/shelf/upper/gear.2"; mkdir "$W/shelf/lower/gear.2" "$W/shelf/upper/gear.3"
cat > "$CSV" <<'EOT'
1043,gear
1043,gear
1044,oil-bottle
EOT
run pk_shelves pk "$CSV"; snap pk_shelves

mkworld; rm -r "$W/shelf/upper/gear" "$W/shelf/upper/gear.2"
mkdir "$W/shelf/upper/gearbox" "$W/shelf/upper/gear.x" "$W/shelf/upper/gear-2" "$W/shelf/lower/xgear" "$W/orders/1042/gear"
[ -z "$DOTNAME" ] || mkdir "$W/shelf/upper/gear."
echo "1043,gear" > "$CSV"
run pk_similar pk "$CSV"; snap pk_similar

mkworld; rule 'motor|refused|EFBIG|File too large|motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm limit is 3.0 kg.'
cat > "$CSV" <<'EOT'
1043,motor
1043,bracket
EOT
run pk_refused pk "$CSV"; snap pk_refused

mkworld; rule 'solvent|refused|EACCES|Permission denied|solvent belongs to stock:supervisor with mode 0770. You are alex (groups: stock).'
echo "1044,solvent" > "$CSV"
run pk_permission pk "$CSV"

mkworld; echo "9999,gear" > "$CSV"; run pk_no_tote pk "$CSV"; snap pk_no_tote

mkworld
cat > "$CSV" <<'EOT'
order,part

# a comment
1043,gear
EOT
run pk_header pk "$CSV"; snap pk_header

# data/orders.csv as shipped (copied into the kit): pack.sh and the cookbook's pack_orders.sh
mkworld; run pk_orders_csv pk "$B/orders_copy.csv"; snap pk_orders_csv
mkworld; mkdir "$W/shelf/gear" "$W/shelf/bracket" "$W/shelf/sensor-box"
sed "s|/world|$W|g" "$B/tools/pack_orders.sh" > "$B/pack_orders_here.sh"
( cd "$B" && cp "$B/orders_copy.csv" orders.csv && run po_orders $SUT "$B/pack_orders_here.sh" )
ls "$W/orders/1043" > "$OUT/po_orders.tote"

mkworld; run pk_noargs pk
mkworld; run pk_nofile pk "$B/no-such-file.csv"
mkworld; echo "1043," > "$CSV"; run pk_noclass pk "$CSV"

mkworld
@REPLICA_MKDIRS@
@REPLICA_CSV@
run pk_replica pk "$CSV"; snap pk_replica
"""


def msys_path(p):
    s = Path(p).as_posix()
    m = re.match(r"^([A-Za-z]):(/.*)$", s)
    if not m:
        return s
    return "/" + m.group(1).lower() + m.group(2)


def wsl_path(p):
    s = Path(p).as_posix()
    m = re.match(r"^([A-Za-z]):(/.*)$", s)
    return f"/mnt/{m.group(1).lower()}{m.group(2)}" if m else s


def driver_text():
    mk = "\n".join(
        f'mkdir "$W/shelf/{place}/{name}"' for place, names in REPLICA_WORLD.items() for name in names
        if not (place == "upper" and name in ("gear", "gear.2", "bracket")) and name != "vial")
    # mkworld already made gear, gear.2, bracket and sensor-box on upper, vial on lower
    rows = len(l16_picks(REPLICA_WORLD, "gear")) + 1
    csv = 'cat > "$CSV" <<\'EOT\'\n' + "".join("1043,gear\n" for _ in range(rows)) + "EOT"
    return (DRIVER.replace("@SETTLE@", str(SETTLE_S)).replace("@REPLICA_MKDIRS@", mk)
            .replace("@REPLICA_CSV@", csv).replace("@ASK_SENTENCE@", ASK_SENTENCE))


def have_wsl():
    """The wsl launcher when the distro answers, else None."""
    wsl = shutil.which("wsl.exe") or shutil.which("wsl")
    if not wsl:
        return None
    try:
        p = subprocess.run([wsl, "-d", WSL_DISTRO, "--exec", "sh", "-c", "command -v dash && command -v bash"],
                           capture_output=True, text=True, timeout=120)
    except (OSError, subprocess.SubprocessError):
        return None
    return wsl if p.returncode == 0 and "dash" in p.stdout and "bash" in p.stdout else None


def write_kit(d, sut, b):
    (d / "bin").mkdir(parents=True)
    (d / "tools").mkdir()
    (d / "out").mkdir()
    for name in ("wfs", "pack.sh", "cookbook/pack_orders.sh"):
        (d / "tools" / Path(name).name).write_bytes((TOOLS / name).read_bytes())
    (d / "orders_copy.csv").write_bytes((ROOT / "data" / "orders.csv").read_bytes())
    (d / "bin" / "mv").write_bytes(MV_STUB.encode())
    (d / "bin" / "wfs").write_bytes(WFS_WRAPPER.encode())
    (d / "askbin").mkdir()
    (d / "askbin" / "wfs-ask").write_bytes(ASK_STUB.encode())
    (d / "driver.sh").write_bytes(driver_text().encode())


def run_local(d, argv, sut):
    env = dict(os.environ)
    env.update(B=msys_path(d), SUT=sut)
    env.pop("DOTNAME", None)
    return subprocess.run([*argv, str(d / "driver.sh")], env=env, capture_output=True, text=True, timeout=1500)


def run_wsl(d, wsl, sut):
    # A private directory from mktemp -d inside WSL for every run, removed by this run alone: lanes
    # share one WSL, and a fixed /tmp name let one run delete another's kit mid-run.
    script = ('work=$(mktemp -d /tmp/wfstools-XXXXXX) || exit 1; trap \'rm -rf "$work"\' EXIT; '
              'cp -r "$1/." "$work" && cd "$work" && '
              'B="$work" SUT="$2" DOTNAME=1 $2 "$work/driver.sh"; rc=$?; '
              'rm -rf "$1/out" && cp -r "$work/out" "$1/out"; exit $rc')
    return subprocess.run([wsl, "-d", WSL_DISTRO, "--exec", "sh", "-c", script, "sh", wsl_path(d), sut],
                          capture_output=True, text=True, timeout=1500)


class Result:
    def __init__(self, out):
        self.dir = Path(out)

    def _read(self, name):
        p = self.dir / name
        assert p.exists(), f"case did not run: {name} (the driver stopped early)"
        return p.read_bytes().decode("utf-8")

    def out(self, case):
        return self._read(f"{case}.out")

    def err(self, case):
        return self._read(f"{case}.err")

    def rc(self, case):
        return int(self._read(f"{case}.rc").strip())

    def lines(self, case):
        return self.out(case).splitlines()

    def tree(self, case):
        """The places and what is in each: {"shelf/upper": ["bracket", ...], ...} (one ls call)."""
        t, key = {}, None
        for line in self._read(f"{case}.tree").splitlines():
            if line.endswith(":") and "/world/" in line:
                key = line[:-1].split("/world/", 1)[1]
                t[key] = []
            elif line and key is not None:
                t[key].append(line)
        return {k: sorted(v) for k, v in t.items()}

    def text(self, name):
        return self._read(name)


FLAVOURS = ["sh", "dash", "bash-posix"]      # the sh on PATH here; dash and bash --posix in WSL


def run_flavour(flavour, d):
    """Run the driver under one shell. A Result, or the text of why that shell is not there."""
    if flavour == "sh":
        sh = shutil.which("sh")
        if not sh:
            return "no sh on PATH"
        write_kit(d, "sh", None)
        p = run_local(d, [sh], "sh")
    else:
        sut = {"dash": "dash", "bash-posix": "bash --posix"}[flavour]
        if WIN:
            wsl = have_wsl()
            if not wsl:
                return f"no WSL distro {WSL_DISTRO} with dash and bash (this is the {flavour} run)"
            write_kit(d, sut, None)
            p = run_wsl(d, wsl, sut)
        else:
            if not shutil.which(sut.split()[0]):
                return f"no {sut.split()[0]} on PATH"
            write_kit(d, sut, None)
            p = run_local(d, [*sut.split()], sut)
    assert (d / "out" / "w_noargs.rc").exists(), f"the driver stopped early: {p.stderr[-2000:]}"
    r = Result(d / "out")
    r.driver_stderr = p.stderr
    return r


@pytest.fixture(scope="module")
def runs(tmp_path_factory):
    """The three shells run side by side; each test waits for its own shell's result."""
    from concurrent.futures import ThreadPoolExecutor
    base = tmp_path_factory.mktemp("kits")
    with ThreadPoolExecutor(max_workers=len(FLAVOURS)) as ex:
        yield {fl: ex.submit(run_flavour, fl, base / fl.replace(" ", "_") / "kit") for fl in FLAVOURS}


@pytest.fixture(scope="module", params=FLAVOURS)
def res(request, runs):
    got = runs[request.param].result()
    if isinstance(got, str):
        pytest.skip(got)
    return got


STAGES = ["checking", "planning", "moving", "verifying", "done"]


def stage_words(lines):
    return [ln.split()[0] for ln in lines if ln.split() and ln.split()[0] in STAGES]


def test_both_tools_pass_the_syntax_check_of_the_shell(res):
    assert res.text("syntax_wfs.rc").strip() == "0"
    assert res.text("syntax_pack.sh.rc").strip() == "0"


# ---- the small commands ----

def test_wfs_with_no_command_prints_the_usage_and_exits_3(res):
    assert res.rc("w_noargs") == 3
    assert res.err("w_noargs").startswith("usage: wfs <command> [args]\n")
    assert res.out("w_noargs") == ""


def test_wfs_help_prints_the_help_text_and_exits_0(res):
    assert res.rc("w_help") == 0
    assert res.out("w_help").startswith("usage: wfs <command> [args]\n")
    assert res.out("w_help").rstrip().endswith("Paths may be given with or without the /world prefix.")


def test_wfs_unknown_command_is_named_and_exits_3(res):
    assert res.rc("w_unknown") == 3
    assert res.err("w_unknown") == "wfs: unknown command 'frob'. Try: wfs help\n"


@pytest.mark.parametrize("case", ["status", "why", "mv", "mode", "stop"])
def test_wfs_says_it_is_not_mounted_and_exits_4(res, case):
    assert res.rc(f"w_nomount_{case}") == 4
    assert re.fullmatch(r"wfs: WorldFS is not mounted at \S+/nomount\n", res.err(f"w_nomount_{case}"))
    assert res.out(f"w_nomount_{case}") == ""


def test_wfs_errno_needs_no_mount(res):
    assert res.rc("w_nomount_errno_still_works") == 0
    assert res.out("w_nomount_errno_still_works") == "EACCES\n"


def test_wfs_status_shows_the_mode_and_the_health_of_every_process(res):
    assert res.rc("w_status") == 0
    lines = res.lines("w_status")
    assert lines[0].startswith("WorldFS   mode: act ")
    assert "safety: armed" in lines[0] and "queue: 0" in lines[0]
    body = "\n".join(lines[1:])
    for proc in "tree referee plan ctrl armdrv safety scene eyes".split():
        assert f"{proc}: healthy" in body
    assert "ask: absent" in body
    assert all(len(ln) <= 80 for ln in lines)
    assert "\x1b" not in res.out("w_status")


def test_wfs_status_prints_a_ready_made_summary_unchanged(res):
    assert res.out("w_status_human") == "WorldFS 0.1.0   mode: act   stop: clear\nqueue   0 waiting\n"


def test_wfs_why_prints_the_sentence_and_prints_nothing_when_there_is_none(res):
    assert res.out("w_why_text") == "motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg.\n"
    assert res.rc("w_why_text") == 0
    assert res.out("w_why_empty") == ""
    assert res.rc("w_why_empty") == 0


def test_wfs_stop_writes_1_and_says_so(res):
    assert res.rc("w_stop") == 0
    assert res.out("w_stop") == "stopped. Nothing will move until: wfs clear\n"
    assert res.text("w_stop.estop").strip() == "1"


def test_wfs_clear_writes_0_and_says_so(res):
    assert res.rc("w_clear") == 0
    assert res.out("w_clear") == "cleared.\n"
    assert res.text("w_clear.estop").strip() == "0"


def test_wfs_stop_that_did_not_take_is_loud_and_exits_1(res):
    assert res.rc("w_stop_fail") == 1
    assert "NOT set" in res.err("w_stop_fail")
    assert "stopped." not in res.out("w_stop_fail")


def test_wfs_clear_that_did_not_take_exits_1_and_gives_the_reason(res):
    assert res.rc("w_clear_fail") == 1
    assert "still set" in res.err("w_clear_fail")
    assert res.out("w_clear_fail") == "Only an operator may re-arm.\n"
    assert "cleared." not in res.out("w_clear_fail")


def test_wfs_mode_shows_sets_and_reports_what_it_was(res):
    assert res.out("w_mode_show") == "mode: act\n"
    assert res.rc("w_mode_set") == 0
    assert res.out("w_mode_set") == "mode: simulate (was act)\n"
    assert res.text("w_mode_set.mode").strip() == "simulate"


def test_wfs_mode_with_a_bad_word_is_a_usage_error(res):
    assert res.rc("w_mode_bad") == 3
    assert res.err("w_mode_bad") == "usage: wfs mode [observe|simulate|act]\n"


def test_wfs_mode_that_was_refused_exits_1_with_the_reason(res):
    assert res.rc("w_mode_fail") == 1
    assert "was not changed" in res.err("w_mode_fail")
    assert res.out("w_mode_fail") == "Stopped.\n"


def test_wfs_timing_prints_the_file(res):
    assert res.out("w_timing") == "period_us 1000\n"


def test_wfs_ls_lists_a_place_given_with_or_without_the_prefix(res):
    assert sorted(res.lines("w_ls")) == ["bracket", "gear", "gear.2", "sensor-box"]
    assert sorted(res.lines("w_ls_abs")) == ["motor", "oil-bottle", "solvent", "vial"]


def test_wfs_plan_writes_the_command_and_prints_what_the_file_then_holds(res):
    assert res.rc("w_plan") == 0
    assert res.text("w_plan.plan") == "mv shelf/upper/gear orders/1043\n"
    assert res.out("w_plan") == "mv shelf/upper/gear orders/1043\n"


def test_wfs_plan_that_was_refused_exits_1_with_the_reason(res):
    assert res.rc("w_plan_refused") == 1
    assert res.out("w_plan_refused") == "solvent is for supervisors.\n"
    assert "refused" in res.err("w_plan_refused")


def test_wfs_plan_without_a_place_is_a_usage_error(res):
    assert res.rc("w_plan_usage") == 3
    assert res.err("w_plan_usage") == "usage: wfs plan <object> <place>\n"


def ask_args(sentence):
    return f"argc=1\narg=<{sentence}>\n"


def test_wfs_ask_hands_the_sentence_to_wfs_ask_as_one_argument(res):
    assert res.out("w_ask_plain") == ask_args("pack order 1044")
    assert res.rc("w_ask_plain") == 0


def test_wfs_ask_passes_spaces_quotes_globs_and_backslashes_through_untouched(res):
    assert res.out("w_ask_quoting") == ask_args(ASK_SENTENCE)


def test_wfs_ask_joins_words_typed_without_quotes_into_one_argument(res):
    assert res.out("w_ask_words") == ask_args("pack order 1044")


def test_wfs_ask_passes_stdin_stdout_and_stderr_straight_through(res):
    assert res.out("w_ask_stdin") == (ask_args("pack order 1044")
                                      + "stdin=<first line>\nstdin=<  second   line  >\n")
    assert res.err("w_ask_stdin") == "to stderr\n"


def test_wfs_ask_exits_with_the_status_of_wfs_ask(res):
    assert res.rc("w_ask_rc") == 7


def test_wfs_ask_does_not_need_world_to_be_mounted(res):
    assert res.rc("w_ask_nomount") == 0
    assert res.out("w_ask_nomount") == ask_args("pack order 1044")


@pytest.mark.parametrize("case", ["w_ask_usage", "w_ask_empty"])
def test_wfs_ask_without_a_sentence_is_a_usage_error(res, case):
    assert res.rc(case) == 3
    assert res.err(case) == "usage: wfs ask <sentence>\n"
    assert res.out(case) == ""


def test_wfs_ask_says_so_and_exits_1_when_wfs_ask_is_not_there(res):
    assert res.rc("w_ask_missing") == 1
    assert res.err("w_ask_missing") == "wfs: ask: wfs-ask is not installed on this system\n"
    assert res.out("w_ask_missing") == ""


ERRNO_TABLE = {
    "Operation not permitted": "EPERM", "No such file or directory": "ENOENT",
    "Input/output error": "EIO", "Permission denied": "EACCES", "Device or resource busy": "EBUSY",
    "File exists": "EEXIST", "Not a directory": "ENOTDIR", "Invalid argument": "EINVAL",
    "File too large": "EFBIG", "No space left on device": "ENOSPC", "Read-only file system": "EROFS",
    "Numerical result out of range": "ERANGE", "Directory not empty": "ENOTEMPTY",
    "Stale file handle": "ESTALE", "Operation canceled": "ECANCELED", "No route to host": "EHOSTUNREACH",
    "mv: cannot move 'shelf/lower/motor' to 'orders/1043/': File too large": "EFBIG",
}


def test_wfs_errno_names_the_errno_of_each_message(res):
    got = dict(line.rsplit("|", 1) for line in res.text("errno.table").splitlines())
    assert got == ERRNO_TABLE


def test_wfs_errno_for_text_it_does_not_know_prints_a_question_mark_and_exits_1(res):
    assert res.out("w_errno_unknown") == "?\n"
    assert res.rc("w_errno_unknown") == 1
    assert res.rc("w_errno_noargs") == 3
    assert res.err("w_errno_noargs") == "usage: wfs errno <message>\n"


def test_the_errno_table_matches_the_wording_of_this_hosts_c_library():
    # The Linux wording, from the standard library: a drift here means a message the table misses.
    import errno
    import os
    names = {"EPERM": "Operation not permitted", "ENOENT": "No such file or directory",
             "EIO": "Input/output error", "EACCES": "Permission denied", "EEXIST": "File exists",
             "ENOTDIR": "Not a directory", "EINVAL": "Invalid argument", "EFBIG": "File too large",
             "ENOSPC": "No space left on device", "EROFS": "Read-only file system",
             "ENOTEMPTY": "Directory not empty"}
    if sys.platform.startswith("linux"):
        for n, text in names.items():
            assert os.strerror(getattr(errno, n)) == text
    assert set(names.values()) <= set(ERRNO_TABLE)


# ---- wfs mv ----

def test_wfs_mv_prints_the_five_stage_words_in_order_and_moves_the_object(res):
    assert res.rc("w_mv_ok") == 0
    lines = res.lines("w_mv_ok")
    assert stage_words(lines) == STAGES
    assert [ln.split()[0] for ln in lines] == STAGES
    assert lines[-1] == "done        gear is in orders/1043"
    t = res.tree("w_mv_ok")
    assert t["orders/1043"] == ["gear"] and "gear" not in t["shelf/upper"]


def test_wfs_mv_accepts_the_mount_prefix_and_a_trailing_slash(res):
    assert res.rc("w_mv_abs") == 0
    assert res.lines("w_mv_abs")[-1] == "done        bracket is in orders/1043"
    assert res.tree("w_mv_abs")["orders/1043"] == ["bracket"]


def test_wfs_mv_with_a_new_final_name_says_where_the_object_is(res):
    assert res.rc("w_mv_relabel") == 0
    assert res.lines("w_mv_relabel")[-1] == "done        gear is at orders/1043/cog"


def test_wfs_mv_in_simulate_mode_says_nothing_moved(res):
    assert res.rc("w_mv_sim") == 0
    assert res.lines("w_mv_sim")[-1] == "done        gear would be in orders/1043 (simulate mode: nothing moved)"


def test_wfs_mv_refusal_stops_at_checking_with_the_reason_and_exits_1(res):
    assert res.rc("w_mv_refused") == 1
    lines = res.lines("w_mv_refused")
    assert lines == ["checking    REFUSED   File too large",
                     "motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm limit is 3.0 kg."]
    assert stage_words(lines) == ["checking"]
    t = res.tree("w_mv_refused")
    assert "motor" in t["shelf/lower"] and t["orders/1043"] == []


def test_wfs_mv_refusal_is_a_refusal_even_if_the_events_were_missed(res):
    assert res.rc("w_mv_refused_silent") == 1
    assert res.lines("w_mv_refused_silent")[0] == "checking    REFUSED   Permission denied"
    assert "solvent" in res.tree("w_mv_refused_silent")["shelf/lower"]


def test_wfs_mv_failure_after_the_arm_started_is_failed_at_moving_and_exits_2(res):
    assert res.rc("w_mv_failed") == 2
    lines = res.lines("w_mv_failed")
    assert lines == ["checking    ok", "planning    ok", "moving      FAILED    Operation canceled",
                     "The emergency stop was set at 10:41. Clear it to continue."]
    assert stage_words(lines) == ["checking", "planning", "moving"]


def test_wfs_mv_input_output_error_is_a_failure_even_without_events(res):
    assert res.rc("w_mv_failed_eio") == 2
    assert res.lines("w_mv_failed_eio")[2] == "moving      FAILED    Input/output error"


def test_wfs_mv_of_a_missing_object_is_refused_at_checking(res):
    assert res.rc("w_mv_nosuch") == 1
    assert res.lines("w_mv_nosuch") == ["checking    REFUSED   No such file or directory"]


def test_wfs_mv_without_a_place_is_a_usage_error(res):
    assert res.rc("w_mv_usage") == 3
    assert res.err("w_mv_usage") == "usage: wfs mv <object> <place>\n"


def test_wfs_mv_leaves_no_scratch_file_behind(res):
    assert res.text("tmp.left") == ""


def test_wfs_mv_waits_for_its_event_follower_before_it_removes_the_scratch_files():
    # The follower opens its output file a moment after it starts; one killed in that moment could
    # create the file again after rm. A leftover wfs.<pid>.events showed this once under load.
    trap = re.search(r"^\s*trap '([^']*)' EXIT$", text_of("wfs"), re.M)
    assert trap
    t = trap.group(1)
    assert 0 <= t.index("kill $w_tp") < t.index("wait $w_tp") < t.index("rm -f")


# ---- pack.sh ----

def picks(res, case):
    return [ln for ln in res.lines(case)]


def test_pack_takes_gear_then_gear_2_then_gear_3(res):
    assert res.rc("pk_order") == 0
    assert picks(res, "pk_order") == ["1043 gear: packed shelf/upper/gear", "1043 gear: packed shelf/upper/gear.2",
                                      "1044 gear: packed shelf/upper/gear.3"]
    t = res.tree("pk_order")
    assert t["orders/1043"] == ["gear", "gear.2"] and t["orders/1044"] == ["gear.3"]
    assert t["shelf/upper"] == ["bracket", "sensor-box"]


def test_pack_with_gear_already_gone_starts_at_gear_2_and_then_runs_out(res):
    assert res.rc("pk_gone") == 1
    assert picks(res, "pk_gone") == ["1043 gear: packed shelf/upper/gear.2", "1043 gear: packed shelf/upper/gear.3",
                                     "1044 gear: none left on the shelves"]
    t = res.tree("pk_gone")
    assert t["orders/1042"] == ["gear"] and t["orders/1043"] == ["gear.2", "gear.3"] and t["orders/1044"] == []


def test_pack_takes_the_lowest_number_so_gear_2_comes_before_gear_10(res):
    assert picks(res, "pk_lex") == ["1043 gear: packed shelf/upper/gear.2", "1043 gear: packed shelf/upper/gear.10"]
    assert res.rc("pk_lex") == 0


def test_pack_looks_on_every_shelf_place_and_orders_by_name_across_them(res):
    assert res.rc("pk_shelves") == 0
    assert picks(res, "pk_shelves") == ["1043 gear: packed shelf/lower/gear.2", "1043 gear: packed shelf/upper/gear.3",
                                        "1044 oil-bottle: packed shelf/lower/oil-bottle"]


def test_pack_does_not_take_a_part_of_another_class_or_one_that_is_not_on_a_shelf(res):
    assert res.rc("pk_similar") == 1
    assert picks(res, "pk_similar") == ["1043 gear: none left on the shelves"]
    t = res.tree("pk_similar")
    assert t["orders/1043"] == [] and t["orders/1042"] == ["gear"]
    assert "gearbox" in t["shelf/upper"] and "gear.x" in t["shelf/upper"] and "gear-2" in t["shelf/upper"]


def test_pack_prints_the_errno_name_and_the_reason_and_carries_on(res):
    assert res.rc("pk_refused") == 1
    assert picks(res, "pk_refused") == [
        "1043 motor: not packed, EFBIG: motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm limit is 3.0 kg.",
        "1043 bracket: packed shelf/upper/bracket"]
    t = res.tree("pk_refused")
    assert "motor" in t["shelf/lower"] and t["orders/1043"] == ["bracket"]


def test_pack_names_a_permission_refusal(res):
    assert res.rc("pk_permission") == 1
    assert picks(res, "pk_permission") == [
        "1044 solvent: not packed, EACCES: solvent belongs to stock:supervisor with mode 0770. You are alex (groups: stock)."]


def test_pack_into_a_tote_that_is_not_there_is_not_packed(res):
    assert res.rc("pk_no_tote") == 1
    assert res.lines("pk_no_tote")[0].startswith("9999 gear: not packed,")
    assert "gear" in res.tree("pk_no_tote")["shelf/upper"]


def test_pack_skips_the_header_a_blank_line_and_a_comment(res):
    assert res.rc("pk_header") == 0
    assert picks(res, "pk_header") == ["1043 gear: packed shelf/upper/gear"]


def test_the_shipped_order_file_has_the_spec_header_and_one_part_per_line():
    # content.md 10, worldfs(7), the cookbook and user-testing T4 all say "order,part".
    lines = (ROOT / "data" / "orders.csv").read_text(encoding="utf-8").splitlines()
    assert lines[0] == "order,part"
    assert len(lines) > 1 and all(re.fullmatch(r"[0-9]+,[a-z][a-z0-9.-]*", ln) for ln in lines[1:])


def test_pack_sh_packs_the_lines_of_the_shipped_order_file_and_skips_its_header(res):
    assert res.rc("pk_orders_csv") == 0
    assert picks(res, "pk_orders_csv") == ["1043 gear: packed shelf/upper/gear",
                                         "1043 bracket: packed shelf/upper/bracket",
                                         "1043 sensor-box: packed shelf/upper/sensor-box"]


def test_the_cookbook_script_skips_the_header_of_the_shipped_order_file(res):
    # Run with /world swapped for the stub one. Without the skip, the header line would be tried as a
    # move of shelf/part into orders/order and print a "not packed" line.
    assert res.rc("po_orders") == 0
    assert res.out("po_orders") == ""
    assert res.err("po_orders") == ""
    assert sorted(res.text("po_orders.tote").split()) == ["bracket", "gear", "sensor-box"]


def test_pack_a_line_with_no_class_is_one_failed_row(res):
    assert res.rc("pk_noclass") == 1
    assert picks(res, "pk_noclass") == ["1043 : none left on the shelves"]


def test_pack_usage_errors_exit_2(res):
    assert res.rc("pk_noargs") == 2 and res.err("pk_noargs") == "usage: pack.sh ORDERS_CSV\n"
    assert res.rc("pk_nofile") == 2 and res.err("pk_nofile") == "usage: pack.sh ORDERS_CSV\n"


def test_pack_picks_in_the_order_of_the_l16_rule(res):
    expect = [f"1043 gear: packed shelf/{place}/{name}" for name, place in l16_picks(REPLICA_WORLD, "gear")]
    expect.append("1043 gear: none left on the shelves")
    assert picks(res, "pk_replica") == expect
    assert res.rc("pk_replica") == 1
    # the picks are the names that match, by number, and nothing else
    names = [n for n, _ in l16_picks(REPLICA_WORLD, "gear")]
    assert names == sorted(names, key=natural_key)
    assert names.index("gear.3") < names.index("gear.10") < names.index("gear.20")
    assert "gearbox" not in names and "gear.x" not in names and "xgear" not in names and "gear.9a" not in names


def test_the_l16_file_still_picks_by_number_among_the_names_on_a_shelf():
    # L16's first_free() orders by (number, name) with the bare name as 0, and only objects on a
    # shelf are candidates: the rule natural_key() above copies. A drift in either fails here.
    here = [ROOT.parent / "L16", ROOT.parent / "WorldFS-wt" / "L16"]
    found = [d / "tests" / "dry" / "dry_script.py" for d in here if (d / "tests" / "dry" / "dry_script.py").exists()]
    if not found:
        pytest.skip("lane L16's tests/dry/dry_script.py is not next to this worktree on this machine")
    src = found[0].read_text(encoding="utf-8")
    assert "int(m.group(1) or 0)" in src and "min(hits)" in src
    assert 'startswith("shelf/")' in src


def test_fs_create_says_out_loud_when_the_wfs_part_of_fs_62_is_skipped():
    t = (ROOT / "tests" / "fs" / "fs_create.sh").read_text(encoding="utf-8")
    line = '    echo "  SKIP FS-62 wfs part: wfs not on PATH"'
    assert line in t
    assert not fsx.RESULT_RE.match("  SKIP FS-62 wfs part: wfs not on PATH")      # a note, not a second result
