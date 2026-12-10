"""Imagination (P1-5), the wire: host/plant/imagine_link.py over a real UDP socket on loopback.

What is checked:
  1. A request of the right size is answered, to the address it came from, with its own req_id, and
     with exactly what imagine.answer gives for the same bytes.
  2. A datagram that is not exactly one request long is dropped, counted, and not answered; one
     that is the right size but not a placement is answered EINVAL; a failed engine is EIO.
  3. The service keeps going: after a bad datagram, after a client that went away, in order for
     requests sent one behind the other, and it stops when asked.
  4. The command line: the LISTENING line, the port, and a bad port.
  5. C and Python through the socket: the C code of qnx/imagine/imagine.c writes the request, this
     service answers it over UDP, and the C verdict reads the answer.

The numbers are HOST numbers (MuJoCo on this laptop, loopback UDP). Nothing here ran on QNX, and
nothing says how long a round trip takes there.
"""
import errno
import os
import socket
import struct
import subprocess
import sys
import threading

import pytest

import cfg
import imagine as im
import imagine_link as il
from test_imagine_rollout import (ROOT, TABLE, body, pack_request, run_shim, shim,  # noqa: F401
                                  tilted)

FLAT = pack_request([TABLE], [body(0, (0.06, 0.06, 0.04), (0, 0, 0.02))], req_id=11)
LEANING = pack_request([TABLE], [body(0, (0.02, 0.02, 0.14), (0, 0, 0.07), tilted(20))], req_id=12)
WAIT_S = 120.0                  # a rollout is quick; the machine running the tests may not be


def ask(port, payload, wait_s=WAIT_S):
    """Send one datagram from a fresh socket; return the reply and the socket's own port."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as c:
        c.bind(("127.0.0.1", 0))
        c.settimeout(wait_s)
        c.sendto(payload, ("127.0.0.1", port))
        return c.recvfrom(4096)[0], c.getsockname()[1]


def silence(port, payload, wait_s=1.0):
    """True if sending payload draws no reply within wait_s seconds."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as c:
        c.bind(("127.0.0.1", 0))
        c.settimeout(wait_s)
        c.sendto(payload, ("127.0.0.1", port))
        try:
            c.recvfrom(4096)
        except socket.timeout:
            return True
        return False


@pytest.fixture
def link():
    srv = il.ImagineLink("127.0.0.1", 0)
    stop = threading.Event()
    t = threading.Thread(target=srv.serve_forever, args=(stop, 0.05), daemon=True)
    t.start()
    yield srv
    stop.set()
    t.join(10)
    srv.close()
    assert not t.is_alive()


def reply_of(buf):
    return im.parse_reply(buf)


# ---- 1. one request, one reply ---------------------------------------------------------------

def test_the_default_port_is_the_headers_and_follows_the_coprocessors():
    header = cfg.load(ROOT / "qnx" / "imagine" / "imagine.h")
    assert il.DEFAULT_PORT == im.PORT == header["WFS_IMAGINE_PORT"] == 47006


def test_a_placement_is_answered_with_its_own_id_and_the_measurements(link):
    raw, _ = ask(link.port, FLAT)
    assert len(raw) == im.REPLY_SIZE
    req_id, err, t_sim, res = reply_of(raw)
    assert (req_id, err, t_sim) == (11, 0, 1.5)
    assert len(res) == 1 and res[0][0] < 1e-3          # set down flat: it stayed
    assert raw == im.answer(FLAT)                      # and nothing was added on the way
    assert (link.served, link.refused, link.bad) == (1, 0, 0)


def test_the_reply_goes_to_the_address_the_request_came_from(link):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as c, \
         socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as other:
        for s in (c, other):
            s.bind(("127.0.0.1", 0))
        c.settimeout(WAIT_S)
        other.settimeout(0.5)
        c.sendto(FLAT, ("127.0.0.1", link.port))
        assert len(c.recvfrom(4096)[0]) == im.REPLY_SIZE
        with pytest.raises(socket.timeout):
            other.recvfrom(4096)


def test_a_leaning_post_is_reported_as_tilted(link):
    _, err, _, res = reply_of(ask(link.port, LEANING)[0])
    assert err == 0 and res[0][1] > 0.175 * 4


