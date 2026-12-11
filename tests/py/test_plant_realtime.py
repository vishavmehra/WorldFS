"""Realtime plant: the render process keeps frames from ever stalling the 1 kHz state replies.

Also a measuring tool. The numbers are for THIS host (a Windows laptop, not a real-time system)
and are only indicative; the real-time claim is made on QNX, not here.

    python tests/py/test_plant_realtime.py --seconds 10 --frames none|read|stall [--root DIR]

--root is a tree laid out like the repo (host/plant, data, qnx/common), to time older code.
"""
import argparse
import multiprocessing
import queue
import re
import socket
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT / "host" / "plant") not in sys.path:
    sys.path.insert(0, str(ROOT / "host" / "plant"))
import bridges  # noqa: E402

HOST = "127.0.0.1"
HOME = (0.0, -0.785398, 0.0, -2.356194, 0.0, 1.570796, 0.785398)


def recv_exact(sock, n):
    buf = bytearray(n)
    view, got = memoryview(buf), 0
    while got < n:
        k = sock.recv_into(view[got:])
        if k == 0:
            raise EOFError("peer closed")
        got += k
    return bytes(buf)


def recv_frame(sock):
    head = recv_exact(sock, bridges.FRAME_HDR_SIZE)
    color_len, depth_len = struct.unpack_from("<II", head, 24)
    return head + recv_exact(sock, color_len + depth_len)


def frame_client(port):
    """Say "connected", read frames until the plant goes away, print how many and the last seq."""
    s = socket.create_connection((HOST, port), timeout=30)
    print("connected", flush=True)
    n = last = 0
    try:
        while True:
            last = struct.unpack_from("<I", recv_frame(s), 12)[0]
            n += 1
    except (OSError, EOFError):
        pass
    print(n, last, flush=True)


def start_plant(root, state_port, render=True):
    cmd = [sys.executable, str(root / "host" / "plant" / "plant.py"), "--scene",
           str(root / "data" / "warehouse_scene.xml"), "--realtime", "--cmd-port", "0",
           "--state-port", str(state_port), "--camera-port", "0"]
    if not render:
        cmd.append("--no-render")
    proc = subprocess.Popen(cmd, stderr=subprocess.PIPE, text=True)
    lines = queue.Queue()
    threading.Thread(target=lambda: [lines.put(ln) for ln in proc.stderr], daemon=True).start()
    seen = []
    t_end = time.time() + 90
    while time.time() < t_end:
        try:
            line = lines.get(timeout=1)
        except queue.Empty:
            continue
        seen.append(line)
        m = re.search(r"udp cmd \S+:(\d+) .*frames tcp (\d+|off)", line)
        if m:
            return proc, int(m[1]), (None if m[2] == "off" else int(m[2]))
    proc.kill()
    raise RuntimeError("plant did not start: " + "".join(seen))


def measure(root, seconds, frames="none"):
    """Run the plant in realtime for `seconds`; return stats of the gaps between state replies.
    frames: none (no client), read (a client in its own process that reads), stall (connected,
    never reads)."""
    client = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    client.bind((HOST, 0))
    client.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)
    client.settimeout(5.0)
    proc, cmd_port, frame_port = start_plant(root, client.getsockname()[1])
    reader = stalled = None
    try:
        if frames == "read":
            reader = subprocess.Popen([sys.executable, __file__, "--client", str(frame_port)],
                                      stdout=subprocess.PIPE, text=True)
            # The client imports numpy and pytest first, which takes 5 to 7 s on a loaded host,
            # longer than the whole measuring window. Wait for its real "connected", not a sleep.
            if reader.stdout.readline().strip() != "connected":
                raise RuntimeError("the frame client could not connect (see its traceback)")
        elif frames == "stall":
            stalled = socket.create_connection((HOST, frame_port))
        cmd = bridges.ArmCmd(mode=bridges.MODE_POSITION, val=HOME, grip_target_m=0.08,
                             grip_force_n=20.0)
        client.sendto(cmd.pack(), (HOST, cmd_port))
        client.recv(2048)
        time.sleep(1.0)     # the renderer has the client by now; let the first frames start
        client.settimeout(5.0)
        stamps, ticks = [], []
        t_end = time.perf_counter() + seconds
        while time.perf_counter() < t_end:
            buf = client.recv(2048)
            stamps.append(time.perf_counter())
            ticks.append(struct.unpack_from("<I", buf, 8)[0])
    finally:
        proc.terminate()
        proc.wait(10)
    got = None
    if reader:
        out = reader.communicate(timeout=30)[0].split()
        got = (int(out[0]), int(out[1])) if out else (0, 0)
    if stalled:
        stalled.close()
    client.close()
    gaps = np.diff(stamps) * 1000.0
    return {"replies": len(stamps), "rate_hz": len(stamps) / (stamps[-1] - stamps[0]),
            "lost": ticks[-1] - ticks[0] + 1 - len(ticks),
            "p50_ms": float(np.percentile(gaps, 50)), "p99_ms": float(np.percentile(gaps, 99)),
            "max_ms": float(gaps.max()), "over5_ms": int((gaps > 5).sum()),
            "over10_ms": int((gaps > 10).sum()), "frames": got}


