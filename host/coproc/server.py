"""The coprocessor: a TCP line server for the QNX side (docs/prompts.md 7).

One request per line, one reply per line, ASCII, newline-terminated:

  PING                                              ->  PONG <mode> <prompt_versions>
  LABEL <id> <class> <sx> <sy> <sz> <color> <n>     ->  OK <id> <label> <conf> <fragile> <mass_kg|->
        (then n bytes of PNG)                           NONE <id>
  ASK <user> <groups> <n>                           ->  CMDS <k> + k command lines
        (then n bytes: listing, blank line,             CANNOT <reason>
         "Request: <sentence>")
  DETECT <id> <w> <h> <n>                           ->  DETS <id> <k> + k DET lines | NONE <id>
        (then n bytes of JPEG; see detect.py)
  anything else                                     ->  ERR <reason>   (the connection stays open,
                                                         but a LABEL, ASK or DETECT line that is
                                                         rejected closes it: SEC-70)

A line is split on single spaces only, and an empty field (two spaces, a leading or trailing space)
makes it malformed, as in the C parser (SEC-73). A tab or a carriage return is part of a field.

Modes: replay answers from data/cache/ (default). hosted asks the hosted models (hosted.py) and
falls back to the replay cache, then to the "unknown" reply, when a call fails; it reads its keys
from the environment (a .env file is loaded for it) and never prints them. local needs a model this
build does not have: it prints a message and exits 2. Binds loopback only.

prompts.md 7 does not define a reply for a bad request. ERR <reason> is this server's choice
(unknown request, malformed request, line too long, payload too large); document it there.
"""
import argparse
import ipaddress
import os
import re
import socket
import socketserver
import sys
import threading
import time
from pathlib import Path

from prompts import PROMPT_VERSIONS
from replay import ROOT, Cache, CacheError, cmds_fit_listing
import detect
import hosted

MAX_LINE = 1024              # bytes in a request line, newline included
MAX_PAYLOAD = 1 << 20        # bytes after a LABEL or ASK line
IDLE_S = 30                  # a connection that sends nothing between requests is closed (SEC-75)
REQUEST_S = 30               # SEC-11: a whole request (line and payload) must arrive in this
WRITE_S = 10                 # a reply the peer will not take in this long drops the connection
MAX_CONNS = 16               # SEC-11: connections served at once; more get "ERR busy"
SHAPES = {"box", "cylinder", "sphere", "other"}
# L44-01: the grammar the C emitter writes (coproc_parse_id, and "%.3f" for a size): a canonical
# decimal, no leading zero, no sign, no exponent, no "_" or edge whitespace that float() and int()
# would take. A request the C side could not have written is malformed here too.
INT_RE = re.compile(r"^(0|[1-9][0-9]{0,8})\Z")
SIZE_RE = re.compile(r"^[0-9]{1,9}(\.[0-9]{1,9})?\Z")
COLOR_RE = re.compile(r"^[A-Za-z0-9_,#.-]{1,24}\Z")
USER_RE = re.compile(r"^[a-z][a-z0-9_-]{0,31}\Z")
GROUPS_RE = re.compile(r"^[a-z][a-z0-9_-]{0,31}(,[a-z][a-z0-9_-]{0,31}){0,15}\Z")


def versions_token():
    return ",".join(f"{k}={v}" for k, v in sorted(PROMPT_VERSIONS.items()))


def _num(s):
    """A size in metres: plain decimal digits (SIZE_RE), never nan, inf, an exponent or a sign."""
    return float(s) if SIZE_RE.match(s) else None


def split_line(raw):
    """SEC-73: a request line as the C parser reads it. The fields between single spaces, after the
    newline; an empty field is kept (as "") so the caller can refuse it. None if not ASCII."""
    try:
        text = raw.decode("ascii")
    except UnicodeDecodeError:
        return None
    return (text[:-1] if text.endswith("\n") else text).split(" ")


def parse_label(parts):
    """('LABEL', id, class, sx, sy, sz, color, n) -> (id, class, color, n) or None."""
    if len(parts) != 8 or not INT_RE.match(parts[1]) or parts[2] not in SHAPES:
        return None
    if any(_num(p) is None for p in parts[3:6]) or not COLOR_RE.match(parts[6]):
        return None
    if not INT_RE.match(parts[7]):
        return None
    return parts[1], parts[2], parts[6].lower(), int(parts[7])


