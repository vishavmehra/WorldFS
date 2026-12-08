"""The filesystem conformance scripts in tests/fs: what can be checked on the host.

Nothing here talks to a /world mount. Four things are checked:
  1. The scripts as text: every FS id (1 to 123) has a check, in the file docs/testing.md names;
     each script is strict POSIX sh (QNX /bin/sh is not bash); the numbers in lib.sh match config.h.
  2. fsprobe, the C probe the scripts use: built with gcc and run on a temp directory.
  3. The shell helpers and the runner, run with a mount that is not there or a stub script.
  4. tests/lib/boot.sh, a draft that has never run on QNX: syntax, order, markers, and a trial with
     stub programs.
A pass here says the harness is sound. It says nothing about the target: the scripts have not been
run against wfs-tree on QNX.
"""
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
FS = ROOT / "tests" / "fs"
TESTING_MD = ROOT / "docs" / "testing.md"
CONFIG_H = ROOT / "qnx" / "common" / "config.h"
N_IDS = 123
SCRIPTS = ["fs_namespace", "fs_dir", "fs_stat", "fs_rename", "fs_create", "fs_links", "fs_props",
           "fs_control", "fs_errors", "fs_concurrency"]
SHELL_FILES = [f"{n}.sh" for n in SCRIPTS] + ["lib.sh", "run_fs.sh"]
WIN = sys.platform == "win32"
RESULT_RE = re.compile(r"^(PASS|FAIL|SKIP) FS-(\d+)\b")


def text_of(name):
    return (FS / name).read_text(encoding="utf-8")


# ---- 1. the scripts as text --------------------------------------------------------------------

def md_ranges():
    """{'fs_dir.sh': (15, 29), ...} from the table in docs/testing.md section 5."""
    rows = re.findall(r"^\| `(fs_\w+\.sh)` \| FS-(\d+) to FS-(\d+) \|", TESTING_MD.read_text(encoding="utf-8"), re.M)
    return {name: (int(a), int(b)) for name, a, b in rows}


ID_CALL_RE = re.compile(r"\b(?:t_pass|t_fail|t_skip|verdict|expect_err|need|need_wfs|need_act)\s+(\d+)\b")


def ids_in(name):
    """Ids a script gives a result for: the literal id after each result or need call."""
    return {int(m) for m in ID_CALL_RE.findall(code_view(text_of(name), keep_dq=True))}


def test_ten_scripts_and_helpers_exist():
    for name in SHELL_FILES + ["fsprobe.c"]:
        assert (FS / name).is_file(), f"tests/fs/{name} is missing"


def test_testing_md_names_the_ten_scripts_and_covers_1_to_123():
    ranges = md_ranges()
    assert sorted(ranges) == sorted(f"{n}.sh" for n in SCRIPTS)
    covered = sorted(i for lo, hi in ranges.values() for i in range(lo, hi + 1))
    assert covered == list(range(1, N_IDS + 1)), "testing.md ranges overlap or leave a gap"


@pytest.mark.parametrize("script", SCRIPTS)
def test_script_declares_the_range_testing_md_names(script):
    lo, hi = md_ranges()[f"{script}.sh"]
    m = re.search(r"^t_begin (\d+) (\d+)\s*$", text_of(f"{script}.sh"), re.M)
    assert m, f"{script}.sh has no 't_begin FIRST LAST'"
    assert (int(m.group(1)), int(m.group(2))) == (lo, hi)
    m = re.search(rf"\b{script}:(\d+):(\d+)\b", text_of("run_fs.sh"))
    assert m and (int(m.group(1)), int(m.group(2))) == (lo, hi), "run_fs.sh ALL table differs from testing.md"


@pytest.mark.parametrize("script", SCRIPTS)
def test_every_id_of_the_range_has_a_check_and_none_outside_it(script):
    lo, hi = md_ranges()[f"{script}.sh"]
    got = ids_in(f"{script}.sh")
    assert not (got - set(range(lo, hi + 1))), f"ids outside FS-{lo}..{hi}: {sorted(got - set(range(lo, hi + 1)))}"
    assert not (set(range(lo, hi + 1)) - got), f"no check for {sorted(set(range(lo, hi + 1)) - got)}"


def test_every_id_is_in_exactly_one_script_and_it_is_the_one_testing_md_names():
    owner = {}
    for name, (lo, hi) in md_ranges().items():
        for i in ids_in(name):
            owner.setdefault(i, []).append(name)
            assert lo <= i <= hi, f"FS-{i} is checked in {name}, which testing.md gives FS-{lo}..{hi}"
    assert sorted(owner) == list(range(1, N_IDS + 1))
    assert {i: n for i, n in owner.items() if len(n) > 1} == {}


@pytest.mark.parametrize("name", SHELL_FILES)
def test_shell_file_is_plain_ascii_with_unix_line_ends(name):
    raw = (FS / name).read_bytes()
    assert b"\r" not in raw, "CRLF line ends: QNX sh reads the carriage return as part of the word"
    raw.decode("ascii")
    assert raw.endswith(b"\n")


@pytest.mark.parametrize("script", SCRIPTS)
def test_script_shape(script):
    t = text_of(f"{script}.sh")
    assert t.startswith("#!/bin/sh\n")
    assert '. "$D/lib.sh"' in t
    assert t.rstrip().endswith("t_done")


def bash_posix_works():
    bash = shutil.which("bash")
    if not bash:
        return None
    try:
        p = subprocess.run([bash, "--posix", "-c", "echo ok"], capture_output=True, text=True, timeout=30)
    except (OSError, subprocess.SubprocessError):
        return None
    return bash if p.returncode == 0 and p.stdout.strip() == "ok" else None


