"""The live link to the QNX guest: reads one snapshot from wfs-export (qnx/tools/wfs_export.c).

wfs-export runs inside the guest next to wfs-tree and lists what any user may read with `cat` and
`ls`. The bridge connects, reads one snapshot, and the guest closes the connection. This side only
reads: it never sends a byte (the exporter does not read from the peer at all). The wire format is
in the header of the C file; the snapshot is length-prefixed, so a file's own text can never look
like a section header, and everything that reaches the page still passes through clean() because
object names are vision-model labels.
"""
import re
import socket
import time

from dash_parse import clean, fmt_mass

MAGIC = b"WFSX 1\n"
END = b"end\n"
MAX_TOTAL = 192 * 1024               # the exporter's buffer is 160 KiB; more than this is not our peer
MAX_SECTION = 160 * 1024
MAX_NODES = 300
KEEP_EVENTS = 20
_HEAD = re.compile(rb"([a-z]{1,16}) (-1|\d{1,10})\n")
_UNAME = re.compile(r"^(\S+) (\S+) (\S+) (.*) (\S+)$")


def parse_snapshot(data):
    """bytes -> {section name: text, or None when the guest could not read that file}.
    Raises ValueError with a reason when the bytes are not a whole version-1 snapshot."""
    if not data.startswith(MAGIC):
        raise ValueError("no WFSX 1 header")
    parts, pos = {}, len(MAGIC)
    while True:
        if data.startswith(END, pos):
            return parts
        m = _HEAD.match(data, pos)
        if not m:
            raise ValueError("bad section header" if pos < len(data) else "cut short")
        name, n, pos = m.group(1).decode("ascii"), int(m.group(2)), m.end()
        if name in parts:
            raise ValueError("section %s twice" % name)
        if n < 0:
            parts[name] = None
            continue
        if n > MAX_SECTION:
            raise ValueError("section %s too long" % name)
        if len(data) < pos + n + 1 or data[pos + n:pos + n + 1] != b"\n":
            raise ValueError("section %s cut short" % name)
        parts[name] = data[pos:pos + n].decode("utf-8", "replace")
        pos += n + 1


def tree_rows(text):
    """The tree section -> the rows read_tree() gives for a directory (dash_sources.py)."""
    rows = []
    for line in (text or "").split("\n"):
        f = line.split("\t", 3)
        if len(f) != 4 or f[0] not in ("p", "o") or not f[3] or len(rows) >= MAX_NODES:
            continue
        path = f[3]
        obj = f[0] == "o"
        rows.append({"path": clean(path, 120), "name": clean(path.rsplit("/", 1)[-1], 48),
                     "depth": path.count("/"), "kind": "object" if obj else "place",
                     "mass": fmt_mass(f[2]) if obj else None,
                     "state": (clean(f[1], 16) or None) if obj else None})
    return rows


def describe(system):
    """The system section -> what the guest says it is: the uname line, and the target word the image
    builder passed. {} when the guest did not say."""
    if not system:
        return {}
    first, _, rest = system.partition("\n")
    out = {"line": clean(first, 120)}
    m = _UNAME.match(first)
    if m:
        out.update(sysname=clean(m.group(1), 16), release=clean(m.group(3), 24), machine=clean(m.group(5), 24))
    t = re.match(r"target ([a-z0-9-]{1,16})$", rest.strip())
    out["target"] = t.group(1) if t else None
    return out


def label_of(sys):
    """One honest line for the page. 'QNX 8.0 in QEMU' needs the guest to say QNX 8.0 and the image to say qemu."""
    if not sys or "sysname" not in sys:
        return "live: a guest that did not say what it is"
    rel = re.match(r"\d+\.\d+", sys["release"])
    what = "%s %s" % (sys["sysname"], rel.group(0) if rel else sys["release"])
    where = {"qemu": " in QEMU", "board": " on a board"}.get(sys.get("target"), "")
    return "live: " + what + where


def fetch(addr, timeout=2.0):
    """Everything the guest sends on one connection, or an OSError/ValueError. The deadline covers all
    of it, so a peer that drips bytes cannot hold a poll."""
    deadline = time.monotonic() + timeout
    data = bytearray()
    with socket.create_connection(addr, timeout=timeout) as s:
        while len(data) <= MAX_TOTAL:
            left = deadline - time.monotonic()
            if left <= 0:
                raise TimeoutError("no end of snapshot within %g s" % timeout)
            s.settimeout(left)
            b = s.recv(65536)
            if not b:
                break
            data += b
    if len(data) > MAX_TOTAL:
        raise ValueError("snapshot too long")
    return bytes(data)


class QnxSource:
    """A /world in the QNX guest, through wfs-export. read() has the same shape as WorldSource.read()
    and returns None while the guest cannot be read; `problem` then says why, in words."""

    def __init__(self, addr, timeout=2.0):
        self.addr, self.timeout = addr, timeout
        self.problem = None
        self.system = {}

    def _peer(self):
        return "%s:%d" % self.addr

    def _fail(self, e):
        p = self._peer()
        if isinstance(e, ConnectionRefusedError):
            return "nothing is listening at %s: is the guest up and wfs-export running?" % p
        if isinstance(e, (TimeoutError, socket.timeout)):
            return "no answer from %s within %g s: is the guest up and wfs-export running?" % (p, self.timeout)
        if isinstance(e, ValueError):
            return "%s answered, but not with a wfs-export snapshot (%s)" % (p, e)
        return "cannot reach %s: %s" % (p, e.strerror or type(e).__name__)

    def read(self, t=None):
        try:
            parts = parse_snapshot(fetch(self.addr, self.timeout))
        except (OSError, ValueError) as e:
            self.problem = clean(self._fail(e), 160)
            return None
        self.system = describe(parts.get("system"))
        status = parts.get("status")
        if not status or not status.strip():
            self.problem = "the guest answers, but /world/.wfs/status cannot be read: is wfs-tree serving /world?"
            return None
        self.problem = None
        events = [ln for ln in (parts.get("events") or "").split("\n") if ln.strip()]
        return {"status": status, "timing": parts.get("timing"), "why": parts.get("why"),
                "events": events[-KEEP_EVENTS:], "tree": tree_rows(parts.get("tree")),
                "clock": clean(parts.get("clock") or "", 8) or time.strftime("%H:%M:%S")}
