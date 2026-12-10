"""The plant's side of the door and switch messages (P1-6, P1-7): takes a command, applies it to
the simulated scene, answers it, and reports the table of states.

The layouts are the ones proposed in qnx/referee/actuate_msg.h (the type codes, the three structs).
tests/py/test_actuate_cmd.py compares them with the sizes and offsets the compiler gives that
header, so the two cannot drift apart unseen.

What a command does here:
  - it is applied to the model through actuate.ActuatorSet: a door gets a new position target, a
    lamp's light is switched, a turntable gets a new speed target;
  - a command the plant cannot apply changes nothing at all: no control value, no light, no
    colour is touched (a refusal is checked bit for bit against a run that never saw it);
  - the answer carries the state the plant MEASURES afterwards, not the state asked for. A door
    that was told to open still reads closed in its answer: it has not moved yet.

Refusals, in the order they are looked for:
  EINVAL  a size or version that is not this one, a kind that is neither door nor switch, a state
          the kind does not have (a door cannot be told "moving")
  ENOENT  no door or switch of that kind on that target
  EBUSY   the door is moving (qnx/tree/props_actuate.h says the same of a write to .door)
A datagram that is not an actuator command at all, or too short to say what it is, gets no answer.

Not a part of plant.Plant: the loop that steps the plant calls CommandSocket.poll() once a tick,
before the step, so a command lands between two steps and never inside one.
"""
import socket
import struct
import time
from collections import namedtuple

import actuate
from bridges import IPC_VERSION

# qnx/common/ipc.h and qnx/referee/actuate_msg.h
MSG_BASE = 0x0400
MSG_REPLY_BIT = 0x8000
MSG_ACTUATE_CMD = MSG_BASE + 0x42
MSG_ACTUATE_STATE = MSG_BASE + 0x43

HDR_FMT = "<HHI"                                  # type, version, req_id
CMD_FMT = HDR_FMT + "IIII"                        # target_id, kind, state, pad
REPLY_FMT = HDR_FMT + "iIII"                      # err, target_id, kind, state
STATE_FMT = HDR_FMT + actuate.ACTUATORS_FMT[1:]   # the whole wfs_actuators_t
HDR_SIZE = struct.calcsize(HDR_FMT)
CMD_SIZE = struct.calcsize(CMD_FMT)
REPLY_SIZE = struct.calcsize(REPLY_FMT)
STATE_SIZE = struct.calcsize(STATE_FMT)

# The values the QNX side sends and expects in err. VERIFY IN QNX 8.0: errno.h in the SDP's
# target include directory. tests/py/test_actuate_cmd.py checks them against the host compiler's,
# which is not the same check.
ENOENT, EBUSY, EINVAL = 2, 16, 22

DEFAULT_PORT = 47005                              # CONFIG-REQUEST: WFS_PLANT_ACTUATE_PORT
MAX_PER_POLL = 64                                 # datagrams one poll handles; the rest wait a tick
PEER_IDLE_S = 10.0                                # L44-03: how long the guest may be silent before
                                                  # a sender at another address can take the link

Reply = namedtuple("Reply", "req_id err target_id kind state")

_STATES = {actuate.KIND_DOOR: (actuate.DOOR_CLOSED, actuate.DOOR_OPEN),
           actuate.KIND_POWER: (actuate.POWER_OFF, actuate.POWER_ON)}


def pack_cmd(req_id, target_id, kind, state, version=IPC_VERSION):
    return struct.pack(CMD_FMT, MSG_ACTUATE_CMD, version, req_id, target_id, kind, state, 0)


def unpack_reply(raw):
    if len(raw) != REPLY_SIZE:
        raise ValueError(f"actuate reply: {len(raw)} bytes, want {REPLY_SIZE}")
    typ, ver, req_id, err, target_id, kind, state = struct.unpack(REPLY_FMT, raw)
    if typ != MSG_ACTUATE_CMD | MSG_REPLY_BIT or ver != IPC_VERSION:
        raise ValueError(f"actuate reply: type {typ:#x} version {ver}")
    return Reply(req_id, err, target_id, kind, state)


def unpack_state(raw):
    """(req_id, {(target_id, kind): state}) of a state message."""
    if len(raw) != STATE_SIZE:
        raise ValueError(f"actuate state: {len(raw)} bytes, want {STATE_SIZE}")
    typ, ver, req_id, n, _pad, *flat = struct.unpack(STATE_FMT, raw)
    if typ != MSG_ACTUATE_STATE or ver != IPC_VERSION or n > actuate.ACTUATE_MAX:
        raise ValueError(f"actuate state: type {typ:#x} version {ver} entries {n}")
    return req_id, {(flat[4 * i], flat[4 * i + 1]): flat[4 * i + 2] for i in range(n)}


def parse_ids(text):
    """{name: id} from "cabinet=3,lamp=9,mixer=11" (the form a command line or an environment
    variable carries). Raises ValueError for a name without an id, an id that is not a positive
    whole number, or a name that appears twice."""
    ids = {}
    for part in filter(None, (t.strip() for t in text.split(","))):
        name, eq, num = part.partition("=")
        name, num = name.strip(), num.strip()
        whole = num.isascii() and num.isdigit()
        if not eq or not name or not whole or int(num) == 0 or name in ids:
            raise ValueError(f"actuator id {part!r}: want name=number, once, number above 0")
        ids[name] = int(num)
    return ids


