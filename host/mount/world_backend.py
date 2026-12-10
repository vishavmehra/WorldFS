"""The one small interface the host bridges use to reach /world, and the plain-directory version of it.

Every bridge (the WebDAV mount in davserver.py, the REST service in host/rest, the ROS 2 node in
host/ros2) talks to the world through the five methods of World and nothing else, so a bridge can be
tested against any tree, and "mount anything" means "write these five methods":

    stat(path)        -> Entry                  what is at path
    listdir(path)     -> [Entry]                what is in the place or object at path, sorted
    read(path, limit) -> bytes                  a property or control file, at most limit bytes
    move(src, dst)    -> None                   one rename; raises WorldError with the errno name
    why()             -> str                    the last refusal's sentence (.wfs/why), or ""

A path is a relative string such as "shelf/upper/gear" or "shelf/upper/gear/.pose"; "" is the root.
Anything else is refused before any file is touched: a leading "/", a backslash or a colon (a Windows
drive or stream), "." or ".." as a segment, an empty segment, a segment of more than 64 characters,
a segment with a character outside A-Z a-z 0-9 . _ + -, a segment that ends in a dot, and (on
Windows) a segment that names a device. A path that resolves, through a symbolic link or a junction,
to a place outside the tree is refused as well.

Standard library only. VERIFY with QNX: how a laptop reaches /world (a network mount of the QNX
machine, or this module run on a machine that can see it). Until that is settled DirWorld reads an
ordinary directory, which is also what the tests use.
"""
import errno
import os
import re
import threading

SEGMENT = re.compile(r"[A-Za-z0-9._+-]{1,64}")      # FS-6 names, the dot-files, lost+found
DEVICE = re.compile(r"(con|prn|aux|nul|com[1-9]|lpt[1-9])(\..*)?", re.I)
MAX_DEPTH = 8
MAX_ENTRIES = 1000          # a listing is cut here; the tree holds a few hundred names at most
READ_MAX = 1 << 20          # bytes of one property read (a thumbnail is the biggest property)
WHY_MAX = 300               # characters of a refusal sentence passed on

# errno name -> HTTP status, shared by every bridge. The names are filesystem-spec 8.1.
HTTP_STATUS = {
    "EPERM": 403, "EACCES": 403, "EROFS": 403, "EMLINK": 403,
    "ENOENT": 404, "EINVAL": 400, "EEXIST": 412, "ENOTDIR": 409, "ENOTEMPTY": 409,
    "EISDIR": 405, "EFBIG": 413, "ENOSPC": 507, "ERANGE": 422, "EHOSTUNREACH": 422, "EBUSY": 423,
    "ESTALE": 503, "ECANCELED": 503, "EAGAIN": 503, "EINTR": 503, "EIO": 500,
}


def http_status(name):
    """The HTTP status for an errno name. An errno the spec does not list is a server fault (500)."""
    return HTTP_STATUS.get(name, 500)


class WorldError(Exception):
    """A refusal or a failure, with the errno name the tree gave and the sentence from .wfs/why."""

    def __init__(self, name, why=""):
        super().__init__(f"{name}: {why}" if why else name)
        self.name, self.why = name, why


class Entry:
    """One name in the tree. kind: "place", "object" (a directory with a .class file) or "property"."""
    __slots__ = ("name", "kind", "size", "mtime", "ctime")

    def __init__(self, name, kind, size=0, mtime=0.0, ctime=0.0):
        self.name, self.kind, self.size, self.mtime, self.ctime = name, kind, size, mtime, ctime

    @property
    def is_dir(self):
        return self.kind != "property"

    def as_dict(self):
        return {"name": self.name, "kind": self.kind, "size": self.size, "mtime": self.mtime}


class World:
    """The interface. Subclass it and the bridges will serve whatever it describes."""

    def stat(self, path):
        raise NotImplementedError

    def listdir(self, path):
        raise NotImplementedError

    def read(self, path, limit=READ_MAX):
        raise NotImplementedError

    def move(self, src, dst):
        raise NotImplementedError

    def why(self):
        return ""


def split_path(path):
    """The segments of a world path, or WorldError EINVAL. "" is the root: no segments."""
    if not isinstance(path, str) or len(path) > 512 or path.startswith("/"):
        raise WorldError("EINVAL", "a path is written without a leading slash")
    if path == "":
        return ()
    parts = tuple(path.split("/"))
    if len(parts) > MAX_DEPTH:
        raise WorldError("EINVAL", "the path is too deep")
    for seg in parts:
        if (not SEGMENT.fullmatch(seg) or seg in (".", "..") or seg.endswith(".")
                or (os.name == "nt" and DEVICE.fullmatch(seg))):
            raise WorldError("EINVAL", "that is not a name in the tree")
    return parts


