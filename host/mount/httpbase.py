"""What the WebDAV mount and the REST service share: the server, and the gate every request passes.

Standard library only. The security choices, in one place:

  * Loopback by default. A listener on any other address needs a token (BridgeServer refuses to be
    built without one), because a bridge can move objects in the physical world.
  * Loopback with no token: the Host header must name a loopback address (a page in the user's browser
    cannot reach the bridge through a DNS name that was re-pointed at 127.0.0.1), and a request that
    carries an Origin header is refused (that is a browser's cross-site request; no file manager or
    script sends one).
  * With a token: HTTP Basic (any user name, the token as the password: what a file manager can send)
    or Bearer. Compared in constant time. The token comes from a file, never from the command line.
  * Every answer is plain text or the bridge's own JSON/XML with nosniff and no-store; the stock HTML
    error page is never sent. Every wait is bounded: a socket timeout, a header and a body cap.
  * On Windows the listener takes the port exclusively, so a look-alike cannot share it.
"""
import base64
import binascii
import hmac
import ipaddress
import os
import re
import socket
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

LOOPBACK_HOST = re.compile(r"(127\.0\.0\.1|localhost|\[::1\])(:\d{1,5})?")
BODY_MAX = 65536            # bytes of request body read (and thrown away, or parsed as JSON)
URL_MAX = 1024              # characters of a request target
SOCKET_TIMEOUT_S = 10


def is_loopback(host):
    if host == "localhost":
        return True
    try:
        return ipaddress.ip_address(host).is_loopback
    except ValueError:
        return False


def read_token(path):
    """The token from a file: its first line, at least 16 characters. Never printed."""
    with open(path, "rb") as f:
        tok = f.readline().strip()
    if len(tok) < 16:
        raise ValueError("the token file must hold a line of at least 16 characters")
    return tok


class BridgeServer(ThreadingHTTPServer):
    allow_reuse_address = os.name != "nt"
    request_queue_size = 16
    daemon_threads = True

    def __init__(self, addr, handler, world, token=None, read_only=False):
        host = addr[0]
        if token is None and not is_loopback(host):
            raise ValueError("a listener outside the loopback address needs a token")
        self.world, self.token, self.read_only = world, token, read_only
        self.v6 = ":" in host
        if self.v6:
            self.address_family = socket.AF_INET6
        super().__init__(addr, handler)

    def server_bind(self):
        if os.name == "nt":
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()


class BridgeHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "wfs-bridge"
    sys_version = ""
    timeout = SOCKET_TIMEOUT_S

    def log_message(self, fmt, *args):
        pass

    # -- answers ----------------------------------------------------------------------------
    def send_bytes(self, code, body=b"", ctype="text/plain; charset=utf-8", headers=(), head=False):
        if isinstance(body, str):
            body = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        if self.close_connection:                    # say so, or the client reuses a dead connection
            self.send_header("Connection", "close")
        for k, v in headers:
            self.send_header(k, v)
        self.end_headers()
        if not head and self.command != "HEAD":
            self.wfile.write(body)

    def send_error(self, code, message=None, explain=None):
        """The stock handler answers a malformed request with an HTML page of its own."""
        self.close_connection = True
        try:
            self.send_bytes(code, "error\n")
        except OSError:
            pass

    # -- the gate ---------------------------------------------------------------------------
    def authorised(self):
        tok = self.server.token
        if tok is None:
            return True
        h = self.headers.get("Authorization", "")
        scheme, _, cred = h.partition(" ")
        cred = cred.strip()
        if scheme.lower() == "bearer":
            given = cred.encode("ascii", "ignore")
        elif scheme.lower() == "basic":
            try:
                given = base64.b64decode(cred, validate=True).partition(b":")[2]
            except (binascii.Error, ValueError):
                return False
        else:
            return False
        return hmac.compare_digest(given, tok)

    def admit(self):
        """True when the request may be served. Otherwise the refusal has been sent."""
        if len(self.path) > URL_MAX:
            self.close_connection = True
            self.send_bytes(414, "request target too long\n")
            return False
        # Python 3.12 rewrites a leading // in self.path to /; read the line as sent, so the answer
        # does not depend on the interpreter. "//etc/passwd" is a try at an absolute path.
        if self.requestline.split(" ")[1:2] and self.requestline.split(" ")[1].startswith("//"):
            self.send_bytes(400, "EINVAL: not a name in the tree\n")
            return False
        if self.server.token is None:
            if not LOOPBACK_HOST.fullmatch(self.headers.get("Host", "")):
                self.send_bytes(403, "forbidden\n")
                return False
            if "Origin" in self.headers:
                self.send_bytes(403, "forbidden\n")
                return False
        if not self.authorised():
            self.send_bytes(401, "authorisation needed\n",
                            headers=[("WWW-Authenticate", 'Basic realm="WorldFS"')])
            return False
        return True

    def body(self):
        """The request body, at most BODY_MAX bytes; None (and a 413 sent) when it is larger or the
        length is not a number. Read in full, so a keep-alive connection stays in step."""
        raw = self.headers.get("Content-Length", "0")
        if not raw.isdigit() or self.headers.get("Transfer-Encoding"):
            self.close_connection = True
            self.send_bytes(400, "bad length\n")
            return None
        n = int(raw)
        if n > BODY_MAX:
            self.close_connection = True
            self.send_bytes(413, "request body too large\n")
            return None
        return self.rfile.read(n) if n else b""

    def guarded(self, fn):
        """Run one request handler behind the gate. One bad request is one answer, never a crash."""
        try:
            if self.admit():
                fn()
        except (BrokenPipeError, ConnectionError, TimeoutError, socket.timeout):
            self.close_connection = True
        except Exception:                           # noqa: BLE001 - the whole point is to not die
            self.close_connection = True
            try:
                self.send_bytes(500, "error\n")
            except OSError:
                pass
