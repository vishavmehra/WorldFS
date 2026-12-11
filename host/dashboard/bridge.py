#!/usr/bin/env python3
"""WorldFS dashboard bridge: serves the page and a JSON view of /world. Display only.

    python host/dashboard/bridge.py --qnx HOST:PORT [--frames HOST:PORT] [--camera simulated|camera]
    python host/dashboard/bridge.py --world /world [--frames HOST:PORT] [--camera simulated|camera]
    python host/dashboard/bridge.py --offline              # developers only: an offline stream, not live data

--qnx reads the live /world of a QNX guest through wfs-export (qnx/tools/wfs_export.c, forwarded by QEMU
to a loopback port); --world reads a /world directory on this machine. The page says which it is.

Pages: / is the full dashboard; /strip.html is the control-loop timing strip, exactly the bottom
tenth of the 1920x1080 recording (walkthrough.md section 2).

Standard library only. Listens on 127.0.0.1 and nowhere else; there is no option to change that.
It only reads: no route writes to the tree, talks to the arm driver, or sends to the plant.
"""
import argparse
import json
import math
import os
import re
import socket
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import dash_offline                                              # noqa: E402
from dash_parse import PROCS, clean, parse_events, parse_status, parse_timing, parse_where  # noqa: E402
from dash_qnx import QnxSource, label_of                      # noqa: E402
from dash_sources import FrameLink, WorldSource               # noqa: E402

HOLD_S = 4.0                    # ui-design 4.4: how long the refusal banner stays up
DEFAULT_STALE_S = 2.0
WALK_EVERY_S = 0.5              # the tree is walked at most this often, whoever asks and however many ask (SEC-50)
FRAME_MAX_AGE_S = 5.0           # a frame older than this is not shown as the live view (SEC-56)
MAX_CONNS = 32                  # SEC-49: requests served at once; one more is closed without a thread
REQUEST_S = 10                  # SEC-49: the whole of one request and its answer; a drip of bytes ends here
MOVING = re.compile(r"^moving \S+ -> \S+$")        # the arm line while a job runs
CONFIG_H = os.path.join(HERE, "..", "..", "qnx", "common", "config.h")
PAGE = {"/": ("index.html", "text/html; charset=utf-8"),
        "/index.html": ("index.html", "text/html; charset=utf-8"),
        "/strip.html": ("strip.html", "text/html; charset=utf-8"),     # bottom tenth of the video
        "/common.js": ("common.js", "text/javascript; charset=utf-8"),
        "/app.js": ("app.js", "text/javascript; charset=utf-8"),
        "/style.css": ("style.css", "text/css; charset=utf-8")}
# The two fonts the page vendors (SIL OFL 1.1, licences beside them). A fixed list, never a path
# taken from the request.
for _f in ("archivo-var", "jetbrains-mono-400", "jetbrains-mono-500", "jetbrains-mono-700"):
    PAGE["/fonts/%s.woff2" % _f] = ("fonts/%s.woff2" % _f, "font/woff2")
HOST = re.compile(r"(127\.0\.0\.1|localhost|\[::1\])(:\d{1,5})?")     # the whole header, nothing after it (SEC-48)
CSP = ("default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; font-src 'self'; "
       "connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'")


def stale_limit_s():
    """The referee's own limit, so the page and the refusals agree. Falls back to 2.0 s."""
    try:
        with open(CONFIG_H, encoding="utf-8") as f:
            m = re.search(r"#define\s+WFS_STALE_LIMIT_NS\s+(\d+)", f.read())
        return int(m.group(1)) / 1e9 if m else DEFAULT_STALE_S
    except OSError:
        return DEFAULT_STALE_S


