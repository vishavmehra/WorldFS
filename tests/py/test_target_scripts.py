"""The target test scripts that cannot run here, checked for what CAN be checked on the host.

Lane L22 wrote four sets of POSIX sh scripts that run ON the QNX target against a live /world:
  tests/contracts/target/   the target halves of the eight protected contracts
  tests/timing/             TT-5 stop latency, TT-6 stat round trip, TT-7 refusal latency, TT-8
                            environment record, the loop-lateness collector, and latprobe.c
  tests/kill/               TR-eyes ... TR-safety
  tests/run.sh              the runner
None of them has run against wfs-tree: there is no wfs-tree on main and no booted target. A pass here
says the harness is sound. It says nothing about the target. What is checked:
  1. Every script exists, is strict POSIX sh (no bash-only construct, only utilities the SDK's
     toybox has), passes `sh -n`, and ends in a newline with no carriage return.
  2. Every script FAILS LOUDLY with no mount, no hook or no environment record: exit 1, a line
     "<name>: FAIL: <why>", never a SKIP, never exit 0.
  3. latprobe.c builds with gcc -Wall -Wextra -Werror and its numbers agree with
     tests/timing_summary.py; its refusal and error paths do what they say.
  4. The timing scripts, run against a stand-in mount, write timing.csv in the columns of
     docs/testing.md 18b with the environment on every row, label short runs, and refuse a results
     directory written under another environment.
  5. The numbers the scripts carry equal the ones in config.h and the docs.
"""
import csv
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

import pytest

from test_fs_scripts import BASHISMS, FORBIDDEN_BUILTINS, FORBIDDEN_UTILITIES, code_view

ROOT = Path(__file__).resolve().parents[2]
CT = ROOT / "tests" / "contracts" / "target"
TM = ROOT / "tests" / "timing"
KL = ROOT / "tests" / "kill"
SH = shutil.which("sh")
GCC = shutil.which("gcc")
WIN = sys.platform == "win32"
needs_sh = pytest.mark.skipif(SH is None, reason="no sh on PATH")
needs_gcc = pytest.mark.skipif(GCC is None, reason="gcc is not on PATH")

CONTRACTS = ["c_driver_limits", "c_estop_latch", "c_no_create", "c_perm_creds", "c_refuse_no_motion",
             "c_stale_refuses", "c_verify_before_ok", "c_walkthrough_offline"]
TIMING = ["tt5_stop_latency", "tt6_stat_roundtrip", "tt7_refusal_latency", "tt8_env_record", "tt_loop_lateness"]
KILL = ["tr_eyes", "tr_scene", "tr_plan", "tr_referee", "tr_tree", "tr_ctrl", "tr_safety"]
TARGET_SH = ([CT / "lib.sh", CT / "run.sh"] + [CT / f"{c}.sh" for c in CONTRACTS]
             + [TM / "lib.sh", TM / "run_timing.sh"] + [TM / f"{t}.sh" for t in TIMING]
             + [KL / "lib.sh", KL / "run_kill.sh"] + [KL / f"{t}.sh" for t in KILL] + [ROOT / "tests" / "run.sh"])
# host_env.sh runs on the HOST (ps, git); it is checked for syntax only.
ALL_SH = TARGET_SH + [TM / "host_env.sh"]
# Utilities the scripts use beyond the list of the filesystem scripts: all are applets of the SDK's
# toybox (the usage strings of qnx800 target/qnx/x86_64/usr/bin/toybox name each of them).
TOYBOX_EXTRA = {"tr", "date", "id", "touch", "cmp"}


def rel(p):
    return str(p.relative_to(ROOT)).replace("\\", "/")


def text(p):
    return p.read_text(encoding="utf-8")


# ---- 1. the scripts as text --------------------------------------------------------------------

@pytest.mark.parametrize("p", ALL_SH, ids=rel)
def test_script_shape(p):
    raw = p.read_bytes()
    assert raw.startswith(b"#!/bin/sh\n") or p.name == "lib.sh", f"{rel(p)}: first line"
    assert raw.endswith(b"\n"), f"{rel(p)}: no final newline"
    assert b"\r" not in raw, f"{rel(p)}: carriage return"


@needs_sh
@pytest.mark.parametrize("p", ALL_SH, ids=rel)
def test_sh_syntax(p):
    r = subprocess.run([SH, "-n", str(p)], capture_output=True, text=True, timeout=60)
    assert r.returncode == 0, r.stderr


