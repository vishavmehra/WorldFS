"""Where the bridge gets its data: a directory tree under /world, and the plant's frame link.

Both are read-only. Nothing here writes to the tree or sends a byte to the plant.
VERIFY with QNX: how the host reaches /world (network mount or socket). Until that is settled
this reads an ordinary directory, which is also what the tests use.
"""
import collections
import os
import socket
import struct
import threading
import time

from dash_parse import clean, fmt_mass

NONBLOCK = getattr(os, "O_NONBLOCK", 0)      # not on Windows; fine, test files are plain files
BINARY = getattr(os, "O_BINARY", 0)
SKIP_TOP = ("by-class", "by-color")          # views of symlinks: not part of the tree
MAX_NODES = 300
MAX_DEPTH = 4


def read_small(path, cap=8192):
    """Bounded, non-blocking read of a small control file. None when it cannot be opened."""
    try:
        fd = os.open(path, os.O_RDONLY | NONBLOCK | BINARY)
    except OSError:
        return None
    chunks, total = [], 0
    try:
        while total < cap:
            try:
                b = os.read(fd, cap - total)
            except OSError:                  # BlockingIOError: nothing more right now
                break
            if not b:
                break
            chunks.append(b)
            total += len(b)
    finally:
        os.close(fd)
    return b"".join(chunks).decode("utf-8", "replace")


class EventTail:
    """Keeps the 'events' stream open and returns the newest lines. The stream never ends,
    so every read is non-blocking and bounded (FS-77): a blocking read would hang the bridge."""

    def __init__(self, path, keep=20, cap=65536):
        self.path, self.cap = path, cap
        self.fd = None
        self.partial = b""
        self.lines = collections.deque(maxlen=keep)

    def poll(self):
        if self.fd is None:
            try:
                self.fd = os.open(self.path, os.O_RDONLY | NONBLOCK | BINARY)
            except OSError:
                return []
            self.partial = b""
        data, total = b"", 0
        try:
            while total < self.cap:
                b = os.read(self.fd, self.cap - total)
                if not b:
                    break
                data += b
                total += len(b)
        except BlockingIOError:
            pass
        except OSError:
            os.close(self.fd)
            self.fd = None
            return list(self.lines)
        buf = self.partial + data
        *whole, self.partial = buf.split(b"\n")
        self.partial = self.partial[-4096:]
        for ln in whole:
            text = ln.decode("utf-8", "replace").strip()
            if text:
                self.lines.append(text)
        return list(self.lines)


def _is_object(path):
    return any(os.path.exists(os.path.join(path, f)) for f in (".class", ".mass"))


def read_tree(root):
    """Flatten the tree to rows in display order. A directory holding .class or .mass is an
    object; any other directory is a place."""
    rows = []

    def walk(path, rel, depth):
        try:
            entries = sorted(e.name for e in os.scandir(path)
                             if not e.name.startswith(".") and e.is_dir(follow_symlinks=False))
        except OSError:
            return
        for name in entries:
            if len(rows) >= MAX_NODES or (depth == 0 and name in SKIP_TOP):
                continue
            p = os.path.join(path, name)
            r = rel + "/" + name if rel else name
            if _is_object(p):
                state = (read_small(os.path.join(p, ".state"), 64) or "").strip()
                mass = fmt_mass(read_small(os.path.join(p, ".mass"), 64))
                rows.append({"path": clean(r, 120), "name": clean(name, 48), "depth": depth,
                             "kind": "object", "mass": mass, "state": clean(state, 16) or None})
            else:
                rows.append({"path": clean(r, 120), "name": clean(name, 48), "depth": depth,
                             "kind": "place", "mass": None, "state": None})
                if depth + 1 < MAX_DEPTH:
                    walk(p, r, depth + 1)

    walk(root, "", 0)
    return rows


class WorldSource:
    """A /world directory. read() returns None while the status file cannot be read."""

    def __init__(self, root):
        self.root = root
        self.events = EventTail(os.path.join(root, ".wfs", "events"))

    def read(self, t=None):
        wfs = os.path.join(self.root, ".wfs")
        status = read_small(os.path.join(wfs, "status"))
        if not status or not status.strip():
            return None
        return {"status": status, "timing": read_small(os.path.join(wfs, "timing")),
                "why": read_small(os.path.join(wfs, "why")), "events": self.events.poll(),
                "tree": read_tree(self.root), "clock": time.strftime("%H:%M:%S")}


# ---- the plant's frame link (ipc.h wfs_frame_hdr_t) -------------------------------------------

FRAME_HDR = struct.Struct("<IHHHHIQII4f7d")
FRAME_MAGIC = 0x46534657
ENC_JPEG = 0x1
MAX_COLOR = 2 << 20                  # 2 MiB, the same cap as the camera source (SEC-43)
MAX_DEPTH_BYTES = 8 << 20
assert FRAME_HDR.size == 104


def _recv_exact(sock, n):
    buf = bytearray()
    while len(buf) < n:
        b = sock.recv(min(65536, n - len(buf)))
        if not b:
            raise ConnectionError("frame link closed")
        buf += b
    return bytes(buf)


def read_frame(sock):
    """One frame: returns the JPEG bytes, or None if this frame carries no JPEG.
    Raises ValueError on a bad header, so the caller drops the connection."""
    f = FRAME_HDR.unpack(_recv_exact(sock, FRAME_HDR.size))
    magic, _ver, enc, _w, _h, _seq, _t_ns, color_len, depth_len = f[:9]
    if magic != FRAME_MAGIC or color_len > MAX_COLOR or depth_len > MAX_DEPTH_BYTES:
        raise ValueError("bad frame header")
    color = _recv_exact(sock, color_len)
    left = depth_len                      # depth is not shown: read it only to stay in step
    while left:
        left -= len(_recv_exact(sock, min(left, 65536)))
    return color if (enc & ENC_JPEG) and color[:2] == b"\xff\xd8" else None


class FrameLink(threading.Thread):
    """Reads frames from the plant in the background and keeps the newest JPEG.
    VERIFY: assumes the plant's frame server accepts a second client next to wfs-eyes."""

    def __init__(self, host, port):
        super().__init__(daemon=True, name="frame-link")
        self.addr = (host, port)
        self._lock = threading.Lock()
        self._jpeg, self._t = None, 0.0
        self._halt = threading.Event()

    def run(self):
        while not self._halt.is_set():
            try:
                with socket.create_connection(self.addr, timeout=3) as s:
                    s.settimeout(5)
                    while not self._halt.is_set():
                        jpeg = read_frame(s)
                        if jpeg:
                            with self._lock:
                                self._jpeg, self._t = jpeg, time.monotonic()
            except (OSError, ValueError, struct.error):
                pass
            self._halt.wait(1.0)

    def stop(self):
        self._halt.set()

    def latest(self):
        """(jpeg bytes or None, age in seconds or None)"""
        with self._lock:
            return (self._jpeg, time.monotonic() - self._t) if self._jpeg else (None, None)
