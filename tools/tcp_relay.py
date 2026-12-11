#!/usr/bin/env python3
"""A TCP relay for the QEMU bring-up: listen on one address, forward every connection to another.

Why it exists: the coprocessor (host/coproc/server.py) binds loopback only, on purpose, but the
QNX guest reaches Windows at the WSL adapter address (the guest's gateway), and wfs-eyes uses one
--host for both the plant's frame port and the coprocessor port. This relay listens on the adapter
address and hands each connection to 127.0.0.1. It is a test tool: no authentication, no limits
beyond a connection cap. Standard library only.

  tcp_relay.py --listen 192.168.208.1:47004 --to 127.0.0.1:47004
"""
import argparse
import socket
import threading

MAX_CONNECTIONS = 8   # bring-up tool: a handful of guest connections at most


def addr(text):
    host, port = text.rsplit(":", 1)
    return host, int(port)


def pipe(src, dst):
    try:
        while True:
            data = src.recv(65536)
            if not data:
                break
            dst.sendall(data)
    except OSError:
        pass
    finally:
        for s in (src, dst):
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass


def serve(client, target):
    try:
        upstream = socket.create_connection(target, timeout=5)
    except OSError:
        client.close()
        return
    upstream.settimeout(None)
    client.settimeout(None)
    t = threading.Thread(target=pipe, args=(upstream, client), daemon=True)
    t.start()
    pipe(client, upstream)
    t.join()
    client.close()
    upstream.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--listen", required=True)
    ap.add_argument("--to", required=True)
    a = ap.parse_args()
    srv = socket.socket()
    srv.bind(addr(a.listen))
    srv.listen(MAX_CONNECTIONS)
    print(f"relay: {a.listen} -> {a.to}", flush=True)
    gate = threading.BoundedSemaphore(MAX_CONNECTIONS)
    while True:
        c, peer = srv.accept()
        if not gate.acquire(blocking=False):
            c.close()
            continue

        def run(c=c):
            try:
                serve(c, addr(a.to))
            finally:
                gate.release()
        threading.Thread(target=run, daemon=True).start()


if __name__ == "__main__":
    main()
