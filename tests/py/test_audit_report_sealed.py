"""A sealed audit log (P1-23) must not change what `wfs report today` says.

The sealed line is the P0 line plus one trailing field, " chain=<64 hex>". Lane L21's report reads
the fields at the front of each line and the part after " -> ", so the report over a sealed log
has to equal the report over the same log without the field. This builds the sealed log with the
real qnx/tree/audit_chain.c (tests/py/seal_shim.c) and runs the real qnx/tools/wfs under sh on a
plain directory tree. Not run on QNX.
"""
import datetime
import os
import re
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SH = shutil.which("sh")

pytestmark = pytest.mark.skipif(shutil.which("gcc") is None or SH is None, reason="needs gcc and sh")


@pytest.fixture(scope="module")
def shim(tmp_path_factory):
    out = tmp_path_factory.mktemp("seal") / ("seal.exe" if os.name == "nt" else "seal")
    cmd = ["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-o", str(out),
           str(ROOT / "tests/py/seal_shim.c"), str(ROOT / "qnx/tree/audit_chain.c"),
           str(ROOT / "qnx/tree/sha256.c")]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
    assert p.returncode == 0, p.stderr
    return out


def log_text(today):
    return "\n".join([
        "2020-01-01T09:00:00+05:30 old    ok      mv bench/apple -> orders/1043 3.1 s",
        f"{today}T10:41:07+05:30 vishav ok      mv shelf/upper/gear -> orders/1042 8.2 s",
        f"{today}T10:42:19+05:30 vishav refused mv bench/motor -> shelf/top EFBIG",
        f"{today}T10:44:00+05:30 alex   ok      mv shelf/upper/gear.2 -> orders/1043/gear.2 7.9 s",
        f"{today}T10:45:00+05:30 alex   ok      mv bench/my part -> orders/1043/my part 8.0 s",
        f"{today}T10:47:31+05:30 agent  failed  mv bench/apple -> inbox 3.1 s ECANCELED",
        f"{today}T10:49:00+05:30 alex   ok      rm bench/apple",
    ]) + "\n"


def report(world):
    env = {k: v for k, v in os.environ.items() if not k.startswith("WFS_")}
    env["WFS_ROOT"] = world.as_posix()
    p = subprocess.run([SH, str(ROOT / "qnx/tools/wfs"), "report", "today"], capture_output=True,
                       text=True, env=env, timeout=60)
    assert p.returncode == 0, p.stderr
    return p.stdout


def make_world(base, name, text):
    w = base / name
    (w / ".wfs").mkdir(parents=True)
    for d in ("orders/1042", "orders/1043", "shelf", "bench"):
        (w / d).mkdir(parents=True)
    (w / ".wfs" / "log").write_text(text, newline="\n")
    (w / "orders/1042/.status").write_text("complete\n")
    (w / "orders/1043/.status").write_text("short\n")
    return w


def test_the_report_over_a_sealed_log_is_the_same(shim, tmp_path):
    today = datetime.date.today().isoformat()
    plain = log_text(today)
    sealed = subprocess.run([str(shim)], input=plain, capture_output=True, text=True, timeout=60)
    assert sealed.returncode == 0
    lines = sealed.stdout.splitlines()
    assert len(lines) == 7 and all(re.search(r" chain=[0-9a-f]{64}$", ln) for ln in lines)
    a = report(make_world(tmp_path, "plain", plain))
    b = report(make_world(tmp_path, "sealed", sealed.stdout))
    assert a == b
    assert "vishav" in a and "alex" in a and "note:" not in a
