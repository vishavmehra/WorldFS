"""Frame sources for the real-camera segment: each yields (jpeg_bytes, capture_time_ns).

  ffmpeg  a webcam, read through the installed ffmpeg as an MJPEG pipe: DirectShow on Windows,
          V4L2 (/dev/videoN) on a Linux host such as a native Ubuntu boot
  url     a phone or IP camera: a multipart MJPEG stream or a still-JPEG URL (LAN only)
  folder  a folder of JPEGs replayed at a fixed rate in a loop (the walkthrough-safe fallback)

Capture time is the wall clock (time.time_ns) when the complete JPEG reached us, which is
the best a pipe or a socket can tell. Standard library only; the host runs this, never QNX.
"""
import argparse
import glob
import http.client
import ipaddress
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.parse
from pathlib import Path

MAX_JPEG_BYTES = 2 << 20     # one cap for every JPEG reader here and in the dashboard (SEC-43)
MAX_PIXELS = 16_000_000      # width times height of the frame header; above this is not a webcam
READ_CHUNK = 65536
NET_TIMEOUT_S = 5.0
SOI = b"\xff\xd8\xff"        # start of image; the third byte is the first marker's 0xFF
_ENTROPY_MARKER = re.compile(rb"\xff[^\x00\xff\xd0-\xd7]")   # a real marker in scan data
_NEED_MORE, _BAD = -1, -2
_SOF = frozenset(range(0xC0, 0xD0)) - {0xC4, 0xC8, 0xCC}   # frame headers: not DHT, JPG or DAC


class SourceError(RuntimeError):
    """A source could not open or stopped. The message is fit to show the user."""


# ---- JPEG splitting -----------------------------------------------------------------------

def _walk(buf):
    """The marker walk of the JPEG that starts at buf[0], as a generator over a buffer that may
    still be growing. It yields (marker, offset, segment length) for every marker once the whole
    segment is in the buffer, and None when it needs more bytes (resume it after appending). It
    ends with the index one past the EOI, or _BAD. Nothing is looked at twice, so feeding a
    stream in small chunks costs no more than feeding it whole (SEC-39).

    The segments are walked by their lengths, so an EOI byte pair inside an embedded thumbnail or
    a comment is not mistaken for the end. The standalone markers (TEM 01, RST D0 to D7) carry no
    length. In scan data a 0xFF is followed by 0x00 (stuffing) or RSTn, so any other 0xFF pair
    there is a real marker. The splitter and jpeg_size both read this walk, so they cannot
    disagree about where a frame header is.
    """
    i = 2
    while True:
        while i + 1 >= len(buf):
            yield None
        if buf[i] != 0xFF:
            return _BAD
        m = buf[i + 1]
        if m == 0xFF:                       # fill byte
            i += 1
        elif m == 0xD9:
            yield m, i, 0
            return i + 2
        elif m in (0x00, 0xD8):             # stuffed zero or a nested SOI: not a marker here
            return _BAD
        elif m == 0x01 or 0xD0 <= m <= 0xD7:   # standalone markers carry no length
            yield m, i, 0
            i += 2
        else:
            while i + 3 >= len(buf):
                yield None
            seg = (buf[i + 2] << 8) | buf[i + 3]
            if seg < 2:
                return _BAD
            while i + 2 + seg > len(buf):
                yield None
            yield m, i, seg
            i += 2 + seg
            if m == 0xDA:                   # SOS: entropy-coded data up to the next marker
                pos = i
                while True:
                    hit = _ENTROPY_MARKER.search(buf, pos)
                    if hit is not None:
                        i = hit.start()
                        break
                    pos = max(pos, len(buf) - 1)    # a last 0xFF may be half of a marker
                    yield None