def test_the_service_times_a_request_in_milliseconds(link):
    ask(link.port, FLAT)
    assert link.last_ms > 0 and link.max_ms >= link.last_ms


def test_a_reply_is_never_longer_than_the_request_it_answers():
    assert im.REPLY_SIZE < im.REQ_SIZE


# ---- 2. what is not a placement --------------------------------------------------------------

@pytest.mark.parametrize("name,payload", [
    ("empty", b""),
    ("one byte", b"\0"),
    ("only a header", FLAT[:8]),
    ("a byte short", FLAT[:-1]),
    ("a byte long", FLAT + b"\0"),
    ("a reply sent back", im.make_reply(1, 0, [(0.0, 0.0, 0.0, 0.0)], 1.5)),
    ("twice a request", FLAT + FLAT),
])
def test_a_datagram_that_is_not_one_request_long_is_dropped_and_counted(link, name, payload):
    assert silence(link.port, payload), name
    assert link.bad == 1 and link.served == 0 and link.refused == 0
    assert reply_of(ask(link.port, FLAT)[0])[1] == 0, "the service must still answer"
    assert link.bad == 1 and link.served == 1


def test_a_datagram_bigger_than_the_buffer_is_dropped_too(link):
    assert silence(link.port, b"\0" * 5000)
    assert reply_of(ask(link.port, FLAT)[0])[1] == 0
    assert link.served == 1


@pytest.mark.parametrize("name,payload", [
    ("other type", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05))], req_id=21,
                                type_=0x0443)),
    ("other version", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05))], req_id=22,
                                   version=im.IPC_VERSION - 1)),
    ("position nan", pack_request([TABLE], [body(0, (.1, .1, .1), (float("nan"), 0, .05))],
                                  req_id=23)),
    ("no body", pack_request([TABLE], [], req_id=24, n_bodies=0)),
])
def test_a_request_of_the_right_size_that_is_not_a_placement_gets_einval(link, name, payload):
    req_id, err, t_sim, res = reply_of(ask(link.port, payload)[0])
    assert req_id == struct.unpack_from("<HHI", payload)[2], name
    assert err == errno.EINVAL and res == [] and t_sim == 0.0
    assert (link.served, link.refused, link.bad) == (0, 1, 0)


def test_an_engine_that_fails_is_eio_and_the_service_goes_on(link, monkeypatch):
    def broken(req):
        raise im.mujoco.FatalError("the engine gave up")

    with monkeypatch.context() as m:
        m.setattr(im, "rollout", broken)
        assert reply_of(ask(link.port, FLAT)[0])[:2] == (11, errno.EIO)
    assert reply_of(ask(link.port, FLAT)[0])[:2] == (11, 0)
    assert (link.served, link.refused) == (1, 1)


# ---- 3. it keeps going -----------------------------------------------------------------------

def test_a_client_that_has_gone_does_not_stop_the_service(link):
    gone = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    gone.bind(("127.0.0.1", 0))
    gone.sendto(FLAT, ("127.0.0.1", link.port))
    gone.close()                          # its reply has nowhere to go
    assert reply_of(ask(link.port, LEANING)[0])[:2] == (12, 0)


def test_requests_sent_one_behind_the_other_are_answered_in_order(link):
    ids = [31, 32, 33, 34]
    reqs = [pack_request([TABLE], [body(0, (0.06, 0.06, 0.04), (0, 0, 0.02))], req_id=i)
            for i in ids]
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as c:
        c.bind(("127.0.0.1", 0))
        c.settimeout(WAIT_S)
        for r in reqs:
            c.sendto(r, ("127.0.0.1", link.port))
        got = [reply_of(c.recvfrom(4096)[0])[0] for _ in ids]
    assert got == ids


def test_two_clients_each_get_their_own_answer(link):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as a, \
         socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as b:
        for s in (a, b):
            s.bind(("127.0.0.1", 0))
            s.settimeout(WAIT_S)
        a.sendto(FLAT, ("127.0.0.1", link.port))
        b.sendto(LEANING, ("127.0.0.1", link.port))
        ra, rb = reply_of(a.recvfrom(4096)[0]), reply_of(b.recvfrom(4096)[0])
    assert ra[0] == 11 and ra[3][0][1] < 0.01          # a's post stayed
    assert rb[0] == 12 and rb[3][0][1] > 0.175 * 4     # b's tilted


