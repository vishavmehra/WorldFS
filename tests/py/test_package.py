"""tools/package.sh (P1-28): the tarball of built binaries, scripts and data.

Run under the sh on PATH (Git's on Windows). The binaries here are tiny ELF headers written by the
test, one per machine, because no QNX build is available to a host test; the script's only look at a
binary is its ELF machine field, and that is what is checked. Not covered: a package unpacked and
run on QNX (nothing here ran on QNX), and the Raspberry Pi 5 image, which needs a BSP that is not
installed (the `pi-image` command says so and exits 3).
"""
import hashlib
import os
import shutil
import struct
import subprocess
import tarfile
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "package.sh"
PROCS = "armdrv safety ctrl scene eyes referee plan tree ask".split()
MACHINE = {"x86_64": 0x3E, "aarch64le": 0xB7}
SH = shutil.which("sh")

pytestmark = pytest.mark.skipif(SH is None, reason="no sh on PATH")


def elf(machine):
    """A 64-byte ELF64 little-endian header for the machine: enough for the script's check."""
    head = b"\x7fELF" + bytes([2, 1, 1, 0]) + bytes(8)
    return head + struct.pack("<HHIQQQIHHHHHH", 2, machine, 1, 0, 64, 0, 0, 64, 56, 0, 64, 0, 0)


def run(*args, env=None):
    e = dict(os.environ, SOURCE_DATE_EPOCH="1700000000", **(env or {}))
    return subprocess.run([SH, str(SCRIPT), *args], capture_output=True, text=True, env=e, timeout=600)


@pytest.fixture
def bins(tmp_path):
    def make(arch, names=PROCS):
        d = tmp_path / ("bin-" + arch)
        d.mkdir(exist_ok=True)
        for n in names:
            (d / ("wfs-" + n)).write_bytes(elf(MACHINE[arch]))
        return d
    return make


def pack(tmp_path, bins, arch="x86_64", names=PROCS, *extra):
    out = tmp_path / "out"
    r = run("--arch", arch, "--bin-dir", str(bins(arch, names)), "--out", str(out), "--version", "t",
            *extra)
    return r, out / ("wfs-t-%s.tar.gz" % arch)


def members(tarball):
    with tarfile.open(tarball) as t:
        return {m.name: m for m in t.getmembers()}


def test_a_full_set_makes_one_tarball_with_every_part(tmp_path, bins):
    r, tb = pack(tmp_path, bins)
    assert r.returncode == 0, r.stderr
    assert "9 of 9 processes" in r.stdout and "WARNING" not in r.stderr
    names = members(tb)
    top = "wfs-t-x86_64/"
    for p in PROCS:
        assert top + "bin/wfs-" + p in names
    for f in ("bin/wfs", "bin/wfs-reconcile", "bin/wfs-lint", "bin/wfs-commit", "data/stock_sheet.csv",
              "data/class_properties.csv", "data/rules.demo", "data/orders.csv", "etc/wfs.conf",
              "install.sh", "MANIFEST.sha256", "man/wfs.1"):
        assert top + f in names, f
    assert not any("host/" in n for n in names)


def test_with_host_adds_the_bridges_and_no_tests_or_caches(tmp_path, bins):
    r, tb = pack(tmp_path, bins, "x86_64", PROCS, "--with-host")
    assert r.returncode == 0
    names = members(tb)
    for f in ("mount/davserver.py", "mount/world_backend.py", "rest/rest_server.py",
              "ros2/translate.py"):
        assert "wfs-t-x86_64/host/" + f in names
    assert not any("__pycache__" in n or "test_" in n for n in names)


def test_the_manifest_matches_the_files_and_install_copies_them(tmp_path, bins):
    r, tb = pack(tmp_path, bins)
    assert r.returncode == 0
    with tarfile.open(tb) as t:
        t.extractall(tmp_path / "x", filter="data")
    pkg = tmp_path / "x" / "wfs-t-x86_64"
    lines = (pkg / "MANIFEST.sha256").read_text().splitlines()
    listed = set()
    for line in lines:
        digest, name = line.split(None, 1)
        name = name.lstrip("*")
        listed.add(name)
        assert hashlib.sha256((pkg / name).read_bytes()).hexdigest() == digest
    on_disk = {p.relative_to(pkg).as_posix() for p in pkg.rglob("*") if p.is_file()}
    assert listed == on_disk - {"MANIFEST.sha256"}
    prefix = tmp_path / "prefix"
    i = subprocess.run([SH, str(pkg / "install.sh"), str(prefix)], capture_output=True, text=True)
    assert i.returncode == 0, i.stderr
    assert (prefix / "bin" / "wfs-tree").read_bytes() == elf(0x3E)
    assert (prefix / "data" / "stock_sheet.csv").is_file() and (prefix / "etc" / "wfs.conf").is_file()
    (pkg / "data" / "orders.csv").write_text("tampered\n")                  # now the check must stop it
    bad = subprocess.run([SH, str(pkg / "install.sh"), str(tmp_path / "p2")], capture_output=True, text=True)
    assert bad.returncode == 1 and "MANIFEST" in bad.stderr
    assert not (tmp_path / "p2" / "bin").exists()