@pytest.mark.parametrize("p", TARGET_SH, ids=rel)
def test_no_bash_only_construct(p):
    src = text(p)
    own = set(re.findall(r"^\s*([A-Za-z_][A-Za-z_0-9]*)\(\)", src, re.M))
    for lib in (CT / "lib.sh", TM / "lib.sh", KL / "lib.sh"):
        own |= set(re.findall(r"^\s*([A-Za-z_][A-Za-z_0-9]*)\(\)", text(lib), re.M))
    hits = []
    for view in (code_view(src), code_view(src, keep_dq=True)):
        for pattern, what in BASHISMS:
            for m in re.finditer(pattern, view, re.M):
                hits.append(f"{rel(p)}:{view.count(chr(10), 0, m.start()) + 1}: {what}: {m.group(0).strip()}")
    view = code_view(src)
    cmd_pos = r"(?:^|[;&|(`\n]|\$\(|\b(?:then|do|else|elif|if|while|until)\b|!)\s*"
    for w in FORBIDDEN_BUILTINS:
        for m in re.finditer(cmd_pos + rf"({w})\s", view):
            hits.append(f"{rel(p)}:{view.count(chr(10), 0, m.start(1)) + 1}: bash builtin {w}")
    for w in FORBIDDEN_UTILITIES:
        if w in own or w in TOYBOX_EXTRA:
            continue
        for m in re.finditer(cmd_pos + rf"({re.escape(w)})(?=\s|;|\)|$)", view):
            hits.append(f"{rel(p)}:{view.count(chr(10), 0, m.start(1)) + 1}: utility outside the list: {w}")
    assert sorted(set(hits)) == []


@pytest.mark.parametrize("p", [CT / f"{c}.sh" for c in CONTRACTS] + [TM / f"{t}.sh" for t in TIMING] + [KL / f"{t}.sh" for t in KILL],
                         ids=rel)
def test_no_skip_and_no_silent_pass(p):
    """The word SKIP never appears as a result, and no script exits 0 before it has checked something."""
    src = code_view(text(p), keep_dq=True)
    assert not re.search(r"\becho\s+[\"']?(SKIP|skipped)\b", src, re.I), f"{rel(p)} prints a skip"
    assert not re.search(r"^\s*exit\s+0\s*$", src, re.M), f"{rel(p)} exits 0 on its own line"


def test_every_contract_has_a_target_script_and_the_runner_names_all_eight():
    run = text(CT / "run.sh")
    for c in CONTRACTS:
        assert (CT / f"{c}.sh").is_file()
        assert c in run, f"{c} is not in tests/contracts/target/run.sh"
    protected = sorted(re.findall(r"^\| `(c_\w+)` \|", text(ROOT / "docs" / "testing.md"), re.M))
    assert set(protected) >= set(CONTRACTS)


# ---- 2. loud failure --------------------------------------------------------------------------

def sh_env(**extra):
    env = dict(os.environ)
    for k in list(env):
        if k.startswith(("TT_", "TR_", "WFS_", "TT5_", "TT6_", "TT7_")):
            env.pop(k)
    env.update(extra)
    return env


def sh_run(script, *args, env=None, timeout=300):
    return subprocess.run([SH, rel(script), *args], cwd=ROOT, capture_output=True, text=True, timeout=timeout,
                          env=sh_env(**(env or {})))


NO_MOUNT = {"WFS_ROOT": "/wfs-no-such-mount-for-the-test"}
TT_ENV = {"TT_HOST_CPU": "test cpu", "TT_QEMU_CORES": "2", "TT_QEMU_VERSION": "QEMU 0", "TT_KVM": "0",
          "TT_COMMIT": "abcdef1", "TT_LOAD": "L0"}


@needs_sh
@pytest.mark.parametrize("c", CONTRACTS)
def test_contract_target_half_fails_loudly_with_no_mount(c):
    p = sh_run(CT / f"{c}.sh", env=NO_MOUNT)
    assert p.returncode == 1, p.stdout + p.stderr
    assert f"{c}: FAIL:" in p.stdout
    assert "this is a failure, not a skip" in p.stdout
    assert "SKIP" not in p.stdout