@pytest.mark.parametrize("name", SHELL_FILES)
def test_bash_posix_syntax_check(name):
    bash = bash_posix_works()
    if bash is None:
        pytest.skip("no working bash on PATH (a WSL launcher with no distro does not count)")
    p = subprocess.run([bash, "--posix", "-n", name], cwd=FS, capture_output=True, text=True, timeout=60)
    assert p.returncode == 0, p.stderr


def code_view(src, keep_dq=False):
    """The shell text with comments removed and quoted text blanked, so a scan sees only code.

    Single-quoted text is always blanked (it holds awk and grep programs). Double-quoted text is
    blanked too unless keep_dq, but a $( ... ) inside it is kept, because that is code.
    """
    out, i, n = [], 0, len(src)
    state, ctx = "code", []          # ctx: paren depth of each $( entered from inside double quotes
    while i < n:
        c = src[i]
        if state == "sq":
            if c == "'":
                state = "code"
                out.append("'")
            else:
                out.append("\n" if c == "\n" else " ")
        elif state == "dq":
            if c == "\\" and i + 1 < n:
                out.append(src[i:i + 2] if keep_dq else "  ")
                i += 1
            elif c == '"':
                state = "code"
                out.append('"')
            elif c == "$" and src[i + 1:i + 2] == "(":
                ctx.append(1)
                state = "code"
                out.append("$(")
                i += 1
            else:
                out.append(c if keep_dq or c == "\n" else " ")
        else:
            if c == "\\" and i + 1 < n:
                out.append("  ")
                i += 1
            elif c == "'":
                state = "sq"
                out.append("'")
            elif c == '"':
                state = "dq"
                out.append('"')
            elif c == "#" and (i == 0 or src[i - 1] in " \t\n;&|("):
                while i < n and src[i] != "\n":
                    i += 1
                continue
            else:
                if ctx and c == "(":
                    ctx[-1] += 1
                elif ctx and c == ")":
                    ctx[-1] -= 1
                    if ctx[-1] == 0:
                        ctx.pop()
                        state = "dq"
                out.append(c)
        i += 1
    return "".join(out)


# Not in the list the brief allows (sh ls cat mv cp rm mkdir rmdir ln chmod echo printf test grep sed
# awk sleep kill wc sort head tail). Functions that lib.sh defines are not flagged.
FORBIDDEN_UTILITIES = (
    "tr cut xargs find stat date tee basename dirname readlink seq timeout flock python python3 perl "
    "bc expr od mktemp id ps env dd touch tar nc curl wget diff cmp md5sum sha1sum sha256sum uniq rev "
    "fold nl paste comm split tac which realpath getent su sudo setsid nohup pkill killall pgrep stty "
    "tty hexdump xxd base64 file gzip less more vi nano ed ex expect mkfifo mknod chown chgrp ls0"
).split()
FORBIDDEN_BUILTINS = "local function declare typeset mapfile readarray shopt source pushd popd coproc select let".split()

BASHISMS = [
    (r"(?:^|[\s;&|(])\[\[(?:\s|$)", "[[ ]] test"),
    (r"\]\](?:\s|;|$)", "]] test end"),
    (r"\becho\s+-[a-zA-Z]*[eE]", "echo -e"),
    (r"(?<!\\)\$'", "$'...' quoting"),
    (r'(?<!\\)\$"', '$"..." quoting'),
    (r"<\(|>\(", "process substitution"),
    (r"\bpipefail\b", "pipefail"),
    (r"&>|\|&|<<<", "&> |& or <<<"),
    (r"\$\{[A-Za-z_0-9]+(?://|/|\^\^?|,,?|@[A-Za-z]|:(?:\s*[0-9$(]|\s+-))", "bash parameter expansion"),
    (r"\$\{[A-Za-z_0-9]+\[", "array element"),
    (r"(?:^|[\s;&|(])[A-Za-z_][A-Za-z_0-9]*=\(", "array assignment"),
    (r"[A-Za-z_][A-Za-z_0-9]*\+=", "+= assignment"),
    (r"(?:^|[;&|\n])\s*\(\(", "(( )) command"),
    (r"\$\{?(?:RANDOM|SECONDS|BASH[A-Z_]*|PIPESTATUS|EPOCHSECONDS|FUNCNAME|OSTYPE)\b", "bash variable"),
    (r"\[\s+-v\s", "[ -v ]"),
    (r"\[[^\]\n]*\s==\s", "== in a test"),
    (r"\[[^\]\n]*\s=~\s", "=~ in a test"),
    (r"\{[0-9]+\.\.[0-9]+\}", "brace expansion"),
    (r"\bprintf\s+-v\b", "printf -v"),
    (r"\bread\s+-[a-zA-Z]*[pntsdu]\b", "read option beyond -r"),
    (r"\bsleep\s+[0-9]*\.[0-9]", "fractional sleep"),
    (r"\bgrep\s+(?:-[A-Za-z]+\s+)*-[A-Za-z]*[oPrR]\b", "grep -o, -P or -r"),
    (r"\bsed\s+(?:-[A-Za-z]+\s+)*-[A-Za-z]*i\b", "sed -i"),
    (r"\bsort\s+(?:-[A-Za-z]+\s+)*-[A-Za-z]*[Vh]\b", "sort -V or -h"),
    (r"\bhead\s+-n\s+-", "head -n -N"),
]


def lib_functions():
    return set(re.findall(r"^([A-Za-z_][A-Za-z_0-9]*)\(\)", text_of("lib.sh"), re.M))