class RefusalBanner:
    """Notices a refusal and holds its sentence for HOLD_S seconds.

    A refusal shows as a changed 'last' line with result refused/failed, a changed 'why' file,
    or a new REFUSED event. The first poll only records the starting point, so a refusal that
    happened before the bridge started does not flash up. `why` is per caller (FS-83): the
    bridge only sees its own, so the 'last' line is the fallback text.
    VERIFY with QNX: whether the bridge's uid is allowed to read the warehouse user's refusal."""

    def __init__(self, hold_s=HOLD_S):
        self.hold_s, self.primed = hold_s, False
        self.prev_last = self.prev_why = None
        self.seen_events = 0
        self.text, self.t0, self.kind = None, 0.0, "refused"

    def update(self, status, why, events, now):
        last = status["last"]["line"] if status["last"] and \
            status["last"]["result"] in ("refused", "failed") else None
        why = (why or "").strip() or None
        refused_ev = sum(1 for e in events if e["kind"] == "refused")
        if self.primed:
            if why and why != self.prev_why:
                self._show(why, now, "refused")
            elif last and last != self.prev_last:
                self._show(why or status["last"]["text"], now, status["last"]["result"])
            elif refused_ev > self.seen_events:
                self._show(why or events[-1]["line"], now, "refused")
        self.primed = True
        self.prev_last, self.prev_why, self.seen_events = last, why, refused_ev
        if self.text is not None and now - self.t0 < self.hold_s:
            return {"kind": self.kind, "text": self.text, "age_s": round(now - self.t0, 2),
                    "hold_s": self.hold_s}
        self.text = None
        return None

    def _show(self, text, now, kind):
        if self.text is None or now - self.t0 >= self.hold_s:
            self.t0 = now
        self.text, self.kind = clean(text, 200), kind


