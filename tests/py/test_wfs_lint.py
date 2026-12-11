"""`wfs lint rules`: the sh wrapper and the checker program, run end to end on the host.

The checker (qnx/tools/wfs_rules_lint.c) is built here with gcc from the referee's own parser and
rule checker; the wrapper (qnx/tools/wfs-lint) is run with sh. The C logic has its own unit tests
(test_referee_rules_lint.c, test_tools_rules_lint.c); this file covers what they cannot: the shell
script, its defaults and its exit codes. Not run on QNX.
"""
import os
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
WRAPPER = ROOT / "qnx" / "tools" / "wfs-lint"
SRC = [ROOT / "qnx" / "tools" / "wfs_rules_lint.c", ROOT / "qnx" / "referee" / "rules.c",
       ROOT / "qnx" / "referee" / "rules_match.c", ROOT / "qnx" / "referee" / "rules_form.c",
       ROOT / "qnx" / "referee" / "rules_lint.c"]
SH = shutil.which("sh")

pytestmark = pytest.mark.skipif(shutil.which("gcc") is None or SH is None, reason="needs gcc and sh")


@pytest.fixture(scope="module")
def checker(tmp_path_factory):
    out = tmp_path_factory.mktemp("lintbin") / ("wfs-rules-lint.exe" if os.name == "nt" else "wfs-rules-lint")
    cmd = ["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", f"-I{ROOT / 'qnx' / 'common'}",
           "-o", str(out)] + [str(s) for s in SRC] + ["-lm"]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
    assert p.returncode == 0, p.stderr
    return out


def run(args, checker_path=None, env_extra=None, cwd=None, path=None):
    env = {k: v for k, v in os.environ.items() if not k.startswith("WFS_")}
    if checker_path is not None:
        env["WFS_LINT_BIN"] = checker_path.as_posix()
    if path is not None:
        env["PATH"] = path
    env.update(env_extra or {})
    p = subprocess.run([SH, WRAPPER.as_posix(), *args], capture_output=True, text=True, env=env,
                       cwd=cwd, timeout=60)
    return p.returncode, p.stdout.replace("\r\n", "\n"), p.stderr.replace("\r\n", "\n")


def test_wrapper_is_plain_ascii_with_unix_line_ends():
    raw = WRAPPER.read_bytes()
    assert raw.startswith(b"#!/bin/sh\n")
    assert b"\r" not in raw
    raw.decode("ascii")
    assert raw.endswith(b"\n")


def test_wrapper_parses_as_sh():
    p = subprocess.run([SH, "-n", WRAPPER.as_posix()], capture_output=True, text=True, timeout=30)
    assert p.returncode == 0, p.stderr


def test_the_site_rules_are_clean(checker):
    rc, out, err = run(["rules", (ROOT / "data" / "site.rules").as_posix()], checker)
    assert (rc, err) == (0, "")
    assert out.endswith("site.rules: no findings\n")


def test_a_contradiction_exits_1_and_names_the_lines(checker, tmp_path):
    f = tmp_path / "site.rules"
    f.write_text("deny move class=solvent unless group=supervisor\ndeny move class=solvent\n")
    rc, out, err = run(["rules", f.as_posix()], checker)
    assert rc == 1 and err == ""
    first = out.splitlines()[0]
    assert first.endswith("site.rules:1: error: the unless on line 1 exempts nobody: line 2 refuses "
                          "the same moves to everyone.")
    assert out.splitlines()[-1].endswith("site.rules: 1 finding, 1 error")


def test_a_file_that_would_not_load_exits_1_with_the_parsers_reason(checker, tmp_path):
    f = tmp_path / "bad.rules"
    f.write_text("deny move class=solvent\nzone bench\n")
    rc, out, _ = run(["rules", f.as_posix()], checker)
    assert rc == 1
    assert out.endswith("bad.rules:2: error: missing or extra words.\n")


def test_class_table_is_optional_and_found_by_flag_or_environment(checker, tmp_path):
    rules = tmp_path / "typo.rules"
    rules.write_text("deny move class=solvnt\n")
    csv = ROOT / "data" / "class_properties.csv"
    assert run(["rules", rules.as_posix()], checker)[0] == 0
    rc, out, _ = run(["rules", "-c", csv.as_posix(), rules.as_posix()], checker)
    assert rc == 1 and "line 1 names the class solvnt" in out
    rc, out, _ = run(["rules", rules.as_posix()], checker, {"WFS_CLASSES": csv.as_posix()})
    assert rc == 1 and "line 1 names the class solvnt" in out