def scan(name, src, own):
    """Every bash-only construct or utility outside the allowed list in the shell text `src`."""
    hits = []
    for view in (code_view(src), code_view(src, keep_dq=True)):
        for pattern, what in BASHISMS:
            for m in re.finditer(pattern, view, re.M):
                hits.append(f"{name}:{view.count(chr(10), 0, m.start()) + 1}: {what}: {m.group(0).strip()}")
    view = code_view(src)
    cmd_pos = r"(?:^|[;&|(`\n]|\$\(|\b(?:then|do|else|elif|if|while|until)\b|!)\s*"
    for w in FORBIDDEN_BUILTINS:
        for m in re.finditer(cmd_pos + rf"({w})\s", view):
            hits.append(f"{name}:{view.count(chr(10), 0, m.start(1)) + 1}: bash builtin {w}")
    for w in FORBIDDEN_UTILITIES:
        if w in own:
            continue
        for m in re.finditer(cmd_pos + rf"({re.escape(w)})(?=\s|;|\)|$)", view):
            hits.append(f"{name}:{view.count(chr(10), 0, m.start(1)) + 1}: utility outside the allowed list: {w}")
    return sorted(set(hits))


@pytest.mark.parametrize("name", SHELL_FILES)
def test_no_bash_only_construct(name):
    own = set(re.findall(r"^\s*([A-Za-z_][A-Za-z_0-9]*)\(\)", text_of(name), re.M)) | lib_functions()
    assert scan(name, text_of(name), own) == []


BAD_SH = r"""
if [[ -f x ]]; then echo -e a; fi
x=$(date)
v=${a//b/c}
local y
f=$'a'
diff <(ls) b
set -o pipefail
arr=(1 2)
sleep 0.5
grep -o x f
read -p q v
for i in {1..3}; do :; done
[ "$a" == b ]
n=${RANDOM}
x=`stat f`
cat f | tr a b
while true; do xargs; done
"""

GOOD_SH = r"""
# [[ in a comment, and local
x=${v:-1}
awk 'BEGIN { if (a == b) print "[[ $" }' f
grep -Ev 'x$' f | sort | head -n 3
case $a in x) :;; esac
n=$((1 + 2))
sleep 1
echo "a | stat b ; date"
"""


def test_the_scan_catches_bash_only_text():
    got = " | ".join(scan("bad.sh", BAD_SH, set()))
    for what in ("[[ ]] test", "echo -e", "utility outside the allowed list: date", "bash parameter expansion",
                 "bash builtin local", "$'...' quoting", "process substitution", "pipefail", "array assignment",
                 "fractional sleep", "grep -o, -P or -r", "read option beyond -r", "brace expansion",
                 "== in a test", "bash variable", "utility outside the allowed list: stat",
                 "utility outside the allowed list: tr", "utility outside the allowed list: xargs"):
        assert what in got, f"the scan missed: {what}"


def test_the_scan_leaves_posix_text_alone():
    assert scan("good.sh", GOOD_SH, set()) == []


def test_code_view_scanner_itself_finds_what_it_should():
    bad = 'if [[ -f x ]]; then echo -e "a"; fi\nx=$(date)\nv=${a//b/c}\nlocal y\n'
    v = code_view(bad)
    assert "[[" in v and "echo -e" in v and "date" in v and "${a//" in code_view(bad, keep_dq=True)
    ok = "# [[ in a comment\nawk 'BEGIN { if (a == b) print \"[[\" }' f\ngrep -Ev 'x$' f\n"
    v = code_view(ok)
    assert "[[" not in v and "==" not in v


def lib_constants():
    return {m[0]: (m[1], m[2]) for m in re.findall(r"^([A-Z_0-9]+)=([0-9.]+)\s+# config\.h (WFS_[A-Z0-9_]+)", text_of("lib.sh"), re.M)}


def test_lib_numbers_match_config_h():
    cfg = CONFIG_H.read_text(encoding="utf-8")
    consts = lib_constants()
    assert len(consts) == 9, f"expected the nine config.h numbers in lib.sh, found {sorted(consts)}"
    for name, (val, macro) in consts.items():
        m = re.search(rf"^#define\s+{macro}\s+([0-9.]+)", cfg, re.M)
        assert m, f"{macro} is not in config.h"
        want = float(m.group(1)) * (1e-9 if macro.endswith("_NS") else 1.0)
        assert float(val) == pytest.approx(want), f"lib.sh {name}={val} but config.h {macro} gives {want}"


def test_fsprobe_source_rules():
    src = text_of("fsprobe.c")
    lines = src.splitlines()
    assert len(lines) <= 500, f"fsprobe.c has {len(lines)} lines; the limit is 500"
    assert not [n for n, line in enumerate(lines, 1) if len(line) > 100], "a line is over 100 columns"
    assert "\t" not in src
    allowed = {"dirent.h", "errno.h", "fcntl.h", "signal.h", "stdarg.h", "stdio.h", "stdlib.h", "string.h",
               "sys/stat.h", "sys/types.h", "time.h", "unistd.h", "utime.h", "poll.h", "sys/select.h", "sys/file.h"}
    assert set(re.findall(r'^#include <([^>]+)>', src, re.M)) <= allowed, "a header outside plain POSIX"
    assert not re.search(r"sys/(neutrino|iofunc|dispatch|resmgr|netmgr)\.h|<(process|devctl)\.h>", src), "a QNX header"
    assert re.search(r"VERIFY IN QNX 8\.0: flock", src), "the flock use is not marked"


# ---- 2. fsprobe, built and run on a temp directory -----------------------------------------------