class Dashboard:
    """Turns whatever the source returns into the one JSON object the page polls."""

    def __init__(self, world=None, offline=False, frames=None, stale_s=None, camera="simulated", qnx=None):
        self.offline = offline
        self.source = QnxSource(qnx) if qnx else WorldSource(world) if world else None
        self.frames = frames
        self.stale_s = stale_s if stale_s is not None else stale_limit_s()
        self.banner = RefusalBanner()
        self.last_ok = None                          # when /world last answered, for "link lost n s ago"
        # What the frames are, said in one of two words. The cloud mirror sends only "simulated" and
        # refuses the rest, so an unknown word fails closed to the real-camera word, never the open one.
        self.camera = "simulated" if camera == "simulated" else "camera"
        self.t0 = time.monotonic()
        # One lock for everything that reads /world or remembers between polls: the tree walk, EventTail,
        # RefusalBanner, the move and peak bookkeeping. Every client goes through it (SEC-50, SEC-55).
        self._lock = threading.Lock()
        self._shared = None                          # (when, state) of the last walk, shared by all clients
        self._prev_max = None                        # the last since-start worst, to see when it rises
        self._move = None                            # (arm line, when it was first seen) for the move now running

    def _t(self, t):
        return time.monotonic() - self.t0 if t is None else t

    def state(self, t=None, long=False, cam=False):
        """Never raises: a source or parser fault becomes 'not connected, here is why'. The page
        keeps polling and the connection stays up (SEC-08). `long` is a preview and only acts on the
        offline stream: one object with a very long name."""
        with self._lock:
            return self._compute(t, long, cam)

    def shared_state(self, t=None, long=False, cam=False):
        """What the HTTP routes call. A real /world is walked at most once per WALK_EVERY_S, and every
        client in that time gets the same answer, so ten tabs cost one walk and not ten (SEC-50). The
        offline stream reads nothing and is a pure function of t, so it is never cached."""
        if self.offline:
            return self.state(t, long, cam)
        with self._lock:
            now = time.monotonic()
            if self._shared is None or now - self._shared[0] >= WALK_EVERY_S:
                self._shared = (now, self._compute(t, long, cam))
            return self._shared[1]

    def _compute(self, t, long, cam=False):
        t = self._t(t)
        try:
            out = self._state(t, bool(long and self.offline), bool(cam and self.offline))
        except Exception as e:                       # noqa: BLE001 - the whole point is to not die
            out = self._blank(t, False)
            out["note"] = "parse error: " + type(e).__name__
        return out

    def _source_info(self, connected):
        """What this data is, in words the page prints as they are (kind: recorded, qnx, directory, none).
        The page never decides this from the data: only the bridge knows where the data came from."""
        src = self.source
        info = {"kind": "none", "label": "QNX side not connected", "detail": "no /world to read",
                "system": None, "peer": None, "problem": None}
        if self.offline:
            info.update(kind="recorded", label="Recorded sequence (not live)", detail="")
        elif isinstance(src, QnxSource):
            sysd = src.system if connected else {}
            info.update(kind="qnx", peer="%s:%d" % src.addr, problem=src.problem,
                        label=label_of(sysd) if connected else "QNX guest at %s:%d: not connected" % src.addr,
                        detail="read through wfs-export" if connected else "no snapshot from the guest",
                        system=sysd.get("line"))
        elif src is not None:
            info.update(kind="directory", label="a /world directory on this machine",
                        detail="not a QNX guest" if connected else "nothing readable there")
        return {k: clean(v, 160) if isinstance(v, str) else v for k, v in info.items()}

    def _blank(self, t, connected, cam=False):
        clock = dash_offline.clock(t % dash_offline.PERIOD) if self.offline else time.strftime("%H:%M:%S")
        return {"offline": self.offline, "source": self._source_info(connected), "status_text": [],
                "connected": connected, "clock": clock,
                "mode": None, "stop": None, "scene_age_s": None, "stale": False,
                "stale_limit_s": self.stale_s, "scene_objects": None, "arm": None, "loop": None,
                "queue": None, "tree": [], "last_event": None, "event": None, "banner": None,
                "log": [], "note": None, "timing": None, "why": "", "lost_s": None,
                "measured": None, "move_s": None,
                "processes": [{"name": n, "state": "unknown"} for n in PROCS],
                "frame": self._frame_info(t, connected, cam)}

    def _lost(self, t):
        """Seconds since /world last answered; None if it never has."""
        if self.offline:
            return dash_offline.lost_s(t)
        return None if self.last_ok is None else round(time.monotonic() - self.last_ok, 1)

    def _state(self, t, long=False, cam=False):
        raw = (dash_offline.scenario(t, long, up=t, cam=cam) if self.offline
               else (self.source.read() if self.source else None))
        out = self._blank(t, raw is not None, cam)
        if raw is None:
            out["lost_s"] = self._lost(t)
            return out
        self.last_ok = time.monotonic()
        st = parse_status(raw["status"])
        out["status_text"] = [clean(ln, 120) for ln in raw["status"].split("\n") if ln.strip()][:8]
        events = parse_events(raw.get("events") or [])
        timing = parse_timing(raw.get("timing"))
        loop = st["loop"] or {}
        worst = None
        if timing:
            worst = timing.get("max_us", timing.get("late_max_us", loop.get("worst_us")))
            loop = {"hz": loop.get("hz"), "worst_us": worst,
                    "overruns": timing.get("overruns", loop.get("overruns"))}
        # The sentence for the last refusal stays for as long as that refusal is the last command
        # (the banner holds it for four seconds, this holds it until something else happens).
        last = st["last"]
        why = clean((raw.get("why") or "").strip(), 200) \
            if last and last["result"] in ("refused", "failed") else ""
        log = [{"time": e["time"][:8], "kind": e["kind"],
                "text": clean((e["subject"] + " " + e["detail"]).strip(), 120)}
               for e in events[-8:]]
        if why:
            for e in reversed(log):
                if e["kind"] == "refused":
                    e["why"] = why
                    break
        age = st["scene_age_s"]
        out.update(
            clock=raw.get("clock", out["clock"]), mode=st["mode"], stop=st["stop"],
            scene_age_s=age, stale=age is not None and age > self.stale_s,
            scene_objects=st["scene_objects"], arm=st["arm"], loop=loop or None,
            queue=st["queue"], tree=raw["tree"] or [],
            last_event=st["last"]["line"] if st["last"] else None,
            event=events[-1]["line"] if events else None,
            log=log, why=why,
            timing=self._timing(timing, worst),
            measured=None if self.offline else parse_where(raw.get("timing")),   # the file says; no flag does
            move_s=self._move_s(t, st["arm"]),
            processes=[{"name": n, "state": st["procs"].get(n, "unknown")} for n in PROCS])
        # The script knows when its refusal happens; a real tree has to be watched for one.
        out["banner"] = raw.get("banner") if self.offline else self.banner.update(
            st, raw.get("why"), events, time.monotonic())
        return out

    def _timing(self, timing, worst):
        """The since-start figures, plus the worst of the newest poll window. Everything /world reports is
        since start; the window figure is the file's own `window_max_us` if it has one, else it is only
        known when the since-start worst has just risen (that new peak happened in this window)."""
        if not timing:
            return None
        out = {}
        for name, keys in (("p99_us", ("p99_us", "late_p99_us")), ("p999_us", ("p999_us", "late_p999_us")),
                           ("median_us", ("median_us", "late_med_us")), ("samples", ("samples",))):
            for k in keys:
                if k in timing:
                    out[name] = timing[k]
                    break
        win = timing.get("window_max_us")
        if win is None and worst is not None and self._prev_max is not None and worst > self._prev_max:
            win = worst
        if worst is not None:
            self._prev_max = worst
        out["window_us"] = win
        return out

    def _move_s(self, t, arm):
        """How long the move now running has been running, or None. The script knows when its move began;
        a real arm line has to be watched for the first poll that shows it."""
        if self.offline:
            return dash_offline.move_s(t)
        if not MOVING.match(arm or ""):
            self._move = None
            return None
        if self._move is None or self._move[0] != arm:
            self._move = (arm, time.monotonic())
        return round(time.monotonic() - self._move[1], 1)

    def _frame_info(self, t, connected, cam=False):
        if self.offline:                    # a stream only when asked for (?cam=1) and rendered frames are installed
            live = connected and cam and dash_offline.has_stream()
            return {"available": live, "age_s": dash_offline.frame_age_s(t) if live else None, "source": "simulated"}
        jpeg, age = self.frames.latest() if self.frames else (None, None)
        return {"available": jpeg is not None and age <= FRAME_MAX_AGE_S,
                "age_s": None if age is None else round(age, 2), "source": self.camera}

    def frame(self, t=None):
        if self.offline:
            return dash_offline.frame_bytes(self._t(t))
        jpeg, age = self.frames.latest() if self.frames else (None, None)
        return jpeg if jpeg is not None and age <= FRAME_MAX_AGE_S else None     # an old frame is not the view now


