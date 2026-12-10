#!/usr/bin/env python3
"""Mount /world in any file manager: a WebDAV server over the world interface (P1-16).

    python host/mount/davserver.py --world /world [--port 8780] [--read-only]
    python host/mount/davserver.py --scripted        # a scripted tree, no QNX needed
    python host/mount/davserver.py --world /world --bind 0.0.0.0 --token-file KEYFILE

Why WebDAV: Windows (Map network drive), macOS (Connect to Server) and Linux (GVfs dav://, davfs2)
all mount it with no software installed, and it is plain HTTP, which the standard library serves.
SMB and 9P need a protocol stack; a FUSE or Dokan driver needs a driver on each laptop.

What it serves (WebDAV class 1): OPTIONS, PROPFIND (Depth 0 and 1), GET and HEAD, MOVE. A MOVE is one
rename of the world: the drag in the file manager is the `mv`, and the tree's answer comes back as an
HTTP status with the errno name in X-WorldFS-Errno and the sentence from .wfs/why in the body
(world_backend.HTTP_STATUS has the table: EFBIG 413, ENOSPC 507, EACCES 403, EBUSY 423, ...).
Everything else is refused in the tree's own words (content.md 4.2): PUT and COPY and DELETE are 403
EPERM, the rest 405. The bridge never overwrites: a MOVE onto a name that exists is 412 whatever the
Overwrite header says (matter is not replaced, FS-53).

Mounting, as the operating systems document it. NONE OF THESE WAS RUN here: the tests drive the
server with an HTTP client, not with Explorer, Finder or davfs2.
    Windows   net use Z: http://127.0.0.1:8780/        (WebClient service; Basic over plain http is
                                                         off by default in Windows, so use loopback
                                                         with no token, or put TLS in front)
    macOS     Finder, Go, Connect to Server: http://127.0.0.1:8780/     (expected to mount read-only:
                                                         Finder wants LOCK, which is not served)
    Linux     gio mount dav://127.0.0.1:8780/   or   mount -t davfs http://127.0.0.1:8780/ /mnt/world

Not served, and why: PROPPATCH, LOCK and MKCOL change or pin things the tree owns; a PROPFIND body is
not parsed (every property below is always sent, which a client may ignore). # ponytail: add LOCK
class 2 if a Finder read-write mount is wanted; add a PROPFIND parser if a client needs only the
properties it asks for.

Standard library only. The listener's security choices are in httpbase.py.
"""
import argparse
import os
import sys
import time
from email.utils import formatdate
from urllib.parse import quote, unquote, urlsplit
from xml.sax.saxutils import escape

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from httpbase import BridgeHandler, BridgeServer, read_token          # noqa: E402
from world_backend import (DirWorld, WorldError, clean_why, http_status,  # noqa: E402
                           split_path)

ALLOW = "OPTIONS, PROPFIND, GET, HEAD, MOVE"
LIST_MAX_BYTES = 1 << 20
# content.md 4.2, word for word
S_CREATE = "New objects cannot be created by writing. Objects appear when the camera sees them."
S_COPY = "Objects cannot be copied. There is only one {obj}."
S_DELETE = ("Objects cannot be deleted. To take something out of use, move it to a place set aside "
            "for that.")
S_READONLY = "This mount was started read-only. Nothing moves through it."


def world_path(url_path):
    """/shelf/gear/ -> "shelf/gear". WorldError EINVAL for anything that is not a name in the tree."""
    raw = url_path
    if not raw.startswith("/"):                      # an absolute URI (a Destination header)
        parts = urlsplit(raw)
        if not parts.scheme or not parts.netloc:
            raise WorldError("EINVAL", "a path starts with a slash")
        raw = parts.path
    # Not urlsplit on a path: it would read "//etc/passwd" as a host and a path.
    p = unquote(raw.split("?", 1)[0].split("#", 1)[0])
    if not p.startswith("/"):
        raise WorldError("EINVAL", "a path starts with a slash")
    p = p[1:]
    if p.endswith("/"):
        p = p[:-1]
    split_path(p)
    return p


def href_of(path, is_dir):
    h = "/" + quote(path, safe="/")
    return h + "/" if is_dir and path else h


def iso8601(t):
    return time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(t))


def prop_response(path, e):
    """One <response> of a multistatus: the properties a file manager reads."""
    rtype = "<D:collection/>" if e.is_dir else ""
    lines = [f"<D:response><D:href>{escape(href_of(path, e.is_dir))}</D:href><D:propstat><D:prop>",
             f"<D:displayname>{escape(e.name)}</D:displayname>",
             f"<D:resourcetype>{rtype}</D:resourcetype>",
             f"<D:getlastmodified>{formatdate(e.mtime, usegmt=True)}</D:getlastmodified>",
             f"<D:creationdate>{iso8601(e.ctime)}</D:creationdate>"]
    if not e.is_dir:
        ctype = "image/jpeg" if e.name.endswith(".jpg") else "text/plain"
        lines.append(f"<D:getcontentlength>{int(e.size)}</D:getcontentlength>"
                     f"<D:getcontenttype>{ctype}</D:getcontenttype>")
    lines.append("</D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>")
    return "".join(lines)


def multistatus(rows):
    return ('<?xml version="1.0" encoding="utf-8"?>\n<D:multistatus xmlns:D="DAV:">'
            + "".join(prop_response(p, e) for p, e in rows) + "</D:multistatus>\n")


def join(parent, name):
    return f"{parent}/{name}" if parent else name