@pytest.fixture(scope="module")
def probe(tmp_path_factory):
    gcc = shutil.which("gcc")
    if not gcc:
        pytest.skip("gcc is not on PATH: fsprobe cannot be built here")
    exe = tmp_path_factory.mktemp("fsprobe_build") / ("fsprobe.exe" if WIN else "fsprobe")
    p = subprocess.run([gcc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L", "-o", str(exe),
                        str(FS / "fsprobe.c")], capture_output=True, text=True, timeout=300)
    assert p.returncode == 0, "fsprobe.c does not build with -Wall -Wextra -Werror:\n" + p.stderr
    return exe


def run(probe, *args, timeout=60):
    p = subprocess.run([str(probe), *[str(a) for a in args]], capture_output=True, text=True, timeout=timeout)
    return p.returncode, p.stdout.splitlines()


def fields(line):
    """'OK dur_ms=1 k=v names=a b' -> {'dur_ms': '1', 'k': 'v', 'names': 'a b'}; names=, data= and
    target= take the rest of the line."""
    assert line.startswith("OK "), line
    rest, tail = line[3:], {}
    m = re.search(r" (names|data|target)=(.*)$", " " + rest)
    if m:
        tail = {m.group(1): m.group(2)}
        rest = (" " + rest)[: m.start()].strip()
    d = dict(tok.split("=", 1) for tok in rest.split() if "=" in tok)
    d.update(tail)
    return d


def ok(probe, *args):
    rc, lines = run(probe, *args)
    assert rc == 0 and len(lines) == 1, f"{args}: rc={rc} {lines}"
    return fields(lines[0])


def err(probe, *args):
    rc, lines = run(probe, *args)
    assert rc == 1 and len(lines) == 1 and re.fullmatch(r"ERR [A-Z][A-Z0-9]+", lines[0]), f"{args}: rc={rc} {lines}"
    return lines[0][4:]


def test_probe_builds_with_the_required_flags(probe):
    assert probe.is_file()


def test_probe_mkdir_then_eexist_and_enoent(probe, tmp_path):
    ok(probe, "mkdir", tmp_path / "a")
    assert err(probe, "mkdir", tmp_path / "a") == "EEXIST"
    assert err(probe, "mkdir", tmp_path / "no" / "b") == "ENOENT"
    assert err(probe, "stat", tmp_path / "nope") == "ENOENT"
    assert err(probe, "readdir", tmp_path / "nope") == "ENOENT"
    assert err(probe, "unlink", tmp_path / "nope") == "ENOENT"
    assert err(probe, "rename", tmp_path / "nope", tmp_path / "x") == "ENOENT"
    assert err(probe, "chmod", tmp_path / "nope", "0600") == "ENOENT"


@pytest.mark.skipif(WIN, reason="the Windows runtime has no mode bits to set")
def test_probe_mkdir_with_a_mode(probe, tmp_path):
    ok(probe, "mkdir", tmp_path / "m", "0700")
    assert ok(probe, "stat", tmp_path / "m")["mode"] == "0700"


def test_probe_rmdir_non_empty_is_enotempty(probe, tmp_path):
    (tmp_path / "d").mkdir()
    (tmp_path / "d" / "f").write_text("x")
    assert err(probe, "rmdir", tmp_path / "d") == "ENOTEMPTY"
    (tmp_path / "d" / "f").unlink()
    ok(probe, "rmdir", tmp_path / "d")
    assert not (tmp_path / "d").exists()
    assert err(probe, "rmdir", tmp_path / "d") == "ENOENT"


def test_probe_stat_fields(probe, tmp_path):
    (tmp_path / "f").write_bytes(b"hello")
    (tmp_path / "d").mkdir()
    f, d = ok(probe, "stat", tmp_path / "f"), ok(probe, "stat", tmp_path / "d")
    assert f["size"] == "5" and f["type"] == "f" and d["type"] == "d"
    for s in (f, d):
        assert re.fullmatch(r"[0-7]{4}", s["mode"])
        for k in ("ino", "uid", "gid", "nlink", "mtime", "atime", "ctime", "blksize", "blocks", "dur_ms", "t_end_ms"):
            assert re.fullmatch(r"-?\d+", s[k]), (k, s)
    assert abs(int(f["t_end_ms"]) / 1000 - time.time()) < 30


def test_probe_readdir_lists_dot_entries_and_names(probe, tmp_path):
    for n in ("b", "a"):
        (tmp_path / n).mkdir()
    r = ok(probe, "readdir", tmp_path)
    assert r["count"] == "4" and sorted(r["names"].split()) == [".", "..", "a", "b"]


@pytest.mark.skipif(WIN, reason="st_ino is 0 in the Windows runtime")
def test_probe_rename_keeps_the_inode(probe, tmp_path):
    (tmp_path / "x").mkdir()
    i0 = ok(probe, "stat", tmp_path / "x")["ino"]
    ok(probe, "rename", tmp_path / "x", tmp_path / "y")
    assert ok(probe, "stat", tmp_path / "y")["ino"] == i0
    assert err(probe, "stat", tmp_path / "x") == "ENOENT"


def test_probe_rename_moves_the_entry(probe, tmp_path):
    (tmp_path / "x").write_text("data")
    ok(probe, "rename", tmp_path / "x", tmp_path / "y")
    assert (tmp_path / "y").read_text() == "data" and not (tmp_path / "x").exists()


def test_probe_unlink(probe, tmp_path):
    (tmp_path / "f").write_text("x")
    ok(probe, "unlink", tmp_path / "f")
    assert err(probe, "unlink", tmp_path / "f") == "ENOENT"