class JpegSplitter:
    """Cut a byte stream into whole JPEGs. Chunk boundaries may fall anywhere, garbage between
    or inside images is skipped, and a truncated image costs only itself."""

    def __init__(self, max_frame=MAX_JPEG_BYTES):
        self._buf = bytearray()
        self._max = max_frame
        self._gen = None            # the walk of the image at the start of the buffer, if any

    def _step(self):
        """Advance the walk as far as the buffer allows: an end index, _NEED_MORE or _BAD."""
        while True:
            try:
                item = next(self._gen)
            except StopIteration as done:
                return done.value
            if item is None:
                return _NEED_MORE

    def feed(self, chunk):
        self._buf += chunk
        out = []
        while True:
            if self._gen is None:
                s = self._buf.find(SOI)
                if s < 0:
                    del self._buf[:max(0, len(self._buf) - 2)]   # keep a possible half SOI
                    return out
                del self._buf[:s]
                self._gen = _walk(self._buf)
            end = self._step()
            if end == _NEED_MORE and len(self._buf) <= self._max:
                return out
            self._gen = None
            if end < 0:                      # malformed, or it never completes: resync after it
                del self._buf[:2]
                continue
            out.append(bytes(self._buf[:end]))
            del self._buf[:end]


def jpeg_size(jpeg):
    """(width, height) of a whole JPEG, from the one frame header (SOFn) in the same marker walk
    the splitter uses. ValueError if there is no frame header or more than one, if the image is
    not complete, or if it has more than MAX_PIXELS pixels."""
    if jpeg[:3] != SOI:
        raise ValueError("jpeg: no start of image")
    walk, size = _walk(jpeg), None
    while True:
        try:
            item = next(walk)
        except StopIteration as done:
            if done.value < 0:
                raise ValueError("jpeg: bad marker structure") from None
            break
        if item is None:
            raise ValueError("jpeg: not a whole image")
        m, i, seg = item
        if m not in _SOF:
            continue
        if size is not None:
            raise ValueError("jpeg: more than one frame header")
        if seg < 8 or seg != 8 + 3 * jpeg[i + 9]:
            raise ValueError("jpeg: bad frame header")
        size = (int.from_bytes(jpeg[i + 7:i + 9], "big"), int.from_bytes(jpeg[i + 5:i + 7], "big"))
    if size is None:
        raise ValueError("jpeg: no frame header")
    if not (size[0] > 0 and size[1] > 0) or size[0] * size[1] > MAX_PIXELS:
        raise ValueError(f"jpeg: {size[0]}x{size[1]} pixels is not a plausible camera frame")
    return size


class _Pacer:
    """Keeps a loop at fps without drifting, and without a burst after a slow consumer."""

    def __init__(self, fps):
        self.period = 1.0 / fps
        self.next = time.monotonic()

    def wait(self):
        delay = self.next - time.monotonic()
        if delay > 0:
            time.sleep(delay)
        self.next = max(self.next + self.period, time.monotonic())


class Source:
    """The interface: frames() yields (jpeg, t_ns) until closed or until it raises SourceError."""

    def frames(self):
        raise NotImplementedError

    def close(self):
        pass


# ---- (c) folder ---------------------------------------------------------------------------

class FolderSource(Source):
    def __init__(self, folder, fps=5.0):
        self.files = sorted(p for p in Path(folder).iterdir()
                            if p.suffix.lower() in (".jpg", ".jpeg") and p.is_file())
        if not self.files:
            raise SourceError(f"folder {folder}: no .jpg files")
        if fps <= 0:
            raise SourceError("fps must be positive")
        self.fps = fps

    def frames(self):
        pace = _Pacer(self.fps)
        while True:
            sent = 0
            for p in self.files:
                with p.open("rb") as fh:
                    got = JpegSplitter().feed(fh.read(MAX_JPEG_BYTES))
                if not got:
                    print(f"folder source: {p.name} is not a whole JPEG, skipped", file=sys.stderr)
                    continue
                pace.wait()
                sent += 1
                yield got[0], time.time_ns()
            if not sent:
                raise SourceError("folder source: no readable JPEG left")


# ---- (a) ffmpeg ---------------------------------------------------------------------------