def test_serve_once_says_what_happened():
    srv = il.ImagineLink("127.0.0.1", 0)
    try:
        assert srv.serve_once(0.05) is None            # nothing arrived
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as c:
            c.bind(("127.0.0.1", 0))
            c.settimeout(WAIT_S)
            c.sendto(b"x", ("127.0.0.1", srv.port))
            assert srv.serve_once(5.0) is False        # dropped
            c.sendto(FLAT, ("127.0.0.1", srv.port))
            assert srv.serve_once(5.0) is True         # answered
            assert reply_of(c.recvfrom(4096)[0])[1] == 0
    finally:
        srv.close()


def test_the_loop_stops_when_asked():
    srv = il.ImagineLink("127.0.0.1", 0)
    stop = threading.Event()
    t = threading.Thread(target=srv.serve_forever, args=(stop, 0.05), daemon=True)
    t.start()
    stop.set()
    t.join(10)
    srv.close()
    assert not t.is_alive()


# ---- 4. the command line ---------------------------------------------------------------------

def test_a_port_out_of_range_is_refused_before_anything_binds(capsys):
    assert il.main(["--port", "70000"]) == 2
    assert "port" in capsys.readouterr().err


def test_a_port_that_is_taken_is_reported_not_raised(capsys):
    held = il.ImagineLink("127.0.0.1", 0)
    try:
        assert il.main(["--bind", "127.0.0.1", "--port", str(held.port)]) == 1
        assert "cannot listen" in capsys.readouterr().err
    finally:
        held.close()


def test_the_process_says_where_it_listens_and_answers():
    env = dict(os.environ, WFS_IMAGINE_PORT="0")
    proc = subprocess.Popen([sys.executable, str(ROOT / "host" / "plant" / "imagine_link.py")],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env)
    timer = threading.Timer(WAIT_S, proc.kill)
    timer.start()
    try:
        line = proc.stdout.readline().strip()
        assert line.startswith("LISTENING 127.0.0.1:"), line
        port = int(line.rsplit(":", 1)[1])
        assert port > 0                      # WFS_IMAGINE_PORT=0 asked for a free one
        assert reply_of(ask(port, FLAT)[0])[:2] == (11, 0)
    finally:
        timer.cancel()
        proc.kill()
        proc.communicate()


# ---- 5. C and Python through the socket ------------------------------------------------------

def through_the_socket(shim, link, tmp_path, scenario):
    """C builds the request, the service answers it over UDP, C judges the answer."""
    req_file, rp_file = tmp_path / "req.bin", tmp_path / "rp.bin"
    out, _ = run_shim(shim, "build", scenario, req_file)
    assert out["build"] == "0"
    raw = req_file.read_bytes()
    assert len(raw) == im.REQ_SIZE
    reply, _ = ask(link.port, raw)
    rp_file.write_bytes(reply)
    verdict, text = run_shim(shim, "judge", scenario, req_file, rp_file)
    return verdict, (text.split("why=", 1)[1] if "why=" in text else "")


def test_a_part_set_down_flat_is_approved_through_the_socket(shim, link, tmp_path):
    verdict, _ = through_the_socket(shim, link, tmp_path, "flat")
    assert verdict["result"] == "0" and verdict["err"] == "0"


def test_a_leaning_post_is_refused_through_the_socket(shim, link, tmp_path):
    verdict, why = through_the_socket(shim, link, tmp_path, "leaning")
    assert verdict["result"] == "1" and verdict["err"] == str(errno.ENOSPC)
    assert verdict["check"] == "stability"
    assert why.startswith("bolt would tip over on bench.")


def test_a_placement_that_shoves_a_neighbour_is_refused_through_the_socket(shim, link, tmp_path):
    verdict, why = through_the_socket(shim, link, tmp_path, "crowded")
    assert verdict["result"] == "1"
    assert why == "Placing gear on bench would disturb nut in a simulated placement.\n"
