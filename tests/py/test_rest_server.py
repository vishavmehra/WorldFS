"""host/rest/rest_server.py: the REST service (P1-26), driven over a real loopback socket.

The server runs on 127.0.0.1 in a thread over the scripted tree (host/mount/scripted.py), which is
the same backend interface the WebDAV mount uses. Every refusal is tested: traversal, absolute paths,
links out of the tree, a wrong content type, a bad body, a browser's cross-site request.
"""
import base64
import http.client
import json
import os
import subprocess
import sys
import threading
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host" / "mount"))
sys.path.insert(0, str(ROOT / "host" / "rest"))

import rest_server                                            # noqa: E402
import scripted                                               # noqa: E402
import world_backend as wb                                    # noqa: E402

TOKEN = b"correct-horse-battery-staple"
JSON_H = {"Content-Type": "application/json"}


def serve(world, **kw):
    srv = rest_server.make_server(world, **kw)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


class Client:
    def __init__(self, port):
        self.port = port

    def __call__(self, method, path, headers=None, body=None, host=None):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=20)
        try:
            c.putrequest(method, path, skip_host=True, skip_accept_encoding=True)
            c.putheader("Host", host or f"127.0.0.1:{self.port}")
            for k, v in (headers or {}).items():
                c.putheader(k, v)
            if body is not None:
                c.putheader("Content-Length", str(len(body)))
            c.endheaders(body)
            r = c.getresponse()
            return r.status, {k.lower(): v for k, v in r.getheaders()}, r.read()
        finally:
            c.close()

    def get(self, path, **kw):
        s, h, b = self(*("GET", path), **kw)
        return s, h, self.decode(h, b)

    @staticmethod
    def decode(h, b):
        """JSON when the service said JSON; the gate's own plain-text refusals stay text."""
        return json.loads(b) if b and h.get("content-type", "").startswith("application/json") else b

    def move(self, src, dst, headers=JSON_H):
        s, h, b = self("POST", "/v1/move", headers, json.dumps({"from": src, "to": dst}).encode())
        return s, h, self.decode(h, b)


@pytest.fixture
def rest():
    world, cleanup = scripted.open_scripted()
    srv = serve(world)
    cli = Client(srv.server_port)
    cli.world, cli.server = world, srv
    yield cli
    srv.shutdown()
    srv.server_close()
    cleanup()


def tree(world):
    return sorted(os.path.relpath(os.path.join(d, n), world.root)
                  for d, dn, fn in os.walk(world.root) for n in dn + fn)


# ---- reading -----------------------------------------------------------------------------------

def test_the_index_names_the_service_and_the_api(rest):
    s, h, b = rest.get("/v1/")
    assert s == 200 and b == {"service": "wfs-rest", "api": 1, "read_only": False}
    assert h["content-type"] == "application/json; charset=utf-8"
    assert rest.get("/v1")[2] == b


def test_a_place_lists_its_children_as_json(rest):
    s, _, b = rest.get("/v1/world/shelf")
    assert s == 200 and b["path"] == "shelf" and b["kind"] == "place"
    assert [c["name"] for c in b["children"]] == ["bearing", "gear", "solvent", "vial"]
    assert {c["kind"] for c in b["children"]} == {"object"}
    assert set(b["children"][0]) == {"name", "kind", "size", "mtime"}


def test_the_root_and_an_object_list_too(rest):
    s, _, b = rest.get("/v1/world")
    assert b["path"] == "" and "shelf" in [c["name"] for c in b["children"]]
    assert [c["name"] for c in rest.get("/v1/world/")[2]["children"]] == [c["name"] for c in b["children"]]
    _, _, g = rest.get("/v1/world/shelf/gear")
    assert g["kind"] == "object"
    assert [c["name"] for c in g["children"]] == [".class", ".mass", ".state"]


def test_a_property_is_text_and_a_control_file_too(rest):
    s, _, b = rest.get("/v1/world/shelf/gear/.mass")
    assert (s, b["kind"], b["encoding"], b["text"]) == (200, "property", "utf-8",
                                                        "0.310 kg (estimated)\n")
    assert b["size"] == len(b["text"])
    assert rest.get("/v1/world/.wfs/status")[2]["text"].startswith("WorldFS 0.1.0")


