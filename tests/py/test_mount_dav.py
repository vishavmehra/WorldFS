"""host/mount/davserver.py: the WebDAV mount (P1-16), driven over a real loopback socket.

The server runs on 127.0.0.1 in a thread over the scripted tree (host/mount/scripted.py) and the tests
talk to it with http.client and raw sockets. Nothing here is Explorer, Finder or davfs2: whether a real
file manager mounts it is not tested (and is said so in davserver.py). Every refusal the brief names
(path traversal, absolute paths, links out of the tree) is tested, and so is every errno-to-status row.
"""
import base64
import http.client
import os
import socket
import subprocess
import sys
import threading
import xml.etree.ElementTree as ET
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host" / "mount"))

import davserver                                              # noqa: E402
import httpbase                                               # noqa: E402
import scripted                                               # noqa: E402
import world_backend as wb                                    # noqa: E402

NS = {"D": "DAV:"}
TOKEN = b"correct-horse-battery-staple"


def serve(world, **kw):
    srv = davserver.make_server(world, **kw)
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()
    return srv, t


class Client:
    def __init__(self, port):
        self.port = port

    def __call__(self, method, path, headers=None, body=None, host=None):
        h = dict(headers or {})
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=20)
        try:
            c.putrequest(method, path, skip_host=True, skip_accept_encoding=True)
            c.putheader("Host", host or f"127.0.0.1:{self.port}")
            for k, v in h.items():
                c.putheader(k, v)
            if body is not None:
                c.putheader("Content-Length", str(len(body)))
            c.endheaders(body)
            r = c.getresponse()
            return r.status, {k.lower(): v for k, v in r.getheaders()}, r.read()
        finally:
            c.close()


@pytest.fixture
def dav():
    world, cleanup = scripted.open_scripted()
    srv, t = serve(world)
    cli = Client(srv.server_port)
    cli.world, cli.server = world, srv
    yield cli
    srv.shutdown()
    srv.server_close()
    cleanup()


def tree(world):
    return sorted(os.path.relpath(os.path.join(d, n), world.root)
                  for d, dn, fn in os.walk(world.root) for n in dn + fn)


def hrefs(body):
    return [e.text for e in ET.fromstring(body).findall("D:response/D:href", NS)]


# ---- OPTIONS and PROPFIND ----------------------------------------------------------------------

def test_options_says_class_1_and_lists_only_what_is_served(dav):
    s, h, _ = dav("OPTIONS", "/")
    assert s == 200 and h["dav"] == "1"
    assert h["allow"] == "OPTIONS, PROPFIND, GET, HEAD, MOVE"
    assert h["ms-author-via"] == "DAV"


def test_propfind_depth_0_describes_one_collection(dav):
    s, h, b = dav("PROPFIND", "/shelf", {"Depth": "0"})
    assert s == 207 and h["content-type"].startswith("application/xml")
    assert hrefs(b) == ["/shelf/"]
    root = ET.fromstring(b)
    assert root.find(".//D:resourcetype/D:collection", NS) is not None
    assert root.find(".//D:displayname", NS).text == "shelf"
    assert root.find(".//D:getlastmodified", NS).text.endswith("GMT")


def test_propfind_depth_1_lists_the_children_with_the_sizes_a_file_manager_shows(dav):
    s, _, b = dav("PROPFIND", "/shelf/gear", {"Depth": "1"})
    assert s == 207
    assert hrefs(b) == ["/shelf/gear/", "/shelf/gear/.class", "/shelf/gear/.mass", "/shelf/gear/.state"]
    sizes = {r.find("D:href", NS).text: r.find(".//D:getcontentlength", NS)
             for r in ET.fromstring(b).findall("D:response", NS)}
    assert sizes["/shelf/gear/"] is None                            # a collection has no length
    assert int(sizes["/shelf/gear/.mass"].text) == len(b"0.310 kg (estimated)\n")


def test_the_root_lists_every_place_and_the_control_directory(dav):
    s, _, b = dav("PROPFIND", "/", {"Depth": "1"})
    assert s == 207
    assert hrefs(b) == ["/", "/.wfs/", "/bench/", "/inbox/", "/orders/", "/shelf/", "/unsorted/"]


def test_propfind_without_a_finite_depth_is_refused_in_the_words_of_rfc_4918(dav):
    for hdr in ({}, {"Depth": "infinity"}, {"Depth": "2"}, {"Depth": "x"}):
        s, _, b = dav("PROPFIND", "/", hdr)
        assert s == 403 and b"propfind-finite-depth" in b


