"""realcam: the frame record, the calibration file, and the client hub on loopback.
Ephemeral ports only; no real camera; no outside network."""
import errno
import io
import json
import socket
import struct
import sys
import threading
import time
from pathlib import Path

import pytest
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "host" / "camera"))
import bridges  # noqa: E402  (host/plant, put on the path by conftest and by realcam)
import realcam  # noqa: E402
import sources  # noqa: E402

INTR = (457.0, 457.5, 319.5, 239.5)
POSE = ((0.30, 0.05, 0.55), (0.9, 0.1, -0.3, 0.3))


def jpeg(w=640, h=480, color=(90, 90, 90)):
    buf = io.BytesIO()
    Image.new("RGB", (w, h), color).save(buf, "JPEG")
    return buf.getvalue()


def recv_exact(sock, n, timeout=5.0):
    sock.settimeout(timeout)
    out = b""
    while len(out) < n:
        chunk = sock.recv(n - len(out))
        if not chunk:
            raise EOFError
        out += chunk
    return out


def read_frame(sock):
    head = recv_exact(sock, bridges.FRAME_HDR_SIZE)
    f = struct.unpack(bridges.FRAME_HDR_FMT, head)
    return head + recv_exact(sock, f[7] + f[8])


def wait_for(cond, timeout=3.0):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if cond():
            return True
        time.sleep(0.01)
    return cond()


@pytest.fixture()
def hub():
    made = []

    def make(**kw):
        h = realcam.ClientHub(0, **kw)
        made.append(h)
        return h

    yield make
    for h in made:
        h.close()


def connect(h):
    s = socket.create_connection(("127.0.0.1", h.port), timeout=5)
    return s


# ---- wire format --------------------------------------------------------------------------

def test_pack_round_trips_through_the_plants_unpack_frame():
    j = jpeg()
    buf = realcam.pack_jpeg_frame(7, 123456789012, 640, 480, INTR, POSE, j)
    f = bridges.unpack_frame(buf)
    assert f["encoding"] == bridges.ENC_JPEG
    assert not f["encoding"] & (bridges.ENC_DEPTH_RAW16 | bridges.ENC_DEPTH_PNG16)
    assert f["depth"] == b"" and f["jpeg"] == j
    assert (f["width"], f["height"], f["seq"], f["t_ns"]) == (640, 480, 7, 123456789012)
    assert f["intrinsics"] == pytest.approx(INTR, rel=1e-6)    # the wire carries float32
    assert f["pose"][0] == pytest.approx(POSE[0]) and f["pose"][1] == pytest.approx(POSE[1])
    assert len(buf) == bridges.FRAME_HDR_SIZE + len(j)


def test_pack_wraps_seq_to_32_bits_and_unpack_still_checks_length():
    buf = realcam.pack_jpeg_frame(2 ** 32 + 5, 1, 640, 480, INTR, POSE, b"\xff\xd8")
    assert bridges.unpack_frame(buf)["seq"] == 5
    with pytest.raises(ValueError):
        bridges.unpack_frame(buf + b"x")


# ---- calibration file ---------------------------------------------------------------------

def good_cal(**over):
    d = {"v": 1, "width": 640, "height": 480,
         "K": {"fx": 457.0, "fy": 457.0, "cx": 319.5, "cy": 239.5},
         "pose": {"p": [0.3, 0.05, 0.55], "q": [1.0, 0.0, 0.0, 0.0]},
         "desk_z_m": 0.0, "rms_px": 0.4}
    d.update(over)
    return d


def write_cal(tmp_path, d):
    p = tmp_path / "c.json"
    p.write_text(json.dumps(d))
    return p


def test_load_cal_good_file(tmp_path):
    c = realcam.load_cal(write_cal(tmp_path, good_cal(
        pose={"p": [0, 0, 1], "q": [1.0005, 0, 0, 0]})))
    assert (c.width, c.height) == (640, 480)
    assert c.intrinsics == (457.0, 457.0, 319.5, 239.5)
    assert c.pose[1] == (1.0, 0.0, 0.0, 0.0)           # normalised