def test_probe_read_escapes_offsets_and_eof(probe, tmp_path):
    (tmp_path / "f").write_bytes(b"hello\nworld\\\x01")
    r = ok(probe, "read", tmp_path / "f")
    assert r["n"] == "13" and r["data"] == "hello\\nworld\\\\\\x01"
    r = ok(probe, "read", tmp_path / "f", 3, 1)
    assert r["n"] == "3" and r["data"] == "ell"
    r = ok(probe, "read", tmp_path / "f", 4000, 100)
    assert r["n"] == "0" and r["data"] == ""
    assert err(probe, "read", tmp_path / "missing") == "ENOENT"


def test_probe_read2_sees_end_of_file_twice(probe, tmp_path):
    (tmp_path / "f").write_bytes(b"abc")
    r = ok(probe, "read2", tmp_path / "f")
    assert r["n"] == "3" and r["n2"] == "0"


def test_probe_reread_reports_same_when_nothing_changes(probe, tmp_path):
    (tmp_path / "f").write_bytes(b"abc")
    r = ok(probe, "reread", tmp_path / "f", 1)
    assert r["same"] == "1" and r["data"] == "abc" and int(r["dur_ms"]) >= 900


def test_probe_nbread_on_a_plain_file_ends_with_zero(probe, tmp_path):
    (tmp_path / "f").write_bytes(b"abc")
    assert ok(probe, "nbread", tmp_path / "f")["extra"] == "0"


def test_probe_follow_on_a_plain_file_prints_waiting_then_end(probe, tmp_path):
    (tmp_path / "f").write_bytes(b"abc")
    rc, lines = run(probe, "follow", tmp_path / "f")
    assert rc == 0 and lines[0] == "WAITING" and fields(lines[1])["data"] == ""


def test_probe_write_trunc_append_and_unescape(probe, tmp_path):
    f = tmp_path / "f"
    f.write_bytes(b"old old old")
    assert ok(probe, "write", f, "AB", "trunc")["n"] == "2" and f.read_bytes() == b"AB"
    assert ok(probe, "write", f, "CD", "append")["n"] == "2" and f.read_bytes() == b"ABCD"
    ok(probe, "write", f, "x\\ny", "trunc")
    assert f.read_bytes() == b"x\ny"
    assert err(probe, "write", tmp_path / "missing", "X") == "ENOENT"
    assert not (tmp_path / "missing").exists(), "write must not create a file"


def test_probe_open_flags(probe, tmp_path):
    f = tmp_path / "f"
    assert ok(probe, "open", f, "creat", "excl", "wronly")["opened"] == "1" and f.is_file()
    assert err(probe, "open", f, "creat", "excl") == "EEXIST"
    assert err(probe, "open", f, "bogus") == "EINVAL"
    assert err(probe, "open", tmp_path / "missing", "rdonly") == "ENOENT"


def test_probe_utime_sets_explicit_times_and_chmod_changes_mode(probe, tmp_path):
    f = tmp_path / "f"
    f.write_text("x")
    ok(probe, "utime", f, 100, 200)
    s = ok(probe, "stat", f)
    assert s["atime"] == "100" and s["mtime"] == "200"
    ok(probe, "utime", f)
    assert int(ok(probe, "stat", f)["mtime"]) > 1_000_000
    ok(probe, "chmod", f, "0400")
    m = ok(probe, "stat", f)["mode"]
    assert re.fullmatch(r"[0-7]{4}", m) and (WIN or m == "0400")


def test_probe_bench_reports_median_and_entry_count(probe, tmp_path):
    (tmp_path / "a").mkdir()
    r = ok(probe, "bench", "stat", tmp_path / "a", 5)
    assert r["n"] == "5" and float(r["median_us"]) > 0 and float(r["p99_us"]) >= float(r["median_us"])
    r = ok(probe, "bench", "readdir", tmp_path, 5)
    assert r["entries"] == "3"
    assert err(probe, "bench", "stat", tmp_path / "missing", 3) == "ENOENT"


def test_probe_usage_errors_exit_2(probe):
    for args in ([], ["stat"], ["nosuchcommand", "x"], ["stat", "a", "b", "c"], ["ids", "extra"]):
        rc, lines = run(probe, *args)
        assert rc == 2 and len(lines) == 1 and lines[0].startswith("ERR USAGE "), (args, rc, lines)


def test_probe_never_prints_strerror_text(probe, tmp_path):
    outs = [run(probe, "stat", tmp_path / "nope")[1][0], run(probe, "mkdir", tmp_path)[1][0],
            run(probe, "open", tmp_path / "x", "bogus")[1][0], run(probe, "rmdir", tmp_path / "nope")[1][0]]
    for line in outs:
        assert re.fullmatch(r"ERR [A-Z][A-Z0-9]+", line), line


def test_probe_t_end_ms_is_after_the_call_started(probe, tmp_path):
    t0 = time.time() * 1000
    r = ok(probe, "stat", tmp_path)
    assert t0 - 50 <= int(r["t_end_ms"]) <= time.time() * 1000 + 50


@pytest.mark.skipif(not WIN, reason="these commands are real on a POSIX host")
@pytest.mark.parametrize("args", [("symlink", "a", "b"), ("link", "a", "b"), ("readlink", "a"), ("mkfifo", "a"),
                                  ("chown", "a", "0", "0"), ("ids",), ("lock", "a", "ex", "0"),
                                  ("pollread", "a", "poll", "10")])
def test_probe_posix_only_commands_say_enosys_on_windows(probe, tmp_path, args):
    assert err(probe, *[str(tmp_path / a) if a == "a" else a for a in args]) == "ENOSYS"


# The commands below are POSIX-only. This machine's runtime is MinGW, so they have been compiled
# and run only if this test file is run on Linux or QNX.

