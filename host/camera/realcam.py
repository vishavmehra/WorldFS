"""Real-camera frame server: the plant's TCP frame format, from a real camera.

Sends wfs_frame_hdr_t (host/plant/bridges.py) then the JPEG, with depth_len 0 because a webcam
has no depth. Intrinsics and the camera pose come from the calibration file, so wfs-eyes does
not care whether a frame came from the simulated plant or from here. Loopback only: a webcam
feed must not leave this machine. The plant's frame server also defaults to port 47003, so run
one of the two, not both.

  python host/camera/realcam.py --source ffmpeg --device "<name>"
  python host/camera/realcam.py --source folder --folder host/camera/recordings/<stamp>
"""
import argparse
import json
import math
import os
import socket
import struct
import sys
import threading
import time
from dataclasses import dataclass
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "plant"))      # bridges.py belongs to the plant lane
sys.path.insert(0, str(HERE))

import bridges  # noqa: E402
import sources  # noqa: E402

DEFAULT_CAL = HERE.parent.parent / "data" / "camera" / "desk_cal.json"
CAL_VERSION = 1
MAX_CAL_BYTES = 1 << 16       # a calibration file is a few hundred bytes
MAX_IMAGE_SIDE = 8192         # a calibration for a bigger image is a typo or an attack
FOCAL_RANGE = (1.0, 1e6)      # pixels; a real lens is hundreds to a few thousand
MAX_CLIENTS = 4
STALL_S = 5.0            # a client that takes no byte for this long is dropped
RETRY_S = 2.0
STATUS_S = 10.0


# ---- wire format --------------------------------------------------------------------------

def pack_jpeg_frame(seq, t_ns, width, height, intrinsics, pose, jpeg):
    """One frame record, JPEG only. bridges.pack_frame always sets the depth bit, so this
    writes the same header with encoding = ENC_JPEG and depth_len = 0."""
    p, q = pose
    head = struct.pack(bridges.FRAME_HDR_FMT, bridges.FRAME_MAGIC, bridges.FRAME_VERSION,
                       bridges.ENC_JPEG, width, height, seq & 0xFFFFFFFF, t_ns, len(jpeg), 0,
                       *intrinsics, *p, *q)
    return head + jpeg


# ---- calibration file ---------------------------------------------------------------------

@dataclass
class Cal:
    width: int
    height: int
    intrinsics: tuple      # fx, fy, cx, cy
    pose: tuple            # (p[3], q[4] as w,x,y,z), camera to bench
    desk_z_m: float
    rms_px: float


def load_cal(path):
    """Read and check a calibration file; ValueError says what is wrong. Nothing in the file
    can raise anything else: a number too big for a float (OverflowError) is a ValueError too."""
    try:
        with open(path, "rb") as fh:
            raw = fh.read(MAX_CAL_BYTES + 1)
        if len(raw) > MAX_CAL_BYTES:
            raise ValueError(f"more than {MAX_CAL_BYTES} bytes")
        d = json.loads(raw)
        if d["v"] != CAL_VERSION:
            raise ValueError(f"version {d['v']}, want {CAL_VERSION}")
        k, pose = d["K"], d["pose"]
        intr = tuple(float(k[n]) for n in ("fx", "fy", "cx", "cy"))
        p = tuple(float(x) for x in pose["p"])
        q = tuple(float(x) for x in pose["q"])
        w, h = int(d["width"]), int(d["height"])
        z, rms = float(d["desk_z_m"]), float(d["rms_px"])
    except (OSError, KeyError, TypeError, ValueError, ArithmeticError, RecursionError) as e:
        raise ValueError(f"calibration {path}: {e}") from e
    if not all(math.isfinite(x) for x in (*intr, *p, *q, z, rms)):
        raise ValueError(f"calibration {path}: a value is not finite")
    if len(p) != 3 or len(q) != 4:
        raise ValueError(f"calibration {path}: bad pose shape")
    if not (0 < w <= MAX_IMAGE_SIDE and 0 < h <= MAX_IMAGE_SIDE):
        raise ValueError(f"calibration {path}: image size {w}x{h} is not in 1..{MAX_IMAGE_SIDE}")
    fx, fy, cx, cy = intr
    if not all(FOCAL_RANGE[0] <= f <= FOCAL_RANGE[1] for f in (fx, fy)):
        raise ValueError(f"calibration {path}: focal length not in {FOCAL_RANGE[0]:g}.."
                         f"{FOCAL_RANGE[1]:g} pixels")
    if not (0 <= cx <= w - 1 and 0 <= cy <= h - 1):
        raise ValueError(f"calibration {path}: the principal point is outside the image")
    try:
        n = math.sqrt(sum(x * x for x in q))
    except OverflowError as e:
        raise ValueError(f"calibration {path}: quaternion too large") from e
    if abs(n - 1.0) > 1e-3:
        raise ValueError(f"calibration {path}: quaternion norm {n:.4f}")
    return Cal(w, h, intr, (p, tuple(x / n for x in q)), z, rms)