def clean_why(text):
    """One line of printable ASCII, cut to WHY_MAX: the sentence goes into HTTP bodies and XML."""
    one = " ".join(text.split())
    return "".join(c for c in one if " " <= c <= "~").strip()[:WHY_MAX]


def name_of(oserr):
    """The errno name of an OSError, e.g. "EFBIG"; "EIO" for one the table does not know."""
    return errno.errorcode.get(oserr.errno, "EIO") if oserr.errno else "EIO"


class DirWorld(World):
    """/world, or any directory laid out like it: a place is a directory, an object is a directory
    with a .class file, a property is a dot-file. move() is one os.rename: on the real tree it blocks
    until the camera has confirmed the move and the tree's errno comes back as the OSError."""

    def __init__(self, root):
        self.root = os.path.realpath(root)
        self._norm = os.path.normcase(self.root)
        self._lock = threading.Lock()       # one move at a time, as the arm does one move at a time

    # -- paths ------------------------------------------------------------------------------
    def _inside(self, real):
        r = os.path.normcase(real)
        return r == self._norm or r.startswith(self._norm.rstrip(os.sep) + os.sep)

    def _full(self, path):
        """The absolute file name for a world path; WorldError if it is not one or it escapes."""
        full = os.path.join(self.root, *split_path(path))
        # ponytail: check-then-use. A link swapped between this realpath and the open could still
        # escape. Nothing in the tree lets a caller make a link out of /world (FS-67); close the gap
        # with O_NOFOLLOW opens on POSIX if the tree ever does.
        if not self._inside(os.path.realpath(full)):
            raise WorldError("EACCES", "that leads out of the tree")
        return full

    # -- the interface ----------------------------------------------------------------------
    def stat(self, path):
        full = self._full(path)
        try:
            st = os.stat(full)
        except OSError as e:
            raise WorldError(name_of(e)) from None
        return self._entry(os.path.basename(full) if path else "", full, st)

    @staticmethod
    def _entry(name, full, st):
        if os.path.isdir(full):
            kind = "object" if os.path.isfile(os.path.join(full, ".class")) else "place"
        else:
            kind = "property"
        return Entry(name, kind, st.st_size, st.st_mtime, st.st_ctime)

    def listdir(self, path):
        full = self._full(path)
        out = []
        try:
            with os.scandir(full) as it:
                for de in it:
                    if not SEGMENT.fullmatch(de.name) or de.name.endswith("."):
                        continue                    # a name the bridges would refuse is not shown
                    if not self._inside(os.path.realpath(de.path)):
                        continue                    # a link that leaves the tree is not shown
                    try:
                        out.append(self._entry(de.name, de.path, de.stat()))
                    except OSError:
                        continue                    # gone while listing
                    if len(out) >= MAX_ENTRIES:
                        break
        except NotADirectoryError:
            raise WorldError("ENOTDIR") from None
        except OSError as e:
            raise WorldError(name_of(e)) from None
        return sorted(out, key=lambda e: e.name)

    def read(self, path, limit=READ_MAX):
        full = self._full(path)
        if os.path.isdir(full):
            raise WorldError("EISDIR")
        # O_NONBLOCK: .wfs/events and a streaming .pose never end (FS-77), so a read takes what is
        # there and returns. Windows has no such flag; a plain file there is never a stream.
        flags = os.O_RDONLY | getattr(os, "O_NONBLOCK", 0) | getattr(os, "O_BINARY", 0)
        try:
            fd = os.open(full, flags)
        except OSError as e:
            raise WorldError(name_of(e)) from None
        chunks, total = [], 0
        try:
            while total < limit:
                try:
                    b = os.read(fd, min(65536, limit - total))
                except BlockingIOError:
                    break
                if not b:
                    break
                chunks.append(b)
                total += len(b)
        except OSError as e:
            raise WorldError(name_of(e)) from None
        finally:
            os.close(fd)
        return b"".join(chunks)

    def move(self, src, dst):
        s, d = self._full(src), self._full(dst)
        if not src or not dst:
            raise WorldError("EPERM", "the root cannot be moved or replaced")
        if d == s or d.startswith(s + os.sep):
            raise WorldError("EINVAL", "an object cannot be moved into itself")     # FS-55
        if not os.path.lexists(s):
            raise WorldError("ENOENT")
        # A rename onto an empty directory replaces it on an ordinary filesystem. Matter is never
        # replaced (FS-53): the destination must be free, whatever the tree would say.
        if os.path.lexists(d):
            raise WorldError("EEXIST", self._why_text())
        with self._lock:
            try:
                self._rename(s, d)
            except OSError as e:
                raise WorldError(name_of(e), self._why_text()) from None

    def _rename(self, s, d):
        os.rename(s, d)

    def _why_text(self):
        try:
            return clean_why(self.read(".wfs/why", 4096).decode("utf-8", "replace"))
        except WorldError:
            return ""

    def why(self):
        return self._why_text()