def test_a_property_that_is_not_text_is_base64(tmp_path):
    root = tmp_path / "w"
    (root / "bench" / "cup").mkdir(parents=True)
    (root / "bench" / "cup" / ".class").write_bytes(b"cup\n")
    jpg = bytes(range(256))
    (root / "bench" / "cup" / ".thumb.jpg").write_bytes(jpg)
    (root / "bench" / "cup" / ".odd").write_bytes(b"\xff\xfe\x00")
    srv = serve(wb.DirWorld(root))
    try:
        cli = Client(srv.server_port)
        for name in (".thumb.jpg", ".odd"):
            _, _, b = cli.get("/v1/world/bench/cup/" + name)
            assert b["encoding"] == "base64"
        assert base64.b64decode(cli.get("/v1/world/bench/cup/.thumb.jpg")[2]["data"]) == jpg
    finally:
        srv.shutdown()
        srv.server_close()


def test_head_gives_the_headers_of_a_get_and_no_body(rest):
    s, h, b = rest("HEAD", "/v1/world/shelf/gear/.mass")
    s2, h2, b2 = rest("GET", "/v1/world/shelf/gear/.mass")
    assert (s, b) == (200, b"") and h["content-length"] == h2["content-length"] == str(len(b2))


def test_a_missing_name_and_a_missing_route_are_404(rest):
    s, h, b = rest.get("/v1/world/shelf/none")
    assert s == 404 and b["errno"] == "ENOENT" and h["x-worldfs-errno"] == "ENOENT"
    for path in ("/", "/v2/world", "/v1/nothing", "/v1/world2", "/v1/world%2Fshelf", "/v1/%77orld"):
        assert rest.get(path)[0] == 404, path


def test_every_answer_is_nosniff_and_no_store_and_has_no_cors_header(rest):
    for path in ("/v1/", "/v1/world/shelf", "/v1/world/none"):
        _, h, _ = rest.get(path)
        assert h["x-content-type-options"] == "nosniff" and h["cache-control"] == "no-store"
        assert not any(k.startswith("access-control-") for k in h)


# ---- moving ------------------------------------------------------------------------------------

def test_a_move_is_one_rename_and_the_answer_says_where_it_went(rest):
    s, _, b = rest.move("shelf/gear", "orders/1042/gear")
    assert (s, b) == (200, {"moved": {"from": "shelf/gear", "to": "orders/1042/gear"}})
    assert [c["name"] for c in rest.get("/v1/world/orders/1042")[2]["children"]] == ["gear"]
    assert rest.get("/v1/world/shelf/gear")[0] == 404
    assert rest.get("/v1/world/orders/1042/gear/.class")[2]["text"] == "gear\n"


def test_a_relabel_in_the_same_place_is_a_move(rest):
    assert rest.move("shelf/vial", "shelf/ampoule")[0] == 200
    assert "ampoule" in [c["name"] for c in rest.get("/v1/world/shelf")[2]["children"]]


@pytest.mark.parametrize("src, dst, status, name, words", [
    ("bench/motor", "shelf/motor", 413, "EFBIG", "motor is about 3.1 kg"),
    ("shelf/solvent", "bench/solvent", 403, "EACCES", "solvent belongs to stock:supervisor"),
    ("shelf/vial", "shelf/gear/vial", 409, "ENOTDIR", "shelf/gear is not a place"),
    ("shelf/none", "bench/none", 404, "ENOENT", ""),
    ("shelf/gear", "bench/apple", 412, "EEXIST", ""),
    ("shelf/gear", "shelf/gear/inner", 400, "EINVAL", ""),
    ("shelf/gear", "nowhere/gear", 404, "ENOENT", ""),
])
def test_the_errno_of_a_refused_move_is_the_status_and_the_sentence_is_in_the_body(
        rest, src, dst, status, name, words):
    before = tree(rest.world)
    s, h, b = rest.move(src, dst)
    assert s == status and h["x-worldfs-errno"] == name and b["errno"] == name
    assert words in b["why"]
    assert tree(rest.world) == before                        # zero motion on a refusal


