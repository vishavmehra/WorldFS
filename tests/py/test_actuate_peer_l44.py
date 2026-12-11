"""L44-03: the plant's actuator socket keeps its peer.

actuate_cmd.CommandSocket used to take any sender whose datagram was a command as the new peer: the
answers and the state messages then went to it, the guest stopped hearing them, and its commands were
applied like the guest's own. Now, once a peer has been answered, a datagram from another IP address
is dropped unread until that peer has been silent for PEER_IDLE_S. Needs no scene: a stand-in takes
the place of the CommandPort.
"""
import socket
import time

import pytest

import actuate_cmd as ac


class Port:
    """What CommandSocket asks of a CommandPort: handle, resend, report_due."""

    def __init__(self):
        self.handled, self.resends = [], 0

    def handle(self, raw):
        self.handled.append(raw)
        return b"R" + raw if raw.startswith(b"C") else None

    def resend(self):
        self.resends += 1

    def report_due(self):
        return None


def udp(host):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.bind((host, 0))
    except OSError:
        s.close()
        pytest.skip(f"cannot bind {host} on this host")
    s.settimeout(0.3)
    return s


@pytest.fixture
def link():
    port = Port()
    srv = ac.CommandSocket(port, port=0)
    socks = []

    def sender(host="127.0.0.1"):
        socks.append(udp(host))
        return socks[-1]
    yield srv, port, sender
    srv.close()
    for s in socks:
        s.close()


def send_and_poll(srv, sock, data):
    sock.sendto(data, ("127.0.0.1", srv.port))
    for _ in range(50):
        if srv.poll():
            return
        time.sleep(0.02)
    raise AssertionError("the datagram never arrived")


def answer(sock):
    try:
        return sock.recvfrom(64)[0]
    except socket.timeout:
        return None


def test_a_stranger_cannot_take_the_link_while_the_guest_is_talking(link):
    srv, port, sender = link
    guest, stranger = sender(), sender("127.0.0.2")
    send_and_poll(srv, guest, b"C1")
    assert answer(guest) == b"RC1"
    send_and_poll(srv, stranger, b"C2")
    assert answer(stranger) is None                       # no answer, so no peer change
    assert port.handled == [b"C1"]                        # and the plant never saw it
    assert srv.peer[0] == "127.0.0.1" and srv.foreign == 1
    send_and_poll(srv, guest, b"C3")
    assert answer(guest) == b"RC3"


def test_the_guest_coming_back_on_a_new_port_is_still_the_guest(link):
    srv, port, sender = link
    first, second = sender(), sender()
    send_and_poll(srv, first, b"C1")
    send_and_poll(srv, second, b"C2")
    assert answer(second) == b"RC2" and srv.peer[1] == second.getsockname()[1]
    assert srv.foreign == 0 and port.resends == 2         # a new sender is owed the whole table


def test_another_address_takes_over_once_the_guest_has_been_silent(link, monkeypatch):
    monkeypatch.setattr(ac, "PEER_IDLE_S", 0.3)
    srv, port, sender = link
    guest, other = sender(), sender("127.0.0.2")
    send_and_poll(srv, guest, b"C1")
    time.sleep(0.4)
    send_and_poll(srv, other, b"C2")
    assert answer(other) == b"RC2" and srv.peer[0] == "127.0.0.2"


def test_junk_from_the_guest_does_not_keep_the_link_alive(link, monkeypatch):
    monkeypatch.setattr(ac, "PEER_IDLE_S", 0.3)
    srv, port, sender = link
    guest, other = sender(), sender("127.0.0.2")
    send_and_poll(srv, guest, b"C1")
    for _ in range(3):
        time.sleep(0.15)
        send_and_poll(srv, guest, b"junk")                # not a command: no answer, not alive
    send_and_poll(srv, other, b"C2")
    assert answer(other) == b"RC2"
