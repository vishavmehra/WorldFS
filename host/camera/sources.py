"""Frame sources for the real-camera segment: each yields (jpeg_bytes, capture_time_ns).

  ffmpeg  a DirectShow webcam, read through the installed ffmpeg as an MJPEG pipe
  url     a phone or IP camera: a multipart MJPEG stream or a still-JPEG URL (LAN only)
  folder  a folder of JPEGs replayed at a fixed rate in a loop (the demo-safe fallback)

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
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

MAX_JPEG_BYTES = 8 << 20     # a frame bigger than this is garbage or an attack
READ_CHUNK = 65536
NET_TIMEOUT_S = 5.0
SOI = b"\xff\xd8\xff"        # start of image; the third byte is the first marker's 0xFF
_ENTROPY_MARKER = re.compile(rb"\xff[^\x00\xff\xd0-\xd7]")   # a real marker in scan data
_NEED_MORE, _BAD = -1, -2


class SourceError(RuntimeError):
    """A source could not open or stopped. The message is fit to show the user."""


# ---- JPEG splitting -----------------------------------------------------------------------

def _jpeg_end(buf, s):
    """Index one past the EOI of the JPEG whose SOI starts at buf[s], else _NEED_MORE / _BAD.

    Walks the marker segments by their lengths, so an EOI byte pair inside an embedded
    thumbnail or a comment is not mistaken for the end. In scan data a 0xFF is followed by
    0x00 (stuffing) or RSTn, so any other 0xFF pair there is a real marker.
    """
    i, n = s + 2, len(buf)
    while True:
        if i + 1 >= n:
            return _NEED_MORE
        if buf[i] != 0xFF:
            return _BAD
        m = buf[i + 1]
        if m == 0xFF:                       # fill byte
            i += 1
        elif m == 0xD9:
            return i + 2
        elif m in (0x00, 0xD8):             # stuffed zero or a nested SOI: not a marker here
            return _BAD
        elif m == 0x01 or 0xD0 <= m <= 0xD7:   # standalone markers carry no length
            i += 2
        else:
            if i + 3 >= n:
                return _NEED_MORE
            seg = (buf[i + 2] << 8) | buf[i + 3]
            if seg < 2:
                return _BAD
            i += 2 + seg
            if m == 0xDA:                   # SOS: entropy-coded data up to the next marker
                hit = _ENTROPY_MARKER.search(buf, i)
                if hit is None:
                    return _NEED_MORE
                i = hit.start()


class JpegSplitter:
    """Cut a byte stream into whole JPEGs. Chunk boundaries may fall anywhere, garbage between
    or inside images is skipped, and a truncated image costs only itself."""

    def __init__(self, max_frame=MAX_JPEG_BYTES):
        self._buf = bytearray()
        self._max = max_frame

    def feed(self, chunk):
        self._buf += chunk
        out = []
        while True:
            s = self._buf.find(SOI)
            if s < 0:
                del self._buf[:max(0, len(self._buf) - 2)]   # keep a possible half SOI
                return out
            del self._buf[:s]
            end = _jpeg_end(self._buf, 0)
            if end == _NEED_MORE and len(self._buf) <= self._max:
                return out
            if end < 0:                      # malformed, or it never completes: resync after it
                del self._buf[:2]
                continue
            out.append(bytes(self._buf[:end]))
            del self._buf[:end]


def jpeg_size(jpeg):
    """(width, height) from the frame header (SOFn) of a JPEG; ValueError if there is none."""
    i = 2
    while i + 4 <= len(jpeg) and jpeg[i] == 0xFF:
        m = jpeg[i + 1]
        if m == 0xFF:
            i += 1
        elif 0xC0 <= m <= 0xCF and m not in (0xC4, 0xC8, 0xCC):
            if i + 9 > len(jpeg):
                break
            height = int.from_bytes(jpeg[i + 5:i + 7], "big")
            return int.from_bytes(jpeg[i + 7:i + 9], "big"), height
        elif m in (0xD9, 0xDA):
            break
        else:
            i += 2 + int.from_bytes(jpeg[i + 2:i + 4], "big")
    raise ValueError("jpeg: no frame header")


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
                got = JpegSplitter().feed(p.read_bytes()[:MAX_JPEG_BYTES])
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
    """Video device names from `ffmpeg -list_devices true -f dshow -i dummy` (stderr text).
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


