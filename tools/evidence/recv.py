#!/usr/bin/env python3
"""A one-purpose HTTP server for the evidence runs: the QNX guest PUTs its result files to it.

Linux or WSL only is not required, but the guest reaches it as 10.0.2.2 (QEMU user networking
maps that address to the loopback of the machine QEMU runs on), so it listens on 127.0.0.1.

  recv.py --port N --out DIR [--serve DIR]

  PUT /<name>   writes DIR/<name>. <name> is 1 to 80 of [A-Za-z0-9._-] (no slash, no dot-dot).
  GET /<name>   sends SERVE/<name> (the same name rule, plus one optional "guest/" prefix), so a
                script under development can be fetched without rebuilding the image.
  GET /ping     answers "ok", so a script can check the link before it measures.

Bodies are capped at 16 MB. Anything else is refused. Standard library only. It prints one line
per request to stderr so the run has a record of what arrived. Stop it by killing its pid.
"""
import argparse
import os
import re
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

NAME = re.compile(r"^[A-Za-z0-9._-]{1,80}$")
MAX_BODY = 16 * 1024 * 1024


def valid(name, allow_guest_prefix=False):
    if allow_guest_prefix and name.startswith("guest/"):
        name = name[len("guest/"):]
    return bool(NAME.match(name)) and ".." not in name


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    out = None
    serve = None

    def log_message(self, fmt, *args):
        sys.stderr.write("recv: %s %s\n" % (self.address_string(), fmt % args))

    def _reply(self, code, body=b"", ctype="text/plain"):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)

    def do_PUT(self):
        name = self.path.lstrip("/")
        if not valid(name):
            return self._reply(400, b"bad name\n")
        try:
            n = int(self.headers.get("Content-Length", "-1"))
        except ValueError:
            n = -1
        if n < 0 or n > MAX_BODY:
            return self._reply(413, b"bad length\n")
        data = self.rfile.read(n)
        if len(data) != n:
            return self._reply(400, b"short body\n")
        tmp = os.path.join(self.out, "." + name + ".part")
        with open(tmp, "wb") as f:
            f.write(data)
        os.replace(tmp, os.path.join(self.out, name))
        self.log_message("PUT %s %d bytes", name, n)
        self._reply(201, b"stored\n")

    def do_GET(self):
        name = self.path.lstrip("/")
        if name == "ping":
            return self._reply(200, b"ok\n")
        if self.serve is None or not valid(name, allow_guest_prefix=True):
            return self._reply(404, b"not found\n")
        path = os.path.join(self.serve, name)
        if not os.path.isfile(path):
            return self._reply(404, b"not found\n")
        with open(path, "rb") as f:
            self._reply(200, f.read())

    def do_POST(self):
        self._reply(405, b"PUT only\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__.strip().splitlines()[0])
    ap.add_argument("--port", type=int, required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--serve", default=None)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    Handler.out = a.out
    Handler.serve = a.serve
    srv = ThreadingHTTPServer(("127.0.0.1", a.port), Handler)
    sys.stderr.write("recv: listening on 127.0.0.1:%d, writing to %s\n" % (a.port, a.out))
    srv.serve_forever()


if __name__ == "__main__":
    main()
