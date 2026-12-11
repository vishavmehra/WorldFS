"""Host half of the contract c_walkthrough_offline (I-16: the product runs with no model reachable).

Started by tests/contracts/c_walkthrough_offline.sh. Standard library only; it needs no key, no network
and no QNX. It does three things.

  check     the driver. Starts the coprocessor the way `make start` starts it (default mode, which
            must be replay), with every key and URL variable removed from the environment and
            with an offline guard installed in that process, then asks it for every answer the
            replay cache holds and compares each reply with the cache. Fails if the guard logged
            even one attempt to reach anything but this machine.
  serve     the child. Installs the guard, then runs host/coproc/server.py.
  selftest  the child that proves the guard is not a no-op: it tries to reach the outside
            and must be refused, and must still be able to talk to the loopback.

The guard is in-process: every connect, send-to, name look-up and process spawn that is not about
the loopback is refused and written to the log file. The operating system's own network is not
switched off (that would need privileges), so the guard is what makes "no outside" a measured
fact, and selftest is what shows the guard works.
"""
import ipaddress
import json
import os
import re
import runpy
import socket
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
COPROC = ROOT / "host" / "coproc"
CACHE = ROOT / "data" / "cache"
PNG = b"\x89PNG\r\n\x1a\nnot a real image"
START_S = 20            # the server must announce itself in this long
REPLY_S = 10            # a reply must arrive in this long

failures = []
checks = 0


def check(cond, what):
    global checks
    checks += 1
    if not cond:
        failures.append(what)
        print(f"  FAIL: {what}")


# ---------------------------------------------------------------- the offline guard

def _loopback(host):
    if isinstance(host, bytes):
        host = host.decode("ascii", "replace")
    if host in ("", "localhost", "::1", "ip6-localhost"):
        return True
    try:
        return ipaddress.ip_address(host.split("%")[0]).is_loopback
    except ValueError:
        return False            # a name that is not "localhost": it would need DNS


def install_guard(log_path):
    """Refuse and log everything that is not about the loopback."""
    def note(kind, what):
        with open(log_path, "a", encoding="ascii", errors="replace") as f:
            f.write(f"{kind} {what}\n")

    def refuse(kind, what):
        note(kind, what)
        raise OSError(101, f"offline guard: {kind} {what} refused")      # ENETUNREACH

    def addr_host(address):
        return address[0] if isinstance(address, tuple) else None       # AF_UNIX path: local

    real_connect, real_connect_ex = socket.socket.connect, socket.socket.connect_ex
    real_sendto, real_gai = socket.socket.sendto, socket.getaddrinfo

    def connect(self, address):
        h = addr_host(address)
        if h is not None and not _loopback(h):
            refuse("connect", f"{h}")
        return real_connect(self, address)

    def connect_ex(self, address):
        h = addr_host(address)
        if h is not None and not _loopback(h):
            refuse("connect_ex", f"{h}")
        return real_connect_ex(self, address)

    def sendto(self, data, *rest):
        h = addr_host(rest[-1]) if rest else None
        if h is not None and not _loopback(h):
            refuse("sendto", f"{h}")
        return real_sendto(self, data, *rest)

    def getaddrinfo(host, *a, **k):
        if host is not None and not _loopback(host):
            refuse("resolve", f"{host}")
        return real_gai(host, *a, **k)

    def popen(self, *a, **k):
        refuse("spawn", f"{a[0] if a else k.get('args')}")

    socket.socket.connect, socket.socket.connect_ex = connect, connect_ex
    socket.socket.sendto, socket.getaddrinfo = sendto, getaddrinfo
    subprocess.Popen.__init__ = popen
    os.system = lambda cmd: refuse("spawn", f"{cmd}")


def serve(log_path, argv):
    install_guard(log_path)
    sys.path.insert(0, str(COPROC))
    sys.argv = [str(COPROC / "server.py")] + argv
    runpy.run_path(str(COPROC / "server.py"), run_name="__main__")


