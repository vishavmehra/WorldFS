"""The plant's state peer: states reach a driver that has not sent a command yet.

The QNX driver waits for a first state before it sends a first command; the plant used to
speak only to a peer it had heard. peer_ip breaks that standoff from the host side."""
import socket

import bridges


def _client():
    c = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    c.bind(("127.0.0.1", 0))
    c.settimeout(1.0)
    return c


def _state(tick=1):
    return bridges.ArmState(tick=tick, req_id=7)


def test_states_arrive_with_no_command_when_a_peer_is_set():
    client = _client()
    link = bridges.ArmLink("127.0.0.1", 0, client.getsockname()[1], peer_ip="127.0.0.1")
    try:
        link.send_state(_state(3))
        got = bridges.ArmState.unpack(client.recvfrom(2048)[0])
        assert (got.tick, got.req_id) == (3, 7)
    finally:
        link.close()
        client.close()


def test_nothing_is_sent_without_a_peer_and_before_a_command():
    client = _client()
    client.settimeout(0.2)
    link = bridges.ArmLink("127.0.0.1", 0, client.getsockname()[1])
    try:
        assert link.peer_ip is None
        link.send_state(_state())
        try:
            client.recvfrom(2048)
            raise AssertionError("a state was sent to nobody")
        except socket.timeout:
            pass
    finally:
        link.close()
        client.close()


def test_a_command_still_relearns_the_peer():
    client = _client()
    link = bridges.ArmLink("127.0.0.1", 0, client.getsockname()[1], peer_ip="127.0.0.2")
    try:
        client.sendto(bridges.ArmCmd(tick=1, val=(0.0,) * bridges.NJOINTS).pack(),
                      ("127.0.0.1", link.port))
        assert link.recv_cmd(1.0) is not None
        assert link.peer_ip == "127.0.0.1"
        link.send_state(_state(5))
        assert bridges.ArmState.unpack(client.recvfrom(2048)[0]).tick == 5
    finally:
        link.close()
        client.close()


def test_a_closed_state_port_does_not_kill_recv_cmd():
    # On Windows the ICMP "port unreachable" of a state sent to a closed port makes the next
    # recvfrom raise ConnectionResetError; on Linux nothing is raised. Either way recv_cmd
    # must return None (no command), not raise.
    gone = _client()
    port = gone.getsockname()[1]
    gone.close()
    link = bridges.ArmLink("127.0.0.1", 0, port, peer_ip="127.0.0.1")
    try:
        for _ in range(5):
            link.send_state(_state())
        assert link.recv_cmd(0.1) is None
    finally:
        link.close()


def test_recv_cmd_skips_a_connection_reset_and_returns_the_next_command():
    cmd = bridges.ArmCmd(tick=9, val=(0.0,) * bridges.NJOINTS).pack()

    class Sock:
        def __init__(self):
            self.calls = 0

        def settimeout(self, t):
            pass

        def recvfrom(self, n):
            self.calls += 1
            if self.calls == 1:
                raise ConnectionResetError(10054, "WSAECONNRESET")
            return cmd, ("127.0.0.1", 40000)

        def close(self):
            pass

    link = bridges.ArmLink("127.0.0.1", 0, 47002)
    link.sock.close()
    link.sock = Sock()
    got = link.recv_cmd(0.5)
    assert got is not None and got.tick == 9
    assert link.peer_ip == "127.0.0.1"


def test_a_failed_send_is_counted_not_raised():
    class Sock:
        def sendto(self, data, addr):
            raise OSError(10051, "network unreachable")

        def close(self):
            pass

    link = bridges.ArmLink("127.0.0.1", 0, 47002, peer_ip="127.0.0.1")
    link.sock.close()
    link.sock = Sock()
    link.send_state(_state())
    assert link.send_errors == 1