def parse_detect(parts):
    """('DETECT', id, w, h, n) -> (id, w, h, n) or None. w and h are 1..4096, n is at least 1
    (a too-large n is the payload cap's to refuse)."""
    if len(parts) != 5 or not all(INT_RE.match(p) for p in parts[1:]):
        return None
    w, h, n = int(parts[2]), int(parts[3]), int(parts[4])
    if not (1 <= w <= detect.MAX_DIM and 1 <= h <= detect.MAX_DIM and n >= 1):
        return None
    return parts[1], w, h, n


def parse_ask(parts):
    """('ASK', user, groups, n) -> n or None."""
    if (len(parts) != 4 or not USER_RE.match(parts[1]) or not GROUPS_RE.match(parts[2])
            or not INT_RE.match(parts[3])):
        return None
    return int(parts[3])


def sentence_of(payload):
    """The request sentence: the last non-empty line, without a leading 'Request:'."""
    lines = [ln.strip() for ln in payload.decode("ascii", "replace").splitlines() if ln.strip()]
    if not lines:
        return ""
    return re.sub(r"^request:\s*", "", lines[-1], flags=re.I)


def listing_of(payload):
    """The tree listing of an ASK payload: everything above the last non-empty line."""
    lines = payload.decode("ascii", "replace").splitlines()
    while lines and not lines[-1].strip():
        lines.pop()
    return "\n".join(lines[:-1]).strip()


def mass_text(mass, mass_max):
    """The mass field: "-" unless MASS_MIN_KG <= mass <= mass_max, so a rounded "0.000" or a mass
    the C reader would refuse is never sent, whatever the source (SEC-21)."""
    if mass is None or not hosted.MASS_MIN_KG <= mass <= mass_max:
        return "-"
    return f"{mass:.3f}"


def label_reply(cache, ident, shape, color, png, extra=None, mass_max=None):
    """extra: keyword arguments only a hosted source takes (the measured sizes)."""
    e = cache.label(png, shape, color, **(extra or {}))
    if e is None:
        return f"NONE {ident}"
    mass = mass_text(e["mass_kg"], hosted.mass_max_kg() if mass_max is None else mass_max)
    return f"OK {ident} {e['label']} {e['conf']:.2f} {1 if e['fragile'] else 0} {mass}"


NOT_IN_LISTING = "CANNOT the answer names a path that is not in the listing"


def ask_reply(cache, sentence, extra=None, listing=None):
    """The reply to one ASK. SEC-71: whatever the source (cache or model), a command list that
    names a path the request's listing does not show, moves a place, or moves into an object, is
    refused whole. listing None skips that check."""
    e = cache.ask(sentence, **(extra or {}))
    if e is None:
        return "CANNOT no cached answer for this request"
    if "cannot" in e:
        return f"CANNOT {e['cannot']}"
    if listing is not None and not cmds_fit_listing(e["cmds"], listing):
        return NOT_IN_LISTING
    return "\n".join([f"CMDS {len(e['cmds'])}"] + e["cmds"])


class Reader:
    """Reads a socket with an idle limit between requests and ONE deadline for each request. A
    file object restarts its timeout on every byte, so a trickle of bytes could hold a thread for
    ever (SEC-11); here the clock starts at a request's first byte and is not restarted."""

    def __init__(self, sock):
        self.sock, self.buf, self.deadline = sock, bytearray(), None

    def start(self):
        """Begins a request. Bytes already received start its clock now."""
        self.deadline = time.monotonic() + REQUEST_S if self.buf else None

    def _fill(self):
        limit = IDLE_S
        if self.deadline is not None:
            limit = min(limit, self.deadline - time.monotonic())
            if limit <= 0:
                raise TimeoutError("request too slow")
        self.sock.settimeout(limit)
        chunk = self.sock.recv(65536)
        if not chunk:
            return False
        if self.deadline is None:
            self.deadline = time.monotonic() + REQUEST_S
        self.buf += chunk
        return True

    def _take(self, n):
        data = bytes(self.buf[:n])
        del self.buf[:n]
        return data

    def readline(self, limit):
        """At most limit bytes, up to and including a newline; b"" at end of stream."""
        while True:
            i = self.buf.find(b"\n", 0, limit)
            if i >= 0:
                return self._take(i + 1)
            if len(self.buf) >= limit or not self._fill():
                return self._take(limit)

    def read(self, n):
        """Exactly n bytes, or fewer if the peer closed first."""
        while len(self.buf) < n and self._fill():
            pass
        return self._take(n)