def test_why_holds_the_last_refusal_until_a_move_works(rest):
    assert rest.get("/v1/why")[2] == {"why": ""}
    rest.move("bench/motor", "shelf/motor")
    assert "motor is about 3.1 kg" in rest.get("/v1/why")[2]["why"]
    rest.move("shelf/vial", "orders/1042/vial")
    assert rest.get("/v1/why")[2] == {"why": ""}


def test_a_read_only_service_moves_nothing():
    world, cleanup = scripted.open_scripted()
    srv = serve(world, read_only=True)
    try:
        cli = Client(srv.server_port)
        before = tree(world)
        s, h, b = cli.move("shelf/gear", "orders/1042/gear")
        assert s == 403 and b["errno"] == "EROFS" and h["x-worldfs-errno"] == "EROFS"
        assert tree(world) == before
        assert cli.get("/v1/")[2]["read_only"] is True and cli.get("/v1/world/shelf")[0] == 200
    finally:
        srv.shutdown()
        srv.server_close()
        cleanup()


# ---- a bad request is a refusal, never a move --------------------------------------------------

def post(rest, body, headers=JSON_H, path="/v1/move"):
    s, h, b = rest("POST", path, headers, body)
    return s, h, b


def test_a_move_must_be_json(rest):
    before = tree(rest.world)
    ok = json.dumps({"from": "shelf/gear", "to": "orders/1042/gear"}).encode()
    for hdr in ({}, {"Content-Type": "text/plain"}, {"Content-Type": "application/x-www-form-urlencoded"},
                {"Content-Type": "multipart/form-data"}):
        assert post(rest, ok, hdr)[0] == 415, hdr
    assert post(rest, ok, {"Content-Type": "Application/JSON; charset=utf-8"})[0] == 200
    assert tree(rest.world) != before                         # only that last one moved


@pytest.mark.parametrize("body", [
    b"", b"not json", b"{", b"[]", b"null", b'"shelf/gear"', b"1",
    b'{"from": "shelf/gear"}', b'{"to": "orders/1042/gear"}', b"{}",
    b'{"from": "shelf/gear", "to": "orders/1042/gear", "force": true}',
    b'{"from": 1, "to": "orders/1042/gear"}', b'{"from": "shelf/gear", "to": null}',
    b'{"from": ["shelf/gear"], "to": "orders/1042/gear"}',
    b"\xff\xfe", b"[" * 60000,
])
def test_a_body_that_is_not_exactly_from_and_to_is_400(rest, body):
    before = tree(rest.world)
    s, _, b = post(rest, body)
    assert s == 400 and json.loads(b)["errno"] == "EINVAL"
    assert tree(rest.world) == before


def test_a_body_that_is_too_large_is_413_and_a_bad_length_is_400(rest):
    s, _, _ = post(rest, b" " * 70000)
    assert s == 413
    s, _, _ = rest("POST", "/v1/move", {**JSON_H, "Content-Length": "abc"})
    assert s == 400
    s, _, _ = rest("POST", "/v1/move", {**JSON_H, "Transfer-Encoding": "chunked"})
    assert s == 400


@pytest.mark.parametrize("bad", [
    "/etc/passwd", "../x", "shelf/../../x", "shelf//gear", "shelf\\gear", "C:/x", "C:\\x", "shelf/./gear",
    "shelf/gear\x00", "shelf/ge ar", "shelf/g\u00e9ar", "a/" * 9 + "b", "a" * 65, "shelf/gear.",
    ".", "..", "shelf/gear/..", "file:///etc/passwd", "~/x", "$HOME/x", "-rf",
])
def test_a_path_that_is_not_a_name_in_the_tree_is_400_in_either_field(rest, bad):
    if bad == "-rf":                                      # a valid segment: refused as a missing name
        assert rest.move(bad, "bench/x")[0] == 404
        return
    before = tree(rest.world)
    assert rest.move(bad, "orders/1042/x")[0] == 400, bad
    assert rest.move("shelf/gear", bad)[0] == 400, bad
    assert tree(rest.world) == before


def test_the_root_cannot_be_moved_or_moved_onto(rest):
    before = tree(rest.world)
    for src, dst in (("", "bench/x"), ("shelf/gear", "")):
        s, _, b = rest.move(src, dst)
        assert s == 403 and b["errno"] == "EPERM"
    assert tree(rest.world) == before