@pytest.mark.skipif(WIN, reason="needs a POSIX runtime")
def test_probe_symlink_readlink_and_nofollow(probe, tmp_path):
    (tmp_path / "t").mkdir()
    ok(probe, "symlink", "t", tmp_path / "l")
    assert ok(probe, "readlink", tmp_path / "l")["target"] == "t"
    assert ok(probe, "stat", tmp_path / "l")["type"] == "d"
    assert ok(probe, "stat", tmp_path / "l", "nofollow")["type"] == "l"
    assert err(probe, "readlink", tmp_path / "t") == "EINVAL"


@pytest.mark.skipif(WIN, reason="needs a POSIX runtime")
def test_probe_hard_link_mkfifo_and_ids(probe, tmp_path):
    (tmp_path / "f").write_text("x")
    ok(probe, "link", tmp_path / "f", tmp_path / "g")
    assert ok(probe, "stat", tmp_path / "f")["nlink"] == "2"
    assert err(probe, "link", tmp_path / "f", tmp_path / "g") == "EEXIST"
    ok(probe, "mkfifo", tmp_path / "ff")
    assert err(probe, "mkfifo", tmp_path / "ff") == "EEXIST"
    r = ok(probe, "ids")
    assert r["uid"] == str(os.getuid()) and r["gid"] == str(os.getgid())


@pytest.mark.skipif(WIN, reason="needs a POSIX runtime")
def test_probe_pollread_on_a_plain_file_is_ready(probe, tmp_path):
    (tmp_path / "f").write_text("x")
    for how in ("poll", "select"):
        rc, lines = run(probe, "pollread", tmp_path / "f", how, 200)
        assert rc == 0 and lines[0] == "WAITING" and fields(lines[1])["ready"] in ("0", "1")


@pytest.mark.skipif(WIN, reason="flock is not in the Windows runtime")
def test_probe_lock_excludes_a_second_holder_until_the_first_ends(probe, tmp_path):
    f = tmp_path / "f"
    f.write_text("x")
    holder = subprocess.Popen([str(probe), "lock", str(f), "ex", "30"], stdout=subprocess.PIPE, text=True)
    try:
        assert holder.stdout.readline().strip() == "LOCKED ex"
        assert err(probe, "lock", f, "ex", 0) == "EAGAIN"
        assert err(probe, "lock", f, "sh", 0) == "EAGAIN"
    finally:
        holder.kill()
        holder.wait()
    ok(probe, "lock", f, "ex", 0)


# ---- 3. the helpers and the runner, with a mount that is not there ----------------------------------

SH = shutil.which("sh")
needs_sh = pytest.mark.skipif(SH is None, reason="no sh on PATH")


def sh_env(**extra):
    env = dict(os.environ)
    env.pop("WFS_FS_SMOKE", None)
    env.update(extra)
    return env


def sh_run(args, root="/wfs-no-such-mount-for-the-test", cwd=FS, timeout=600, **env):
    return subprocess.run([SH, *args], cwd=cwd, capture_output=True, text=True, timeout=timeout,
                          env=sh_env(WFS_ROOT=root, **env))


@needs_sh
@pytest.mark.parametrize("script", SCRIPTS)
def test_script_with_no_mount_fails_each_of_its_ids_exactly_once(script):
    lo, hi = md_ranges()[f"{script}.sh"]
    p = sh_run([f"{script}.sh"])
    ids = [int(m.group(2)) for line in p.stdout.splitlines() if (m := RESULT_RE.match(line))]
    assert sorted(ids) == list(range(lo, hi + 1)), p.stdout + p.stderr
    assert all(line.startswith("FAIL FS-") for line in p.stdout.splitlines())
    assert p.returncode == 1


@needs_sh
def test_run_fs_no_mount_summary_and_exit_status():
    p = sh_run(["run_fs.sh", "fs_namespace"])
    lines = p.stdout.splitlines()
    assert p.returncode == 1
    assert "-- fs_namespace: pass=0 fail=14 skip=0" in lines
    assert lines[-1].startswith("SUMMARY pass=0 fail=14 skip=0 ")
    for line in lines[:-2]:
        assert RESULT_RE.match(line), line


@needs_sh
def test_run_fs_rejects_an_unknown_script_name():
    p = sh_run(["run_fs.sh", "fs_nothing"])
    assert p.returncode == 1 and "FAIL FS-0 unknown script 'fs_nothing'" in p.stdout


@needs_sh
def test_run_fs_prints_a_missing_or_repeated_id_as_fail(tmp_path):
    d = tmp_path / "fs"
    d.mkdir()
    shutil.copy(FS / "run_fs.sh", d / "run_fs.sh")
    (d / "fs_namespace.sh").write_text("#!/bin/sh\necho 'PASS FS-1'\necho 'PASS FS-1'\necho 'SKIP FS-2 no hook'\nexit 0\n")
    p = sh_run(["run_fs.sh", "fs_namespace"], cwd=d)
    lines = p.stdout.splitlines()
    assert "FAIL FS-1 printed 2 result lines; each check prints exactly one" in lines
    assert [l for l in lines if l.startswith("FAIL FS-") and "no result line" in l] == \
        [f"FAIL FS-{i} no result line: fs_namespace.sh stopped before it" for i in range(3, 15)]
    assert p.returncode == 1
    assert lines[-1].startswith("SUMMARY pass=2 fail=13 skip=1 ")


@needs_sh
def test_run_fs_exits_0_when_nothing_fails(tmp_path):
    d = tmp_path / "fs"
    d.mkdir()
    shutil.copy(FS / "run_fs.sh", d / "run_fs.sh")
    body = "".join(f"echo 'PASS FS-{i}'\n" for i in range(1, 15))
    (d / "fs_namespace.sh").write_text("#!/bin/sh\n" + body)
    p = sh_run(["run_fs.sh", "fs_namespace"], cwd=d)
    assert p.returncode == 0 and p.stdout.splitlines()[-1].startswith("SUMMARY pass=14 fail=0 skip=0 ")