def find_ffmpeg(explicit=None):
    """WFS_FFMPEG, else PATH, else the WinGet package folder. Raises SourceError."""
    env = explicit or os.environ.get("WFS_FFMPEG")
    if env:
        if not Path(env).is_file():
            raise SourceError(f"ffmpeg not found at {env} (from --ffmpeg or WFS_FFMPEG)")
        return env
    found = shutil.which("ffmpeg")
    if found:
        return found
    local = os.environ.get("LOCALAPPDATA") or str(Path.home() / "AppData" / "Local")
    pattern = str(Path(local) / "Microsoft" / "WinGet" / "Packages" / "Gyan.FFmpeg*" / "**"
                  / "bin" / "ffmpeg.exe")
    hits = sorted(glob.glob(pattern, recursive=True))
    if hits:
        return hits[-1]
    raise SourceError("ffmpeg not found: set WFS_FFMPEG, put it on PATH, or pass --ffmpeg")


def parse_device_list(text):
    """Video device names from `ffmpeg -list_devices true -f dshow -i unused` (stderr text).
    Handles both the old section headings and the newer `"name" (video)` form."""
    names, section = [], None
    for line in text.splitlines():
        if "Alternative name" in line:
            continue
        if "DirectShow video devices" in line:
            section = "video"
        elif "DirectShow audio devices" in line:
            section = "audio"
        else:
            m = re.search(r'"([^"]+)"(?:\s+\(([^)]*)\))?', line)
            if m and "video" in (m.group(2) or section or ""):
                names.append(m.group(1))
    return names


APIS = ("dshow", "v4l2")


def default_api():
    return "dshow" if sys.platform == "win32" else "v4l2"


def list_devices(ffmpeg=None, api=None):
    """Names of the video devices. Opens no camera: it only enumerates. DirectShow asks ffmpeg;
    V4L2 lists the /dev/video nodes (some of them are metadata nodes, not cameras)."""
    if (api or default_api()) == "v4l2":
        return sorted(glob.glob("/dev/video[0-9]*"))
    exe = find_ffmpeg(ffmpeg)
    try:
        run = subprocess.run([exe, "-hide_banner", "-list_devices", "true", "-f", "dshow",
                              "-i", "unused"], capture_output=True, timeout=30)
    except (OSError, subprocess.TimeoutExpired) as e:
        raise SourceError(f"could not run ffmpeg: {e}") from e
    return parse_device_list(run.stderr.decode("utf-8", "replace"))   # it prints on stderr


class FfmpegSource(Source):
    def __init__(self, device, ffmpeg=None, size="640x480", fps=5.0, api="dshow"):
        if not device:
            raise SourceError("--device is required for the ffmpeg source (see --list-devices)")
        if not re.fullmatch(r"\d{2,4}x\d{2,4}", size):
            raise SourceError(f"bad --size {size!r}, want WIDTHxHEIGHT")
        if api not in APIS:
            raise SourceError(f"bad --api {api!r}, want dshow or v4l2")
        if api == "v4l2" and not re.fullmatch(r"/dev/video\d{1,3}", device):
            raise SourceError(f"bad --device {device!r} for v4l2, want /dev/video0 or similar")
        src = (["-f", "v4l2", "-i", device] if api == "v4l2"
               else ["-f", "dshow", "-i", f"video={device}"])
        self.cmd = [find_ffmpeg(ffmpeg), "-hide_banner", "-loglevel", "error", *src,
                    "-vf", f"scale={size.replace('x', ':')},fps={fps:g}",
                    "-f", "mjpeg", "-q:v", "5", "-"]
        self._proc = None
        self._err = None

    def frames(self):
        self._err = tempfile.TemporaryFile()
        try:
            # bufsize=0: read() returns what the pipe has instead of waiting for a full chunk
            self._proc = subprocess.Popen(self.cmd, stdout=subprocess.PIPE, stderr=self._err,
                                          stdin=subprocess.DEVNULL, bufsize=0)
        except OSError as e:
            raise SourceError(f"could not start ffmpeg: {e}") from e
        split = JpegSplitter()
        while True:
            chunk = self._proc.stdout.read(READ_CHUNK)
            if not chunk:
                break
            for jpeg in split.feed(chunk):
                yield jpeg, time.time_ns()
        self._err.seek(0)
        tail = self._err.read()[-400:].decode("utf-8", "replace").strip()
        raise SourceError(f"ffmpeg stopped: {tail or 'no message'}")

    def close(self):
        p, self._proc = self._proc, None
        if p is not None and p.poll() is None:
            p.terminate()
            try:
                p.wait(3)
            except subprocess.TimeoutExpired:
                p.kill()
        if p is not None:
            p.stdout.close()
        if self._err is not None:
            self._err.close()