# ---- the hub: accept, cap, never block ----------------------------------------------------

class _Client:
    def __init__(self, sock):
        self.sock = sock
        self.rest = None             # unsent tail of the frame in flight, a memoryview
        self.blocked_since = None
        self.dropped = 0

    def push(self, data):
        """Hand as much as the kernel will take. True when all of it went."""
        view = memoryview(data)
        try:
            n = self.sock.send(view)
        except (BlockingIOError, InterruptedError):
            n = 0
        if n:
            self.blocked_since = None
        if n < len(view):
            self.rest = view[n:]
            if self.blocked_since is None:
                self.blocked_since = time.monotonic()
            return False
        self.rest = None
        return True

    def flush(self):
        return self.rest is None or self.push(self.rest)


class ClientHub:
    """Loopback TCP fan-out. broadcast() never waits on a client: a client that is behind misses
    frames (counted in dropped) and is cut loose after stall_s with no progress. The frame in
    flight is always finished before the next starts, so the byte stream stays intact."""

    def __init__(self, port, max_clients=MAX_CLIENTS, stall_s=STALL_S, sndbuf=None):
        self._srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        if os.name != "nt":      # on Windows SO_REUSEADDR lets a second process share the port
            self._srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._srv.bind(("127.0.0.1", port))
        self._srv.listen(4)
        self._srv.settimeout(0.25)   # so close() is noticed even where closing does not wake accept
        self.port = self._srv.getsockname()[1]
        self.max_clients, self.stall_s, self._sndbuf = max_clients, stall_s, sndbuf
        self.refused = self.accept_errors = self.dropped_gone = 0
        self._clients = []
        self._lock = threading.Lock()
        self._closed = threading.Event()
        threading.Thread(target=self._accept_loop, daemon=True).start()

    def _accept(self):
        return self._srv.accept()

    def _accept_loop(self):
        while not self._closed.is_set():
            try:
                conn, _ = self._accept()
            except TimeoutError:
                continue
            except OSError:
                if self._closed.is_set():
                    return
                self.accept_errors += 1      # EMFILE and friends: back off, keep serving
                time.sleep(0.1)
                continue
            conn.setblocking(False)
            if self._sndbuf:
                conn.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, self._sndbuf)
            with self._lock:
                room = len(self._clients) < self.max_clients
                if room:
                    self._clients.append(_Client(conn))
            if not room:
                self.refused += 1
                conn.close()

    def client_count(self):
        with self._lock:
            return len(self._clients)

    def dropped(self):
        """Frames skipped for slow clients, total over the clients still connected."""
        with self._lock:
            return sum(c.dropped for c in self._clients) + self.dropped_gone

    def _remove(self, c):
        with self._lock:
            if c in self._clients:
                self._clients.remove(c)
                self.dropped_gone += c.dropped
        c.sock.close()

    def broadcast(self, payload):
        with self._lock:
            clients = list(self._clients)
        for c in clients:
            try:
                if c.flush():
                    c.push(payload)
                else:
                    c.dropped += 1
                    if time.monotonic() - c.blocked_since > self.stall_s:
                        self._remove(c)
            except OSError:              # the client went away
                self._remove(c)

    def close(self):
        self._closed.set()
        self._srv.close()
        with self._lock:
            for c in self._clients:
                c.sock.close()
            self._clients.clear()


