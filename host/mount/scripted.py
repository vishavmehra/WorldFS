"""A scripted tree for the bridges: laid out like /world, answering moves the way the tree does.

It is the world the dashboard already scripts (the scenario in host/dashboard at second 0: the same
places, the same objects, the same masses, the same status text), written out as plain directories,
plus the three refusals the kitting bench is built around. Nothing here is measured: the masses are
the scripted ones. Use it to try a bridge, a codelab step or a test with no QNX and no plant.

A move is refused, with the errno and the sentence the tree gives (content.md 4.2) when:
    the object is the motor            EFBIG    "motor is about 3.1 kg (estimated, treated as 4.7 kg)..."
    the object is the solvent          EACCES   "solvent belongs to stock:supervisor with mode 0770..."
    the destination parent is an object  ENOTDIR "{dst} is not a place. Objects can be moved only into places."
Every other move is one os.rename. A refusal writes the sentence to .wfs/why; a move that works empties it.
"""
import errno
import getpass
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "dashboard"))
import dash_fake as script                                # noqa: E402
from world_backend import DirWorld                        # noqa: E402

S_MOTOR = script.scenario(20.0)["why"].strip()         # the scripted refusal sentence for the motor
S_SOLVENT = "solvent belongs to stock:supervisor with mode 0770. You are %s (groups: stock)."
S_NOT_A_PLACE = "%s is not a place. Objects can be moved only into places."


def _write(path, text):
    with open(path, "w", encoding="ascii", newline="\n") as f:
        f.write(text)


def _kg(mass):
    """"310 g" or "3.1 kg" -> kilograms as the .mass file writes them."""
    value, unit = mass.split()
    return float(value) / (1000.0 if unit == "g" else 1.0)


def materialise(root, t=0.0):
    """Write the scripted tree at second t of the dashboard's script (default: before any move)."""
    raw = script.scenario(t)
    ctl = os.path.join(root, ".wfs")
    os.makedirs(ctl, exist_ok=True)
    _write(os.path.join(ctl, "status"), raw["status"])
    _write(os.path.join(ctl, "timing"), raw["timing"])
    _write(os.path.join(ctl, "why"), raw["why"])
    _write(os.path.join(ctl, "events"), "".join(e + "\n" for e in raw["events"]))
    for row in raw["tree"]:
        d = os.path.join(root, *row["path"].split("/"))
        os.makedirs(d, exist_ok=True)
        if row["kind"] == "object":
            _write(os.path.join(d, ".class"), row["name"] + "\n")
            _write(os.path.join(d, ".mass"), "%.3f kg (estimated)\n" % _kg(row["mass"]))
            _write(os.path.join(d, ".state"), (row["state"] or "visible") + "\n")


class ScriptedWorld(DirWorld):
    def _rename(self, s, d):
        name = os.path.basename(s)
        parent = os.path.dirname(d)
        if name == "motor":
            return self._refuse(errno.EFBIG, S_MOTOR)
        if name == "solvent":
            return self._refuse(errno.EACCES, S_SOLVENT % getpass.getuser())
        if os.path.isfile(os.path.join(parent, ".class")):
            rel = os.path.relpath(parent, self.root).replace(os.sep, "/")
            return self._refuse(errno.ENOTDIR, S_NOT_A_PLACE % rel)
        os.rename(s, d)
        _write(os.path.join(self.root, ".wfs", "why"), "")

    def _refuse(self, num, sentence):
        _write(os.path.join(self.root, ".wfs", "why"), sentence + "\n")
        raise OSError(num, os.strerror(num))


def open_scripted(t=0.0):
    """(world, cleanup): a ScriptedWorld over a private temporary directory, and what removes it."""
    root = tempfile.mkdtemp(prefix="wfs-scripted-")
    materialise(root, t)
    return ScriptedWorld(root), lambda: shutil.rmtree(root, ignore_errors=True)


def main(argv=None):
    """`python scripted.py DIR`: write the scripted tree into an empty or new DIR and leave it."""
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 1 or args[0].startswith("-"):
        print("usage: scripted.py DIR   (writes the scripted tree into DIR)", file=sys.stderr)
        return 2
    if os.path.isdir(args[0]) and os.listdir(args[0]):
        print("scripted: %s is not empty" % args[0], file=sys.stderr)
        return 2
    materialise(args[0])
    print("scripted tree (not WorldFS) written to %s" % args[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