def lib_call(code, probe_exe=None, **env):
    """Source lib.sh against an empty mount directory and run `code`."""
    mount = Path(env.pop("mount"))
    extra = {"FSPROBE": Path(probe_exe).as_posix()} if probe_exe else {}
    p = sh_run(["-c", f". ./lib.sh\n{code}"], root=mount.as_posix(), **extra, **env)
    assert p.returncode == 0, p.stderr
    return p.stdout.splitlines()


@needs_sh
def test_lib_result_lines_and_counters(tmp_path):
    out = lib_call('t_pass 5\nt_fail 6 "two\nlines"\nt_skip 7 "no hook"\necho "$NPASS $NFAIL $NSKIP"', mount=tmp_path)
    assert out == ["PASS FS-5", "FAIL FS-6 two lines", "SKIP FS-7 no hook", "1 1 1"]


@needs_sh
def test_lib_long_reasons_stay_on_one_line(tmp_path):
    out = lib_call('t_fail 9 "$(awk \'BEGIN { for (i = 0; i < 400; i++) printf "x" }\')"', mount=tmp_path)
    assert len(out) == 1 and out[0].startswith("FAIL FS-9 x") and len(out[0]) < 300


@needs_sh
def test_lib_field_and_comparison_helpers(tmp_path):
    out = lib_call(
        'R="OK dur_ms=5 x=7 names=a b c"\n'
        'fld dur_ms; fld x; fld nope; rst names\n'
        'm_re "^a.c$" abc && echo m1; m_re "^a.c$" abd || echo m2\n'
        'near 1 1.05 0.1 && echo n1; near 1 2 0.1 || echo n2\n'
        'lt 1 2 && echo l1; lt 2 1 || echo l2\n'
        'is_ok && echo ok1; R="ERR EPERM"; is_ok || echo ok2\n', mount=tmp_path)
    assert out == ["5", "7", "a b c", "m1", "m2", "n1", "n2", "l1", "l2", "ok1", "ok2"]   # fld nope prints nothing


@needs_sh
def test_lib_mass_g_reads_kg_and_grams(tmp_path):
    (tmp_path / "kg").write_text("0.310 kg (estimated)\n")
    (tmp_path / "g").write_text("310 g\n")
    out = lib_call(f'mass_g "{tmp_path.as_posix()}/kg"; mass_g "{tmp_path.as_posix()}/g"', mount=tmp_path)
    assert out == ["310", "310"]


@needs_sh
def test_lib_verdict_and_acc_err_with_the_real_probe(probe, tmp_path):
    (tmp_path / "d").mkdir()
    code = (f'D="{tmp_path.as_posix()}"\n'
            'acc_err ENOENT "missing" stat "$D/nope"\nverdict 10\n'
            'acc_err EEXIST "wrong errno" stat "$D/nope"\nacc_ok "a stat that fails" stat "$D/nope"\nverdict 11\n'
            'expect_err 12 EEXIST "mkdir twice" mkdir "$D/d"\n'
            'kids "$D"; st type "$D/d"; st size "$D/nope"\n')
    out = lib_call(code, probe_exe=probe, mount=tmp_path)
    assert out[0] == "PASS FS-10"
    assert out[1].startswith("FAIL FS-11 [wrong errno: want ERR EEXIST, got: ERR ENOENT] [a stat that fails: want OK")
    assert out[2] == "PASS FS-12"
    assert out[3:] == ["d", "d"]            # kids, then st type; st size of a missing path prints nothing


# ---- 4. tests/lib/boot.sh: a draft, unverified, tried here only with stub processes -----------------

BOOT = ROOT / "tests" / "lib" / "boot.sh"
ARCH = ROOT / "docs" / "architecture.md"
BOOT_ORDER = ["wfs-armdrv", "wfs-safety", "wfs-ctrl", "wfs-scene", "wfs-eyes", "wfs-referee", "wfs-plan", "wfs-tree"]


def boot_text():
    return BOOT.read_text(encoding="utf-8")


def test_boot_sh_is_a_marked_draft_in_plain_posix_sh():
    raw = BOOT.read_bytes()
    assert b"\r" not in raw
    raw.decode("ascii")
    t = boot_text()
    assert t.startswith("#!/bin/sh\n") and "DRAFT, UNVERIFIED" in t
    own = set(re.findall(r"^\s*([A-Za-z_][A-Za-z_0-9]*)\(\)", t, re.M))
    assert scan("boot.sh", t, own) == []
    bash = bash_posix_works()
    if bash:
        p = subprocess.run([bash, "--posix", "-n", "boot.sh"], cwd=BOOT.parent, capture_output=True, text=True, timeout=60)
        assert p.returncode == 0, p.stderr


def test_boot_sh_marks_every_qnx_specific_assumption():
    lines = boot_text().splitlines()
    for needle in ("/usr/bin", "/dev/arm0", '"$_p" </dev/null', "kill -TERM"):
        at = [i for i, line in enumerate(lines) if needle in line and not line.lstrip().startswith("#")]
        assert at, f"{needle!r} is not in boot.sh"
        for i in at:
            near = lines[max(0, i - 5): i + 1]
            assert any("VERIFY IN QNX 8.0" in line for line in near), f"line {i + 1} ({needle}) has no VERIFY IN QNX 8.0 marker"