class CommandPort:
    """The messages, without a socket: handle() takes a datagram and gives the answer, and
    report_due() gives the state message when one is owed. `ids` maps the name of each door and
    switch of the scene to the id the rest of the system calls it by."""

    def __init__(self, acts, ids):
        self.acts, self.ids = acts, dict(ids)
        self._target = {}
        for kind, names in ((actuate.KIND_DOOR, acts.doors), (actuate.KIND_POWER, acts.powers)):
            for name in names:
                key = (self.ids[name], kind)
                if key in self._target:
                    raise ValueError(f"target {key[0]} has two actuators of kind {kind}")
                self._target[key] = name
        self.dropped = self.refused = self.applied = 0
        self._sent, self._cause, self._owed = None, 0, True

    def _measure(self, name, kind):
        read = self.acts.door_state if kind == actuate.KIND_DOOR else self.acts.power_state
        return read(name)

    def _judge(self, target_id, kind, state):
        """(err, name): err is 0 when the command may be applied."""
        if state not in _STATES.get(kind, ()):
            return EINVAL, None
        name = self._target.get((target_id, kind))
        if name is None:
            return ENOENT, None
        if kind == actuate.KIND_DOOR and self.acts.door_state(name) == actuate.DOOR_MOVING:
            return EBUSY, name
        return 0, name

    @staticmethod
    def _reply(req_id, err, target_id, kind, state):
        return struct.pack(REPLY_FMT, MSG_ACTUATE_CMD | MSG_REPLY_BIT, IPC_VERSION, req_id, err,
                           target_id, kind, state)

    def handle(self, raw):
        """The answer to one datagram, or None when it is not a command and gets none."""
        if len(raw) < HDR_SIZE or struct.unpack_from(HDR_FMT, raw)[0] != MSG_ACTUATE_CMD:
            self.dropped += 1
            return None
        _, version, req_id = struct.unpack_from(HDR_FMT, raw)
        if version != IPC_VERSION or len(raw) != CMD_SIZE:
            self.refused += 1
            return self._reply(req_id, EINVAL, 0, 0, 0)
        _, _, _, target_id, kind, state, _pad = struct.unpack(CMD_FMT, raw)
        err, name = self._judge(target_id, kind, state)
        if err == 0:
            if kind == actuate.KIND_DOOR:
                self.acts.set_door(name, state == actuate.DOOR_OPEN)
            else:
                self.acts.set_power(name, state == actuate.POWER_ON)
            self.applied += 1
            self._cause, self._owed = req_id, True
        else:
            self.refused += 1
        return self._reply(req_id, err, target_id, kind,
                           self._measure(name, kind) if name else 0)

    def resend(self):
        """Owe the whole table to whoever is listening (a new sender has just written)."""
        self._owed = True

    def report(self, req_id=0):
        """The state message: the whole table as it reads now."""
        head = struct.pack(HDR_FMT, MSG_ACTUATE_STATE, IPC_VERSION, req_id)
        return head + self.acts.pack(self.ids)

    def report_due(self):
        """The state message if one is owed (a command was applied, a sender is new, or a state
        changed since the last one went out), else None."""
        now = self.acts.states()
        if not self._owed and now == self._sent:
            return None
        msg = self.report(self._cause)
        self._sent, self._cause, self._owed = now, 0, False
        return msg


class CommandSocket:
    """A CommandPort on a UDP socket. Commands arrive from one sender; the answers and the state
    messages go to the address the last datagram that got an answer came from. The sender is not
    trusted: a datagram the port does not answer is counted and dropped, as bridges.ArmLink does."""

    def __init__(self, cmds, host="127.0.0.1", port=DEFAULT_PORT):
        self.cmds = cmds
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind((host, port))
        self.sock.setblocking(False)
        self.port = self.sock.getsockname()[1]
        self.peer = None
        self._peer_seen = 0.0
        self.foreign = 0                          # datagrams from another address, dropped unread

    def _admit(self, sender):
        """L44-03: once a peer has been answered, a datagram from another IP address is dropped
        before the plant sees it, until the peer has been silent for PEER_IDLE_S. A new port at the
        same address (the guest restarted) is the same peer."""
        if (self.peer is not None and sender[0] != self.peer[0]
                and time.monotonic() - self._peer_seen < PEER_IDLE_S):
            self.foreign += 1
            return False
        return True

    def _send(self, data):
        try:
            self.sock.sendto(data, self.peer)
        except OSError:
            pass                                  # the peer went away; the next datagram says so

    def poll(self):
        """Handle what has arrived (at most MAX_PER_POLL datagrams), then send the state message
        if one is owed. Never blocks. Returns the number of datagrams handled."""
        n = 0
        for _ in range(MAX_PER_POLL):
            try:
                raw, sender = self.sock.recvfrom(2048)
            except (BlockingIOError, InterruptedError):
                break
            except ConnectionResetError:          # Windows: an earlier answer bounced; not data
                continue
            n += 1
            if not self._admit(sender):
                continue
            reply = self.cmds.handle(raw)
            if reply is None:
                continue
            if sender != self.peer:
                self.peer = sender
                self.cmds.resend()
            self._peer_seen = time.monotonic()
            self._send(reply)
        if self.peer is not None:
            state = self.cmds.report_due()
            if state is not None:
                self._send(state)
        return n

    def close(self):
        self.sock.close()