@pytest.mark.parametrize("over", [
    {"v": 2}, {"K": {"fx": 457.0}}, {"width": 0}, {"width": 70000},
    {"K": {"fx": -1.0, "fy": 457.0, "cx": 1.0, "cy": 1.0}},
    {"pose": {"p": [0, 0], "q": [1, 0, 0, 0]}}, {"pose": {"p": [0, 0, 1], "q": [0, 0, 0, 0]}},
    {"pose": {"p": [0, 0, 1], "q": [2, 0, 0, 0]}},
    {"pose": {"p": [0, 0, float("nan")], "q": [1, 0, 0, 0]}}, {"desk_z_m": "high"},
    # SEC-41: limits on every number, and nothing that overflows may escape as a traceback
    {"K": {"fx": 0.5, "fy": 457.0, "cx": 319.5, "cy": 239.5}},
    {"K": {"fx": 457.0, "fy": 2e6, "cx": 319.5, "cy": 239.5}},
    {"K": {"fx": 457.0, "fy": 457.0, "cx": -1.0, "cy": 239.5}},
    {"K": {"fx": 457.0, "fy": 457.0, "cx": 640.0, "cy": 239.5}},
    {"K": {"fx": 457.0, "fy": 457.0, "cx": 319.5, "cy": 480.0}},
    {"width": 8193}, {"height": 8193}, {"width": float("inf")}, {"height": 1e999},
    {"K": {"fx": 10 ** 400, "fy": 457.0, "cx": 319.5, "cy": 239.5}},
    {"desk_z_m": 10 ** 400}, {"rms_px": 10 ** 400},
    {"pose": {"p": [10 ** 400, 0, 1], "q": [1, 0, 0, 0]}},
    {"pose": {"p": [0, 0, 1], "q": [10 ** 400, 0, 0, 0]}},
])
def test_load_cal_refuses_bad_files(tmp_path, over):
    with pytest.raises(ValueError):
        realcam.load_cal(write_cal(tmp_path, good_cal(**over)))


def test_load_cal_accepts_the_limits(tmp_path):
    c = realcam.load_cal(write_cal(tmp_path, good_cal(
        width=8192, height=8192, K={"fx": 1.0, "fy": 1e6, "cx": 0.0, "cy": 8191.0})))
    assert (c.width, c.height) == (8192, 8192) and c.intrinsics == (1.0, 1e6, 0.0, 8191.0)


def test_main_exits_2_with_a_message_for_a_calibration_that_overflows(tmp_path, capsys):
    p = write_cal(tmp_path, good_cal())
    p.write_text(p.read_text().replace('"width": 640', '"width": 1e999'))
    rc = realcam.main(["--source", "folder", "--folder", str(tmp_path), "--cal", str(p)])
    err = capsys.readouterr().err
    assert rc == 2 and "calibration" in err and "Traceback" not in err


def test_load_cal_refuses_a_huge_or_deeply_nested_file(tmp_path):
    (tmp_path / "big.json").write_text(" " * (1 << 17) + json.dumps(good_cal()))
    with pytest.raises(ValueError, match="bytes"):
        realcam.load_cal(tmp_path / "big.json")
    (tmp_path / "deep.json").write_text("[" * 50000 + "]" * 50000)
    with pytest.raises(ValueError):
        realcam.load_cal(tmp_path / "deep.json")


def test_load_cal_missing_and_garbage(tmp_path):
    with pytest.raises(ValueError):
        realcam.load_cal(tmp_path / "nope.json")
    (tmp_path / "g.json").write_text("{not json")
    with pytest.raises(ValueError):
        realcam.load_cal(tmp_path / "g.json")


# ---- hub ----------------------------------------------------------------------------------