class Handler(BaseHTTPRequestHandler):
    server_version = "wfs-dashboard"
    sys_version = ""
    timeout = 10                # per read; a byte every few seconds restarts it, so REQUEST_S is the real limit

    def setup(self):
        """SEC-49: one connection is one request (HTTP/1.0), and it has REQUEST_S in all. A watchdog
        shuts the socket when that runs out, which ends a read the per-read timeout would keep alive."""
        super().setup()
        self._watchdog = threading.Timer(REQUEST_S, self._expire)
        self._watchdog.daemon = True
        self._watchdog.start()

    def finish(self):
        self._watchdog.cancel()
        super().finish()

    def _expire(self):
        try:
            self.connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass                                          # it had already finished

    def log_message(self, fmt, *args):
        pass

    def _send(self, code, body, ctype, head=False):
        if isinstance(body, str):
            body = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")   # no other site may embed it
        self.send_header("Content-Security-Policy", CSP)
        self.end_headers()
        if not head:
            self.wfile.write(body)

    def send_error(self, code, message=None, explain=None):
        """The stock handler answers a malformed or unsupported request with its own HTML page, which has
        none of the headers above. Every answer goes through _send, errors included (SEC-54)."""
        self.close_connection = True
        try:
            self._send(code, "error\n", "text/plain; charset=utf-8", getattr(self, "command", None) == "HEAD")
        except OSError:
            pass

    def _route(self, head):
        if not HOST.fullmatch(self.headers.get("Host", "")):             # DNS-rebinding guard
            return self._send(403, "forbidden\n", "text/plain; charset=utf-8", head)
        url = urlsplit(self.path)
        dash = self.server.dashboard
        qs = parse_qs(url.query)
        try:
            t = float(qs["t"][0]) if dash.offline else None
            if t is not None and not math.isfinite(t):      # ?t=nan and ?t=inf mean "no ?t"
                t = None
        except (KeyError, ValueError):
            t = None
        if url.path in PAGE:
            name, ctype = PAGE[url.path]
            try:
                with open(os.path.join(HERE, name), "rb") as f:
                    return self._send(200, f.read(), ctype, head)
            except OSError:
                return self._send(404, "missing\n", "text/plain; charset=utf-8", head)
        if url.path == "/favicon.ico":                  # no icon, and no 404 in the console
            return self._send(204, b"", "image/x-icon", head)
        if url.path == "/api/state":
            if head:                                    # HEAD must not cost a walk of /world (SEC-50)
                return self._send(200, b"", "application/json", True)
            body = json.dumps(dash.shared_state(t, qs.get("long", [""])[0] == "1", qs.get("cam", [""])[0] == "1"),
                              separators=(",", ":"))
            return self._send(200, body, "application/json", head)
        if url.path == "/api/frame.jpg":
            jpeg = dash.frame(t)
            if jpeg is None:
                return self._send(404, "no frame\n", "text/plain; charset=utf-8", head)
            return self._send(200, jpeg, "image/jpeg", head)
        self._send(404, "not found\n", "text/plain; charset=utf-8", head)

    def _guarded(self, head):
        try:
            self._route(head)
        except (BrokenPipeError, ConnectionError, TimeoutError):
            pass                                      # the browser went away; nothing to answer
        except Exception:                             # noqa: BLE001 - one bad request, not a crash
            try:
                self._send(500, "error\n", "text/plain; charset=utf-8", head)
            except OSError:
                pass

    def do_GET(self):
        self._guarded(False)

    def do_HEAD(self):
        self._guarded(True)

    def _no(self):
        self._send(405, "read only\n", "text/plain; charset=utf-8")

    do_POST = do_PUT = do_DELETE = do_PATCH = do_OPTIONS = _no


