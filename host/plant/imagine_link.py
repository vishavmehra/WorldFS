"""Imagination (P1-5), the wire: one UDP datagram in, one back, a rollout in between.

qnx/imagine/imagine.c writes a placement request (wfs_msg_imagine_req_t, imagine.REQ_SIZE bytes) and
sends it here; host/plant/imagine.py runs it in MuJoCo; the reply (wfs_msg_imagine_reply_t,
imagine.REPLY_SIZE bytes) goes back to the address the request came from. The referee on the QNX
side waits a bounded time and approves the placement if no reply comes (imagination can only add a
refusal), so everything that goes wrong here is a missing reply and never an approval.

This runs as its own process, not inside the plant's tick loop: a rollout is a few hundred to a few
thousand MuJoCo steps and must not delay a state reply to the arm driver.

  python host/plant/imagine_link.py [--bind 127.0.0.1] [--port 47006]

Port: the environment's WFS_IMAGINE_PORT, else the one in qnx/imagine/imagine.h (47006; 47005
is the plant actuator port). Prints one line, "LISTENING <host>:<port>", once the socket is
bound, then answers until it is stopped.

The reply should leave from the address the request was sent to, so --bind is the address the asker
uses (as plant.py's --bind is), not 0.0.0.0. Not tried through the QEMU network yet.

Datagrams come from another machine and are not trusted (as in bridges.ArmLink):
  - a datagram that is not exactly REQ_SIZE bytes is dropped and counted in `bad`, and is not
    answered, so that no short datagram can draw a longer reply;
  - one of the right size is always answered: with the measurements, or EINVAL (type, version or a
    value is wrong) or EIO (the engine could not finish), each carrying the request's own req_id.
Requests are served one at a time, in arrival order. A reply that comes after the asker gave up
carries the old req_id, and the asker must discard it.

Numbers this file reports (`last_ms`, `max_ms`) are HOST wall-clock numbers. They say nothing about
timing on QNX.
"""
import argparse
import os
import socket
import sys
import time

import imagine

DEFAULT_PORT = imagine.PORT
_RECV_BYTES = 2048          # room for REQ_SIZE and a margin, so an oversize datagram is seen as one


class ImagineLink:
    """The UDP socket and the loop around imagine.answer."""

    def __init__(self, host="127.0.0.1", port=DEFAULT_PORT):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind((host, port))
        self.host = host
        self.port = self.sock.getsockname()[1]
        self.served = 0         # requests answered with measurements
        self.refused = 0        # requests answered with an errno (EINVAL, EIO)
        self.bad = 0            # datagrams dropped for their size
        self.lost = 0           # replies that could not be sent
        self.last_ms = 0.0
        self.max_ms = 0.0

    def serve_once(self, timeout=None):
        """Handle one datagram. Returns True if a reply was sent, False if a datagram was dropped
        or its reply could not be sent, None if nothing arrived within timeout seconds."""
        self.sock.settimeout(timeout)
        try:
            buf, peer = self.sock.recvfrom(_RECV_BYTES)
        except (socket.timeout, BlockingIOError):
            return None
        except ConnectionResetError:
            return False        # Windows: ICMP "port unreachable" from an earlier reply
        except OSError:
            self.bad += 1       # Windows: a datagram bigger than the buffer
            return False
        if len(buf) != imagine.REQ_SIZE:
            self.bad += 1
            return False
        t0 = time.perf_counter()
        reply = imagine.answer(buf)
        self.last_ms = (time.perf_counter() - t0) * 1000.0
        self.max_ms = max(self.max_ms, self.last_ms)
        # Count before sending: the asker may read the counters the moment its reply arrives.
        answered = imagine.parse_reply(reply)[1] == 0
        if answered:
            self.served += 1
        else:
            self.refused += 1
        try:
            self.sock.sendto(reply, peer)
        except OSError:
            if answered:
                self.served -= 1
            else:
                self.refused -= 1
            self.lost += 1
            return False
        return True

    def serve_forever(self, stop=None, poll_s=0.2):
        """Answer until stop (anything with is_set()) is set. Without one, until interrupted."""
        while stop is None or not stop.is_set():
            self.serve_once(poll_s)

    def close(self):
        self.sock.close()


def main(argv=None):
    ap = argparse.ArgumentParser(description="WorldFS imagination: rollout service (UDP)")
    ap.add_argument("--bind", default="127.0.0.1")
    ap.add_argument("--port", type=int,
                    default=int(os.environ.get("WFS_IMAGINE_PORT", DEFAULT_PORT)),
                    help="0 asks the system for a free port")
    a = ap.parse_args(argv)
    if not 0 <= a.port <= 65535:
        print("config error: the port must be from 0 to 65535", file=sys.stderr)
        return 2
    try:
        link = ImagineLink(a.bind, a.port)
    except OSError as e:
        print(f"imagine: cannot listen on {a.bind}:{a.port}: {e}", file=sys.stderr)
        return 1
    print(f"LISTENING {link.host}:{link.port}", flush=True)
    try:
        link.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        link.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