@pytest.mark.parametrize("target", [
    "/v1/world/../../etc/passwd", "/v1/world/shelf/../../etc/passwd", "/v1/world/%2e%2e/%2e%2e/etc/passwd",
    "/v1/world/shelf/%2E%2E/x", "/v1/world/shelf//gear", "/v1/world//etc/passwd", "//etc/passwd",
    "/v1/world/shelf%5cgear", "/v1/world/C:/Windows/win.ini", "/v1/world/C%3A/Windows",
    "/v1/world/shelf/gear%00.mass", "/v1/world/" + "a" * 65, "/v1/world/" + "a/" * 9 + "b",
    "/v1/world/shelf/./gear", "/v1/world/shelf/gear/..", "/v1/world/%2fetc/passwd", "/v1/world/shelf/ge%20ar",
    "/v1/world/shelf/%e9", "/v1/world/shelf/gear.",
])
def test_a_url_that_is_not_a_name_in_the_tree_is_400(rest, target):
    assert rest.get(target)[0] == 400, target


def test_a_very_long_request_target_is_414(rest):
    assert rest("GET", "/v1/world/" + "a" * 2000)[0] == 414


@pytest.fixture
def linked(tmp_path):
    out = tmp_path / "outside"
    out.mkdir()
    (out / "secret.txt").write_bytes(b"not for the bridge\n")
    world, cleanup = scripted.open_scripted()
    root = Path(world.root)
    for link in (root / "escape", root / "shelf" / "gear" / "via"):
        try:
            os.symlink(out, link, target_is_directory=True)
        except OSError:                                        # Windows without the privilege
            subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(out)], check=True,
                           capture_output=True)
    srv = serve(world)
    yield Client(srv.server_port), out
    srv.shutdown()
    srv.server_close()
    cleanup()


def test_a_link_out_of_the_tree_cannot_be_listed_read_or_moved_through(linked):
    cli, out = linked
    s, _, b = cli.get("/v1/world")
    assert s == 200 and "escape" not in [c["name"] for c in b["children"]]
    for t in ("/v1/world/escape", "/v1/world/escape/secret.txt", "/v1/world/shelf/gear/via/secret.txt"):
        assert cli.get(t)[0] == 403, t
    s, _, b = cli.move("shelf/gear", "escape/gear")
    assert s == 403 and b["errno"] == "EACCES" and not (out / "gear").exists()
    assert cli.move("escape/secret.txt", "shelf/secret.txt")[0] == 403 and (out / "secret.txt").exists()


# ---- the other methods, and who may ask --------------------------------------------------------

@pytest.mark.parametrize("method", ["PUT", "PATCH", "DELETE", "OPTIONS", "PROPFIND", "MOVE", "COPY"])
def test_only_get_and_post_exist(rest, method):
    before = tree(rest.world)
    s, h, b = rest(method, "/v1/world/shelf/gear", {"Destination": "/v1/world/bench/gear"}, b"x")
    assert s == 405 and h["allow"] == "GET, POST" and json.loads(b)["errno"] == "EPERM"
    assert tree(rest.world) == before


def test_post_to_any_other_route_is_404_and_moves_nothing(rest):
    before = tree(rest.world)
    ok = json.dumps({"from": "shelf/gear", "to": "orders/1042/gear"}).encode()
    for path in ("/v1/world/shelf/gear", "/v1/", "/v1/move/x", "/move", "/v1/why"):
        assert post(rest, ok, path=path)[0] == 404, path
    assert tree(rest.world) == before


def test_a_host_header_that_is_not_loopback_is_refused(rest):
    for host in ("evil.example", "evil.example:80", "127.0.0.1.evil.example", "10.0.0.5"):
        assert rest("GET", "/v1/world/shelf", host=host)[0] == 403
    for host in (f"127.0.0.1:{rest.port}", "localhost", "localhost:8781", "[::1]:80"):
        assert rest("GET", "/v1/world/shelf", host=host)[0] == 200


def test_a_request_that_a_browser_made_for_another_site_is_refused(rest):
    before = tree(rest.world)
    ok = json.dumps({"from": "shelf/gear", "to": "orders/1042/gear"}).encode()
    s, _, _ = rest("POST", "/v1/move", {**JSON_H, "Origin": "https://evil.example"}, ok)
    assert s == 403 and tree(rest.world) == before
    assert rest("GET", "/v1/world/shelf", {"Origin": "http://127.0.0.1"})[0] == 403