@needs_sh
def test_contract_runner_counts_eight_failures():
    p = sh_run(CT / "run.sh", env=NO_MOUNT)
    assert p.returncode == 1
    assert p.stdout.rstrip().splitlines()[-1] == "contracts-target: 0 passed, 8 failed"


@needs_sh
@pytest.mark.parametrize("t", TIMING + KILL)
def test_timing_and_kill_scripts_fail_loudly_with_no_mount(t):
    d = TM if t in TIMING else KL
    p = sh_run(d / f"{t}.sh", env={**NO_MOUNT, **TT_ENV})
    assert p.returncode == 1, p.stdout + p.stderr
    assert f"{t}: FAIL:" in p.stdout, p.stdout
    assert ": FAIL:" in p.stdout and "this is a failure, not a skip" in p.stdout
    assert "SKIP" not in p.stdout


@needs_sh
@pytest.mark.parametrize("missing", ["TT_HOST_CPU", "TT_QEMU_CORES", "TT_QEMU_VERSION", "TT_KVM", "TT_COMMIT", "TT_LOAD"])
def test_a_timing_script_will_not_run_without_a_tt8_value(missing, tmp_path):
    env = {k: v for k, v in TT_ENV.items() if k != missing}
    (tmp_path / ".wfs").mkdir()
    p = sh_run(TM / "tt6_stat_roundtrip.sh", env={**env, "WFS_ROOT": str(tmp_path).replace("\\", "/")})
    assert p.returncode == 1
    assert f"needs {missing}" in p.stdout


@needs_sh
@pytest.mark.parametrize("bad", [{"TT_KVM": "2"}, {"TT_LOAD": "L9"}, {"TT_QEMU_CORES": "0"}, {"TT_QEMU_CORES": "two"},
                                 {"TT_COMMIT": "not-a-hash"}])
def test_malformed_tt8_values_fail(bad, tmp_path):
    (tmp_path / ".wfs").mkdir()
    p = sh_run(TM / "tt6_stat_roundtrip.sh", env={**TT_ENV, **bad, "WFS_ROOT": str(tmp_path).replace("\\", "/")})
    assert p.returncode == 1 and "FAIL" in p.stdout, p.stdout


@needs_sh
def test_tt_env_file_is_sourced(tmp_path):
    f = tmp_path / "env.sh"
    f.write_text("\n".join(f"{k}='{v}'" for k, v in TT_ENV.items()) + "\n")
    (tmp_path / ".wfs").mkdir()
    p = sh_run(TM / "tt6_stat_roundtrip.sh", env={"TT_ENV_FILE": str(f).replace("\\", "/"),
                                                  "WFS_ROOT": str(tmp_path).replace("\\", "/")})
    # The values are accepted; it then fails for the next missing thing (the probe), not for the env.
    assert "needs TT_" not in p.stdout and "latprobe" in p.stdout, p.stdout


@needs_sh
def test_run_sh_has_no_silent_levels():
    p = sh_run(ROOT / "tests" / "run.sh", "moves")
    assert p.returncode == 1 and "has no runner" in p.stdout
    p = sh_run(ROOT / "tests" / "run.sh", "all", env=NO_MOUNT, timeout=600)
    last = p.stdout.rstrip().splitlines()[-1]
    assert p.returncode == 1
    assert last.startswith("run: 0 levels passed, 6 failed or missing"), last
    for level in ("fs", "contracts", "scenes", "moves", "kill", "timing"):
        assert level in last
    assert sh_run(ROOT / "tests" / "run.sh", "bogus").returncode == 2
    assert sh_run(ROOT / "tests" / "run.sh").returncode == 2


@needs_sh
def test_run_timing_and_run_kill_name_what_failed():
    p = sh_run(TM / "run_timing.sh", "tt9", env={**NO_MOUNT, **TT_ENV})
    assert p.returncode == 1 and "unknown test 'tt9'" in p.stdout
    assert p.stdout.rstrip().splitlines()[-1] == "timing: 0 ran to the end, 1 did not"
    p = sh_run(KL / "run_kill.sh", "bogus")
    assert p.returncode == 1 and p.stdout.rstrip().splitlines()[-1] == "kill: 0 passed, 1 failed"


# ---- 3. latprobe ------------------------------------------------------------------------------