class Handler(socketserver.StreamRequestHandler):
    def setup(self):
        super().setup()
        self.rd = Reader(self.request)

    def send(self, text):
        self.request.settimeout(WRITE_S)
        self.wfile.write((text + "\n").encode("ascii"))

    def payload(self, n):
        """n bytes after a header, or None if the peer went away or n is too large."""
        if n > MAX_PAYLOAD:
            self.send("ERR payload too large")
            return None
        data = self.rd.read(n)
        return data if len(data) == n else None

    def handle(self):
        try:
            while self.one_request():
                pass
        except TimeoutError:
            if self.rd.deadline is not None:     # a request had begun: say why it is dropped
                try:
                    self.send("ERR request too slow")
                except OSError:
                    pass
        except OSError:
            pass   # reset: just drop this connection
        except Exception as e:
            # SEC-19: a bug must not look like a dropped connection. The client is told, and the
            # log names the exception type only (its text could hold anything).
            sys.stderr.write(f"coproc: internal error {type(e).__name__}\n")
            try:
                self.send("ERR internal error")
            except OSError:
                pass

    def one_request(self):
        """Serves one request. Returns False when the connection should close."""
        self.rd.start()
        raw = self.rd.readline(MAX_LINE + 1)
        if not raw:
            return False
        if len(raw) > MAX_LINE:
            self.send("ERR line too long")
            return False   # the rest of the line is still in the stream: cannot resync
        parts = split_line(raw)
        cache = self.server.answers
        verb = parts[0] if parts and parts[0] else None
        if verb in ("LABEL", "ASK", "DETECT") and (parts is None or "" in parts):
            return self.reject()
        if verb == "LABEL":
            return self.do_label(cache, parts)
        if verb == "ASK":
            return self.do_ask(cache, parts)
        if verb == "DETECT":
            return self.do_detect(parts)
        if verb == "PING" and len(parts) == 1:
            self.send(f"PONG {self.server.mode} {versions_token()}")
        elif verb is None or verb == "PING":
            self.send("ERR malformed request")     # (an empty line, a bad byte, "PING x")
        else:
            self.send("ERR unknown request")
        return True

    def reject(self):
        """SEC-70: a rejected LABEL, ASK or DETECT header closes the connection. Its payload, if the
        peer sent one, is still in the stream and would be read as requests, so it cannot resync."""
        self.send("ERR malformed request")
        return False

    def do_label(self, cache, parts):
        req = parse_label(parts)
        if req is None:
            return self.reject()
        ident, shape, color, n = req
        png = self.payload(n)
        if png is None:
            return False
        extra = {"sizes": parts[3:6]}     # replay's size keys too (replay.Cache.label)
        self.send(label_reply(cache, ident, shape, color, png, extra, self.server.mass_max))
        return True

    def do_detect(self, parts):
        req = parse_detect(parts)
        if req is None:
            return self.reject()
        ident, w, h, n = req
        jpeg = self.payload(n)
        if jpeg is None:
            return False
        dets = self.server.detects.detect(jpeg, w, h)
        if dets is None:
            self.send(f"NONE {ident}")
        else:
            self.send(detect.format_reply(ident, detect.fit(dets, w, h)))
        return True

    def do_ask(self, cache, parts):
        n = parse_ask(parts)
        if n is None:
            return self.reject()
        body = self.payload(n)
        if body is None:
            return False
        listing = listing_of(body)
        extra = ({"user": parts[1], "groups": parts[2], "listing": listing}
                 if self.server.live else None)
        self.send(ask_reply(cache, sentence_of(body), extra, listing))
        return True


class Server(socketserver.ThreadingTCPServer):
    # SEC-10: on Windows SO_REUSEADDR lets a second process bind a port that is already
    # listening, and take its connections. There it is off and SO_EXCLUSIVEADDRUSE is on. On
    # other systems SO_REUSEADDR only skips TIME_WAIT, which a quick restart needs.
    allow_reuse_address = not hasattr(socket, "SO_EXCLUSIVEADDRUSE")
    daemon_threads = True

    def __init__(self, addr, cache, mode, answers=None, detects=None):
        """answers: what the reply builders ask. The replay cache itself, or in hosted mode a
        hosted.HostedAnswers that falls back to that cache. detects: the DETECT source, a
        detect.DetectCache or a hosted.HostedDetect; none means no frame is ever known."""
        self.detects = detects or detect.DetectCache()
        self.slots = threading.BoundedSemaphore(MAX_CONNS)
        super().__init__(addr, Handler)
        self.cache = cache
        self.answers = answers or cache
        self.live = answers is not None
        self.mode = mode
        self.mass_max = hosted.mass_max_kg()

    def server_bind(self):
        if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()

    def process_request(self, request, client_address):
        """SEC-11: a connection past MAX_CONNS is told so and closed, without a thread."""
        if not self.slots.acquire(blocking=False):
            try:
                request.settimeout(1)
                request.sendall(b"ERR busy\n")
            except OSError:
                pass
            self.shutdown_request(request)
            return
        super().process_request(request, client_address)

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self.slots.release()


