"""Smoke test for tools/start_host.sh: the host side of the walkthrough starts, answers and stops clean.

The script starts the replay coprocessor, the dashboard bridge, the plant and the rollout service.
This runs `sh tools/start_host.sh start` on free ports (the script reads them from WFS_COPROC_PORT,
WFS_PLANT_CMD_PORT, WFS_PLANT_STATE_PORT, WFS_CAMERA_PORT, WFS_IMAGINE_PORT and WFS_DASH_PORT),
waits for the dashboard's HTTP port to answer, checks that every process the script started is
alive, stops them with `sh tools/start_host.sh stop` and checks that nothing is left: no pid alive,
the pidfile gone, every port free. What it guards against: the bridge was started without
`--camera simulated`, said "--frames needs --camera ..." and exited at once, so the dashboard never
came up.

It only ever stops what it started: if this checkout already has a walkthrough running (a live pid in
build/start_host.pids) it does not run. Host only; not run on QNX.
"""
import os
import shutil
import socket
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = (ROOT / "tools" / "start_host.sh").as_posix()
PIDFILE = ROOT / "build" / "start_host.pids"
LOGS = [ROOT / "build" / n for n in ("start_coproc.log", "start_dashboard.log", "start_plant.log",
                                     "imagine_link.log")]
SH = shutil.which("sh")
ORCHESTRATOR_PORT = 8790                    # in use by the build orchestrator: never touch it
START_S = 150                               # imports are slow on a busy host; a pass is much faster

pytestmark = pytest.mark.skipif(SH is None, reason="needs sh")


def free_ports(kinds):
    """One port per entry of kinds ("tcp" or "udp"): all distinct, free a moment ago, never 8790."""
    socks, ports = [], []
    try:
        while len(ports) < len(kinds):
            s = socket.socket(socket.AF_INET,
                              socket.SOCK_STREAM if kinds[len(ports)] == "tcp" else socket.SOCK_DGRAM)
            s.bind(("127.0.0.1", 0))
            port = s.getsockname()[1]
            if port == ORCHESTRATOR_PORT or port in ports:
                s.close()
                continue
            socks.append(s)
            ports.append(port)
    finally:
        for s in socks:
            s.close()
    return ports


def pid_alive(pid):
    """The pids in the pidfile belong to the shell that wrote them (an MSYS pid on Windows), so
    ask that shell."""
    return subprocess.run([SH, "-c", f"kill -0 {int(pid)} 2>/dev/null"]).returncode == 0


def pids_in_pidfile():
    try:
        return [p for p in PIDFILE.read_text().split() if p.isdigit()]
    except OSError:
        return []


def tcp_open(port):
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=2):
            return True
    except OSError:
        return False


def udp_free(port):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        try:
            s.bind(("127.0.0.1", port))
            return True
        except OSError:
            return False


def dashboard_answers(port):
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=3) as r:
            return r.status == 200
    except OSError:
        return False


def tails(script_log):
    out = []
    for p in [Path(script_log)] + LOGS:
        text = p.read_text(errors="replace") if p.exists() else "(no file)"
        out.append(f"--- {p.name}\n" + "\n".join(text.splitlines()[-12:]))
    return "\n".join(out)


def wait_for(cond, seconds, proc, script_log, what):
    """Poll cond(); fail at once if the script's own shell or any process it started died (the
    script keeps waiting for the others, so a bridge that exited would otherwise look like a hang),
    or on timeout."""
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if cond():
            return
        if proc.poll() is not None:
            pytest.fail(f"start_host.sh exited with {proc.returncode} before {what}\n"
                        + tails(script_log))
        dead = [p for p in pids_in_pidfile() if not pid_alive(p)]
        if dead:
            pytest.fail(f"process {dead} exited before {what}\n" + tails(script_log))
        time.sleep(1.0)
    pytest.fail(f"{what} did not happen in {seconds} s\n" + tails(script_log))


def test_walkthrough_host_starts_answers_and_stops_clean(tmp_path):
    if any(pid_alive(p) for p in pids_in_pidfile()):
        pytest.skip("a walkthrough is already running from this checkout (build/start_host.pids); "
                    "this test will not stop it")
    coproc, plant_cmd, plant_state, camera, dash, imagine = free_ports(
        ["tcp", "udp", "udp", "tcp", "tcp", "udp"])
    env = dict(os.environ, PYTHON=Path(sys.executable).as_posix(),
               WFS_COPROC_PORT=str(coproc), WFS_PLANT_CMD_PORT=str(plant_cmd),
               WFS_PLANT_STATE_PORT=str(plant_state), WFS_CAMERA_PORT=str(camera),
               WFS_IMAGINE_PORT=str(imagine), WFS_DASH_PORT=str(dash))
    script_log = tmp_path / "start.log"
    started = False
    with script_log.open("w") as out:
        proc = subprocess.Popen([SH, SCRIPT, "start"], cwd=ROOT, env=env, stdout=out,
                                stderr=subprocess.STDOUT)
    try:
        started = True
        wait_for(lambda: dashboard_answers(dash), START_S, proc, script_log,
                 f"the dashboard answered on 127.0.0.1:{dash}")
        wait_for(lambda: tcp_open(coproc), START_S, proc, script_log, "the coprocessor accepted")
        wait_for(lambda: tcp_open(camera), START_S, proc, script_log, "the plant served frames")

        pids = pids_in_pidfile()
        # the coprocessor, the dashboard, the plant and, when the script has it, the rollout service
        assert len(pids) >= 3, f"expected at least the coprocessor, dashboard and plant, got {pids}"
        dead = [p for p in pids if not pid_alive(p)]
        assert not dead, f"started but not alive: {dead}\n" + tails(script_log)

        stop = subprocess.run([SH, SCRIPT, "stop"], cwd=ROOT, env=env, capture_output=True,
                              text=True, timeout=60)
        assert stop.returncode == 0 and "stopped" in stop.stdout, stop.stdout + stop.stderr
        proc.wait(timeout=60)                 # with its children gone the start script returns
        started = False

        # a spawned render process may need a moment to see its parent go
        wait_end = time.monotonic() + 20
        while time.monotonic() < wait_end:
            left = [p for p in pids if pid_alive(p)]
            busy = [p for p in (coproc, camera, dash) if tcp_open(p)]
            busy += [p for p in (plant_cmd, plant_state, imagine) if not udp_free(p)]
            if not left and not busy and not PIDFILE.exists():
                break
            time.sleep(0.5)
        assert not left, f"still alive after stop: {left}"
        assert not busy, f"ports still taken after stop: {busy}"
        assert not PIDFILE.exists(), "the pidfile outlived the walkthrough"
    finally:
        if started:                           # a failed run: stop only what this test started
            subprocess.run([SH, SCRIPT, "stop"], cwd=ROOT, env=env, capture_output=True, timeout=60)
            if proc.poll() is None:
                proc.kill()