@pytest.fixture(scope="module")
def latprobe(tmp_path_factory):
    if GCC is None:
        pytest.skip("gcc is not on PATH")
    exe = tmp_path_factory.mktemp("latprobe") / ("latprobe.exe" if WIN else "latprobe")
    p = subprocess.run([GCC, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-D_POSIX_C_SOURCE=200809L",
                        "-o", str(exe), str(TM / "latprobe.c")], capture_output=True, text=True, timeout=300)
    assert p.returncode == 0, p.stderr
    return exe


def lp(latprobe, *args, timeout=120):
    p = subprocess.run([str(latprobe), *map(str, args)], capture_output=True, text=True, timeout=timeout)
    return p.returncode, p.stdout.strip()


def fields(line):
    return dict(kv.split("=", 1) for kv in line.split()[1:] if "=" in kv)


@needs_gcc
def test_latprobe_stat_statistics_agree_with_timing_summary(latprobe, tmp_path):
    raw = tmp_path / "raw.txt"
    rc, out = lp(latprobe, "stat", tmp_path, 1500, raw)
    assert rc == 0 and out.startswith("OK samples=1500 "), out
    f = fields(out)
    assert len(raw.read_text().split()) == 1500
    s = subprocess.run([sys.executable, str(ROOT / "tests" / "timing_summary.py"), str(raw)], capture_output=True,
                       text=True, timeout=60)
    row = list(csv.DictReader(s.stdout.splitlines()))[0]
    for mine, theirs in (("median_us", "median_us"), ("p99_us", "p99_us"), ("p999_us", "p999_us"), ("max_us", "max_us")):
        assert float(f[mine]) == pytest.approx(float(row[theirs]), abs=0.001), (mine, out, row)
    rc, out2 = lp(latprobe, "summarize", raw)
    assert fields(out2)["median_us"] == f["median_us"] and fields(out2)["max_us"] == f["max_us"]


@needs_gcc
def test_latprobe_nearest_rank_on_known_numbers(latprobe, tmp_path):
    f = tmp_path / "n.txt"
    f.write_text("# header\n" + "\n".join(str(i * 1000) for i in range(1, 1001)) + "\n")   # 1..1000 us
    rc, out = lp(latprobe, "summarize", f)
    v = fields(out)
    assert rc == 0 and v["samples"] == "1000"
    assert (v["min_us"], v["median_us"], v["p99_us"], v["p999_us"], v["max_us"]) == (
        "1.000", "500.000", "990.000", "999.000", "1000.000")
    big = tmp_path / "big.txt"                  # 100,000 samples, 1..100000 us: exact ranks 50000, 99000, 99900
    big.write_text("\n".join(str(i * 1000) for i in range(1, 100001)) + "\n")
    b = fields(lp(latprobe, "summarize", big)[1])
    assert (b["median_us"], b["p99_us"], b["p999_us"], b["max_us"]) == (
        "50000.000", "99000.000", "99900.000", "100000.000")
    two = tmp_path / "two.txt"
    two.write_text("10 100\n30 200\n20 300\n")
    assert fields(lp(latprobe, "summarize", two, 2)[1])["median_us"] == "0.200"


@needs_gcc
def test_latprobe_errors_and_usage(latprobe, tmp_path):
    rc, out = lp(latprobe, "stat", tmp_path / "nothing-here", 5)
    assert rc == 1 and out.startswith("ERR ENOENT sample=0"), out
    for args in (("stat", tmp_path), ("stat", tmp_path, 0), ("stat", tmp_path, 3000000), ("refuse", "a", "b", "EBOGUS", 5),
                 ("nosuchcommand",), ()):
        rc, out = lp(latprobe, *args)
        assert rc == 2 and out.startswith("ERR USAGE"), (args, out)
    rc, out = lp(latprobe, "summarize", tmp_path / "missing.txt")
    assert rc == 1 and out.startswith("ERR ENOENT")
    empty = tmp_path / "empty.txt"
    empty.write_text("# nothing\n")
    assert lp(latprobe, "summarize", empty)[1].startswith("ERR EINVAL no_samples")
    rc, out = lp(latprobe, "clock")
    assert rc == 0 and "clock_res_ns=" in out and "clock_cost_ns=" in out
    rc, out = lp(latprobe, "now")
    assert rc == 0 and out.startswith("OK ms=") and out[6:].isdigit()