# ---- (b) url ------------------------------------------------------------------------------

def resolve_lan_url(url):
    """(urlsplit result, ip string): url must be http(s) to a loopback or private LAN address.
    The name is resolved here, once, and every address it resolves to must pass; the caller then
    connects to the returned IP, so a second DNS answer cannot redirect it (SEC-42). Link-local
    addresses (169.254/16, fe80::/10) are refused: a phone or IP camera on a LAN has a real one.
    """
    u = urllib.parse.urlsplit(url)
    if u.scheme not in ("http", "https") or not u.hostname:
        raise SourceError("url source: want http://host[:port]/path")
    if u.username or u.password:
        raise SourceError("url source: no credentials in the URL")
    try:
        infos = socket.getaddrinfo(u.hostname, u.port or (443 if u.scheme == "https" else 80),
                                   type=socket.SOCK_STREAM)
    except (OSError, ValueError) as e:
        raise SourceError(f"url source: cannot resolve {u.hostname}: {e}") from e
    for info in infos:
        ip = ipaddress.ip_address(info[4][0].split("%")[0])
        ip = getattr(ip, "ipv4_mapped", None) or ip
        if ip.is_unspecified or ip.is_multicast or ip.is_link_local or not (
                ip.is_loopback or ip.is_private):
            raise SourceError(f"url source: {ip} is not a loopback or LAN address; refusing")
    if not infos:
        raise SourceError(f"url source: {u.hostname} did not resolve")
    return u, infos[0][4][0].split("%")[0]


def check_lan_url(url):
    """Return url if it passes resolve_lan_url, else raise SourceError."""
    resolve_lan_url(url)
    return url


class _PinnedHTTPS(http.client.HTTPSConnection):
    """TLS to a fixed IP with the certificate checked against the URL's host name."""

    def __init__(self, ip, port, hostname, **kw):
        super().__init__(ip, port, **kw)
        self._hostname = hostname

    def connect(self):
        http.client.HTTPConnection.connect(self)
        self.sock = self._context.wrap_socket(self.sock, server_hostname=self._hostname)


class UrlSource(Source):
    def __init__(self, url, fps=5.0):
        self.url = url
        self._parts, self._ip = resolve_lan_url(url)
        self.fps = fps
        self._resp = self._conn = None

    def _open(self):
        """GET the URL on a connection to the checked IP. No redirects are followed: the reply
        has to come from the address that was checked, so a 3xx is an error."""
        u = self._parts
        host = f"[{u.hostname}]" if ":" in u.hostname else u.hostname
        port = u.port or (443 if u.scheme == "https" else 80)
        path = (u.path or "/") + (f"?{u.query}" if u.query else "")
        self._close_conn()
        try:
            if u.scheme == "https":
                conn = _PinnedHTTPS(self._ip, port, u.hostname, timeout=NET_TIMEOUT_S)
            else:
                conn = http.client.HTTPConnection(self._ip, port, timeout=NET_TIMEOUT_S)
            self._conn = conn
            conn.request("GET", path, headers={"Host": f"{host}:{u.port}" if u.port else host,
                                               "Accept": "image/jpeg, multipart/x-mixed-replace",
                                               "Connection": "close"})
            resp = conn.getresponse()
        except (OSError, http.client.HTTPException) as e:
            raise SourceError(f"url source: {self.url}: {e}") from e
        if resp.status != 200:
            resp.close()
            raise SourceError(f"url source: {self.url}: HTTP {resp.status} {resp.reason}")
        return resp

    def _close_conn(self):
        if self._conn is not None:
            self._conn.close()
            self._conn = None

    def frames(self):
        self._resp = self._open()
        kind = self._resp.headers.get_content_type()
        try:
            if kind == "multipart/x-mixed-replace":
                yield from self._stream()
            elif kind in ("image/jpeg", "image/jpg"):
                yield from self._still()
            else:
                raise SourceError(f"url source: content type {kind!r}, want MJPEG or JPEG")
        except (OSError, http.client.HTTPException) as e:
            raise SourceError(f"url source: {self.url}: {e}") from e

    def _stream(self):
        # Boundaries and part headers are ASCII, so the splitter treats them as garbage.
        split, last = JpegSplitter(), 0.0
        while True:
            chunk = self._resp.read1(READ_CHUNK)
            if not chunk:
                raise SourceError("url source: the stream ended")
            for jpeg in split.feed(chunk):
                now = time.monotonic()
                if now - last >= 0.9 / self.fps:    # a phone streams at 30 fps; keep fps
                    last = now
                    yield jpeg, time.time_ns()

    def _still(self):
        pace = _Pacer(self.fps)
        while True:
            body = self._resp.read(MAX_JPEG_BYTES + 1)
            got = JpegSplitter().feed(body)
            if not got:
                raise SourceError("url source: the reply is not a whole JPEG")
            yield got[0], time.time_ns()
            self._resp.close()
            pace.wait()
            self._resp = self._open()

    def close(self):
        if self._resp is not None:
            self._resp.close()
        self._close_conn()