def test_hub_broadcasts_whole_frames_to_every_client(hub):
    h = hub()
    clients = [connect(h) for _ in range(3)]
    assert wait_for(lambda: h.client_count() == 3)
    frames = [realcam.pack_jpeg_frame(i, i, 640, 480, INTR, POSE, jpeg(color=(i * 40,) * 3))
              for i in range(3)]
    for f in frames:
        h.broadcast(f)
    for c in clients:
        for f in frames:
            assert read_frame(c) == f
        c.close()


def test_hub_caps_clients_at_four(hub):
    h = hub()
    clients = [connect(h) for _ in range(6)]
    assert wait_for(lambda: h.refused == 2)
    assert h.client_count() == 4
    refused = 0
    for c in clients:
        c.settimeout(0.3)
        try:
            if c.recv(1) == b"":                       # closed by the server
                refused += 1
        except ConnectionError:
            refused += 1
        except TimeoutError:                           # accepted: nothing to read yet
            pass
    assert refused == 2
    h.broadcast(b"x" * 10)                             # the four still work
    assert h.client_count() == 4
    for c in clients:
        c.close()


def test_hub_frees_a_slot_when_a_client_leaves(hub):
    h = hub(max_clients=1)
    a = connect(h)
    assert wait_for(lambda: h.client_count() == 1)
    a.close()
    for _ in range(50):                                # the hub notices on the next sends
        h.broadcast(b"x" * 1000)
        if h.client_count() == 0:
            break
        time.sleep(0.02)
    assert h.client_count() == 0
    b = connect(h)
    assert wait_for(lambda: h.client_count() == 1)
    b.close()


def test_a_slow_client_costs_frames_not_time_and_does_not_hurt_others(hub):
    h = hub(sndbuf=4096, stall_s=60)
    slow = connect(h)
    slow.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)   # never read: the buffers fill
    fast = connect(h)
    assert wait_for(lambda: h.client_count() == 2)
    big = realcam.pack_jpeg_frame(0, 0, 640, 480, INTR, POSE, b"\xff\xd8" + bytes(1_500_000))
    got = []
    done = threading.Event()

    def reader():
        try:
            while not done.is_set():
                got.append(read_frame(fast))
        except (EOFError, OSError, TimeoutError):
            pass

    t = threading.Thread(target=reader, daemon=True)
    t.start()
    worst = 0.0
    for _ in range(12):
        t0 = time.monotonic()
        h.broadcast(big)
        worst = max(worst, time.monotonic() - t0)
        time.sleep(0.02)
    assert worst < 0.5, f"broadcast blocked for {worst:.2f} s"
    assert h.dropped() > 0
    assert wait_for(lambda: len(got) >= 3)             # the reader keeps getting whole frames
    assert all(g == big for g in got)
    done.set()
    slow.close()
    fast.close()


def test_a_stalled_client_is_cut_loose_after_stall_s(hub):
    h = hub(sndbuf=4096, stall_s=0.3)
    dead = connect(h)
    assert wait_for(lambda: h.client_count() == 1)
    big = b"\x00" * 2_000_000
    for _ in range(100):                               # the buffers fill, then nothing moves
        h.broadcast(big)
        if h.client_count() == 0:
            break
        time.sleep(0.05)
    assert h.client_count() == 0
    assert h.dropped() >= 1                            # its dropped frames stay counted
    dead.close()


def test_accept_survives_emfile(hub):
    h = hub()
    real = h._accept
    fails = {"n": 0}

    def flaky():
        if fails["n"] < 3:
            fails["n"] += 1
            raise OSError(errno.EMFILE, "Too many open files")
        return real()

    h._accept = flaky
    assert wait_for(lambda: h.accept_errors == 3, 3.0)
    c = connect(h)
    assert wait_for(lambda: h.client_count() == 1)
    h.broadcast(b"hello")
    assert recv_exact(c, 5) == b"hello"
    c.close()


def test_hub_binds_loopback_only_and_close_stops_it(hub):
    h = hub()
    assert h._srv.getsockname()[0] == "127.0.0.1"
    port = h.port
    h.close()
    assert wait_for(lambda: not h._clients)
    with pytest.raises(OSError):
        socket.create_connection(("127.0.0.1", port), timeout=1)


