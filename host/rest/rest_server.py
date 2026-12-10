#!/usr/bin/env python3
"""A small REST service over /world, for scripts and tools that speak JSON (P1-26).

    python host/rest/rest_server.py --world /world [--port 8781] [--read-only]
    python host/rest/rest_server.py --scripted          # a scripted tree, no QNX needed
    python host/rest/rest_server.py --world /world --bind 0.0.0.0 --token-file KEYFILE

It reaches the world through the five methods of host/mount/world_backend.World, the same interface
the WebDAV mount uses, so it serves a real /world, a plain directory or a scripted tree alike.

  GET  /v1/                  {"service": "wfs-rest", "api": 1, "read_only": false}
  GET  /v1/world[/<path>]    a place or object: {"path", "kind", "children": [{name, kind, size, mtime}]}
                             a property:        {"path", "kind", "size", "encoding", "text" | "data"}
  GET  /v1/why               {"why": "<the last refusal's sentence>"}
  POST /v1/move              {"from": "shelf/gear", "to": "orders/1042/gear"}  ->  {"moved": {...}}

A refused move is the errno as an HTTP status (world_backend.HTTP_STATUS: EFBIG 413, ENOSPC 507,
EACCES 403, EBUSY 423, ...) and a body {"errno": "EFBIG", "why": "<the sentence>"}; nothing moved.
A move never replaces what is at the destination (EEXIST, 412): matter is not replaced (FS-53).
Paths are written without a leading slash and are checked by split_path before any file is touched.

What it does not do, deliberately: no CORS headers (a page in a browser cannot call it), no
cookies, no PUT, PATCH or DELETE (objects are not created, edited or deleted through the filesystem;
405). POST must be application/json, at most BODY_MAX bytes, with exactly the two keys above.
The listener's security choices are in host/mount/httpbase.py.
"""
import argparse
import base64
import json
import os
import sys
from urllib.parse import unquote

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "mount"))
from httpbase import BridgeHandler, BridgeServer, read_token          # noqa: E402
from world_backend import (DirWorld, WorldError, clean_why, http_status,  # noqa: E402
                           split_path)

API = 1
ALLOW = "GET, POST"
PREFIX = "/v1/world"
JSON = "application/json; charset=utf-8"
S_READONLY = "This service was started read-only. Nothing moves through it."


def world_path(target):
    """/v1/world/shelf/gear/ -> "shelf/gear"; "" for the root. WorldError EINVAL for anything else."""
    rest = unquote(target.split("?", 1)[0].split("#", 1)[0])[len(PREFIX):]
    if rest.endswith("/"):
        rest = rest[:-1]
    if rest and not rest.startswith("/"):
        raise WorldError("EINVAL", "that is not a name in the tree")
    p = rest[1:]
    split_path(p)
    return p


def property_body(path, data):
    """A property as JSON: text when it is UTF-8 text, base64 when it is not (a thumbnail)."""
    try:
        if path.endswith(".jpg"):
            raise ValueError
        return {"encoding": "utf-8", "text": data.decode("utf-8")}
    except ValueError:
        return {"encoding": "base64", "data": base64.b64encode(data).decode("ascii")}


