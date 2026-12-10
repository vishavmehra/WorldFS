"""`wfs audit verify`: the hook in qnx/tools/wfs and the checker program, run end to end on the host.

A log is sealed with the real qnx/tree/audit_chain.c (tests/py/seal_shim.c), then `wfs audit verify`
is run on it as a user would, through the wfs helper with the checker on the PATH. The log as sealed
passes; a line changed, a line removed and two lines swapped each fail, and the report names the
line. The C logic has its own unit test (test_tools_audit_verify.c); this file covers the helper's
hand-over, the defaults ($WFS_AUDIT, $WFS_AUDIT_KEY) and the exit codes. Not run on QNX.
"""
import os
import re
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
WFS = ROOT / "qnx" / "tools" / "wfs"
SH = shutil.which("sh")
EXE = ".exe" if os.name == "nt" else ""

pytestmark = pytest.mark.skipif(shutil.which("gcc") is None or SH is None, reason="needs gcc and sh")

LOG = [
    "2026-12-10T09:00:00+05:30 old    ok      mv bench/apple -> orders/1043 3.1 s",
    "2026-12-10T10:41:07+05:30 vishav ok      mv shelf/upper/gear -> orders/1042 8.2 s",
    "2026-12-10T10:42:19+05:30 vishav refused mv bench/motor -> shelf/top EFBIG",
    "2026-12-10T10:44:00+05:30 alex   ok      mv shelf/upper/gear.2 -> orders/1043/gear.2 7.9 s",
    "2026-12-10T10:45:00+05:30 alex   ok      mv bench/my part -> orders/1043/my part 8.0 s",
    "2026-12-10T10:47:31+05:30 agent  failed  mv bench/apple -> inbox 3.1 s ECANCELED",
    "2026-12-10T10:49:00+05:30 alex   ok      rm bench/apple",
]
KEY = b"a site key, 32 bytes of anything"


def build(out, srcs):
    cmd = ["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-o", str(out)] + [str(s) for s in srcs]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
    assert p.returncode == 0, p.stderr
    return out


@pytest.fixture(scope="module")
def tools(tmp_path_factory):
    d = tmp_path_factory.mktemp("auditbin")
    tree = ROOT / "qnx" / "tree"
    build(d / ("wfs-audit" + EXE), [ROOT / "qnx/tools/wfs_audit_verify.c", tree / "audit_chain.c", tree / "sha256.c"])
    build(d / ("seal" + EXE), [ROOT / "tests/py/seal_shim.c", tree / "audit_chain.c", tree / "sha256.c"])
    return d


def seal(tools, keyfile=None, lines=LOG):
    cmd = [str(tools / ("seal" + EXE))] + ([str(keyfile)] if keyfile else [])
    p = subprocess.run(cmd, input="\n".join(lines) + "\n", capture_output=True, text=True, timeout=60)
    assert p.returncode == 0
    out = p.stdout.replace("\r\n", "\n").splitlines()
    assert len(out) == len(lines) and all(re.search(r" chain=[0-9a-f]{64}$", ln) for ln in out)
    return out


def write(path, lines):
    path.write_text("\n".join(lines) + "\n", newline="\n")
    return path


def wfs(args, tools, env_extra=None, on_path=True):
    env = {k: v for k, v in os.environ.items() if not k.startswith("WFS_")}
    if on_path:
        env["PATH"] = str(tools) + os.pathsep + env["PATH"]
    env.update(env_extra or {})
    p = subprocess.run([SH, WFS.as_posix(), *args], capture_output=True, text=True, env=env, timeout=60)
    return p.returncode, p.stdout.replace("\r\n", "\n"), p.stderr.replace("\r\n", "\n")


def test_a_sealed_log_passes(tools, tmp_path):
    log = write(tmp_path / "audit.log", seal(tools))
    rc, out, err = wfs(["audit", "verify", log.as_posix()], tools)
    assert (rc, err) == (0, "")
    assert out == f"{log.as_posix()}: audit log ok: 7 lines\n"


