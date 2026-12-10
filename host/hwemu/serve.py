"""Serve the emulated servo board over TCP, so something outside this process can drive it.
HOST ONLY. EMULATED DEVICE, HOST: no real servo is involved.

    python host/hwemu/serve.py --cal host/hwemu/hw_cal.example --listen 127.0.0.1:47010
    python host/hwemu/serve.py --cal host/hwemu/hw_cal.example --plant      # also move MuJoCo

The client sends servo-bus bytes and gets the board's reply bytes back after the time a real bus
would have taken. A QEMU guest reaches it with  -serial tcp:127.0.0.1:47010  (QEMU connects out
to this listener); on a Linux host a pty bridge such as socat does the same for a program that
wants a serial device. Neither of those has been run: see the hardware-day notes.

The listener is bound to loopback only. A different address needs --bind-any, because anyone who
can reach the port can move the simulated arm (and, with --plant, the simulation).
"""
import argparse
import ipaddress
import socket
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import servo_emu as se  # noqa: E402

DEFAULT_PORT = 47010
MAX_WAIT_S = 1.0     # a reply is never held longer than this, whatever the bus clock says


def _split(addr):
    host, _, port = addr.rpartition(":")
    return host or "127.0.0.1", int(port or DEFAULT_PORT)


def serve(board, host="127.0.0.1", port=DEFAULT_PORT, stop=None, ready=None, bind_any=False):
    """Accept one client at a time and run the board against the wall clock until stop is set."""
    if not bind_any and not ipaddress.ip_address(host).is_loopback:
        raise ValueError(f"{host} is not a loopback address; pass bind_any=True to allow it")
    stop = stop or threading.Event()
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
        # L44-05 (as SEC-10): on Windows SO_REUSEADDR lets a second process bind a port that is
        # already listening and take the guest's serial connection. There it is exclusive instead.
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
    else:
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    srv.listen(1)
    srv.settimeout(0.2)
    if ready is not None:
        ready(srv.getsockname()[1])
    try:
        while not stop.is_set():
            try:
                conn, _ = srv.accept()
            except socket.timeout:
                continue
            with conn:
                _session(board, conn, stop)
    finally:
        srv.close()


def _session(board, conn, stop):
    conn.settimeout(0.2)
    wall0 = time.monotonic_ns() - board.now_ns
    while not stop.is_set():
        try:
            data = conn.recv(256)
        except socket.timeout:
            board.idle_until(time.monotonic_ns() - wall0)    # the servos keep moving while idle
            continue
        except OSError:
            return
        if not data:
            return
        board.idle_until(time.monotonic_ns() - wall0)
        board.write(data)
        out = bytearray()
        t_last = board.now_ns
        while board.rx:
            t, b = board.rx.popleft()
            out.append(b)
            t_last = max(t_last, t)
        if out:
            wait = min(MAX_WAIT_S, (wall0 + t_last - time.monotonic_ns()) / 1e9)
            if wait > 0:
                time.sleep(wait)
            try:
                conn.sendall(bytes(out))
            except OSError:
                return


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--cal", default=str(Path(__file__).with_name("hw_cal.example")),
                    help="truth calibration of the emulated device (the driver has its own copy)")
    ap.add_argument("--listen", default=f"127.0.0.1:{DEFAULT_PORT}")
    ap.add_argument("--bind-any", action="store_true", help="allow a non-loopback address")
    ap.add_argument("--baud", type=int, default=1_000_000)
    ap.add_argument("--return-delay-us", type=float, default=150.0)
    ap.add_argument("--plant", action="store_true", help="move the MuJoCo arm from the servos")
    a = ap.parse_args(argv)

    truth = se.TruthCal.load(a.cal)
    # parked mid-range, where any sane calibration has the arm inside its limits
    q0 = [truth.to_unit(i, 0.5 * (c["min"] + c["max"])) for i, c in enumerate(truth.ch[:7])]
    sink, grip = None, 0.04
    if a.plant:
        from plant_sink import PlantSink      # puts host/plant on sys.path
        import cfg
        import plant as plant_mod
        pl = plant_mod.Plant(cfg.REPO / "data" / "demo_scene.xml")
        q0, grip = list(pl.state().q), pl.state().grip_m
        sink = PlantSink(pl, truth)
    board = se.build_board(truth, q0, grip, sink=sink, baud=a.baud,
                           return_delay_us=a.return_delay_us)
    host, port = _split(a.listen)
    print(f"emulated servo board (host) on {host}:{port}", flush=True)
    try:
        serve(board, host, port, bind_any=a.bind_any)
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
