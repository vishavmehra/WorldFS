"""Frames in their own process, so rendering can never stall the 1 kHz loop.

A colour-plus-depth render costs tens of milliseconds on the laptop, three orders of magnitude
more than a control tick. In one process the render holds the interpreter and the GL driver for
that long (measured: the state replies stopped for 62 ms), so the renderer is a separate spawned
process with its own MjModel, MjData, renderer and TCP frame server.

The plant sends (seq, t_ns, qpos) every 1/WFS_CAM_FPS of SIMULATED time, same schedule as the
in-process FramePump. Flow control is one frame in flight: the plant sends only after the
renderer has reported back, and otherwise drops the frame (seq gaps tell the client). A slow
render, a client that stops reading, or a dead renderer therefore cost frames, never plant time;
the pipe never holds more than one small message.

Pipe messages, child to plant: first ("ready", tcp_port) or ("error", text); afterwards the
number of connected clients, once after each frame and whenever it changes while idle.
Plant to child: (seq, t_ns, qpos), or None to stop. Latest wins if more than one is waiting.
"""
import multiprocessing

import mujoco

import cfg

IDLE_POLL_S = 0.05   # how often an idle renderer looks for a new client


def _serve(scene_path, host, port, conn):
    """Child entry point."""
    import bridges
    import camera
    import scene
    try:
        model = scene.load_model(scene_path)
        cam = camera.Camera(model)
        server = bridges.FrameServer(host, port)
        data = mujoco.MjData(model)
        # The first render costs about ten times a steady one (GL set-up on first use, the JPEG
        # codec: 0.7 to 0.9 s of CPU against 0.08 to 0.12 s). On a loaded host that was 5 to 13 s
        # of wall time before the first frame reached a client (BUG-024), so a client saw one late
        # frame and the plant was gone. Pay it here, before "ready", while nobody waits for a frame.
        cam.capture(data, 0, 0)
    except Exception as e:   # the GL context is the usual failure; say so, do not die silent
        conn.send(("error", f"{type(e).__name__}: {e}"))
        return
    conn.send(("ready", server.port))
    clients = 0
    try:
        while True:
            if not conn.poll(IDLE_POLL_S):
                if server.client_count() != clients:
                    clients = server.client_count()
                    conn.send(clients)
                continue
            job = conn.recv()
            while conn.poll(0):
                job = conn.recv()
            if job is None:
                return
            seq, t_ns, qpos = job
            data.qpos[:] = qpos
            server.broadcast(cam.capture(data, seq, t_ns))
            clients = server.client_count()
            conn.send(clients)
    except (EOFError, OSError):   # the plant is gone
        return
    finally:
        server.close()


class RenderPump:
    """Same tick() contract as plant.FramePump, with the render in a spawned process."""

    def __init__(self, plant, scene_path, host="127.0.0.1", port=47003, start_timeout_s=60.0):
        self.plant = plant
        self._period_s = 1.0 / cfg.get("WFS_CAM_FPS")
        self._next_s = 0.0
        self._seq = 0
        self._busy = False
        self.clients = 0
        self.sent = 0
        self.dropped = 0
        self.alive = True
        ctx = multiprocessing.get_context("spawn")
        self._conn, child = ctx.Pipe()
        self._proc = ctx.Process(target=_serve, args=(str(scene_path), host, port, child),
                                 daemon=True)
        self._proc.start()
        child.close()
        try:
            if not self._conn.poll(start_timeout_s):
                raise RuntimeError("render process did not start")
            kind, value = self._conn.recv()
            if kind != "ready":
                raise RuntimeError(f"render process failed: {value}")
        except (EOFError, OSError):
            self.close()
            raise RuntimeError("render process exited while starting") from None
        except RuntimeError:
            self.close()
            raise
        self.port = value

    def poll(self):
        """Take in what the renderer has said: its client count, and that it is idle again."""
        try:
            while self._conn.poll(0):
                self.clients = self._conn.recv()
                self._busy = False
        except (EOFError, OSError):
            self.alive = False

    def tick(self):
        p = self.plant
        if not self.alive or p.sim_time_s < self._next_s:
            return
        self._next_s += self._period_s
        self.poll()
        if self.clients == 0 or not self.alive:
            return
        seq = self._seq
        self._seq += 1
        if self._busy:
            self.dropped += 1   # the renderer is behind: drop the frame, never wait for it
            return
        try:
            self._conn.send((seq, int(round(p.sim_time_s * 1e9)), p.data.qpos.copy()))
        except (EOFError, OSError):
            self.alive = False
            return
        self._busy = True
        self.sent += 1

    def close(self):
        try:
            self._conn.send(None)
        except (EOFError, OSError):
            pass
        self._proc.join(2.0)
        if self._proc.is_alive():
            self._proc.terminate()
        self._conn.close()
