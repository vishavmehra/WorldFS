"""Wire formats and sockets between the plant and the QNX side (technical-doc 6.2 and 6.4).

Record layouts are byte for byte the structs in qnx/common/ipc.h (the struct formats below are
the ones quoted in that header's comments; tests/py/test_bridge_formats.py checks both). All
little-endian, no padding.

  UDP  ArmLink     wfs_arm_cmd_t in, wfs_arm_state_t out, one datagram each way per tick
  TCP  FrameServer wfs_frame_hdr_t, then JPEG colour, then raw uint16 millimetre depth
"""
import math
import socket
import struct
import threading
from dataclasses import dataclass

IPC_VERSION = 2
MSG_ARM_STATE = 0x0440
MSG_ARM_CMD = 0x0441
NJOINTS = 7

ARM_STATE_FMT = "<HHIII22d"
ARM_CMD_FMT = "<HHIII9d"
FRAME_HDR_FMT = "<IHHHHIQII4f7d"
ARM_STATE_SIZE = struct.calcsize(ARM_STATE_FMT)
ARM_CMD_SIZE = struct.calcsize(ARM_CMD_FMT)
FRAME_HDR_SIZE = struct.calcsize(FRAME_HDR_FMT)

FRAME_MAGIC = 0x46534657
FRAME_VERSION = 1
ENC_JPEG = 0x1
ENC_DEPTH_PNG16 = 0x2
ENC_DEPTH_RAW16 = 0x4

F_ENABLED = 0x1
F_BRAKED = 0x2
F_FAULT = 0x4
F_GRIP_CONTACT = 0x8
F_REJECTED = 0x10

MODE_TORQUE = 0
MODE_POSITION = 1


@dataclass
class ArmCmd:
    """wfs_arm_cmd_t. val is torques (N*m) or positions (rad), by mode."""
    tick: int = 0
    mode: int = MODE_POSITION
    val: tuple = (0.0,) * NJOINTS
    grip_target_m: float = 0.0
    grip_force_n: float = 0.0
    req_id: int = 0

    def pack(self):
        return struct.pack(ARM_CMD_FMT, MSG_ARM_CMD, IPC_VERSION, self.req_id, self.tick,
                           self.mode, *self.val, self.grip_target_m, self.grip_force_n)

    @classmethod
    def unpack(cls, buf):
        """Raise ValueError for anything a peer must not be trusted to send."""
        if len(buf) != ARM_CMD_SIZE:
            raise ValueError(f"arm cmd: {len(buf)} bytes, want {ARM_CMD_SIZE}")
        t, ver, req_id, tick, mode, *rest = struct.unpack(ARM_CMD_FMT, buf)
        if t != MSG_ARM_CMD or ver != IPC_VERSION:
            raise ValueError(f"arm cmd: type {t:#x} version {ver}")
        if mode not in (MODE_TORQUE, MODE_POSITION):
            raise ValueError(f"arm cmd: mode {mode}")
        if not all(math.isfinite(x) for x in rest):
            raise ValueError("arm cmd: non-finite value")
        return cls(tick, mode, tuple(rest[:NJOINTS]), rest[NJOINTS], rest[NJOINTS + 1], req_id)


@dataclass
class ArmState:
    """wfs_arm_state_t. tick is the plant's own tick counter; req_id echoes the command."""
    tick: int = 0
    flags: int = F_ENABLED
    q: tuple = (0.0,) * NJOINTS
    qd: tuple = (0.0,) * NJOINTS
    tau: tuple = (0.0,) * NJOINTS
    grip_m: float = 0.0
    req_id: int = 0

    def pack(self):
        return struct.pack(ARM_STATE_FMT, MSG_ARM_STATE, IPC_VERSION, self.req_id, self.tick,
                           self.flags, *self.q, *self.qd, *self.tau, self.grip_m)

    @classmethod
    def unpack(cls, buf):
        if len(buf) != ARM_STATE_SIZE:
            raise ValueError(f"arm state: {len(buf)} bytes, want {ARM_STATE_SIZE}")
        t, ver, req_id, tick, flags, *rest = struct.unpack(ARM_STATE_FMT, buf)
        if t != MSG_ARM_STATE or ver != IPC_VERSION:
            raise ValueError(f"arm state: type {t:#x} version {ver}")
        n = NJOINTS
        return cls(tick, flags, tuple(rest[:n]), tuple(rest[n:2 * n]), tuple(rest[2 * n:3 * n]),
                   rest[3 * n], req_id)