def test_boot_order_follows_the_start_matrix_in_architecture_md():
    order = re.search(r'^ORDER="([^"]+)"', boot_text(), re.M).group(1).split()
    assert order == BOOT_ORDER and order[-1] == "wfs-tree"
    arch = ARCH.read_text(encoding="utf-8")
    sec = arch[arch.index("# 11d. Start and stop matrix"):]
    sec = sec[: sec.index("\n---")]
    rows = re.findall(r"^\| `(wfs-\w+)` \| ([^|]+) \|", sec, re.M)
    assert {n for n, _ in rows} >= set(order)
    for name, after in rows:
        if name not in order:
            continue                                  # wfs-ask starts on demand
        deps = order[: order.index(name)] if "All of the above" in after else [f"wfs-{d}" for d in re.findall(r"`(\w+)`", after)]
        for d in deps:
            assert order.index(d) < order.index(name), f"{name} starts after {d} in architecture.md 11d"


class Boot:
    """Eight stub programs that log their start; wfs-armdrv makes a device, wfs-tree makes the mount."""

    def __init__(self, tmp):
        self.bin, self.root, self.log = tmp / "bin", tmp / "world", tmp / "order.log"
        self.dev, self.run_dir = tmp / "arm0", tmp / "run"
        self.bin.mkdir()
        for n in BOOT_ORDER:
            extra = {"wfs-armdrv": f": > {self.dev.as_posix()}", "wfs-tree": f"mkdir -p {self.root.as_posix()}/.wfs"}.get(n, ":")
            self.stub(n, f"echo {n} >> {self.log.as_posix()}\n{extra}\nexec sleep 30\n")
        self.env = dict(os.environ, WFS_BIN=self.bin.as_posix(), WFS_ROOT=self.root.as_posix(), WFS_ARM_DEV=self.dev.as_posix(),
                        BOOT_RUN=self.run_dir.as_posix(), BOOT_SETTLE_S="0", BOOT_WAIT_S="3", FSPROBE="sh")

    def stub(self, name, body):
        with open(self.bin / name, "w", newline="\n") as f:
            f.write("#!/bin/sh\n" + body)
        os.chmod(self.bin / name, 0o755)

    def boot(self, *args, **env):
        return subprocess.run([SH, BOOT.as_posix(), *args], capture_output=True, text=True, timeout=180, env=dict(self.env, **env))

    def started(self):
        return self.log.read_text().split() if self.log.exists() else []


@pytest.fixture
def boot(tmp_path):
    if SH is None:
        pytest.skip("no sh on PATH")
    b = Boot(tmp_path)
    yield b
    subprocess.run([SH, BOOT.as_posix(), "stop"], capture_output=True, timeout=60, env=b.env)


def test_boot_runs_in_order_waits_for_the_mount_then_the_tests_then_stops(boot):
    p = boot.boot("run", "fs_dir", BOOT_TEST_CMD="echo tests-ran", BOOT_STOP_AFTER="1", BOOT_SETTLE_S="1")  # 1 s: each start logs before the next
    assert p.returncode == 0, p.stderr
    assert boot.started() == BOOT_ORDER
    out = p.stdout.splitlines()
    assert out.index(f"boot: {boot.root.as_posix()} is up") < out.index("tests-ran fs_dir")
    stopped = [line for line in out if line.startswith("boot: stopped ")]
    assert stopped == [f"boot: stopped {n}" for n in reversed(BOOT_ORDER)]


def test_boot_exits_1_when_the_tests_fail(boot):
    assert boot.boot(BOOT_TEST_CMD="false", BOOT_STOP_AFTER="1").returncode == 1


def test_boot_refuses_when_the_mount_is_already_there(boot):
    (boot.root / ".wfs").mkdir(parents=True)
    p = boot.boot("start")
    assert p.returncode == 5 and boot.started() == []


def test_boot_exits_5_when_something_mounts_before_the_tree(boot):
    boot.stub("wfs-plan", f"echo wfs-plan >> {boot.log.as_posix()}\nmkdir -p {boot.root.as_posix()}/.wfs\nexec sleep 30\n")
    p = boot.boot("start", BOOT_SETTLE_S="2")        # the stub needs a moment to make the mount
    assert p.returncode == 5 and "before wfs-tree" in p.stderr
    assert sorted(boot.started()) == sorted(BOOT_ORDER[:-1])


def test_boot_names_a_program_that_is_missing(boot):
    (boot.bin / "wfs-ctrl").unlink()
    p = boot.boot("start", BOOT_SETTLE_S="1")
    assert p.returncode == 2 and "wfs-ctrl" in p.stderr and sorted(boot.started()) == ["wfs-armdrv", "wfs-safety"]


def test_boot_exits_3_when_a_process_dies_at_once(boot):
    boot.stub("wfs-safety", f"echo wfs-safety >> {boot.log.as_posix()}\nexit 0\n")
    p = boot.boot("start", BOOT_SETTLE_S="1")
    assert p.returncode == 3 and "wfs-safety" in p.stderr


def test_boot_exits_4_when_the_mount_never_appears(boot):
    boot.stub("wfs-tree", f"echo wfs-tree >> {boot.log.as_posix()}\nexec sleep 30\n")
    p = boot.boot("start", BOOT_WAIT_S="1")
    assert p.returncode == 4 and "did not appear" in p.stderr


def test_boot_proc_restart_stops_and_starts_one_process(boot):
    assert boot.boot("start").returncode == 0
    p = boot.boot("proc", "restart", "wfs-scene", BOOT_SETTLE_S="1")
    assert p.returncode == 0, p.stderr
    assert boot.started().count("wfs-scene") == 2 and boot.started().count("wfs-eyes") == 1
    assert boot.boot("proc", "restart").returncode == 2
    assert boot.boot("proc", "bounce", "wfs-scene").returncode == 2