class DavHandler(BridgeHandler):
    server_version = "wfs-mount"

    # -- helpers ----------------------------------------------------------------------------
    def refuse(self, err):
        name = "".join(c for c in err.name if c.isalnum() or c == "_")[:24] or "EIO"
        text = name + (": " + clean_why(err.why) if err.why else "") + "\n"
        self.send_bytes(http_status(err.name), text, headers=[("X-WorldFS-Errno", name)])

    def say(self, name, sentence, code=403):
        self.close_connection = True                 # a body may be on the wire that is not read
        self.send_bytes(code, f"{name}: {sentence}\n", headers=[("X-WorldFS-Errno", name)])

    def attempt(self, fn):
        try:
            fn()
        except WorldError as e:
            self.refuse(e)

    # -- methods ----------------------------------------------------------------------------
    def do_OPTIONS(self):
        self.guarded(lambda: self.send_bytes(200, b"", headers=[
            ("DAV", "1"), ("Allow", ALLOW), ("MS-Author-Via", "DAV")]))

    def do_PROPFIND(self):
        self.guarded(lambda: self.attempt(self.propfind))

    def propfind(self):
        if self.body() is None:                      # read and not parsed
            return
        depth = self.headers.get("Depth", "infinity").strip()
        if depth not in ("0", "1"):
            self.send_bytes(403, '<?xml version="1.0" encoding="utf-8"?>\n<D:error xmlns:D="DAV:">'
                            "<D:propfind-finite-depth/></D:error>\n", "application/xml; charset=utf-8")
            return
        path = world_path(self.path)
        w = self.server.world
        top = w.stat(path)
        rows = [(path, top)]
        if depth == "1" and top.is_dir:
            rows += [(join(path, e.name), e) for e in w.listdir(path)]
        self.send_bytes(207, multistatus(rows), "application/xml; charset=utf-8")

    def do_GET(self):
        self.guarded(lambda: self.attempt(self.get))

    do_HEAD = do_GET

    def get(self):
        path = world_path(self.path)
        w = self.server.world
        top = w.stat(path)
        if top.is_dir:                               # a browser pointed at the mount: names, one a line
            names = "".join(e.name + ("/" if e.is_dir else "") + "\n" for e in w.listdir(path))
            self.send_bytes(200, names)
            return
        data = w.read(path)
        ctype = "image/jpeg" if top.name.endswith(".jpg") else "text/plain; charset=utf-8"
        self.send_bytes(200, data, ctype)

    def do_MOVE(self):
        self.guarded(lambda: self.attempt(self.move))

    def move(self):
        if self.body() is None:
            return
        if self.server.read_only:
            return self.say("EROFS", S_READONLY)
        dest = self.headers.get("Destination")
        if not dest:
            return self.send_bytes(400, "EINVAL: a MOVE needs a Destination header\n")
        d = urlsplit(dest)
        if d.netloc and d.netloc != self.headers.get("Host", ""):
            return self.send_bytes(502, "the destination is on another server\n")
        src, dst = world_path(self.path), world_path(d.path)
        self.server.world.move(src, dst)
        self.send_bytes(201, b"", headers=[("Location", href_of(dst, True))])

    def do_PUT(self):
        self.guarded(lambda: self.say("EPERM", S_CREATE))

    def do_DELETE(self):
        self.guarded(lambda: self.say("EPERM", S_DELETE))

    def do_COPY(self):
        def copy():
            try:
                obj = split_path(world_path(self.path))[-1]
            except (WorldError, IndexError):
                obj = "object"
            self.say("EPERM", S_COPY.format(obj=obj))
        self.guarded(copy)

    def not_allowed(self):
        self.guarded(lambda: self.send_bytes(405, "method not allowed\n", headers=[("Allow", ALLOW)]))

    do_MKCOL = do_PROPPATCH = do_LOCK = do_UNLOCK = do_POST = do_PATCH = not_allowed


def make_server(world, bind="127.0.0.1", port=0, token=None, read_only=False):
    return BridgeServer((bind, port), DavHandler, world, token, read_only)


def main(argv=None):
    ap = argparse.ArgumentParser(description="WorldFS WebDAV mount (loopback unless a token is given)")
    src = ap.add_mutually_exclusive_group()
    src.add_argument("--world", metavar="DIR", default="/world", help="the /world tree (default /world)")
    src.add_argument("--scripted", action="store_true", help="serve a scripted tree, no QNX needed")
    ap.add_argument("--bind", default="127.0.0.1", help="listen address (default 127.0.0.1)")
    ap.add_argument("--port", type=int, default=8780)
    ap.add_argument("--token-file", metavar="FILE", help="a file whose first line is the password; "
                    "needed for any address but the loopback")
    ap.add_argument("--read-only", action="store_true", help="refuse every MOVE")
    a = ap.parse_args(argv)
    token = read_token(a.token_file) if a.token_file else None
    cleanup = None
    if a.scripted:
        import scripted
        world, cleanup = scripted.open_scripted()
    else:
        world = DirWorld(a.world)
    try:
        srv = make_server(world, a.bind, a.port, token, a.read_only)
    except ValueError as e:
        print("davserver:", e, file=sys.stderr)
        return 2
    print("WebDAV on http://%s:%d/%s" % (a.bind, srv.server_port,
                                          "  (scripted tree, not WorldFS)" if a.scripted else ""))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        if cleanup:
            cleanup()
    return 0


if __name__ == "__main__":
    sys.exit(main())
