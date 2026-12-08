"""The coprocessor: a TCP line server for the QNX side (docs/prompts.md 7).

One request per line, one reply per line, ASCII, newline-terminated:

  PING                                              ->  PONG <mode> <prompt_versions>
  LABEL <id> <class> <sx> <sy> <sz> <color> <n>     ->  OK <id> <label> <conf> <fragile> <mass_kg|->
        (then n bytes of PNG)                           NONE <id>
  ASK <user> <groups> <n>                           ->  CMDS <k> + k command lines
        (then n bytes: listing, blank line,             CANNOT <reason>
         "Request: <sentence>")
  anything else                                     ->  ERR <reason>   (the connection stays open)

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
import socketserver
import sys
from pathlib import Path

from prompts import PROMPT_VERSIONS
from replay import ROOT, Cache, CacheError
import hosted

MAX_LINE = 1024              # bytes in a request line, newline included
MAX_PAYLOAD = 1 << 20        # bytes after a LABEL or ASK line
IDLE_S = 120                 # a silent connection is closed
SHAPES = {"box", "cylinder", "sphere", "other"}
INT_RE = re.compile(r"^[0-9]{1,9}\Z")
COLOR_RE = re.compile(r"^[A-Za-z0-9_,#.-]{1,24}\Z")
USER_RE = re.compile(r"^[a-z][a-z0-9_-]{0,31}\Z")
GROUPS_RE = re.compile(r"^[a-z][a-z0-9_-]{0,31}(,[a-z][a-z0-9_-]{0,31}){0,15}\Z")


def versions_token():
    return ",".join(f"{k}={v}" for k, v in sorted(PROMPT_VERSIONS.items()))


def _num(s):
    try:
        v = float(s)
    except ValueError:
        return None
    return v if v == v and abs(v) != float("inf") and v >= 0 else None


def parse_label(parts):
    """('LABEL', id, class, sx, sy, sz, color, n) -> (id, class, color, n) or None."""
    if len(parts) != 8 or not INT_RE.match(parts[1]) or parts[2] not in SHAPES:
        return None
    if any(_num(p) is None for p in parts[3:6]) or not COLOR_RE.match(parts[6]):
        return None
    if not INT_RE.match(parts[7]):
        return None
    return parts[1], parts[2], parts[6].lower(), int(parts[7])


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


def label_reply(cache, ident, shape, color, png, extra=None):
    """extra: keyword arguments only a hosted source takes (the measured sizes)."""
    e = cache.label(png, shape, color, **(extra or {}))
    if e is None:
        return f"NONE {ident}"
    mass = "-" if e["mass_kg"] is None else f"{e['mass_kg']:.3f}"
    return f"OK {ident} {e['label']} {e['conf']:.2f} {1 if e['fragile'] else 0} {mass}"


def ask_reply(cache, sentence, extra=None):
    e = cache.ask(sentence, **(extra or {}))
    if e is None:
        return "CANNOT no cached answer for this request"
    if "cannot" in e:
        return f"CANNOT {e['cannot']}"
    return "\n".join([f"CMDS {len(e['cmds'])}"] + e["cmds"])


class Handler(socketserver.StreamRequestHandler):
    def send(self, text):
        self.wfile.write((text + "\n").encode("ascii"))

    def payload(self, n):
        """n bytes after a header, or None if the peer went away or n is too large."""
        if n > MAX_PAYLOAD:
            self.send("ERR payload too large")
            return None
        data = self.rfile.read(n)
        return data if len(data) == n else None

    def handle(self):
        self.request.settimeout(IDLE_S)
        try:
            while self.one_request():
                pass
        except OSError:
            pass   # reset or timeout: just drop this connection

    def one_request(self):
        """Serves one request. Returns False when the connection should close."""
        raw = self.rfile.readline(MAX_LINE + 1)
        if not raw:
            return False
        if len(raw) > MAX_LINE:
            self.send("ERR line too long")
            return False   # the rest of the line is still in the stream: cannot resync
        try:
            parts = raw.decode("ascii").split()
        except UnicodeDecodeError:
            parts = None
        cache = self.server.answers
        verb = parts[0] if parts else None
        if verb == "LABEL":
            return self.do_label(cache, parts)
        if verb == "ASK":
            return self.do_ask(cache, parts)
        if verb == "PING" and len(parts) == 1:
            self.send(f"PONG {self.server.mode} {versions_token()}")
        elif verb is None or verb == "PING":
            self.send("ERR malformed request")
        else:
            self.send("ERR unknown request")
        return True

    def do_label(self, cache, parts):
        req = parse_label(parts)
        if req is None:
            self.send("ERR malformed request")
            return True
        ident, shape, color, n = req
        png = self.payload(n)
        if png is None:
            return False
        extra = {"sizes": parts[3:6]} if self.server.live else None
        self.send(label_reply(cache, ident, shape, color, png, extra))
        return True

    def do_ask(self, cache, parts):
        n = parse_ask(parts)
        if n is None:
            self.send("ERR malformed request")
            return True
        body = self.payload(n)
        if body is None:
            return False
        extra = ({"user": parts[1], "groups": parts[2], "listing": listing_of(body)}
                 if self.server.live else None)
        self.send(ask_reply(cache, sentence_of(body), extra))
        return True


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True

    def __init__(self, addr, cache, mode, answers=None):
        """answers: what the reply builders ask. The replay cache itself, or in hosted mode a
        hosted.HostedAnswers that falls back to that cache."""
        super().__init__(addr, Handler)
        self.cache = cache
        self.answers = answers or cache
        self.live = answers is not None
        self.mode = mode


def default_cache_dir():
    d = Path(os.environ.get("WFS_CACHE_DIR", "data/cache"))
    return d if d.is_absolute() else ROOT / d


def is_loopback(host):
    if host == "localhost":
        return True
    try:
        return ipaddress.ip_address(host).is_loopback
    except ValueError:
        return False


def hosted_answers(cache):
    """(HostedAnswers, 0), or (None, exit code) after printing why hosted mode cannot start."""
    try:
        cfg = hosted.Config.from_env()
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
    ap.add_argument("--port", type=int, default=None)
    ap.add_argument("--cache-dir", type=Path, default=None)
    args = ap.parse_args(argv)

    if args.mode == "local":
        print("NOT AVAILABLE tonight: local needs a model or a key")
        return 2
    if not is_loopback(args.host):
        print(f"refused: {args.host} is not a loopback address (loopback only)")
        return 2
    if args.mode == "hosted":
        hosted.load_dotenv(ROOT / ".env")   # only here: replay stays independent of a .env file
    port = args.port
    if port is None:
        port = int(os.environ.get("WFS_COPROC_PORT", "47004"))
    try:
        cache = Cache(args.cache_dir or default_cache_dir())
    except (CacheError, OSError) as e:
        print(f"cache error: {e}")
        return 1
    answers = None
    if args.mode == "hosted":
        answers, code = hosted_answers(cache)
        if answers is None:
            return code
    with Server((args.host, port), cache, args.mode, answers) as srv:
        host, port = srv.server_address[:2]
        print(f"LISTENING {host}:{port} mode={args.mode}", flush=True)
        try:
            srv.serve_forever()
        except KeyboardInterrupt:
            pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