def test_propfind_of_a_missing_name_is_404_and_the_body_is_never_parsed(dav):
    assert dav("PROPFIND", "/shelf/none", {"Depth": "0"})[0] == 404
    # a body that would hurt an XML parser is read and thrown away
    bomb = (b'<?xml version="1.0"?><!DOCTYPE x [<!ENTITY a "aaaa"><!ENTITY b "&a;&a;&a;&a;">]>'
            b"<D:propfind xmlns:D='DAV:'>&b;</D:propfind>")
    s, _, b = dav("PROPFIND", "/shelf", {"Depth": "0"}, bomb)
    assert s == 207 and hrefs(b) == ["/shelf/"]


def test_names_that_need_quoting_in_a_url_are_quoted_in_the_href(dav):
    s, _, b = dav("PROPFIND", "/", {"Depth": "0"})
    assert hrefs(b) == ["/"]
    from urllib.parse import quote
    assert davserver.href_of("lost+found/unknown.1", True) == "/lost%2Bfound/unknown.1/"
    assert quote("lost+found", safe="") == "lost%2Bfound"
    s, _, _ = dav("PROPFIND", "/lost%2Bfound", {"Depth": "0"})
    assert s == 404                                                  # no such place in the scripted tree


# ---- GET and HEAD ------------------------------------------------------------------------------

def test_get_a_property_gives_its_text_and_head_gives_the_same_headers(dav):
    s, h, b = dav("GET", "/shelf/gear/.mass")
    assert (s, b) == (200, b"0.310 kg (estimated)\n") and h["content-type"].startswith("text/plain")
    s2, h2, b2 = dav("HEAD", "/shelf/gear/.mass")
    assert s2 == 200 and b2 == b"" and h2["content-length"] == h["content-length"] == str(len(b))


def test_get_a_control_file_and_a_collection(dav):
    s, _, b = dav("GET", "/.wfs/status")
    assert s == 200 and b.startswith(b"WorldFS 0.1.0")
    s, _, b = dav("GET", "/shelf")
    assert (s, b) == (200, b"bearing/\ngear/\nsolvent/\nvial/\n")


def test_get_of_a_missing_name_is_404_with_the_errno(dav):
    s, h, b = dav("GET", "/shelf/none/.mass")
    assert s == 404 and h["x-worldfs-errno"] == "ENOENT" and b == b"ENOENT\n"


# ---- MOVE: the point of it ---------------------------------------------------------------------

def move(dav, src, dst, **hdr):
    return dav("MOVE", src, {"Destination": dst, **hdr})


def test_a_move_in_the_file_manager_is_one_rename_of_the_world(dav):
    s, h, b = move(dav, "/shelf/gear", f"http://127.0.0.1:{dav.port}/orders/1042/gear")
    assert (s, b) == (201, b"") and h["location"] == "/orders/1042/gear/"
    assert dav("GET", "/orders/1042")[2] == b"gear/\n"
    assert dav("GET", "/shelf/gear/.class")[0] == 404
    assert dav("GET", "/orders/1042/gear/.class")[2] == b"gear\n"       # the object, not a copy


def test_a_move_to_a_new_name_in_the_same_place_is_a_relabel(dav):
    assert move(dav, "/shelf/vial", "/shelf/ampoule")[0] == 201
    assert dav("GET", "/shelf")[2] == b"ampoule/\nbearing/\ngear/\nsolvent/\n"


@pytest.mark.parametrize("src, dst, status, name, words", [
    ("/bench/motor", "/shelf/motor", 413, "EFBIG", b"motor is about 3.1 kg"),
    ("/shelf/solvent", "/bench/solvent", 403, "EACCES", b"solvent belongs to stock:supervisor"),
    ("/shelf/vial", "/shelf/gear/vial", 409, "ENOTDIR", b"shelf/gear is not a place"),
    ("/shelf/none", "/bench/none", 404, "ENOENT", b""),
    ("/shelf/gear", "/bench/apple", 412, "EEXIST", b""),
    ("/shelf/gear", "/shelf/gear/inner", 400, "EINVAL", b""),
    ("/shelf/gear", "/nowhere/gear", 404, "ENOENT", b""),
])
def test_the_errno_of_a_refused_move_comes_back_as_the_http_status_and_the_sentence(
        dav, src, dst, status, name, words):
    before = tree(dav.world)
    s, h, b = move(dav, src, dst)
    assert s == status and h["x-worldfs-errno"] == name
    assert b.startswith(name.encode()) and words in b
    assert tree(dav.world) == before                               # zero motion on a refusal


