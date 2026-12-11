"""Mount anything: a greenhouse that is not a directory, served by the same two bridges.

The WebDAV mount and the REST service reach a world through five methods (host/mount/
world_backend.py: stat, listdir, read, move, why). Below are those five, over a plain dict. Nothing
else is needed: serve it, and a file manager, curl or a script sees plants as folders and a refusal
as an error with a sentence.

    python codelab/greenhouse.py --bridge dav  --port 8782
    python codelab/greenhouse.py --bridge rest --port 8783

A plant is an object (a folder with .class); a place is a folder. Properties are dot-files. A plant
cannot be moved to a place colder than it can stand; the answer is ERANGE and the reason, the same
way the real tree answers a move it cannot make. This is a teaching world, not WorldFS.
"""
import argparse
import os
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
for sub in ("host/mount", "host/rest"):
    sys.path.insert(0, os.path.join(ROOT, sub))
import davserver                                          # noqa: E402
import rest_server                                        # noqa: E402
from world_backend import Entry, World, WorldError, split_path   # noqa: E402


class Greenhouse(World):
    def __init__(self):
        self.places = {"": 20, "bench": 18, "cold-frame": 4}       # place -> degrees C, as .temp
        self.plants = {"bench/basil": ("basil", 10), "bench/orchid": ("orchid", 15),
                       "cold-frame/kale": ("kale", 0)}             # plant -> (class, lowest C)
        self.last = ""                                             # the last refusal's sentence

    def _kind(self, path):
        split_path(path)
        if path in self.places:
            return "place"
        if path in self.plants:
            return "object"
        head, _, leaf = path.rpartition("/")
        if leaf in self._props(head):
            return "property"
        raise WorldError("ENOENT")

    def _props(self, path):
        if path in self.places:
            return {".temp": "%d C\n" % self.places[path]}
        if path in self.plants:
            name, low = self.plants[path]
            return {".class": name + "\n", ".min_temp": "%d C\n" % low}
        return {}

    def stat(self, path):
        kind = self._kind(path)
        size = len(self.read(path)) if kind == "property" else 0
        return Entry(path.rpartition("/")[2], kind, size)

    def listdir(self, path):
        if self._kind(path) == "property":
            raise WorldError("ENOTDIR")
        names = {p.rpartition("/")[2]: "place" for p in self.places
                 if p and p.rpartition("/")[0] == path}
        names.update({p.rpartition("/")[2]: "object" for p in self.plants
                      if p.rpartition("/")[0] == path})
        names.update({n: "property" for n in self._props(path)})
        return [Entry(n, k, len(self._props(path).get(n, ""))) for n, k in sorted(names.items())]

    def read(self, path, limit=1 << 20):
        if self._kind(path) != "property":
            raise WorldError("EISDIR")
        head, _, leaf = path.rpartition("/")
        return self._props(head)[leaf].encode("ascii")[:limit]

    def move(self, src, dst):
        if not src or not dst:
            raise WorldError("EPERM", "the root cannot be moved or replaced")
        if self._kind(src) != "object":
            raise WorldError("EPERM", "only plants can be moved")
        parent = dst.rpartition("/")[0]
        if parent in self.plants:
            self._refuse("ENOTDIR",
                         "%s is not a place. Plants can be moved only into places." % parent)
        if parent not in self.places:
            raise WorldError("ENOENT")
        if dst in self.places or dst in self.plants:
            self._refuse("EEXIST", "%s is already there." % dst)
        name, low = self.plants[src]
        if self.places[parent] < low:
            self._refuse("ERANGE", "%s needs %d C or more; %s is %d C." %
                         (name, low, parent, self.places[parent]))
        self.plants[dst] = self.plants.pop(src)
        self.last = ""

    def _refuse(self, name, sentence):
        self.last = sentence
        raise WorldError(name, sentence)

    def why(self):
        return self.last


def main(argv=None):
    ap = argparse.ArgumentParser(description="a greenhouse, mounted through the WorldFS bridges")
    ap.add_argument("--bridge", choices=("dav", "rest"), default="dav")
    ap.add_argument("--port", type=int, default=8782)
    a = ap.parse_args(argv)
    maker = davserver.make_server if a.bridge == "dav" else rest_server.make_server
    srv = maker(Greenhouse(), "127.0.0.1", a.port)
    print("greenhouse (%s) on http://127.0.0.1:%d/" % (a.bridge, srv.server_port), flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