def default_cache_dir():
    d = Path(os.environ.get("WFS_CACHE_DIR", "data/cache"))
    return d if d.is_absolute() else ROOT / d


def check_host(host):
    """(address, None), or (None, why not). Loopback IPv4 only: the server is AF_INET, so "::1" is
    refused with a clear message, and "localhost" is 127.0.0.1 and not whatever it resolves to."""
    if host == "localhost":
        return "127.0.0.1", None
    try:
        ip = ipaddress.ip_address(host)
    except ValueError:
        return None, f"refused: {host} is not a loopback address (loopback only)"
    if ip.version != 4:
        return None, f"refused: {host} is IPv6 and this server is IPv4 only: use 127.0.0.1"
    if not ip.is_loopback:
        return None, f"refused: {host} is not a loopback address (loopback only)"
    return host, None


def parse_port(text):
    """SEC-74: whole decimal digits, 0 to 65535. 0 asks the system for a free port, which the
    tests and the LISTENING line rely on; the default is a fixed 47004."""
    if not re.match(r"^[0-9]{1,5}\Z", str(text)) or int(text) > 65535:
        raise ValueError("the port must be a whole number from 0 to 65535")
    return int(text)


def hosted_answers(cache, allow_base=False):
    """(HostedAnswers, 0), or (None, exit code) after printing why hosted mode cannot start."""
    try:
        cfg = hosted.Config.from_env(allow_base=allow_base)
        problems = cfg.problems()
        if all(problems.values()):
            print("NOT AVAILABLE tonight: hosted needs a model or a key")   # nothing is set up
        else:
            classes = hosted.load_classes()
    except hosted.ConfigError as e:
        print(f"config error: {e}")
        return None, 2
    for line in cfg.key_lines():
        sys.stderr.write(f"hosted: {line}\n")
    for provider, why in problems.items():
        if why:
            sys.stderr.write(f"hosted: {provider}: {why}\n")
    if all(problems.values()):
        return None, 2
    return hosted.HostedAnswers(hosted.Hosted(cfg, classes), cache), 0


def main(argv=None):
    ap = argparse.ArgumentParser(description="WorldFS coprocessor (line protocol)")
    ap.add_argument("--mode", choices=("replay", "local", "hosted"),
                    default=os.environ.get("WFS_COPROC_MODE", "replay"))
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", default=None, help="0 to 65535; default WFS_COPROC_PORT or 47004")
    ap.add_argument("--cache-dir", type=Path, default=None)
    ap.add_argument("--allow-base", action="store_true",
                    help="hosted: accept a WFS_*_BASE_URL on a host other than the provider's own")
    ap.add_argument("--detect-dir", type=Path, default=None,
                    help="folder with the detect.json to answer DETECT from (default: --cache-dir),"
                         " for example host/coproc/recordings")
    args = ap.parse_args(argv)

    if args.mode == "local":
        print("NOT AVAILABLE tonight: local needs a model or a key")
        return 2
    host, why = check_host(args.host)
    if why:
        print(why)
        return 2
    if args.mode == "hosted":
        hosted.load_dotenv(ROOT / ".env")   # only here: replay stays independent of a .env file
    try:
        port = parse_port(args.port if args.port is not None
                          else os.environ.get("WFS_COPROC_PORT", "47004"))
    except ValueError as e:
        print(f"config error: {e}")
        return 2
    cache_dir = args.cache_dir or default_cache_dir()
    try:
        cache = Cache(cache_dir)
        detects = detect.DetectCache(args.detect_dir or cache_dir)
    except (CacheError, OSError) as e:
        print(f"cache error: {e}")
        return 1
    answers = None
    if args.mode == "hosted":
        answers, code = hosted_answers(cache, args.allow_base)
        if answers is None:
            return code
        detects = hosted.HostedDetect(answers.hosted, detects)
    try:
        srv = Server((host, port), cache, args.mode, answers, detects)
    except (hosted.ConfigError, OSError, ValueError, OverflowError) as e:
        # config.h unreadable, the port taken or refused: say so, no traceback (SEC-74)
        print(f"config error: {e}")
        return 2
    with srv:
        host, port = srv.server_address[:2]
        print(f"LISTENING {host}:{port} mode={args.mode}", flush=True)
        try:
            srv.serve_forever()
        except KeyboardInterrupt:
            pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