def selftest(log_path):
    """Exit 0 only if the guard refused four ways to reach the outside and allowed the loopback."""
    install_guard(log_path)
    refused = 0
    for attempt in (
        lambda: socket.create_connection(("192.0.2.1", 80), timeout=1),
        lambda: socket.getaddrinfo("example.com", 80),
        lambda: socket.socket(socket.AF_INET, socket.SOCK_DGRAM).sendto(b"x", ("192.0.2.1", 53)),
        lambda: subprocess.Popen(["echo", "x"]),
    ):
        try:
            attempt()
        except OSError:
            refused += 1
    listener = socket.socket()
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    try:
        socket.create_connection(listener.getsockname(), timeout=2).close()
        loop_ok = True
    except OSError:
        loop_ok = False
    print(f"selftest refused={refused} loopback={'ok' if loop_ok else 'refused'}")
    return 0 if refused == 4 and loop_ok else 1


# ---------------------------------------------------------------- the driver

def scrubbed_env():
    """The environment of a machine with no keys: nothing that names a key, a token, a URL base,
    a proxy, or the coprocessor's own settings."""
    env = {}
    for k, v in os.environ.items():
        u = k.upper()
        if any(w in u for w in ("KEY", "TOKEN", "SECRET", "PASSWORD", "CREDENTIAL", "PROXY")):
            continue
        if u.endswith("_BASE_URL") or u in ("WFS_COPROC_MODE", "WFS_COPROC_PORT", "WFS_CACHE_DIR"):
            continue
        env[k] = v
    return env


class Client:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=REPLY_S)
        self.f = self.sock.makefile("rb")

    def send(self, data):
        self.sock.sendall(data if isinstance(data, bytes) else data.encode("ascii"))

    def line(self):
        return self.f.readline().decode("ascii").rstrip("\n")

    def close(self):
        self.f.close()
        self.sock.close()


def listing_for(cmds_all):
    """A tree listing that shows every path the cached commands use: a source is an object, a
    destination a place, an ls argument a place unless a command moves it, a cat argument an
    object. The shape the C side sends (one /world path per line, a place ends with /)."""
    objects, places = set(), set()
    for line in cmds_all:
        w = line.split(" ")
        if w[0] == "mv":
            objects.add(w[1])
            places.add(w[2].rstrip("/"))
        elif w[0] == "wfs":
            objects.add(w[2])
            places.add(w[3])
        elif w[0] == "cat":
            objects.add(w[1])
    for line in cmds_all:
        w = line.split(" ")
        if w[0] == "ls" and w[1] not in objects:
            places.add(w[1])
    return "\n".join(sorted(objects) + sorted(p + "/" for p in places))


def ask_req(listing, sentence, user="alex", groups="mover,supervisor"):
    body = f"{listing}\n\nRequest: {sentence}".encode("ascii")
    return f"ASK {user} {groups} {len(body)}\n".encode("ascii") + body


def label_req(ident, shape, color):
    return f"LABEL {ident} {shape} 0.060 0.060 0.020 {color} {len(PNG)}\n".encode("ascii") + PNG