# ---- the capture loop ---------------------------------------------------------------------

def run(hub, make_source, cal, stop, log=print):
    """Pull frames from a fresh source until stop is set; reopen it after a failure. Returns the
    exit code: 0 after a stop, 2 if the calibration cannot be put on the wire (it is checked
    before the first frame and again for every frame, so this never ends in a traceback)."""
    def pack(seq, t_ns, size, jpeg):
        return pack_jpeg_frame(seq, t_ns, *size, cal.intrinsics, cal.pose, jpeg)

    try:
        pack(0, 0, (cal.width, cal.height), b"")
    except (struct.error, OverflowError) as e:
        log(f"realcam: the calibration does not fit the frame header: {e}")
        return 2
    seq = skipped = 0
    last_status = time.monotonic()
    while not stop.is_set():
        src = None
        try:
            src = make_source()
            for jpeg, t_ns in src.frames():
                if stop.is_set():
                    break
                try:
                    size = sources.jpeg_size(jpeg)
                except ValueError:
                    continue
                if size != (cal.width, cal.height):
                    if not skipped:
                        log(f"realcam: frame is {size[0]}x{size[1]} but the calibration is for "
                            f"{cal.width}x{cal.height}; skipping such frames")
                    skipped += 1
                    continue
                if hub.client_count():
                    try:
                        frame = pack(seq, t_ns, size, jpeg)
                    except (struct.error, OverflowError) as e:
                        log(f"realcam: the calibration does not fit the frame header: {e}")
                        return 2
                    hub.broadcast(frame)
                    seq += 1
                if time.monotonic() - last_status > STATUS_S:
                    last_status = time.monotonic()
                    log(f"realcam: frames={seq} clients={hub.client_count()} "
                        f"dropped={hub.dropped()} wrong_size={skipped}")
        except sources.SourceError as e:
            log(f"realcam: {e}; retrying in {RETRY_S:g} s")
        finally:
            if src is not None:
                src.close()
        stop.wait(RETRY_S)
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sources.add_source_args(ap)
    ap.add_argument("--cal", default=str(DEFAULT_CAL), help="calibration file (calibrate.py)")
    ap.add_argument("--port", type=int,
                    default=int(os.environ.get("WFS_CAMERA_PORT") or 47003))
    a = ap.parse_args(argv)
    try:
        if a.list_devices:
            return sources.print_devices(a.ffmpeg)
        cal = load_cal(a.cal)
        sources.open_source(a).close()       # fail now, with a clear message, not in the loop
    except (ValueError, sources.SourceError) as e:
        print(f"realcam: {e}", file=sys.stderr)
        if not Path(a.cal).exists():
            print("realcam: make the calibration first with host/camera/calibrate.py",
                  file=sys.stderr)
        return 2
    try:
        hub = ClientHub(a.port)
    except OSError as e:
        print(f"realcam: cannot listen on 127.0.0.1:{a.port}: {e}", file=sys.stderr)
        return 2
    print(f"realcam: serving {cal.width}x{cal.height} JPEG frames on 127.0.0.1:{hub.port}",
          flush=True)
    stop = threading.Event()
    rc = 0
    try:
        rc = run(hub, lambda: sources.open_source(a), cal, stop, lambda m: print(m, flush=True))
    except KeyboardInterrupt:
        pass
    finally:
        stop.set()
        hub.close()
    return rc


if __name__ == "__main__":
    sys.exit(main())