def test_a_move_onto_a_name_that_exists_is_refused_whatever_overwrite_says(dav):
    before = tree(dav.world)
    for ow in ("T", "F"):
        assert move(dav, "/shelf/gear", "/bench/apple", Overwrite=ow)[0] == 412
    assert tree(dav.world) == before


def test_a_move_needs_a_destination_in_the_same_server(dav):
    assert dav("MOVE", "/shelf/gear")[0] == 400
    s, _, b = move(dav, "/shelf/gear", "http://elsewhere.example/orders/1042/gear")
    assert s == 502 and b"another server" in b
    assert dav("GET", "/shelf/gear/.class")[0] == 200


def test_the_last_refusal_stays_readable_in_why_until_a_move_works(dav):
    move(dav, "/bench/motor", "/shelf/motor")
    assert b"motor is about 3.1 kg" in dav("GET", "/.wfs/why")[2]
    move(dav, "/shelf/vial", "/orders/1042/vial")
    assert dav("GET", "/.wfs/why")[2] == b""


def test_a_read_only_mount_moves_nothing(tmp_path):
    world, cleanup = scripted.open_scripted()
    srv, _ = serve(world, read_only=True)
    try:
        before = tree(world)
        s, h, b = move(Client(srv.server_port), "/shelf/gear", "/orders/1042/gear")
        assert s == 403 and h["x-worldfs-errno"] == "EROFS" and b"read-only" in b
        assert tree(world) == before
        assert Client(srv.server_port)("GET", "/shelf/gear/.class")[0] == 200       # reads still work
    finally:
        srv.shutdown()
        srv.server_close()
        cleanup()


# ---- the rest of the methods, in the tree's own words ------------------------------------------

def test_put_copy_and_delete_are_refused_with_the_sentences_of_content_md(dav):
    before = tree(dav.world)
    s, h, b = dav("PUT", "/shelf/new", body=b"x")
    assert s == 403 and h["x-worldfs-errno"] == "EPERM"
    assert b"New objects cannot be created by writing. Objects appear when the camera sees them." in b
    s, h, b = dav("COPY", "/shelf/gear", {"Destination": "/orders/1042/gear"})
    assert s == 403 and b"Objects cannot be copied. There is only one gear." in b
    s, h, b = dav("DELETE", "/shelf/gear")
    assert s == 403 and b"Objects cannot be deleted. To take something out of use, move it to a place" in b
    assert tree(dav.world) == before


@pytest.mark.parametrize("method", ["MKCOL", "PROPPATCH", "LOCK", "UNLOCK", "POST", "PATCH"])
def test_the_other_methods_are_405_with_the_allow_list(dav, method):
    s, h, _ = dav(method, "/shelf/new")
    assert s == 405 and h["allow"] == "OPTIONS, PROPFIND, GET, HEAD, MOVE"


def test_a_method_nobody_asked_for_is_501_in_plain_text(dav):
    s, h, b = dav("REPORT", "/")
    assert s == 501 and h["content-type"].startswith("text/plain") and b == b"error\n"


def test_a_refused_put_does_not_leave_its_body_on_the_connection(dav):
    # the 403 closes the connection, so the body is never read as the next request
    c = http.client.HTTPConnection("127.0.0.1", dav.port, timeout=20)
    c.request("PUT", "/x", body=b"GET /.wfs/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n" * 3)
    r = c.getresponse()
    assert r.status == 403 and r.getheader("Connection", "").lower() == "close"
    r.read()
    c.close()


# ---- paths that must not work ------------------------------------------------------------------

@pytest.mark.parametrize("target", [
    "/../../etc/passwd", "/shelf/../../etc/passwd", "/%2e%2e/%2e%2e/etc/passwd", "/shelf/%2e%2e/x",
    "/shelf/%2E%2E/%2E%2E/x", "/shelf//gear", "//etc/passwd", "/shelf\\gear", "/shelf%5cgear",
    "/C:/Windows/win.ini", "/C%3A/Windows", "/shelf/gear%00.mass", "/shelf/%00", "/" + "a" * 65,
    "/" + "a/" * 9 + "b", "/shelf/./gear", "/shelf/gear.", "/shelf/gear/..", "/%2fetc/passwd",
    "/shelf/gear/.mass:stream", "/shelf/ge%20ar", "/shelf/%e9",
])
def test_path_traversal_and_absolute_paths_are_refused_for_every_method(dav, target):
    before = tree(dav.world)
    for method, hdr in (("GET", {}), ("HEAD", {}), ("PROPFIND", {"Depth": "0"}),
                        ("MOVE", {"Destination": "/orders/1042/x"})):
        s, _, _ = dav(method, target, hdr)
        assert s == 400, (method, target, s)
    for method in ("MOVE",):
        s, _, _ = dav(method, "/shelf/gear", {"Destination": target})
        # "//etc/passwd" is a network-path reference to a host called etc: another server, 502
        assert s in (400, 502), (method, target, s)
    assert tree(dav.world) == before