@needs_gcc
def test_latprobe_refuse_demands_the_errno_every_time(latprobe, tmp_path):
    missing_a, missing_b = tmp_path / "a", tmp_path / "b"
    raw = tmp_path / "r.txt"
    rc, out = lp(latprobe, "refuse", missing_a, missing_b, "ENOENT", 200, raw)
    assert rc == 0 and fields(out)["samples"] == "200", out
    assert len(raw.read_text().split()) == 200
    rc, out = lp(latprobe, "refuse", missing_a, missing_b, "EACCES", 5)
    assert rc == 1 and out.startswith("ERR UNEXPECTED sample=0 got=ENOENT want=EACCES"), out
    # A rename that SUCCEEDS is an error, and the probe puts the file back.
    src = tmp_path / "src.txt"
    src.write_text("x")
    rc, out = lp(latprobe, "refuse", src, tmp_path / "dst.txt", "EACCES", 5)
    assert rc == 1 and "got=OK" in out and "moved=1" in out, out
    assert src.exists() and not (tmp_path / "dst.txt").exists(), "the probe did not put the file back"


@needs_gcc
def test_latprobe_target_only_commands_fail_with_enosys_on_the_host(latprobe):
    if sys.platform.startswith("qnx"):
        pytest.skip("on QNX these commands work")
    for args in (("stop", "x", 1, 1, 1), ("armstatus",), ("killbrake", 99999, 10)):
        rc, out = lp(latprobe, *args)
        assert rc == 1 and out.startswith("ERR ENOSYS") and "needs QNX" in out, (args, out)


# ---- 4. the timing scripts against a stand-in mount ----------------------------------------------

@pytest.fixture
def stand_in(tmp_path, latprobe):
    """A directory with the shape of /world and the real probes on PATH. Not WorldFS; numbers from it mean nothing."""
    if GCC is None:
        pytest.skip("gcc is not on PATH")
    w = tmp_path / "world"
    for d in (".wfs", "shelf/upper/gear", "shelf/lower/solvent", "orders/1043"):
        (w / d).mkdir(parents=True)
    (w / ".wfs" / "mode").write_text("act\n")
    (w / ".wfs" / "estop").write_text("0\n")
    (w / ".wfs" / "timing").write_text("period_us 1000\nsamples 5000\nmax_us 100\nmedian_us 10\np99_us 20\n"
                                       "p999_us 30\noverruns 0\nwhere host\n")
    bindir = tmp_path / "bin"
    bindir.mkdir()
    exe = ".exe" if WIN else ""
    shutil.copy(latprobe, bindir / f"latprobe{exe}")
    p = subprocess.run([GCC, "-std=c11", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L", "-o",
                        str(bindir / f"fsprobe{exe}"), str(ROOT / "tests" / "fs" / "fsprobe.c")],
                       capture_output=True, text=True, timeout=300)
    assert p.returncode == 0, p.stderr
    wfs = bindir / "wfs"
    wfs.write_text('#!/bin/sh\nexit 0\n')
    posix = lambda q: str(q).replace("\\", "/")
    env = {**TT_ENV, "WFS_ROOT": posix(w), "WFS_RESULTS": posix(tmp_path / "res"),
           "PATH": posix(bindir) + os.pathsep + os.environ["PATH"]}
    return w, tmp_path / "res", env


@needs_sh
def test_tt6_writes_a_labelled_row_in_the_columns_of_testing_md_18b(stand_in):
    w, res, env = stand_in
    p = sh_run(TM / "tt6_stat_roundtrip.sh", env={**env, "TT6_SAMPLES": "300"})
    assert p.returncode == 0, p.stdout + p.stderr
    lines = (res / "timing.csv").read_text().splitlines()
    assert lines[0].startswith("# command:") and lines[1] == "# commit: abcdef1"
    assert lines[2].startswith("# env: host_cpu=test cpu; qemu_cores=2; qemu_version=QEMU 0; kvm=0; commit=abcdef1")
    rows = list(csv.DictReader(l for l in lines if not l.startswith("#")))
    assert list(rows[0]) == ["measure", "condition", "samples", "median_us", "p999_us", "max_us", "overruns",
                             "host_cpu", "qemu_cores", "kvm", "commit"]
    r = rows[0]
    assert r["samples"] == "300" and "short run: 300 of 100000" in r["condition"] and "load L0" in r["condition"]
    assert (r["host_cpu"], r["qemu_cores"], r["kvm"], r["commit"]) == ("test cpu", "2", "0", "abcdef1")
    assert float(r["median_us"]) > 0
    detail = list(csv.DictReader(l for l in (res / "timing_detail.csv").read_text().splitlines() if not l.startswith("#")))
    assert float(detail[0]["p99_us"]) >= float(detail[0]["median_us"])
    raws = list((res / "raw").glob("tt6_stat_L0_*.raw"))
    assert len(raws) == 1 and len(raws[0].read_text().split()) == 300
    assert "goal P-7 stat, median" in p.stdout and "goal P-7 stat, 99th percentile" in p.stdout