class RestHandler(BridgeHandler):
    server_version = "wfs-rest"

    def reply(self, code, obj, headers=()):
        self.send_bytes(code, json.dumps(obj, separators=(",", ":")) + "\n", JSON, headers)

    def refuse(self, err):
        name = "".join(c for c in err.name if c.isalnum() or c == "_")[:24] or "EIO"
        self.reply(http_status(err.name), {"errno": name, "why": clean_why(err.why)},
                   [("X-WorldFS-Errno", name)])

    def attempt(self, fn):
        try:
            fn()
        except WorldError as e:
            self.refuse(e)

    def route(self):
        return self.path.split("?", 1)[0].split("#", 1)[0].rstrip("/") or "/"

    # -- GET --------------------------------------------------------------------------------
    def do_GET(self):
        self.guarded(lambda: self.attempt(self.get))

    do_HEAD = do_GET

    def get(self):
        r = self.route()
        if r == "/v1":
            return self.reply(200, {"service": "wfs-rest", "api": API,
                                    "read_only": bool(self.server.read_only)})
        if r == "/v1/why":
            return self.reply(200, {"why": clean_why(self.server.world.why())})
        if r == PREFIX or r.startswith(PREFIX + "/"):
            return self.get_world()
        self.reply(404, {"errno": "ENOENT", "why": "no such route"})

    def get_world(self):
        path = world_path(self.path)
        w = self.server.world
        top = w.stat(path)
        if top.is_dir:
            self.reply(200, {"path": path, "kind": top.kind,
                             "children": [e.as_dict() for e in w.listdir(path)]})
        else:
            data = w.read(path)
            self.reply(200, {"path": path, "kind": "property", "size": top.size,
                             **property_body(path, data)})

    # -- POST -------------------------------------------------------------------------------
    def do_POST(self):
        self.guarded(lambda: self.attempt(self.post))

    def post(self):
        if self.route() != "/v1/move":
            self.close_connection = True
            return self.reply(404, {"errno": "ENOENT", "why": "no such route"})
        if self.headers.get("Content-Type", "").split(";")[0].strip().lower() != "application/json":
            self.close_connection = True
            return self.reply(415, {"errno": "EINVAL", "why": "send application/json"})
        raw = self.body()
        if raw is None:
            return
        try:
            req = json.loads(raw.decode("utf-8"))
        except (ValueError, RecursionError):
            return self.reply(400, {"errno": "EINVAL", "why": "the body is not JSON"})
        if (not isinstance(req, dict) or set(req) != {"from", "to"}
                or not all(isinstance(v, str) for v in req.values())):
            return self.reply(400, {"errno": "EINVAL", "why": 'the body is {"from": ..., "to": ...}'})
        if self.server.read_only:
            return self.reply(403, {"errno": "EROFS", "why": S_READONLY},
                              [("X-WorldFS-Errno", "EROFS")])
        src, dst = req["from"], req["to"]
        split_path(src)
        split_path(dst)
        self.server.world.move(src, dst)
        self.reply(200, {"moved": {"from": src, "to": dst}})

    # -- the rest ---------------------------------------------------------------------------
    def not_allowed(self):
        self.guarded(lambda: self.reply(405, {"errno": "EPERM", "why": "method not allowed"},
                                        [("Allow", ALLOW)]))

    do_PUT = do_PATCH = do_DELETE = do_OPTIONS = do_PROPFIND = do_MOVE = do_COPY = not_allowed


def make_server(world, bind="127.0.0.1", port=0, token=None, read_only=False):
    return BridgeServer((bind, port), RestHandler, world, token, read_only)


def main(argv=None):
    ap = argparse.ArgumentParser(description="WorldFS REST service (loopback unless a token is given)")
    src = ap.add_mutually_exclusive_group()
    src.add_argument("--world", metavar="DIR", default="/world", help="the /world tree (default /world)")
    src.add_argument("--scripted", action="store_true", help="serve a scripted tree, no QNX needed")
    ap.add_argument("--bind", default="127.0.0.1", help="listen address (default 127.0.0.1)")
    ap.add_argument("--port", type=int, default=8781)
    ap.add_argument("--token-file", metavar="FILE", help="a file whose first line is the token; "
                    "needed for any address but the loopback")
    ap.add_argument("--read-only", action="store_true", help="refuse every move")
    a = ap.parse_args(argv)
    token = read_token(a.token_file) if a.token_file else None
    cleanup = None
    if a.scripted:
        sys.path.insert(0, os.path.join(HERE, "..", "mount"))
        import scripted
        world, cleanup = scripted.open_scripted()
    else:
        world = DirWorld(a.world)
    try:
        srv = make_server(world, a.bind, a.port, token, a.read_only)
    except ValueError as e:
        print("rest_server:", e, file=sys.stderr)
        return 2
    print("REST on http://%s:%d/v1/%s" % (a.bind, srv.server_port,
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
