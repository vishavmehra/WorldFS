"""The camera side of the bench, end to end on the host: the plant renders, wfs-eyes and wfs-scene read.

What runs is the real C: eyes_run_frame (geometry, label cache, crops, rate limit), the labeler's
own request and reply code, the frame and JPEG parsers, and wfs-scene's tracker, name table and
scene model, built into tests/py/eyes_render_shim.c and driven over a pipe. Only the seams the OS
fills are replaced (clock, arm pose, the socket to the coprocessor). The coprocessor on the other
end of that socket is the replay one: a ReplayPeer answers from host/coproc/replay.py's Cache the
way server.py does, a ServerPeer asks a real `server.py --mode replay` over TCP.

  chain = Chain(build_shim(), ReplayPeer(cache))
  scene = chain.settle(frame_path, q)          # frames until the names are given
  scene.objects                                # [Obj(id, name, cls, state, pos, parent, ...)]

Host only; nothing here is part of the QNX build. A measured time is a host time.
"""
import hashlib
import os
import shutil
import socket
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
COPROC = ROOT / "host" / "coproc"
sys.path.insert(0, str(COPROC))

import server  # noqa: E402  (host/coproc/server.py: the line parser and the reply builder)

BUILD = ROOT / "build" / "perception"
SHIM_SOURCES = """
tests/py/eyes_render_shim.c
qnx/eyes/pipeline.c qnx/eyes/labeler.c qnx/eyes/label_cache.c qnx/eyes/label_accept.c
qnx/eyes/coproc_client.c qnx/eyes/coproc_common.c qnx/eyes/coproc_label.c qnx/eyes/coproc_detect.c
qnx/eyes/detect.c qnx/eyes/rgbrec.c qnx/eyes/frame_rgb.c qnx/eyes/plane_ray.c
qnx/eyes/framerec.c qnx/eyes/sanitize.c qnx/eyes/sockline.c qnx/eyes/frame.c
qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c
qnx/eyes/color.c qnx/eyes/crop.c qnx/eyes/intake_colour.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c
qnx/eyes/handpub.c qnx/eyes/hand.c
qnx/plan/kin.c qnx/common/math3d.c
qnx/scene/world.c qnx/scene/places.c qnx/scene/tracker.c qnx/scene/scene_model.c
qnx/scene/relations.c qnx/scene/mass.c qnx/scene/verify.c qnx/scene/names.c
qnx/tree/places.c
""".split()
HEADER_DIRS = ["qnx/common", "qnx/eyes", "qnx/scene", "qnx/tree", "qnx/plan"]
CFLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-Iqnx/common", "-Iqnx/eyes"]

PLACES_FILE = ROOT / "data" / "worldfs.places"
CLASSES_FILE = ROOT / "data" / "class_properties.csv"


def have_gcc():
    return shutil.which("gcc") is not None


def _digest(paths):
    h = hashlib.sha256()
    for p in paths:
        h.update(p.read_bytes())
    return h.hexdigest()


def build_shim():
    """build/perception/eyes_render_shim(.exe), rebuilt only when a source or a header changed.
    An object is rebuilt when its source or any header of the directories it includes from
    changed; the objects are built two at a time."""
    BUILD.mkdir(parents=True, exist_ok=True)
    headers = sorted(h for d in HEADER_DIRS for h in (ROOT / d).glob("*.h"))
    head = _digest(headers + [ROOT / "tests" / "unit" / "ut.h"])
    objs, todo = [], []
    for src in SHIM_SOURCES:
        obj = BUILD / (src.replace("/", "_") + ".o")
        stamp = BUILD / (obj.name + ".stamp")
        want = hashlib.sha256((head + _digest([ROOT / src]) + " ".join(CFLAGS)).encode()).hexdigest()
        objs.append(obj)
        if not (obj.is_file() and stamp.is_file() and stamp.read_text() == want):
            todo.append((src, obj, stamp, want))

    def compile_one(job):
        src, obj, stamp, want = job
        done = subprocess.run(["gcc", *CFLAGS, "-c", src, "-o", str(obj)], cwd=ROOT,
                              capture_output=True, text=True)
        if done.returncode != 0:
            raise RuntimeError(f"{src}: {done.stderr[:2000]}")
        stamp.write_text(want)

    if todo:
        with ThreadPoolExecutor(max_workers=2) as pool:
            list(pool.map(compile_one, todo))
    exe = BUILD / ("eyes_render_shim" + (".exe" if os.name == "nt" else ""))
    newest = max(o.stat().st_mtime for o in objs)
    if todo or not exe.is_file() or exe.stat().st_mtime < newest:
        done = subprocess.run(["gcc", *map(str, objs), "-o", str(exe), "-lm", "-pthread"],
                              cwd=ROOT, capture_output=True, text=True)
        if done.returncode != 0:
            raise RuntimeError(f"link: {done.stderr[:2000]}")
    return exe


