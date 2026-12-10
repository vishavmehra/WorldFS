"""On-target vision, the port's host-side pieces (P1-17): ports/onnx/test/make_model.py and the
shape of ports/onnx/build.sh.

Pinned here:
  * the model writer produces a well-formed ONNX ModelProto (decoded again below with a small
    protocol-buffer reader written for the test): IR version 8, opset 13, nodes Add(A,B)->S then
    Relu(S)->Y, float [1,4] inputs A and B, output Y; the bytes are the same on every run;
  * the command line refuses a missing or extra argument and writes exactly one file;
  * build.sh is valid shell, pins one commit, fetches only archives named in ORT's own deps.txt
    (never one by a URL of its own), checks each SHA-1, and stops at its download limit.

This test cannot show that ONNX Runtime loads the model: no ONNX Runtime is installed on the
host. ortcheck.c does that, on the target, when the library builds (see ports/onnx/README.md).
"""
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

import cfg

ROOT = cfg.REPO
PORT = ROOT / "ports" / "onnx"
sys.path.insert(0, str(PORT / "test"))
import make_model as mm  # noqa: E402


def read_varint(buf, i):
    n = shift = 0
    while True:
        b = buf[i]
        i += 1
        n |= (b & 0x7F) << shift
        if not b & 0x80:
            return n, i
        shift += 7


def fields(buf):
    """[(field number, wire type, value)] of one message; value is int or bytes."""
    out, i = [], 0
    while i < len(buf):
        key, i = read_varint(buf, i)
        num, wire = key >> 3, key & 7
        if wire == 0:
            val, i = read_varint(buf, i)
        elif wire == 2:
            n, i = read_varint(buf, i)
            val, i = buf[i:i + n], i + n
        else:
            raise AssertionError(f"wire type {wire} is not used by this model")
        out.append((num, wire, val))
    assert i == len(buf)
    return out


def get(msg, num):
    return [v for n, _, v in fields(msg) if n == num]


def test_the_model_decodes_to_add_then_relu():
    m = mm.model()
    assert get(m, 1) == [8]                                      # ir_version
    assert get(m, 2) == [b"wfs"]                                 # producer_name
    (opset,) = get(m, 8)
    assert get(opset, 1) == [b""] and get(opset, 2) == [13]
    (graph,) = get(m, 7)
    nodes = get(graph, 1)
    assert len(nodes) == 2
    assert [get(n, 4)[0] for n in nodes] == [b"Add", b"Relu"]
    assert [get(n, 1) for n in nodes] == [[b"A", b"B"], [b"S"]]
    assert [get(n, 2) for n in nodes] == [[b"S"], [b"Y"]]
    assert get(graph, 2) == [b"add_relu"]


def test_the_inputs_and_the_output_are_float_one_by_four():
    (graph,) = get(mm.model(), 7)
    for num, names in ((11, [b"A", b"B"]), (12, [b"Y"])):
        infos = get(graph, num)
        assert [get(v, 1)[0] for v in infos] == names
        for v in infos:
            (typ,) = get(v, 2)
            (tensor,) = get(typ, 1)
            assert get(tensor, 1) == [1]                         # FLOAT
            (shape,) = get(tensor, 2)
            assert [get(d, 1)[0] for d in get(shape, 1)] == [1, 4]


def test_the_bytes_are_the_same_every_time_and_small():
    assert mm.model() == mm.model()
    assert 100 < len(mm.model()) < 400


@pytest.mark.parametrize("n,expect", [(0, b"\x00"), (1, b"\x01"), (127, b"\x7f"),
                                      (128, b"\x80\x01"), (300, b"\xac\x02")])
def test_varint(n, expect):
    assert mm.varint(n) == expect
    assert read_varint(expect, 0) == (n, len(expect))


def test_the_command_line_writes_one_file(tmp_path):
    out = tmp_path / "m.onnx"
    done = subprocess.run([sys.executable, str(PORT / "test" / "make_model.py"), str(out)],
                          capture_output=True, text=True)
    assert done.returncode == 0 and out.read_bytes() == mm.model()
    assert [p.name for p in tmp_path.iterdir()] == ["m.onnx"]


@pytest.mark.parametrize("args", [[], ["a", "b"]])
def test_the_command_line_refuses_a_wrong_argument_count(args, tmp_path):
    done = subprocess.run([sys.executable, str(PORT / "test" / "make_model.py"), *args],
                          capture_output=True, text=True, cwd=tmp_path)
    assert done.returncode == 2 and list(tmp_path.iterdir()) == []


# ---- build.sh -------------------------------------------------------------------------------------

SCRIPT = (PORT / "build.sh").read_text()


@pytest.mark.skipif(shutil.which("sh") is None, reason="needs a POSIX sh")
def test_build_script_is_valid_shell():
    # the script is bash, but sh -n (bash on Git for Windows, dash on Debian) reads all of it
    done = subprocess.run(["sh", "-n", "build.sh"], capture_output=True, text=True, cwd=PORT)
    assert done.returncode == 0, done.stderr


def test_build_script_pins_a_tag_and_the_commit_it_pointed_at():
    assert re.search(r"^ORT_TAG=v\d+\.\d+\.\d+$", SCRIPT, re.M)
    assert re.search(r"^ORT_COMMIT=[0-9a-f]{40}$", SCRIPT, re.M)
    assert "is not at pinned commit" in SCRIPT


def test_every_archive_comes_from_ort_own_dependency_list_and_is_checked():
    deps = re.search(r'^DEPS="([^"]+)"', SCRIPT, re.M).group(1).split()
    assert len(deps) == len(set(deps)) and 8 <= len(deps) <= 20
    assert all(re.fullmatch(r"[a-z0-9_]+", d) for d in deps)
    curls = re.findall(r"^\s*curl .*$", SCRIPT, re.M)
    urls = [c for c in curls if "$url" not in c]
    # the only curl lines with a literal URL are CMake's own binary, checked by SHA-256
    assert all("Kitware/CMake" in c for c in urls)
    assert "SHA-1 differs from deps.txt" in SCRIPT and "sha256sum -c" in SCRIPT


def test_build_script_stops_at_the_download_limit():
    assert "WFS_DL_LIMIT_MB:-100" in SCRIPT
    assert "download limit" in SCRIPT


def test_build_script_writes_nothing_into_the_repository():
    # every output path hangs off $W (default $HOME/ports-onnx), none off $HERE
    for m in re.finditer(r"(mkdir -p|cp -a|-o|-B)\s+\"?(\$[A-Za-z_]+)", SCRIPT):
        assert m.group(2) != "$HERE", m.group(0)