def drive(port):
    labels = json.loads((CACHE / "labels.json").read_text(encoding="utf-8"))["entries"]
    agent = json.loads((CACHE / "agent.json").read_text(encoding="utf-8"))["entries"]
    check(len(labels) >= 5, f"labels.json holds {len(labels)} entries (expected the walkthrough set)")
    check(len(agent) >= 5, f"agent.json holds {len(agent)} sentences (expected the walkthrough set)")
    cmds_all = [c for e in agent.values() for c in e.get("cmds", [])]
    listing = listing_for(cmds_all)

    c = Client(port)
    c.send("PING\n")
    pong = c.line()
    check(pong.startswith("PONG replay "), f"PING answers from replay: {pong!r}")

    wrong = 0
    for i, (key, e) in enumerate(labels.items()):
        shape, color = key.split(" ")
        c.send(label_req(i, shape, color))
        mass = "-" if e["mass_kg"] is None else f"{e['mass_kg']:.3f}"
        want = f"OK {i} {e['label']} {e['conf']:.2f} {int(e['fragile'])} {mass}"
        got = c.line()
        if got != want:
            wrong += 1
            print(f"  label {key!r}: got {got!r}, want {want!r}")
    check(wrong == 0, f"every cached LABEL ({len(labels)}) answered from the cache, {wrong} wrong")

    c.send(label_req(900, "cylinder", "purple"))
    check(c.line() == "NONE 900", "a LABEL the cache does not hold answers NONE, with no outside")

    wrong = 0
    for sentence, e in agent.items():
        c.send(ask_req(listing, sentence))
        first = c.line()
        if "cannot" in e:
            ok = first == f"CANNOT {e['cannot']}"
        else:
            got = [c.line() for _ in range(len(e["cmds"]))] if first == f"CMDS {len(e['cmds'])}" \
                else None
            ok = got == e["cmds"]
        if not ok:
            wrong += 1
            print(f"  ask {sentence!r}: first line {first!r}")
    check(wrong == 0, f"every cached ASK ({len(agent)}) answered from the cache, {wrong} wrong")

    c.send(ask_req(listing, "juggle the totes"))
    check(c.line().startswith("CANNOT "), "an ASK the cache does not hold answers CANNOT")
    c.send("PING\n")
    check(c.line() == pong, "the connection is still in step after all of that")
    c.close()


def start_server(env, log):
    argv = [sys.executable, str(Path(__file__)), "serve", log, "--port", "0"]
    proc = subprocess.Popen(argv, env=env, cwd=str(ROOT), stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
    watchdog = threading.Timer(START_S, proc.kill)
    watchdog.start()
    line = proc.stdout.readline()
    watchdog.cancel()
    m = re.match(r"LISTENING 127\.0\.0\.1:(\d+) mode=replay", line)
    check(m is not None, f"the default mode is replay and binds the loopback only: {line!r}")
    return proc, int(m.group(1)) if m else None


def main_check():
    with tempfile.TemporaryDirectory() as tmp:
        # 1. The guard works, or nothing below means anything.
        slog = os.path.join(tmp, "selftest.log")
        r = subprocess.run([sys.executable, str(Path(__file__)), "selftest", slog],
                           capture_output=True, text=True, timeout=60)
        check(r.returncode == 0, f"the offline guard refuses the outside and allows the "
                                 f"loopback ({r.stdout.strip()!r} {r.stderr.strip()[-200:]!r})")
        refused = Path(slog).read_text(encoding="ascii").count("\n") if os.path.exists(slog) else 0
        check(refused >= 4, f"the guard logged {refused} refused attempts (expected 4 or more)")

        # 2. The coprocessor, as `make start` starts it, with no key and no outside.
        log = os.path.join(tmp, "server.log")
        proc, port = start_server(scrubbed_env(), log)
        try:
            if port is not None:
                drive(port)
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
            proc.stdout.close()
        attempts = Path(log).read_text(encoding="ascii").splitlines() if os.path.exists(log) else []
        check(not attempts, f"the coprocessor tried to reach beyond this machine: {attempts[:5]}")

    # 3. The host side of `make start`: the coprocessor is started in replay mode, and no part of
    #    the walkthrough script reaches for a key or a hosted mode.
    script = (ROOT / "tools" / "start_host.sh").read_text(encoding="utf-8")
    check("host/coproc/server.py --mode replay" in script,
          "tools/start_host.sh starts the coprocessor with --mode replay")
    check("--mode hosted" not in script and "GEMINI" not in script and ".env" not in script,
          "tools/start_host.sh names no hosted mode, key or .env file")
    run_all = ROOT / "tools" / "run_all.sh"
    if run_all.exists():
        text = run_all.read_text(encoding="utf-8")
        check("--mode hosted" not in text and "curl " not in text and "wget " not in text,
              "tools/run_all.sh starts no hosted mode and fetches nothing")

    print(f"c_walkthrough_offline host half: {checks} checks, {len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else "check"
    if cmd == "serve":
        serve(sys.argv[2], sys.argv[3:])
    elif cmd == "selftest":
        sys.exit(selftest(sys.argv[2]))
    else:
        sys.exit(main_check())