class Server(ThreadingHTTPServer):
    """On Windows SO_REUSEADDR lets a second process bind a port that is already in use, so a
    look-alike could take over 8765. Windows gets an exclusive bind instead (SEC-10); elsewhere
    the default (reuse a port in TIME_WAIT only) is the safe one."""
    allow_reuse_address = os.name != "nt"
    request_queue_size = 16

    def __init__(self, *args, **kw):
        self.slots = threading.BoundedSemaphore(MAX_CONNS)
        super().__init__(*args, **kw)

    def server_bind(self):
        if os.name == "nt":
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()

    def process_request(self, request, client_address):
        """SEC-49: a connection past MAX_CONNS is closed at once, with no thread of its own."""
        if not self.slots.acquire(blocking=False):
            self.shutdown_request(request)
            return
        super().process_request(request, client_address)

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self.slots.release()

    def handle_error(self, request, client_address):
        """A peer that left, or was cut off by the watchdog, is not worth a traceback."""
        if not isinstance(sys.exc_info()[1], (ConnectionError, TimeoutError)):
            super().handle_error(request, client_address)


def make_server(world=None, offline=False, frames=None, port=0, stale_s=None, camera="simulated", qnx=None):
    srv = Server(("127.0.0.1", port), Handler)
    srv.daemon_threads = True
    srv.dashboard = Dashboard(world, offline, frames, stale_s, camera, qnx)
    return srv


def main(argv=None):
    ap = argparse.ArgumentParser(description="WorldFS dashboard bridge (read-only, loopback only)")
    src = ap.add_mutually_exclusive_group()
    src.add_argument("--world", metavar="DIR", help="the /world tree (reads DIR/.wfs/*)")
    src.add_argument("--qnx", metavar="HOST:PORT",
                     help="the live /world of a QNX guest, through wfs-export (QEMU forwards its port to this one)")
    src.add_argument("--offline", action="store_true",
                     help="developers only: play a recorded sequence instead of reading /world; the page says it is not live")
    ap.add_argument("--frames", metavar="HOST:PORT", help="plant frame link, for the camera image")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--stale-s", type=float, help="scene age shown as stale (default: config.h)")
    ap.add_argument("--camera", choices=("simulated", "camera"), default=None,
                    help="what the frames are: the plant's render, or a real camera (served as source "
                         "\"camera\"; the cloud mirror will not send those). Required with --frames")
    a = ap.parse_args(argv)
    if a.frames and a.camera is None:       # the label decides what the cloud mirror will publish (SEC-52)
        ap.error("--frames needs --camera simulated or --camera camera: say what the frames are")
    link = None
    if a.frames:
        host, _, port = a.frames.rpartition(":")
        link = FrameLink(host or "127.0.0.1", int(port))
        link.start()
    qnx = None
    if a.qnx:
        host, _, port = a.qnx.rpartition(":")
        if not host or not port.isdigit() or not 0 < int(port) < 65536:
            ap.error("--qnx needs HOST:PORT, for example 127.0.0.1:18766")
        qnx = (host, int(port))
    if not (a.world or a.offline or qnx):
        print("no --qnx, no --world and no --offline: the page will say the QNX side is not connected",
              file=sys.stderr)
    srv = make_server(a.world, a.offline, link, a.port, a.stale_s, a.camera or "simulated", qnx=qnx)
    print("dashboard on http://127.0.0.1:%d/%s"
          % (srv.server_port, "  (offline stream, not live)" if a.offline else ""))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