# ---- the loop, end to end with a folder source --------------------------------------------

def test_run_sends_calibrated_frames_and_skips_a_wrong_size(tmp_path, hub):
    (tmp_path / "a.jpg").write_bytes(jpeg(color=(10, 10, 10)))
    (tmp_path / "b.jpg").write_bytes(jpeg(320, 240))   # not the calibrated size
    (tmp_path / "c.jpg").write_bytes(jpeg(color=(200, 200, 200)))
    cal = realcam.load_cal(write_cal(tmp_path, good_cal()))
    h = hub()
    client = connect(h)
    assert wait_for(lambda: h.client_count() == 1)
    stop = threading.Event()
    logs = []
    t = threading.Thread(target=realcam.run, daemon=True, args=(
        h, lambda: sources.FolderSource(tmp_path, fps=100), cal, stop, logs.append))
    t.start()
    seen = [bridges.unpack_frame(read_frame(client)) for _ in range(5)]
    stop.set()
    t.join(5)
    assert not t.is_alive()
    assert [f["seq"] for f in seen] == [0, 1, 2, 3, 4]
    assert all((f["width"], f["height"]) == (640, 480) and f["depth"] == b"" for f in seen)
    assert {f["jpeg"][:2] for f in seen} == {b"\xff\xd8"}
    assert all(f["intrinsics"] == pytest.approx(cal.intrinsics, rel=1e-6) for f in seen)
    assert seen[0]["jpeg"] != seen[1]["jpeg"]          # a then c: b was skipped
    assert any("320x240" in m for m in logs)
    client.close()


def test_run_reopens_a_failing_source(tmp_path, hub, monkeypatch):
    monkeypatch.setattr(realcam, "RETRY_S", 0.05)
    cal = realcam.load_cal(write_cal(tmp_path, good_cal()))
    h = hub()
    client = connect(h)
    assert wait_for(lambda: h.client_count() == 1)
    j = jpeg()
    opens = []

    class Flaky(sources.Source):
        def frames(self):
            opens.append(1)
            if len(opens) == 1:
                raise sources.SourceError("device busy")
            yield j, 1
            time.sleep(0.05)
            yield j, 2

    stop = threading.Event()
    logs = []
    t = threading.Thread(target=realcam.run, daemon=True,
                         args=(h, Flaky, cal, stop, logs.append))
    t.start()
    assert bridges.unpack_frame(read_frame(client))["seq"] == 0
    stop.set()
    t.join(5)
    assert len(opens) >= 2 and any("device busy" in m for m in logs)
    client.close()


def test_run_exits_2_when_a_frame_cannot_be_packed(tmp_path, hub):
    # a Cal built by hand, past load_cal: 1e300 does not fit the wire's float32
    (tmp_path / "a.jpg").write_bytes(jpeg())
    cal = realcam.Cal(640, 480, (1e300, 1e300, 319.5, 239.5), POSE, 0.0, 0.1)
    h = hub()
    client = connect(h)
    assert wait_for(lambda: h.client_count() == 1)
    logs = []
    rc = realcam.run(h, lambda: sources.FolderSource(tmp_path, fps=100), cal,
                     threading.Event(), logs.append)
    assert rc == 2 and any("calibration" in m for m in logs)
    client.close()


def test_run_returns_0_when_stopped(tmp_path, hub):
    cal = realcam.load_cal(write_cal(tmp_path, good_cal()))
    stop = threading.Event()
    stop.set()
    assert realcam.run(hub(), lambda: None, cal, stop, lambda m: None) == 0


def test_main_refuses_a_missing_calibration(tmp_path, capsys):
    rc = realcam.main(["--source", "folder", "--folder", str(tmp_path),
                       "--cal", str(tmp_path / "none.json")])
    assert rc == 2 and "calibration" in capsys.readouterr().err