@pytest.mark.parametrize("dest", ["/etc/passwd", "/../x", "file:///etc/passwd", "C:\\x", "x/y",
                                  "http://127.0.0.1/../../etc/x"])
def test_a_destination_that_is_not_a_name_in_the_tree_is_refused(dav, dest):
    before = tree(dav.world)
    s, _, _ = move(dav, "/shelf/gear", dest)
    assert s in (400, 404, 502)
    assert tree(dav.world) == before


def test_a_very_long_request_target_is_414(dav):
    assert dav("GET", "/" + "a" * 2000)[0] == 414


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
        except OSError:                                              # Windows without the privilege
            subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(out)], check=True,
                           capture_output=True)
    srv, _ = serve(world)
    yield Client(srv.server_port), world, out
    srv.shutdown()
    srv.server_close()
    cleanup()


def test_a_link_out_of_the_tree_cannot_be_listed_read_or_moved_through(linked):
    cli, world, out = linked
    s, _, b = cli("PROPFIND", "/", {"Depth": "1"})
    assert s == 207 and "/escape/" not in hrefs(b)                  # not shown
    assert "/shelf/gear/via/" not in hrefs(cli("PROPFIND", "/shelf/gear", {"Depth": "1"})[2])
    for method, hdr in (("GET", {}), ("PROPFIND", {"Depth": "1"})):
        for t in ("/escape", "/escape/secret.txt", "/shelf/gear/via/secret.txt"):
            assert cli(method, t, hdr)[0] == 403
    s, h, _ = cli("MOVE", "/shelf/gear", {"Destination": "/escape/gear"})
    assert s == 403 and h["x-worldfs-errno"] == "EACCES" and not (out / "gear").exists()
    s, _, _ = cli("MOVE", "/escape/secret.txt", {"Destination": "/shelf/secret.txt"})
    assert s == 403 and (out / "secret.txt").exists()


# ---- who may ask -------------------------------------------------------------------------------

def test_a_host_header_that_is_not_loopback_is_refused(dav):
    for host in ("evil.example", "evil.example:80", "127.0.0.1.evil.example", "10.0.0.5"):
        assert dav("GET", "/shelf", host=host)[0] == 403
    for host in (f"127.0.0.1:{dav.port}", "localhost", "localhost:8780", "[::1]:80"):
        assert dav("GET", "/shelf", host=host)[0] == 200


def test_a_request_that_a_browser_made_for_another_site_is_refused(dav):
    s, _, _ = dav("MOVE", "/shelf/gear", {"Destination": "/orders/1042/gear",
                                         "Origin": "https://evil.example"})
    assert s == 403 and dav("GET", "/shelf/gear/.class")[0] == 200


def test_a_listener_outside_the_loopback_needs_a_token():
    world = wb.DirWorld(".")
    for bad in ("0.0.0.0", "192.0.2.1", "::", "example.org"):
        with pytest.raises(ValueError):
            davserver.make_server(world, bind=bad)
    assert [httpbase.is_loopback(h) for h in ("127.0.0.1", "127.0.0.9", "::1", "localhost", "0.0.0.0",
                                              "192.168.1.5", "x")] == [True, True, True, True, False,
                                                                       False, False]


def test_a_token_file_is_read_and_a_short_one_is_refused(tmp_path):
    good = tmp_path / "good"
    good.write_bytes(TOKEN + b"\nsecond line\n")
    short = tmp_path / "short"
    short.write_bytes(b"abc\n")
    assert httpbase.read_token(good) == TOKEN
    with pytest.raises(ValueError):
        httpbase.read_token(short)


@pytest.fixture
def locked():
    world, cleanup = scripted.open_scripted()
    srv, _ = serve(world, token=TOKEN)
    yield Client(srv.server_port), world
    srv.shutdown()
    srv.server_close()
    cleanup()


def basic(user, pw):
    return {"Authorization": "Basic " + base64.b64encode(user + b":" + pw).decode()}