# ---- shared command-line pieces -----------------------------------------------------------

def add_source_args(ap):
    ap.add_argument("--source", choices=("ffmpeg", "url", "folder"))
    ap.add_argument("--device", help="video device (ffmpeg source): a DirectShow name, or "
                    "/dev/video0 with --api v4l2")
    ap.add_argument("--api", choices=APIS,
                    help="ffmpeg capture API (default: dshow on Windows, v4l2 elsewhere)")
    ap.add_argument("--url", help="MJPEG stream or still-JPEG URL, loopback or LAN only")
    ap.add_argument("--folder", help="folder of .jpg files to replay")
    ap.add_argument("--fps", type=float, default=5.0, help="frames per second (default 5)")
    ap.add_argument("--size", default="640x480", help="ffmpeg output size (default 640x480)")
    ap.add_argument("--ffmpeg", help="path to ffmpeg (else WFS_FFMPEG, PATH, WinGet folder)")
    ap.add_argument("--list-devices", action="store_true",
                    help="print the video device names and exit; opens no camera")


def print_devices(ffmpeg=None, api=None):
    try:
        sys.stdout.reconfigure(errors="backslashreplace")
    except AttributeError:
        pass
    names = list_devices(ffmpeg, api)
    for name in names:
        print(name)
    if not names:
        print("no video devices found: is the camera plugged in" + (
            " and allowed under Windows Settings > Privacy > Camera?"
            if (api or default_api()) == "dshow" else
            ", and is your user in the video group (ls -l /dev/video*)?"), file=sys.stderr)
    return 0 if names else 1


def open_source(a):
    """Build the Source the parsed args describe. Raises SourceError."""
    if not 0 < a.fps <= 60:
        raise SourceError("--fps must be above 0 and at most 60")
    if a.source == "ffmpeg":
        api = getattr(a, "api", None) or default_api()
        return FfmpegSource(a.device, a.ffmpeg, a.size, a.fps, api)
    if a.source == "url":
        if not a.url:
            raise SourceError("--url is required for the url source")
        return UrlSource(a.url, a.fps)
    if a.source == "folder":
        if not a.folder:
            raise SourceError("--folder is required for the folder source")
        return FolderSource(a.folder, a.fps)
    raise SourceError("choose --source ffmpeg, url or folder")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description="List the video devices ffmpeg can see.")
    ap.add_argument("--ffmpeg")
    ap.add_argument("--list-devices", action="store_true", required=True)
    args = ap.parse_args()
    try:
        sys.exit(print_devices(args.ffmpeg))
    except SourceError as err:
        sys.exit(f"sources: {err}")