# ---- the coprocessor on the other end ---------------------------------------------------------

class ReplayPeer:
    """Answers a LABEL request from a replay Cache as server.py's handler does when it hands the
    cache the measured sizes of the request line (what a hosted source is given today)."""

    def __init__(self, cache):
        self.cache = cache
        self.asked = []

    def exchange(self, req):
        head, _, payload = req.partition(b"\n")
        parts = server.split_line(head + b"\n")
        parsed = server.parse_label(parts)
        if parsed is None:
            return "ERR malformed request"
        ident, shape, color, n = parsed
        png = payload[:n]
        self.asked.append((ident, shape, color, tuple(parts[3:6]), len(png)))
        return server.label_reply(self.cache, ident, shape, color, png,
                                  {"sizes": parts[3:6]}, server.hosted.mass_max_kg())

    def close(self):
        pass


class ServerPeer:
    """The same, through a real `server.py --mode replay --cache-dir DIR` over TCP."""

    def __init__(self, cache_dir):
        import re
        import threading
        self.proc = subprocess.Popen(
            [sys.executable, str(COPROC / "server.py"), "--port", "0", "--cache-dir",
             str(cache_dir)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        watchdog = threading.Timer(30, self.proc.kill)
        watchdog.start()
        line = self.proc.stdout.readline()
        watchdog.cancel()
        m = re.match(r"LISTENING 127\.0\.0\.1:(\d+) mode=replay", line)
        if not m:
            self.proc.kill()
            raise RuntimeError(f"server did not start: {line!r}")
        self.sock = socket.create_connection(("127.0.0.1", int(m.group(1))), timeout=10)
        self.f = self.sock.makefile("rb")
        self.asked = []

    def exchange(self, req):
        self.asked.append(req.partition(b"\n")[0].decode("ascii", "replace"))
        self.sock.sendall(req)
        return self.f.readline().decode("ascii").rstrip("\n")

    def close(self):
        try:
            self.sock.close()
        finally:
            self.proc.terminate()
            self.proc.wait(timeout=10)
            self.proc.stdout.close()


# ---- the chain ----------------------------------------------------------------------------------

@dataclass
class Obj:
    id: int
    name: str
    cls: str
    state: int
    pos: tuple
    parent: str
    size: tuple
    shape: int


@dataclass
class Result:
    named: int = 0
    objects: list = field(default_factory=list)
    records: list = field(default_factory=list)
    asks: int = 0


class Chain:
    """One wfs-eyes + wfs-scene, started cold. Frames go in with a clock, replies come back."""

    def __init__(self, exe, peer):
        self.peer = peer
        self.proc = subprocess.Popen([str(exe), str(PLACES_FILE), str(CLASSES_FILE)], cwd=ROOT,
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE)
        self.t_ns = 1_000_000_000
        self.log = []

    def close(self):
        try:
            self.proc.stdin.write(b"QUIT\n")
            self.proc.stdin.flush()
        except OSError:
            pass
        self.proc.stdin.close()
        self.proc.stdout.close()
        try:
            self.proc.wait(timeout=10)
        finally:
            self.proc.stderr.close()
            self.peer.close()

    def _line(self):
        raw = self.proc.stdout.readline()
        if not raw:
            err = self.proc.stderr.read().decode("utf-8", "replace")
            raise RuntimeError(f"the shim stopped: {err[:500]}")
        return raw

    def frame(self, rec_path, q, dt_ns=0):
        """One FRAME at the clock + dt. The coprocessor's answers are relayed on the way."""
        self.t_ns += dt_ns
        cmd = "FRAME %s %d %s\n" % (str(rec_path).replace("\\", "/"), self.t_ns,
                                    " ".join(f"{v:.9f}" for v in q))
        self.proc.stdin.write(cmd.encode("ascii"))
        self.proc.stdin.flush()
        res = Result()
        while True:
            raw = self._line()
            text = raw.decode("utf-8", "replace").rstrip("\r\n")
            if text == "END":
                return res
            if text.startswith("ASK "):
                n = int(text[4:])
                req = b""
                while len(req) < n:
                    chunk = self.proc.stdout.read(n - len(req))
                    if not chunk:
                        raise RuntimeError("the shim stopped in the middle of a request")
                    req += chunk
                reply = self.peer.exchange(req)
                self.proc.stdin.write(b"REPLY " + reply.encode("ascii", "replace") + b"\n")
                self.proc.stdin.flush()
            elif text.startswith("NAMED "):
                res.named = int(text[6:])
            elif text.startswith("OBJ "):
                f = text.split(" ")
                res.objects.append(Obj(int(f[1]), f[2], f[3], int(f[4]),
                                       (float(f[5]), float(f[6]), float(f[7])), f[8],
                                       (float(f[9]), float(f[10]), float(f[11])), int(f[12])))
            elif text.startswith("ASKS "):
                res.asks = int(text[5:])
            elif text.startswith("ERR "):
                raise RuntimeError(f"the shim refused the frame: {text}")
            elif text.startswith("REC "):
                res.records.append(text)
            self.log.append(text)

    def settle(self, rec_path, q, frames, dt_ns):
        """The same frame again and again, as a still scene looks to the camera, for `frames`
        frames dt_ns apart. Returns the last frame's result, with `named` the most names given on
        any one frame."""
        res, named = None, 0
        for _ in range(frames):
            res = self.frame(rec_path, q, dt_ns)
            named = max(named, res.named)        # the names are given once, on one frame
        res.named = named
        return res


# ---- the script's states --------------------------------------------------------------------

@dataclass
class State:
    """The bench after step `step` of the script (docs/walkthrough.md): which object stands where.
    where: {object name in the scene file: (place name, (x, y, z) of its centre in the bench
    frame, the plant's pose of it: x y z qw qx qy qz)}."""
    step: str
    where: dict


def script_states():
    """The scene before the script, and after every step of tests/dry/dry_script.WALKTHROUGH that the
    referee approves and the script means to work, in script order; the placements are the
    referee's own (the paper pass of the dry-run). Needs gcc (the planner is built for it)."""
    sys.path.insert(0, str(ROOT / "tests" / "dry"))
    import dry_move
    import dry_native
    import dry_script
    dry_native.native()
    plant = dry_move.fresh_plant()
    where = {}
    for ob in dry_move.World(plant).yaml["objects"]:
        (x, y, z), (qw, qx, qy, qz) = plant.object_pose(ob["name"])
        where[ob["name"]] = (ob["at"], (x, y, z, qw, qx, qy, qz))
    states = [State("start", dict(where))]
    for st, res in zip(dry_script.WALKTHROUGH, dry_script.paper_pass(dry_script.WALKTHROUGH)):
        if res.get("state") == "approved" and st.expect == "ok" and res.get("object"):
            where[res["object"]] = (st.dst, tuple(res["referee"]["placement"]))
            states.append(State(st.id, dict(where)))
    return states


class Bench:
    """The plant and its camera: put the objects of a State where it says, take a picture."""

    def __init__(self):
        import mujoco
        import camera
        import plant
        self.mujoco = mujoco
        self.plant = plant.Plant(ROOT / "data" / "warehouse_scene.xml")
        self.camera = camera.Camera(self.plant.model)
        self.q = [float(v) for v in self.plant.data.qpos[self.plant.qadr]]
        self.seq = 0

    def shoot(self, state, path):
        """Writes the frame record of the bench in `state` to path. Returns the arm's q."""
        d = self.plant.data
        for name, (_, pose) in state.where.items():
            a = self.plant.objects[name]
            d.qpos[a:a + 7] = pose
            d.qvel[self.plant.model.jnt_dofadr[self.plant.model.body_jntadr[
                self.mujoco.mj_name2id(self.plant.model, self.mujoco.mjtObj.mjOBJ_BODY, name)]]:][:6] = 0.0
        self.mujoco.mj_forward(self.plant.model, d)
        self.seq += 1
        Path(path).write_bytes(self.camera.capture(d, self.seq, 1_000_000_000))
        return self.q
