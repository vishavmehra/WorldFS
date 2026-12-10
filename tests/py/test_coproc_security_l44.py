"""L44-01: the coprocessor reads a request number and an id as the C emitter writes them.

Python's float() and int() take more than the C side ever sends: "1_0", "+1", "1e2", a number with a
tab or carriage return on its end, and an id with leading zeros ("007"). The line server used to
accept all of those and echo the id back, so a peer could make it answer a request the C parser
(coproc_parse_id, "%.3f") would call malformed: the same bug class as SEC-68, SEC-73 and SEC-86.
Replay mode, no network, no model.
"""
import socket
import threading

import pytest

from test_coproc_hosted_fakes import ROOT  # noqa: E402  (also puts host/coproc on sys.path)
import server as srv  # noqa: E402
from replay import Cache  # noqa: E402

CACHE_DIR = ROOT / "data" / "cache"
PNG = b"\x89PNG\r\n\x1a\nabc"


class Wire:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.f = self.sock.makefile("rb")

    def send(self, data):
        self.sock.sendall(data if isinstance(data, bytes) else data.encode("ascii"))

    def line(self):
        return self.f.readline().decode("ascii").rstrip("\n")

    def closed(self):
        return self.f.readline() == b""


@pytest.fixture
def wire():
    server = srv.Server(("127.0.0.1", 0), Cache(CACHE_DIR), "replay")
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    conns = []

    def connect():
        conns.append(Wire(server.server_address[1]))
        return conns[-1]
    yield connect
    for c in conns:
        c.f.close()
        c.sock.close()
    server.shutdown()
    server.server_close()
    thread.join(5)


# What the C emitter writes (tests/unit/test_coproc_proto.c): a canonical id, "%.3f" sizes.
GOOD = [
    "LABEL 7 cylinder 0.060 0.060 0.020 grey 12",
    "LABEL 0 box 0.060 0.060 0.020 red 12",             # id 0 is canonical: one digit
    "LABEL 999999999 box 1 1 1 grey 12",                # nine digits is the most
    "LABEL 5 sphere 0.5 0.5 0.5 red 12",
]

# Each one a number float() or int() takes and the C grammar refuses.
BAD = [
    "LABEL 007 box 0.060 0.060 0.020 grey 12",          # leading zeros in the id
    "LABEL 00 box 0.060 0.060 0.020 grey 12",
    "LABEL 1 box 0.060 0.060 0.020 grey 012",           # and in the count
    "LABEL 1 box 1_0 0.060 0.020 grey 12",              # an underscore: float("1_0") is 10.0
    "LABEL 1 box 0.060 1e2 0.020 grey 12",              # an exponent
    "LABEL 1 box +0.06 0.060 0.020 grey 12",            # a sign
    "LABEL 1 box 0.060 0.060 0x1p-4 grey 12",           # a hex float
    "LABEL 1 box 0.060 0.060 0.020\t grey 12",          # edge whitespace: float("0.020\t") works
    "LABEL 1 box 0.060 0.060 .5 grey 12",               # no digit before the point
    "LABEL 1 box 0.060 0.060 5. grey 12",               # none after it
    "LABEL 1 box 0.060 0.060 1234567890 grey 12",       # ten digits
    "LABEL 1 box 0.060 0.060 0.1234567890 grey 12",
    "LABEL 1 box 0.060 0.060 infinity grey 12",
    "DETECT 007 640 480 12",
    "DETECT 1 0640 480 12",
    "DETECT 1 640 480 012",
    "ASK alex mover 012",
]


@pytest.mark.parametrize("line", BAD)
def test_the_parsers_refuse_what_the_c_side_cannot_have_written(line):
    parts = srv.split_line((line + "\n").encode("ascii"))
    parse = {"LABEL": srv.parse_label, "DETECT": srv.parse_detect, "ASK": srv.parse_ask}[parts[0]]
    assert parse(parts) is None


@pytest.mark.parametrize("line", GOOD)
def test_the_parsers_still_take_what_the_c_side_writes(line):
    parts = srv.split_line((line + "\n").encode("ascii"))
    assert srv.parse_label(parts) is not None


@pytest.mark.parametrize("line", BAD)
def test_on_the_wire_a_non_canonical_header_is_malformed_and_closes_the_connection(wire, line):
    c = wire()
    c.send(line + "\nPING\n")
    assert c.line() == "ERR malformed request"
    assert c.closed()


@pytest.mark.parametrize("line", GOOD)
def test_on_the_wire_the_canonical_header_is_answered(wire, line):
    c = wire()
    head = line.rsplit(" ", 1)[0]
    c.send(f"{head} {len(PNG)}\n".encode("ascii") + PNG)
    reply = c.line()
    ident = line.split(" ")[1]
    assert reply.startswith(f"OK {ident} ") or reply == f"NONE {ident}", reply


def test_the_id_in_a_reply_is_the_canonical_one(wire):
    # The reply echoes the id; before the fix a request for "007" got "OK 007 ..." back.
    c = wire()
    c.send(b"LABEL 007 box 0.1 0.1 0.1 grey " + str(len(PNG)).encode() + b"\n" + PNG)
    assert c.line() == "ERR malformed request"