@needs_sh
def test_tt6_full_count_is_not_labelled_short(stand_in):
    w, res, env = stand_in
    p = sh_run(TM / "tt6_stat_roundtrip.sh", env=env, timeout=600)
    assert p.returncode == 0, p.stdout + p.stderr
    assert "short" not in p.stdout
    row = list(csv.DictReader(l for l in (res / "timing.csv").read_text().splitlines() if not l.startswith("#")))[0]
    assert row["samples"] == "100000" and "short" not in row["condition"]


@needs_sh
def test_a_results_directory_refuses_a_second_environment(stand_in):
    w, res, env = stand_in
    assert sh_run(TM / "tt6_stat_roundtrip.sh", env={**env, "TT6_SAMPLES": "50"}).returncode == 0
    p = sh_run(TM / "tt6_stat_roundtrip.sh", env={**env, "TT6_SAMPLES": "50", "TT_QEMU_CORES": "4"})
    assert p.returncode == 1 and "another environment" in p.stdout
    rows = [l for l in (res / "timing.csv").read_text().splitlines() if not l.startswith("#")]
    assert len(rows) == 2, "the second environment must not have added a row"


@needs_sh
def test_tt6_fails_if_the_object_cannot_be_statted(stand_in):
    w, res, env = stand_in
    p = sh_run(TM / "tt6_stat_roundtrip.sh", env={**env, "TT6_PATH": "/wfs-no-such-object"})
    assert p.returncode == 1 and "does not stat" in p.stdout
    assert not (res / "timing.csv").exists()


@needs_sh
def test_tt8_records_the_environment_and_refuses_a_different_one(stand_in):
    w, res, env = stand_in
    p = sh_run(TM / "tt8_env_record.sh", env=env)
    assert p.returncode == 0, p.stdout + p.stderr
    t = (res / "timing_env.txt").read_text()
    for line in ("host_cpu=test cpu", "qemu_cores=2", "qemu_version=QEMU 0", "kvm=0", "commit=abcdef1", "load=L0",
                 "loop_period_us=1000", "timing_where=host"):
        assert line in t.splitlines(), line
    assert "target_clock=clock_res_ns=" in t
    assert sh_run(TM / "tt8_env_record.sh", env=env).returncode == 0
    p = sh_run(TM / "tt8_env_record.sh", env={**env, "TT_KVM": "1"})
    assert p.returncode == 1 and "another environment" in p.stdout


@needs_sh
def test_tt5_and_tt7_need_their_hooks_and_tt5_needs_qnx(stand_in):
    w, res, env = stand_in
    p = sh_run(TM / "tt5_stop_latency.sh", env=env)
    assert p.returncode == 1 and "needs WFS_AS_USER" in p.stdout
    p = sh_run(TM / "tt7_refusal_latency.sh", env=env)
    assert p.returncode == 1 and "needs WFS_AS_USER" in p.stdout
    asuser = w.parent / "bin" / "asuser"
    asuser.write_text('#!/bin/sh\nshift\nexec sh -c "$1"\n')
    reset = w.parent / "bin" / "reset"
    reset.write_text("#!/bin/sh\nexit 0\n")
    hooks = {**env, "WFS_AS_USER": str(asuser).replace("\\", "/"), "WFS_RESET": str(reset).replace("\\", "/")}
    # TT-5: re-arming works on the stand-in, then the probe says what it is: stop needs QNX.
    p = sh_run(TM / "tt5_stop_latency.sh", env=hooks)
    assert p.returncode == 1 and "ENOSYS" in p.stdout and "needs QNX" in p.stdout, p.stdout
    # TT-7: on the stand-in the first refusal is not EACCES (nothing refuses a rename), and the script says so.
    p = sh_run(TM / "tt7_refusal_latency.sh", env=hooks)
    assert p.returncode == 1 and "not ERR EACCES" in p.stdout, p.stdout