def test_a_listener_outside_the_loopback_needs_a_token():
    world = wb.DirWorld(".")
    for bad in ("0.0.0.0", "192.0.2.1", "::", "example.org"):
        with pytest.raises(ValueError):
            rest_server.make_server(world, bind=bad)


@pytest.fixture
def locked():
    world, cleanup = scripted.open_scripted()
    srv = serve(world, token=TOKEN)
    cli = Client(srv.server_port)
    cli.world = world
    yield cli
    srv.shutdown()
    srv.server_close()
    cleanup()


def test_with_a_token_every_request_needs_it(locked):
    before = tree(locked.world)
    ok = json.dumps({"from": "shelf/gear", "to": "orders/1042/gear"}).encode()
    for method, path, body in (("GET", "/v1/", None), ("GET", "/v1/world/shelf", None),
                               ("POST", "/v1/move", ok), ("DELETE", "/v1/world/shelf/gear", None)):
        s, h, _ = locked(method, path, JSON_H, body)
        assert s == 401 and h["www-authenticate"].startswith("Basic realm="), (method, path)
    assert tree(locked.world) == before


@pytest.mark.parametrize("hdr", [
    {"Authorization": "Bearer wrong"}, {"Authorization": "Bearer " + TOKEN.decode()[:-1]},
    {"Authorization": "Bearer " + TOKEN.decode() + "x"}, {"Authorization": "Bearer"},
    {"Authorization": "Basic !!!"}, {"Authorization": "Digest user=x"}, {"Authorization": TOKEN.decode()},
    {"Authorization": "Basic " + base64.b64encode(b"u:wrong").decode()},
])
def test_a_wrong_credential_is_401(locked, hdr):
    assert locked("GET", "/v1/world/shelf", hdr)[0] == 401


def test_the_right_token_works_as_bearer_and_as_basic(locked):
    bearer = {"Authorization": "Bearer " + TOKEN.decode()}
    basic = {"Authorization": "Basic " + base64.b64encode(b"anyone:" + TOKEN).decode()}
    assert locked("GET", "/v1/world/shelf", bearer)[0] == 200
    assert locked("GET", "/v1/world/shelf", basic)[0] == 200
    body = json.dumps({"from": "shelf/gear", "to": "orders/1042/gear"}).encode()
    assert locked("POST", "/v1/move", {**JSON_H, **bearer}, body)[0] == 200


def test_an_unexpected_fault_is_500_and_the_service_keeps_serving(rest):
    class Broken(wb.World):
        def stat(self, path):
            raise RuntimeError("boom")
    rest.server.world = Broken()
    assert rest("GET", "/v1/world/shelf")[0] == 500
    assert rest("GET", "/v1/")[0] == 200


def test_any_five_methods_make_a_world_the_service_can_serve():
    class Thermostat(wb.World):
        def __init__(self):
            self.data = {"room": b"21.5 C\n", "target": b"20.0 C\n"}

        def stat(self, path):
            if path == "":
                return wb.Entry("", "place")
            if path in self.data:
                return wb.Entry(path, "property", len(self.data[path]))
            raise wb.WorldError("ENOENT")

        def listdir(self, path):
            return [self.stat(n) for n in sorted(self.data)] if path == "" else []

        def read(self, path, limit=wb.READ_MAX):
            return self.stat(path) and self.data[path][:limit]

        def move(self, src, dst):
            if src not in self.data or dst in self.data:
                raise wb.WorldError("ENOENT" if src not in self.data else "EEXIST")
            self.data[dst] = self.data.pop(src)

    srv = serve(Thermostat())
    cli = Client(srv.server_port)
    try:
        assert [c["name"] for c in cli.get("/v1/world")[2]["children"]] == ["room", "target"]
        assert cli.get("/v1/world/room")[2]["text"] == "21.5 C\n"
        assert cli.move("room", "hall")[0] == 200 and cli.move("room", "x")[0] == 404
        assert cli.get("/v1/world/hall")[2]["text"] == "21.5 C\n"
    finally:
        srv.shutdown()
        srv.server_close()