def test_a_keyed_log_needs_its_key(tools, tmp_path):
    key = tmp_path / "audit.key"
    key.write_bytes(KEY)
    log = write(tmp_path / "audit.log", seal(tools, key))
    rc, out, _ = wfs(["audit", "verify", "-k", key.as_posix(), log.as_posix()], tools)
    assert rc == 0 and out.endswith("audit log ok: 7 lines\n")
    rc, out, _ = wfs(["audit", "verify", log.as_posix()], tools)       # no key: broken at the first line
    assert rc == 1 and ":1: error: audit log BROKEN at line 1: the tag does not match\n" in out
    # The defaults: $WFS_AUDIT names the log, $WFS_AUDIT_KEY the key file.
    rc, out, _ = wfs(["audit", "verify"], tools, {"WFS_AUDIT": log.as_posix(), "WFS_AUDIT_KEY": key.as_posix()})
    assert rc == 0 and out == f"{log.as_posix()}: audit log ok: 7 lines\n"


@pytest.mark.parametrize("keyed", [False, True])
def test_a_changed_removed_or_reordered_line_is_found(tools, tmp_path, keyed):
    key = tmp_path / "audit.key"
    key.write_bytes(KEY)
    sealed = seal(tools, key if keyed else None)
    extra = ["-k", key.as_posix()] if keyed else []

    def verify(lines):
        log = write(tmp_path / "t.log", lines)
        return wfs(["audit", "verify", *extra, log.as_posix()], tools)[:2]

    changed = list(sealed)
    changed[2] = changed[2].replace("refused", "ok     ")          # line 3 rewritten, its tag left
    rc, out = verify(changed)
    assert rc == 1 and ":3: error: audit log BROKEN at line 3: the tag does not match\n" in out
    assert "Lines 1 to 2 are intact. Line 3 was changed" in out

    removed = sealed[:3] + sealed[4:]                              # line 4 gone: line 5 now sits at 4
    rc, out = verify(removed)
    assert rc == 1 and ":4: error: audit log BROKEN at line 4: the tag does not match\n" in out
    assert "a line was removed or moved just before it" in out

    swapped = list(sealed)
    swapped[4], swapped[5] = swapped[5], swapped[4]                # lines 5 and 6 swapped
    rc, out = verify(swapped)
    assert rc == 1 and ":5: error: audit log BROKEN at line 5: the tag does not match\n" in out

    rc, out = verify(sealed)                                       # and the log untouched still passes
    assert rc == 0 and out.endswith("audit log ok: 7 lines\n")


def test_the_last_tag_catches_a_cut_end(tools, tmp_path):
    sealed = seal(tools)
    last = sealed[-1].rsplit("chain=", 1)[1]
    log = write(tmp_path / "audit.log", sealed[:-2])
    rc, out, _ = wfs(["audit", "verify", log.as_posix()], tools)
    assert rc == 0                                                 # the chain alone cannot see it
    rc, out, _ = wfs(["audit", "verify", "-t", last, log.as_posix()], tools)
    assert rc == 1 and "Lines were cut off the end or added." in out
    rc, out, _ = wfs(["audit", "verify", "-t", last, write(tmp_path / "all.log", sealed).as_posix()], tools)
    assert rc == 0


def test_exit_codes_and_a_missing_checker(tools, tmp_path):
    assert wfs(["audit"], tools)[0] == 3
    assert wfs(["audit", "verify", "a", "b"], tools)[0] == 3
    rc, _, err = wfs(["audit", "verify", (tmp_path / "none.log").as_posix()], tools)
    assert rc == 5 and "wfs audit: cannot read" in err
    empty = tmp_path / "bin"
    empty.mkdir()
    rc, out, err = wfs(["audit", "verify", "x"], empty, on_path=True)
    assert rc == 1 and err == "wfs: audit: wfs-audit is not installed on this system\n"


def test_the_user_wording_rule():
    banned = "|".join(("fa" + "ke", "de" + "mo", "mo" + "ck", "dum" + "my"))
    for f in ("qnx/tools/wfs_audit_verify.c", "qnx/tools/wfs-lint", "qnx/tools/wfs_rules_lint.c"):
        assert not re.search(rf"\b({banned})\b", (ROOT / f).read_text(encoding="utf-8"), re.I), f