def test_with_a_token_every_method_needs_it_and_the_answer_says_how(locked):
    cli, world = locked
    before = tree(world)
    for method in ("OPTIONS", "GET", "PROPFIND", "MOVE", "PUT", "DELETE"):
        s, h, _ = cli(method, "/shelf/gear", {"Depth": "0", "Destination": "/orders/1042/gear"})
        assert s == 401 and h["www-authenticate"].startswith("Basic realm=")
    assert tree(world) == before


@pytest.mark.parametrize("hdr", [
    basic(b"u", b"wrong"), basic(b"u", TOKEN[:-1]), basic(b"u", TOKEN + b"x"), basic(b"u", b""),
    {"Authorization": "Basic !!!not-base64!!!"}, {"Authorization": "Bearer wrong"},
    {"Authorization": "Digest user=x"}, {"Authorization": "Basic"}, {"Authorization": TOKEN.decode()},
])
def test_a_wrong_credential_is_401(locked, hdr):
    assert locked[0]("GET", "/shelf", hdr)[0] == 401


def test_the_right_token_works_as_basic_and_as_bearer(locked):
    cli, world = locked
    assert cli("GET", "/shelf/gear/.class", basic(b"anyone", TOKEN))[0] == 200
    assert cli("GET", "/shelf/gear/.class", {"Authorization": "Bearer " + TOKEN.decode()})[0] == 200
    s, _, _ = cli("MOVE", "/shelf/gear", {"Destination": "/orders/1042/gear", **basic(b"", TOKEN)})
    assert s == 201


# ---- limits ------------------------------------------------------------------------------------

def test_a_body_that_is_too_large_or_has_no_honest_length_is_refused(dav):
    s, _, b = dav("PROPFIND", "/", {"Depth": "0", "Content-Length": str(10 ** 6)})
    assert s == 413
    c = http.client.HTTPConnection("127.0.0.1", dav.port, timeout=20)
    c.putrequest("PROPFIND", "/", skip_host=True)
    c.putheader("Host", f"127.0.0.1:{dav.port}")
    c.putheader("Depth", "0")
    c.putheader("Content-Length", "abc")
    c.endheaders()
    assert c.getresponse().status == 400
    c.close()
    c = http.client.HTTPConnection("127.0.0.1", dav.port, timeout=20)
    c.putrequest("PROPFIND", "/", skip_host=True)
    c.putheader("Host", f"127.0.0.1:{dav.port}")
    c.putheader("Depth", "0")
    c.putheader("Transfer-Encoding", "chunked")
    c.endheaders()
    assert c.getresponse().status == 400
    c.close()


def raw(port, data):
    s = socket.create_connection(("127.0.0.1", port), timeout=20)
    try:
        s.sendall(data)
        buf = b""
        while True:
            chunk = s.recv(65536)
            if not chunk:
                break
            buf += chunk
        return buf
    finally:
        s.close()


@pytest.mark.parametrize("junk", [b"\x00\x01\x02\r\n\r\n", b"GET\r\n\r\n", b"GET / HTTP/9.9\r\n\r\n",
                                  b"G\xffT / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"])
def test_garbage_gets_a_short_plain_text_answer_never_the_stock_html_page(dav, junk):
    out = raw(dav.port, junk)
    assert b"<html" not in out.lower() and b"<!doctype" not in out.lower()
    # a request with no (or a bad) version is answered as HTTP/0.9 is: the bare body, no headers
    assert out in (b"", b"error\n") or (out.startswith((b"HTTP/1.1 4", b"HTTP/1.1 501"))
                                        and out.endswith(b"error\n"))


def test_a_server_that_hits_an_unexpected_fault_answers_500_and_keeps_serving(dav):
    class Broken(wb.World):
        def stat(self, path):
            raise RuntimeError("boom")
    dav.server.world = Broken()
    assert dav("PROPFIND", "/", {"Depth": "0"})[0] == 500
    assert dav("OPTIONS", "/")[0] == 200


# ---- mount anything ----------------------------------------------------------------------------

def test_any_five_methods_make_a_world_a_file_manager_can_mount():
    class Thermostat(wb.World):
        """Not a tree at all: two readings and a setpoint, served as files."""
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

    srv, _ = serve(Thermostat())
    cli = Client(srv.server_port)
    try:
        assert hrefs(cli("PROPFIND", "/", {"Depth": "1"})[2]) == ["/", "/room", "/target"]
        assert cli("GET", "/room")[2] == b"21.5 C\n"
        assert cli("MOVE", "/room", {"Destination": "/hall"})[0] == 201
        assert cli("MOVE", "/room", {"Destination": "/x"})[0] == 404
        assert cli("GET", "/hall")[2] == b"21.5 C\n"
    finally:
        srv.shutdown()
        srv.server_close()