def list_devices(ffmpeg=None):
    """Names of the DirectShow video devices. Opens no camera: it only enumerates."""
    exe = find_ffmpeg(ffmpeg)
    try:
        run = subprocess.run([exe, "-hide_banner", "-list_devices", "true", "-f", "dshow",
                              "-i", "dummy"], capture_output=True, timeout=30)
    except (OSError, subprocess.TimeoutExpired) as e:
        raise SourceError(f"could not run ffmpeg: {e}") from e
    return parse_device_list(run.stderr.decode("utf-8", "replace"))   # it prints on stderr


class FfmpegSource(Source):
    def __init__(self, device, ffmpeg=None, size="640x480", fps=5.0):
        if not device:
            raise SourceError("--device is required for the ffmpeg source (see --list-devices)")
        if not re.fullmatch(r"\d{2,4}x\d{2,4}", size):
            raise SourceError(f"bad --size {size!r}, want WIDTHxHEIGHT")
        self.cmd = [find_ffmpeg(ffmpeg), "-hide_banner", "-loglevel", "error", "-f", "dshow",
                    "-i", f"video={device}", "-vf", f"scale={size.replace('x', ':')},fps={fps:g}",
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

def check_lan_url(url):
    """Return url if it is http(s) to a loopback or LAN address, else raise SourceError.
    Every address the name resolves to must pass.
    ponytail: checked once at open; a hostile DNS could change its answer later."""
    u = urllib.parse.urlsplit(url)
    if u.scheme not in ("http", "https") or not u.hostname:
        raise SourceError("url source: want http://host[:port]/path")
    if u.username or u.password:
        raise SourceError("url source: no credentials in the URL")
    try:
        infos = socket.getaddrinfo(u.hostname, u.port or (443 if u.scheme == "https" else 80),
                                   type=socket.SOCK_STREAM)
    except OSError as e:
        raise SourceError(f"url source: cannot resolve {u.hostname}: {e}") from e
    for info in infos:
        ip = ipaddress.ip_address(info[4][0].split("%")[0])
        ip = getattr(ip, "ipv4_mapped", None) or ip
        if ip.is_unspecified or ip.is_multicast or not (
                ip.is_loopback or ip.is_private or ip.is_link_local):
            raise SourceError(f"url source: {ip} is not a loopback or LAN address; refusing")
    return url


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None          # a redirect could point off the LAN, so it becomes an HTTPError


class UrlSource(Source):
    def __init__(self, url, fps=5.0):
        self.url = check_lan_url(url)
        self.fps = fps
        self._opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), _NoRedirect)
        self._resp = None

    def _open(self):
        try:
            return self._opener.open(self.url, timeout=NET_TIMEOUT_S)
        except (OSError, http.client.HTTPException) as e:
            raise SourceError(f"url source: {self.url}: {e}") from e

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


# ---- shared command-line pieces -----------------------------------------------------------

def add_source_args(ap):
    ap.add_argument("--source", choices=("ffmpeg", "url", "folder"))
    ap.add_argument("--device", help="DirectShow video device name (ffmpeg source)")
    ap.add_argument("--url", help="MJPEG stream or still-JPEG URL, loopback or LAN only")
    ap.add_argument("--folder", help="folder of .jpg files to replay")
    ap.add_argument("--fps", type=float, default=5.0, help="frames per second (default 5)")
    ap.add_argument("--size", default="640x480", help="ffmpeg output size (default 640x480)")
    ap.add_argument("--ffmpeg", help="path to ffmpeg (else WFS_FFMPEG, PATH, WinGet folder)")
    ap.add_argument("--list-devices", action="store_true",
                    help="print the video device names and exit; opens no camera")


def print_devices(ffmpeg=None):
    try:
        sys.stdout.reconfigure(errors="backslashreplace")
    except AttributeError:
        pass
    names = list_devices(ffmpeg)
    for name in names:
        print(name)
    if not names:
        print("no video devices found: is the camera plugged in and allowed under Windows "
              "Settings > Privacy > Camera?", file=sys.stderr)
    return 0 if names else 1


def open_source(a):
    """Build the Source the parsed args describe. Raises SourceError."""
    if not 0 < a.fps <= 60:
        raise SourceError("--fps must be above 0 and at most 60")
    if a.source == "ffmpeg":
        return FfmpegSource(a.device, a.ffmpeg, a.size, a.fps)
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