# ---- tests ----------------------------------------------------------------------------------
# Host scheduling noise alone gives single gaps of 10 to 55 ms on this laptop (measured with no
# frames at all), so these bounds catch a real stall (a blocked send is 2 s, an in-loop render
# 74 ms and up per frame, seven times a second), not noise. The medians are noise-proof.
MAX_GAP_MS = 250.0
INLINE_RENDER_MS = 74.0   # cheapest colour-plus-depth render measured; tick() must be far below


@pytest.mark.parametrize("frames", ["read", "stall"])
def test_frame_client_cannot_stall_the_state_replies(frames):
    r = measure(ROOT, 4.0, frames)
    print(frames, r)
    assert r["rate_hz"] > 500
    assert r["max_ms"] < MAX_GAP_MS
    if frames == "read":
        assert r["frames"][0] >= 2   # and frames do flow


@pytest.fixture
def rig():
    import plant
    import render_proc
    warehouse = ROOT / "data" / "warehouse_scene.xml"
    p = plant.Plant(warehouse, settle_s=0.05)
    pump = render_proc.RenderPump(p, warehouse, HOST, 0)
    yield p, pump
    pump.close()


def _wait_for_client(pump):
    t_end = time.time() + 10
    while time.time() < t_end:
        pump.poll()
        if pump.clients == 1:
            return
        time.sleep(0.02)
    raise AssertionError("render process never saw the client")


def test_frame_from_the_render_process_matches_an_in_process_render(rig):
    import camera
    from bridges import unpack_frame
    p, pump = rig
    c = socket.create_connection((HOST, pump.port), timeout=20)
    _wait_for_client(pump)
    pump.tick()   # sim time 0: the first frame is due
    f = unpack_frame(recv_frame(c))
    assert (f["seq"], f["t_ns"]) == (0, 0)
    _, depth, pose = camera.Camera(p.model).render(p.data)
    w, h = f["width"], f["height"]
    assert np.array_equal(np.frombuffer(f["depth"], "<u2").reshape(h, w), depth)
    assert np.allclose(f["pose"][0], pose[0]) and np.allclose(f["pose"][1], pose[1])
    c.close()


def test_a_client_that_stops_reading_costs_frames_not_plant_time(rig):
    p, pump = rig
    c = socket.create_connection((HOST, pump.port), timeout=20)   # never read
    _wait_for_client(pump)
    due, worst, t_end = [], 0.0, time.perf_counter() + 4.0
    while time.perf_counter() < t_end:   # the renderer's send blocks for ~2 s in here
        t = time.perf_counter()
        p.step()
        before = pump.sent + pump.dropped
        pump.tick()
        now = time.perf_counter()
        worst = max(worst, now - t)
        if pump.sent + pump.dropped != before:   # a frame was due and a client was there
            due.append(now - t)
    assert len(due) > 10 and pump.sent >= 1 and pump.dropped >= 1
    assert np.median(due) * 1000 < INLINE_RENDER_MS / 10   # a send, not a render
    assert worst * 1000 < MAX_GAP_MS
    c.close()


def test_the_render_process_renders_once_before_it_says_ready(monkeypatch):
    """BUG-024: the first render costs ten times a steady one (0.7 to 0.9 s of CPU against 0.1 s).
    Paid after a client connects, a loaded host took 5 to 13 s over it and the client got one
    frame, late. So the first render must happen before "ready", when nobody waits for a frame.
    The renderer runs in a thread here so the test can see its calls; the logic is the same."""
    import camera
    import render_proc
    calls = []
    real = camera.Camera.capture

    def spy(self, *args):
        calls.append(args)
        return real(self, *args)
    monkeypatch.setattr(camera.Camera, "capture", spy)
    parent, child = multiprocessing.Pipe()
    t = threading.Thread(target=render_proc._serve, daemon=True,
                         args=(str(ROOT / "data" / "warehouse_scene.xml"), HOST, 0, child))
    t.start()
    try:
        assert parent.poll(60), "the renderer never said ready"
        kind, _ = parent.recv()
        assert kind == "ready"
        assert len(calls) >= 1   # a frame was already rendered when "ready" came
    finally:
        parent.send(None)
        t.join(10)


def test_plant_carries_on_if_the_render_process_dies(rig):
    p, pump = rig
    c = socket.create_connection((HOST, pump.port), timeout=20)
    _wait_for_client(pump)
    pump._proc.terminate()
    pump._proc.join()
    for _ in range(300):   # several frame periods of simulated time
        p.step()
        pump.tick()
    assert p.tick == 300 and not pump.alive
    c.close()


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--client", type=int, help="(internal) run as the frame client on this port")
    ap.add_argument("--seconds", type=float, default=10.0)
    ap.add_argument("--frames", choices=["none", "read", "stall"], default="none")
    ap.add_argument("--root", type=Path, default=ROOT)
    a = ap.parse_args()
    if a.client:
        frame_client(a.client)
    else:
        r = measure(a.root, a.seconds, a.frames)
        print(f"{a.root.name if a.root != ROOT else 'repo'}, frames={a.frames}, {a.seconds:g} s: "
              f"{r['replies']} replies ({r['rate_hz']:.0f}/s, {r['lost']} lost), gap p50 "
              f"{r['p50_ms']:.2f} p99 {r['p99_ms']:.2f} max {r['max_ms']:.2f} ms, "
              f">5 ms: {r['over5_ms']}, >10 ms: {r['over10_ms']}, client frames: {r['frames']}")
