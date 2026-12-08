#!/usr/bin/env python3
"""WorldFS dashboard bridge: serves the page and a JSON view of /world. Display only.

    python host/dashboard/bridge.py --world /world [--frames HOST:PORT]
    python host/dashboard/bridge.py --fake              # scripted demo stream, no QNX needed

Pages: / is the full dashboard; /strip.html is the control-loop timing strip, exactly the bottom
tenth of the 1920x1080 recording (demo.md section 2).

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
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import dash_fake                                              # noqa: E402
from dash_parse import PROCS, clean, parse_events, parse_status, parse_timing  # noqa: E402
from dash_sources import FrameLink, WorldSource               # noqa: E402

HOLD_S = 4.0                    # ui-design 4.4: how long the refusal banner stays up
DEFAULT_STALE_S = 2.0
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
HOSTS = ("127.0.0.1", "localhost", "[::1]")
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
    VERIFY with QNX: whether the bridge's uid is allowed to read the demo user's refusal."""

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

    def __init__(self, world=None, fake=False, frames=None, stale_s=None, measured="QEMU",
                 camera="simulated"):
        self.fake = fake
        self.source = WorldSource(world) if world else None
        self.frames = frames
        self.stale_s = stale_s if stale_s is not None else stale_limit_s()
        self.banner = RefusalBanner()
        self.measured = measured if measured in ("QEMU", "host") else "QEMU"
        self.camera = camera if camera in ("simulated", "desk") else "simulated"
        self.t0 = time.monotonic()

    def _t(self, t):
        return time.monotonic() - self.t0 if t is None else t

    def state(self, t=None):
        """Never raises: a source or parser fault becomes 'not connected, here is why'. The page
        keeps polling and the connection stays up (SEC-08)."""
        t = self._t(t)
        try:
            return self._state(t)
        except Exception as e:                       # noqa: BLE001 - the whole point is to not die
            out = self._blank(t, False)
            out["note"] = "parse error: " + type(e).__name__
            return out

    def _blank(self, t, connected):
        clock = dash_fake.clock(t % dash_fake.PERIOD) if self.fake else time.strftime("%H:%M:%S")
        return {"fake": self.fake, "connected": connected, "clock": clock,
                "mode": None, "stop": None, "scene_age_s": None, "stale": False,
                "stale_limit_s": self.stale_s, "scene_objects": None, "arm": None, "loop": None,
                "queue": None, "tree": [], "last_event": None, "event": None, "banner": None,
                "log": [], "note": None,
                "measured": None if self.fake else self.measured,
                "processes": [{"name": n, "state": "unknown"} for n in PROCS],
                "frame": self._frame_info(t, connected)}

    def _state(self, t):
        raw = dash_fake.scenario(t) if self.fake else (self.source.read() if self.source else None)
        out = self._blank(t, raw is not None)
        if raw is None:
            return out
        st = parse_status(raw["status"])
        events = parse_events(raw.get("events") or [])
        timing = parse_timing(raw.get("timing"))
        loop = st["loop"] or {}
        if timing:
            worst = timing.get("max_us", timing.get("late_max_us", loop.get("worst_us")))
            loop = {"hz": loop.get("hz"), "worst_us": worst,
                    "overruns": timing.get("overruns", loop.get("overruns"))}
        age = st["scene_age_s"]
        out.update(
            clock=raw.get("clock", out["clock"]), mode=st["mode"], stop=st["stop"],
            scene_age_s=age, stale=age is not None and age > self.stale_s,
            scene_objects=st["scene_objects"], arm=st["arm"], loop=loop or None,
            queue=st["queue"], tree=raw["tree"] or [],
            last_event=st["last"]["line"] if st["last"] else None,
            event=events[-1]["line"] if events else None,
            log=[{"time": e["time"][:8], "kind": e["kind"],
                  "text": clean((e["subject"] + " " + e["detail"]).strip(), 120)}
                 for e in events[-8:]],
            processes=[{"name": n, "state": st["procs"].get(n, "unknown")} for n in PROCS])
        # The script knows when its refusal happens; a real tree has to be watched for one.
        out["banner"] = raw.get("banner") if self.fake else self.banner.update(
            st, raw.get("why"), events, time.monotonic())
        return out

    def _frame_info(self, t, connected):
        if self.fake:                    # no rendered frames installed = no camera stream
            live = connected and dash_fake.has_stream()
            return {"available": live, "age_s": 0.0 if live else None, "source": "simulated"}
        jpeg, age = self.frames.latest() if self.frames else (None, None)
        return {"available": jpeg is not None, "age_s": None if age is None else round(age, 2),
                "source": self.camera}

    def frame(self, t=None):
        if self.fake:
            return dash_fake.frame_bytes(self._t(t))
        return self.frames.latest()[0] if self.frames else None


class Handler(BaseHTTPRequestHandler):
    server_version = "wfs-dashboard"
    sys_version = ""
    timeout = 10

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

    def _route(self, head):
        host = self.headers.get("Host", "")
        if host.rpartition(":")[0] not in HOSTS and host not in HOSTS:   # DNS-rebinding guard
            return self._send(403, "forbidden\n", "text/plain; charset=utf-8", head)
        url = urlsplit(self.path)
        dash = self.server.dashboard
        try:
            t = float(parse_qs(url.query)["t"][0]) if dash.fake else None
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
            return self._send(200, json.dumps(dash.state(t), separators=(",", ":")),
                              "application/json", head)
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

    def server_bind(self):
        if os.name == "nt":
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()


def make_server(world=None, fake=False, frames=None, port=0, stale_s=None, measured="QEMU",
                camera="simulated"):
    srv = Server(("127.0.0.1", port), Handler)
    srv.daemon_threads = True
    srv.dashboard = Dashboard(world, fake, frames, stale_s, measured, camera)
    return srv


def main(argv=None):
    ap = argparse.ArgumentParser(description="WorldFS dashboard bridge (read-only, loopback only)")
    src = ap.add_mutually_exclusive_group()
    src.add_argument("--world", metavar="DIR", help="the /world tree (reads DIR/.wfs/*)")
    src.add_argument("--fake", action="store_true", help="scripted demo stream, labelled FAKE DATA")
    ap.add_argument("--frames", metavar="HOST:PORT", help="plant frame link, for the camera image")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--stale-s", type=float, help="scene age shown as stale (default: config.h)")
    ap.add_argument("--measured", choices=("QEMU", "host"), default="QEMU",
                    help="where the timing numbers were measured, as the page labels them")
    ap.add_argument("--camera", choices=("simulated", "desk"), default="simulated",
                    help="what the frames are: the plant's render, or a real camera at /world/desk")
    a = ap.parse_args(argv)
    link = None
    if a.frames:
        host, _, port = a.frames.rpartition(":")
        link = FrameLink(host or "127.0.0.1", int(port))
        link.start()
    if not (a.world or a.fake):
        print("no --world and no --fake: the page will say 'no connection'", file=sys.stderr)
    srv = make_server(a.world, a.fake, link, a.port, a.stale_s, a.measured, a.camera)
    print("dashboard on http://127.0.0.1:%d/%s"
          % (srv.server_port, "  (FAKE DATA)" if a.fake else ""))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
