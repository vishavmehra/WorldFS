"""codelab/README.md (P1-25): every command in the tutorial is run, in order, and its output compared.

The README's ```console blocks are the single source: a line that starts with "$ " is a command, the
lines after it are the output it must give, "..." inside a line stands for any text, and a command
that ends in " &" is a server (its first lines of output are compared, then it is left running until
the end). The four ports in the text are swapped for free ones, in the commands and the output alike.

What this proves: the commands in the codelab do what the codelab says on this machine, against the
scripted tree. What it does not: anything on QNX, a file manager's own mount, ROS 2 itself.
"""
import os
import queue
import re
import shlex
import shutil
import socket
import subprocess
import sys
import threading
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
README = ROOT / "codelab" / "README.md"
SH = shutil.which("sh")
CURL = shutil.which("curl")

pytestmark = pytest.mark.skipif(SH is None or CURL is None, reason="needs sh and curl on PATH")


def steps(text):
    """[(command, [expected lines])] from the ```console blocks, in order."""
    out = []
    for block in re.findall(r"```console\n(.*?)```", text, re.S):
        for line in block.split("\n"):
            if line.startswith("$ "):
                out.append((line[2:], []))
            elif line.strip() or out:
                if line.strip():
                    out[-1][1].append(line)
    return out


def free_ports(text):
    ports = sorted(set(re.findall(r"\b87\d\d\b", text)))
    socks, mapping = [], {}
    for p in ports:
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        socks.append(s)
        mapping[p] = str(s.getsockname()[1])
    for s in socks:
        s.close()
    return mapping


def retarget(line, mapping):
    return re.sub(r"\b87\d\d\b", lambda m: mapping[m.group(0)], line)


def matches(want, got):
    parts = [re.escape(p) for p in want.rstrip().split("...")]
    return re.fullmatch(".*".join(parts), got.rstrip()) is not None


def compare(cmd, want, got_lines):
    bad = []
    if len(want) != len(got_lines):
        bad.append("%s: expected %d lines, got %d" % (cmd[:70], len(want), len(got_lines)))
    for w, g in zip(want, got_lines):
        if not matches(w, g):
            bad.append("%s:\n    want %r\n    got  %r" % (cmd[:70], w, g))
    return bad


def read_lines(proc, n, timeout=20):
    q = queue.Queue()

    def pump():
        for _ in range(n):
            q.put(proc.stdout.readline().rstrip("\r\n"))

    threading.Thread(target=pump, daemon=True).start()
    got = []
    try:
        for _ in range(n):
            got.append(q.get(timeout=timeout))
    except queue.Empty:
        pass
    return got


def test_every_command_in_the_codelab_gives_the_output_the_codelab_shows():
    text = README.read_text(encoding="utf-8")
    mapping = free_ports(text)
    env = dict(os.environ, PYTHONUNBUFFERED="1")
    env["PATH"] = str(Path(sys.executable).parent) + os.pathsep + env["PATH"]
    servers, bad, ran = [], [], 0
    try:
        for cmd, want in steps(text):
            cmd = retarget(cmd, mapping)
            want = [retarget(w, mapping) for w in want]
            if cmd.endswith(" &"):
                argv = shlex.split(cmd[:-2])
                assert argv[0] == "python", cmd
                argv[0] = sys.executable
                p = subprocess.Popen(argv, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT, text=True)
                servers.append(p)
                bad += compare(cmd, want, read_lines(p, len(want)))
            else:
                r = subprocess.run([SH, "-c", cmd], cwd=ROOT, env=env, text=True, timeout=120,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                bad += compare(cmd, want, r.stdout.splitlines())
            ran += 1
    finally:
        for p in servers:
            p.terminate()
        for p in servers:
            p.wait(timeout=10)
            p.stdout.close()
    assert not bad, "\n".join(bad)
    assert ran >= 30, "the README should hold its commands; found %d" % ran


def test_the_codelab_states_what_it_did_not_run():
    text = README.read_text(encoding="utf-8")
    assert "scripted" in text and "None of those were tried" in text
    assert "has not been run" in text and "none of it has run" in text
    assert "wfs reconcile" in text


def test_the_stock_sheet_of_the_codelab_is_the_scripted_tree():
    sys.path.insert(0, str(ROOT / "host" / "mount"))
    import scripted
    world, done = scripted.open_scripted()
    try:
        have = set()
        for place in ("shelf", "bench"):
            for e in world.listdir(place):
                have.add((place, e.name))
        sheet = (ROOT / "codelab" / "stock.csv").read_text().split()[1:]
        want = {tuple(line.split(",")[:2]) for line in sheet}
        assert want == have
    finally:
        done()