class Ticker(threading.Thread):
    """Rewrites the stand-in timing file the way a running loop would: more ticks every interval."""

    def __init__(self, path, step, every=0.05, overruns=lambda n: 0, restart_at=None, restart_after_poll_in=None):
        super().__init__(daemon=True)
        self.path, self.step, self.every, self.overruns, self.restart_at = path, step, every, overruns, restart_at
        self.poll_dir = restart_after_poll_in
        self.stop = threading.Event()

    def _polled(self):
        """True once the collector has logged its first poll (always, when not gated). Under load the
        shell can start later than a fixed tick count, and a restart before poll 1 is invisible."""
        if self.poll_dir is None:
            return True
        for p in self.poll_dir.glob("*.polls"):     # a header line, then one line per poll
            try:
                if p.read_text().count("\n") >= 2:
                    return True
            except OSError:                         # the shell has it open (Windows): try next round
                pass
        return False

    def run(self):
        n = 5000
        while not self.stop.is_set():
            n += self.step
            if self.restart_at and n > self.restart_at and self._polled():
                n = 100
                self.restart_at = None
            tmp = self.path.with_name("timing.new")
            tmp.write_text(f"period_us 1000\nsamples {n}\nmedian_us 18\np99_us 44\np999_us 71\nmax_us {100 + n // 1000}\n"
                           f"overruns {self.overruns(n)}\nwhere host\n")
            try:
                os.replace(tmp, self.path)
            except OSError:                    # the reader had the file open (Windows); the next round tries again
                pass
            time.sleep(self.every)