def test_the_default_rules_file_comes_from_the_environment(checker, tmp_path):
    f = tmp_path / "env.rules"
    f.write_text("keep any upright\nkeep any upright\n")
    rc, out, _ = run(["rules"], checker, {"WFS_RULES": f.as_posix()})
    assert rc == 1 and "env.rules:2: warning: line 2 changes nothing: line 1" in out


def test_wrong_arguments_exit_3(checker):
    for args in ([], ["rule"], ["rules", "-z"], ["rules", "a", "b"], ["rules", "-c"], ["status"]):
        rc, out, err = run(args, checker)
        assert (rc, out) == (3, ""), args
        assert err.startswith("usage: wfs lint rules"), args


def test_an_unreadable_file_exits_5(checker, tmp_path):
    rc, out, err = run(["rules", (tmp_path / "missing").as_posix()], checker)
    assert (rc, out) == (5, "")
    assert "cannot read" in err


def test_a_missing_checker_exits_5_and_says_so(tmp_path):
    rc, out, err = run(["rules", "x"], None, {"WFS_LINT_BIN": (tmp_path / "nope").as_posix()})
    assert (rc, out, err) == (5, "", "wfs lint: wfs-rules-lint is not installed\n")


def test_the_checker_is_found_beside_the_script_or_on_the_path(checker, tmp_path):
    rules = tmp_path / "r.rules"
    rules.write_text("keep any upright\n")
    # Beside the script: copy both into one folder.
    d = tmp_path / "beside"
    d.mkdir()
    shutil.copy(WRAPPER, d / "wfs-lint")
    shutil.copy(checker, d / "wfs-rules-lint")
    env = {k: v for k, v in os.environ.items() if not k.startswith("WFS_")}
    p = subprocess.run([SH, (d / "wfs-lint").as_posix(), "rules", rules.as_posix()],
                       capture_output=True, text=True, env=env, cwd=tmp_path, timeout=60)
    assert p.returncode == 0 and "no findings" in p.stdout
    # On the PATH: the script alone in another folder, the checker in a third.
    s = tmp_path / "scriptdir"
    s.mkdir()
    shutil.copy(WRAPPER, s / "wfs-lint")
    b = tmp_path / "bindir"
    b.mkdir()
    shutil.copy(checker, b / "wfs-rules-lint")
    env["PATH"] = b.as_posix() + os.pathsep + env["PATH"]
    p = subprocess.run([SH, (s / "wfs-lint").as_posix(), "rules", rules.as_posix()],
                       capture_output=True, text=True, env=env, cwd=tmp_path, timeout=60)
    assert p.returncode == 0 and "no findings" in p.stdout


def test_wfs_hands_lint_over_to_wfs_lint(checker, tmp_path):
    """`wfs lint rules FILE` is the helper's hand-over to wfs-lint, found by name on the PATH."""
    rules = tmp_path / "r.rules"
    rules.write_text("deny move class=solvent unless group=supervisor\ndeny move class=solvent\n")
    d = tmp_path / "onpath"
    d.mkdir()
    shutil.copy(WRAPPER, d / "wfs-lint")
    (d / "wfs-lint").chmod(0o755)
    env = {k: v for k, v in os.environ.items() if not k.startswith("WFS_")}
    env["WFS_LINT_BIN"] = checker.as_posix()
    helper = (ROOT / "qnx" / "tools" / "wfs").as_posix()
    direct = subprocess.run([SH, WRAPPER.as_posix(), "rules", rules.as_posix()], capture_output=True,
                            text=True, env=env, timeout=60)
    env["PATH"] = d.as_posix() + os.pathsep + env["PATH"]
    via = subprocess.run([SH, helper, "lint", "rules", rules.as_posix()], capture_output=True, text=True,
                         env=env, timeout=60)
    assert via.returncode == direct.returncode == 1
    assert via.stdout == direct.stdout and "exempts nobody" in via.stdout
    env["PATH"] = os.environ["PATH"]                    # without wfs-lint on the PATH: said so, status 1
    gone = subprocess.run([SH, helper, "lint", "rules", rules.as_posix()], capture_output=True, text=True,
                          env=env, timeout=60)
    assert gone.returncode == 1 and gone.stderr.replace("\r\n", "\n") == \
        "wfs: lint: wfs-lint is not installed on this system\n"