def pack_frame(seq, t_ns, width, height, intrinsics, pose, jpeg, depth_raw16):
    """One TCP frame record. intrinsics = (fx, fy, cx, cy); pose = (p[3], q[4] as w,x,y,z)."""
    p, q = pose
    head = struct.pack(FRAME_HDR_FMT, FRAME_MAGIC, FRAME_VERSION, ENC_JPEG | ENC_DEPTH_RAW16,
                       width, height, seq, t_ns, len(jpeg), len(depth_raw16), *intrinsics,
                       *p, *q)
    return head + jpeg + depth_raw16


def unpack_frame(buf):
    """Inverse of pack_frame; returns a dict. Raises ValueError on a bad header or length."""
    if len(buf) < FRAME_HDR_SIZE:
        raise ValueError("frame: short header")
    f = struct.unpack(FRAME_HDR_FMT, buf[:FRAME_HDR_SIZE])
    if f[0] != FRAME_MAGIC or f[1] != FRAME_VERSION:
        raise ValueError(f"frame: magic {f[0]:#x} version {f[1]}")
    color_len, depth_len = f[7], f[8]
    if len(buf) != FRAME_HDR_SIZE + color_len + depth_len:
        raise ValueError("frame: length does not match the header")
    body = buf[FRAME_HDR_SIZE:]
    return {"encoding": f[2], "width": f[3], "height": f[4], "seq": f[5], "t_ns": f[6],
            "intrinsics": f[9:13], "pose": (f[13:16], f[16:20]),
            "jpeg": body[:color_len], "depth": body[color_len:]}


class ArmLink:
    """UDP link. Commands arrive on cmd_port; state goes to the sender's address, state_port.

    Datagrams that are the wrong size, type, version or mode, or hold NaN or inf, are counted
    in `bad` and dropped: the sender is another machine and is not trusted.

    peer_ip: where states go before any command has arrived. Without it the plant speaks only
    to a peer it has heard, and a driver that waits for the first state before it sends the
    first command never hears anything (measured in QEMU on the laptop: no state ever
    arrived, the stop never cleared). A command that arrives still re-learns the peer.
    """

    def __init__(self, host="127.0.0.1", cmd_port=47001, state_port=47002, peer_ip=None):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind((host, cmd_port))
        self.port = self.sock.getsockname()[1]
        self.state_port = state_port
        self.peer_ip = peer_ip
        self.bad = 0
        self.send_errors = 0

    def recv_cmd(self, timeout=None):
        """Return the next valid ArmCmd, or None if none arrives within timeout seconds."""
        self.sock.settimeout(timeout)
        while True:
            try:
                buf, (ip, _) = self.sock.recvfrom(2048)
            except (socket.timeout, BlockingIOError):
                return None
            except ConnectionResetError:
                continue    # Windows: ICMP "port unreachable" for a state sent to a closed port
            try:
                cmd = ArmCmd.unpack(buf)
            except ValueError:
                self.bad += 1
                continue
            self.peer_ip = ip
            return cmd

    def send_state(self, state):
        if self.peer_ip is not None:
            try:
                self.sock.sendto(state.pack(), (self.peer_ip, self.state_port))
            except OSError:
                self.send_errors += 1   # the peer's network is down: the next state tries again

    def close(self):
        self.sock.close()


class FrameServer:
    """TCP server that pushes every frame record to every connected client."""

    def __init__(self, host="127.0.0.1", port=47003, send_timeout_s=2.0):
        self._srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._srv.bind((host, port))
        self._srv.listen(4)
        self.port = self._srv.getsockname()[1]
        self._send_timeout_s = send_timeout_s
        self._clients = []
        self._lock = threading.Lock()
        threading.Thread(target=self._accept_loop, daemon=True).start()

    def _accept_loop(self):
        while True:
            try:
                conn, _ = self._srv.accept()
            except OSError:
                return
            conn.settimeout(self._send_timeout_s)
            with self._lock:
                self._clients.append(conn)

    def client_count(self):
        with self._lock:
            return len(self._clients)

    def broadcast(self, payload):
        with self._lock:
            clients = list(self._clients)
        for c in clients:
            try:
                c.sendall(payload)
            except OSError:  # gone or too slow: drop it, the plant must not stall
                with self._lock:
                    self._clients.remove(c)
                c.close()

    def close(self):
        self._srv.close()
        with self._lock:
            for c in self._clients:
                c.close()
            self._clients.clear()