@needs_sh
def test_lateness_collector_reports_exact_ticks_overruns_and_a_bound(stand_in):
    w, res, env = stand_in
    t = Ticker(w / ".wfs" / "timing", step=100, overruns=lambda n: (n - 5000) // 500)
    t.start()
    try:
        p = sh_run(TM / "tt_loop_lateness.sh", env={**env, "TT_LAT_DURATION_S": "3", "TT_LAT_INTERVAL_S": "1"})
    finally:
        t.stop.set()
        t.join()
    assert p.returncode == 0, p.stdout + p.stderr
    row = list(csv.DictReader(l for l in (res / "timing.csv").read_text().splitlines() if not l.startswith("#")))[0]
    assert row["measure"] == "loop_lateness" and int(row["samples"]) > 0
    assert row["median_us"] == "" and row["p999_us" ] == "", "a run-wide median and p99.9 cannot be had from the windows"
    assert "upper bound" in row["condition"] and "short run" in row["condition"]
    assert int(row["overruns"]) >= 1
    assert "NOT 600,000-sample percentiles" in p.stdout


@needs_sh
def test_lateness_collector_fails_on_a_gap_and_on_a_restart(stand_in):
    w, res, env = stand_in
    e = {**env, "TT_LAT_DURATION_S": "2", "TT_LAT_INTERVAL_S": "1"}
    t = Ticker(w / ".wfs" / "timing", step=70000, every=0.02)          # more than the ring between two polls
    t.start()
    try:
        p = sh_run(TM / "tt_loop_lateness.sh", env=e)
    finally:
        t.stop.set()
        t.join()
    assert p.returncode == 1 and "gap" in p.stdout and "ticks were missed" in p.stdout, p.stdout
    shutil.rmtree(res)
    t = Ticker(w / ".wfs" / "timing", step=100, restart_at=12000,       # after poll 1 and before poll 2: the counter goes back
               restart_after_poll_in=res / "raw")
    t.start()
    try:
        p = sh_run(TM / "tt_loop_lateness.sh", env=e)
    finally:
        t.stop.set()
        t.join()
    assert p.returncode == 1 and "restarted" in p.stdout, p.stdout


@needs_sh
def test_lateness_interval_longer_than_the_ring_is_refused(stand_in):
    w, res, env = stand_in
    p = sh_run(TM / "tt_loop_lateness.sh", env={**env, "TT_LAT_DURATION_S": "200", "TT_LAT_INTERVAL_S": "70"})
    assert p.returncode == 1 and "not below the ring" in p.stdout


# ---- 5. the numbers the scripts carry --------------------------------------------------------------

def lib_value(lib, name):
    m = re.search(rf"^{name}=(\d+)", text(lib), re.M)
    assert m, f"{name} not in {rel(lib)}"
    return int(m.group(1))


def test_ring_and_thresholds_equal_config_h():
    cfg = text(ROOT / "qnx" / "common" / "config.h")
    ring = int(re.search(r"#define WFS_CTRL_TIMING_RING\s+(\d+)", cfg).group(1))
    assert lib_value(TM / "lib.sh", "RING_TICKS") == ring
    assert float(re.search(r"^MOVE_THRESH_DEG=([0-9.]+)", text(TM / "lib.sh"), re.M).group(1)) == 0.01
    assert "under 0.01 degrees" in text(ROOT / "docs" / "testing.md")


def test_sample_counts_equal_testing_md_9():
    t = text(ROOT / "docs" / "testing.md")
    section = t[t.index("# 9. Timing tests"):t.index("# 10. Manual tests")]
    assert re.search(r"\| Stop latency \| 1,000 \|", section)
    assert re.search(r"\| `stat` round trip \| 100,000 \|", section)
    assert re.search(r"\| Refusal latency \(permission\) \| 10,000 \|", section)
    assert re.search(r"\| Loop wake-up lateness, idle \| 600,000", section)
    assert (lib_value(TM / "lib.sh", "TT5_DOC"), lib_value(TM / "lib.sh", "TT6_DOC"),
            lib_value(TM / "lib.sh", "TT7_DOC")) == (1000, 100000, 10000)


def test_goals_equal_performance_md_1():
    t = text(ROOT / "docs" / "performance.md")
    assert re.search(r"\| P-7 \| `stat` on an object \| Under 200 µs \| 2 ms \|", t)
    assert re.search(r"\| P-14 \| Stop: request to zero commanded motion \| Under 5 ms \| 10 ms \|", t)
    assert re.search(r"\| P-4 \| Loop lateness, worst over 10 min under load \| Under 200 µs \| 1,000 µs", t)
    lib = TM / "lib.sh"
    assert (lib_value(lib, "P7_TARGET_US"), lib_value(lib, "P7_LIMIT_US")) == (200, 2000)
    assert (lib_value(lib, "P14_TARGET_US"), lib_value(lib, "P14_LIMIT_US")) == (5000, 10000)
    assert (lib_value(lib, "P4_TARGET_US"), lib_value(lib, "P4_LIMIT_US")) == (200, 1000)


def test_kill_criteria_equal_testing_md_8():
    t = text(ROOT / "docs" / "testing.md")
    section = t[t.index("# 8. Resilience tests"):t.index("# 9. Timing tests")]
    assert "10 times while idle and 10 times during a move" in section
    assert "writes `ESTALE` within 2.5 s; restart within 10 s" in section
    assert "Brake within 2 ms" in section
    assert "That `mv` returns `EIO`" in section and "Writes `EIO`" in section
    lib = KL / "lib.sh"
    assert (lib_value(lib, "EYES_REFUSE_MAX_MS"), lib_value(lib, "RESTART_MAX_MS"), lib_value(lib, "BRAKE_MAX_US")) == (
        2500, 10000, 2000)
    assert lib_value(lib, "TR_DOC_TRIALS") == 10
    assert "writes_refused_after_ms" in text(lib) and "process,phase,trial" in text(lib)
    for name in ("eyes", "scene", "plan", "referee", "tree", "ctrl", "safety"):
        assert f"`wfs-{name}`" in section


def test_kill_csv_header_is_the_one_of_testing_md_18b():
    t = text(ROOT / "docs" / "testing.md")
    row = re.search(r"\| `results/kill.csv` \| `([^`]*)` \|", t).group(1)
    cols = [c.strip().split(" ")[0] for c in row.split(",")]
    assert cols == ["process", "phase", "trial", "writes_refused_after_ms", "recovered_after_ms", "unsafe_motion",
                    "names_intact"]
    assert ",".join(cols) in text(KL / "lib.sh")
    timing = re.search(r"\| `results/timing.csv` \| `([^`]*)` \|", t).group(1)
    tcols = [c.strip().split(" ")[0] for c in timing.split(",")]
    assert ",".join(tcols) in text(TM / "lib.sh")