def test_the_same_inputs_make_the_same_bytes(tmp_path, bins):
    _, a = pack(tmp_path, bins)
    first = a.read_bytes()
    _, b = pack(tmp_path, bins)
    assert b.read_bytes() == first


def test_a_binary_for_the_other_machine_or_not_an_elf_is_refused(tmp_path, bins):
    d = bins("aarch64le")
    r = run("--arch", "x86_64", "--bin-dir", str(d), "--out", str(tmp_path / "o"), "--version", "t")
    assert r.returncode == 1 and "aarch64le, not x86_64" in r.stderr
    assert not (tmp_path / "o" / "wfs-t-x86_64.tar.gz").exists()
    d2 = bins("x86_64")
    (d2 / "wfs-tree").write_text("#!/bin/sh\necho hi\n")
    r = run("--arch", "x86_64", "--bin-dir", str(d2), "--out", str(tmp_path / "o"), "--version", "t")
    assert r.returncode == 1 and "not an ELF" in r.stderr


def test_the_aarch64le_package_takes_aarch64le_binaries(tmp_path, bins):
    r, tb = pack(tmp_path, bins, "aarch64le")
    assert r.returncode == 0 and tb.is_file() and "arch aarch64le" in r.stdout


def test_missing_binaries_warn_and_package_the_rest_unless_all_are_required(tmp_path, bins):
    r, tb = pack(tmp_path, bins, "x86_64", ["tree", "ask"])
    assert r.returncode == 0 and "2 of 9" in r.stdout
    assert "wfs-armdrv" in r.stderr and "wfs-tree" not in r.stderr.split("looked in")[0]
    assert "wfs-t-x86_64/bin/wfs-tree" in members(tb)
    r, _ = pack(tmp_path, bins, "x86_64", ["tree"], "--require-all")
    assert r.returncode == 1 and "8 of 9" not in r.stderr and "--require-all" in r.stderr
    r = run("--arch", "x86_64", "--bin-dir", str(tmp_path / "none"), "--out", str(tmp_path / "o2"),
            "--version", "t")
    assert r.returncode == 0 and "0 of 9" in r.stdout          # scripts and data alone still package


def test_scripts_and_data_leave_with_unix_line_ends(tmp_path, bins):
    r, tb = pack(tmp_path, bins)
    with tarfile.open(tb) as t:
        for m in t.getmembers():
            if m.isfile() and not m.name.endswith(".sha256"):
                data = t.extractfile(m).read()
                if b"\x7fELF" not in data[:4]:
                    assert b"\r" not in data, m.name


def test_bad_arguments_are_refused_before_anything_is_written(tmp_path, bins):
    for args in (["--arch", "arm"], ["--version", "a b"], ["--version", "../x"], ["--bogus"],
                 ["--arch", ""]):
        r = run(*args, "--out", str(tmp_path / "o"))
        assert r.returncode == 1, args
    assert not (tmp_path / "o").exists()


def test_the_default_output_is_under_build_and_git_ignores_it():
    r = subprocess.run(["git", "check-ignore", "build/wfs-dev-x86_64.tar.gz"], cwd=ROOT,
                       capture_output=True, text=True)
    assert r.returncode == 0, "build/ must be ignored, or a package would be committed"
    text = SCRIPT.read_text()
    assert 'OUT=$root/build' in text


def test_the_pi_image_command_says_what_is_missing_and_builds_nothing(tmp_path):
    r = run("pi-image", env={"HOME": str(tmp_path), "QNX_PI_BSP": "", "QNX_TARGET": str(tmp_path)})
    assert r.returncode == 3
    assert "No Raspberry Pi 5 BSP" in r.stderr and "has not been run" in r.stderr
    assert list(tmp_path.iterdir()) == []
    bsp = tmp_path / "bsp"
    (bsp / "rpi5").mkdir(parents=True)
    r = run("pi-image", env={"HOME": str(tmp_path), "QNX_PI_BSP": str(bsp), "QNX_TARGET": str(tmp_path)})
    assert r.returncode == 3 and "rpi5" in r.stderr and "unchecked" in r.stderr   # found is not built


def test_the_script_carries_the_placeholder_and_verify_markers():
    text = SCRIPT.read_text()
    assert "PLACEHOLDER" in text and "VERIFY IN QNX 8.0" in text
