#!/usr/bin/env python3
"""Which process ran when: a summary of one QNX kernel trace, made from traceprinter output.

Host side of tools/trace_mv.sh. Standard library only, runs anywhere Python 3 does.

  trace_summary.py TRACE.txt           text that traceprinter wrote (trace_mv.sh makes it)
  trace_summary.py TRACE.kev           a raw trace; runs traceprinter (SDK host tool) on it first
  trace_summary.py -                   text on stdin

It reads the default traceprinter format (docs: utilities reference, traceprinter):
  t:0x1310f052 CPU:00 THREAD :THRUNNING pid:1 tid:1
  t:0x1310e89d CPU:01 PROCESS :PROCCREATE_NAME  ppid:0 pid:1 name:./procnto-smp-instr
The time is the low 32 bits of the cycle count; CONTROL:TIME lines carry the high 32 bits, and a
wrap of the low half is detected. TRACE_CYCLES_PER_SEC in the header turns cycles into seconds.

What it prints for the window of the traced command (the `mv` process by default):
  1. the processes that ran in the window, in order of first run, with run counts and CPU time
  2. a timeline of bursts (a burst is runs of one process less than --gap-ms apart)
  3. who sent messages to whom (sender = the thread running on that CPU at SND_MESSAGE)
Everything is a reading of the trace, not a measurement of a deadline: tracing slows the system.

Exit code: 0 all good, 1 the trace could not be read (no events, no THRUNNING, no cycle rate),
2 bad usage or traceprinter missing.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys

MASK32 = 0xFFFFFFFF
HALF32 = 1 << 31
EVENT = re.compile(r"^(?P<tag>[tc]):(?P<t>\S+)\s+CPU:(?P<cpu>\d+)\s+(?P<cls>\w+)\s*:\s*"
                   r"(?P<ev>\w+)(?:/\d+)?(?P<rest>.*)$")
HEADER = re.compile(r"^(TRACE_\w+)::\s*(.*?)\s*$")
US_TIME = re.compile(r"^(\d+)\.(\d+)\.(\d+)us$")
_TIME_MSB = re.compile(r"CONTROL\s*:\s*TIME\s+msb:0x([0-9a-fA-F]+)")
DEFAULT_ONLY = r"(^|/)wfs-|(^|/)mv$"


class TraceError(Exception):
    """The trace text cannot be turned into a summary."""


class Trace:
    def __init__(self):
        self.header = {}
        self.names = {}        # pid -> last name seen
        self.created = {}      # pid -> seconds
        self.destroyed = {}    # pid -> seconds
        self.segments = []     # (cpu, pid, tid, t0, t1)
        self.messages = []     # (t, sender_pid, receiver_pid)
        self.pulses = {}       # receiver pid -> count (the sender of a pulse is often the kernel)
        self.n_events = 0
        self.first_t = None
        self.last_t = None

    def name(self, pid):
        full = self.names.get(pid)
        return os.path.basename(full) if full else "pid%d" % pid


class Clock:
    """Rebuild a 64-bit cycle count from the 32-bit values traceprinter prints."""

    def __init__(self, cycles_per_sec):
        self.cps = cycles_per_sec
        self.msb = 0
        self.last = None

    def seconds(self, tok, time_msb=None, time_offset=None):
        m = US_TIME.match(tok)
        if m:       # "%t" format: seconds.milliseconds.microseconds (read from the docs sample)
            s, ms, us = (int(g) for g in m.groups())
            return s + ms / 1e3 + us / 1e6
        if not tok.lower().startswith("0x"):
            raise TraceError("unknown time field %r" % tok)
        if not self.cps:
            raise TraceError("no TRACE_CYCLES_PER_SEC in the header; run traceprinter without -p")
        v = int(tok, 16)
        if v > MASK32:                      # a full 64-bit value (printed at a wrap)
            self.msb, v = v >> 32, v & MASK32
        else:
            if time_msb is not None:
                self.msb = time_msb
                if time_offset is not None and v + HALF32 < time_offset:
                    self.msb += 1           # the event is past a wrap of the offset
            elif self.last is not None and v + HALF32 < self.last:
                self.msb += 1               # the low half wrapped
        self.last = v
        return ((self.msb << 32) | v) / self.cps


def _events(lines):
    """Yield (match, rest) per event; a line that starts with a blank continues the last one."""
    cur = None
    for raw in lines:
        line = raw.rstrip("\r\n")
        if line[:1] in (" ", "\t") and cur is not None:
            cur[1].append(line.strip())
            continue
        if cur is not None:
            yield cur[0], " ".join(cur[1])
            cur = None
        m = EVENT.match(line)
        if m:
            cur = (m, [m.group("rest").strip()])
        else:
            h = HEADER.match(line)
            if h:
                yield h, None
    if cur is not None:
        yield cur[0], " ".join(cur[1])


def _num(rest, key):
    m = re.search(r"\b%s:(-?\d+)" % key, rest)
    return int(m.group(1)) if m else None


def parse(lines):
    tr = Trace()
    clock = None
    cur = {}                                # cpu -> [pid, tid, t_start]
    lines = list(lines)
    # Events before the first CONTROL:TIME line (the buffer marker) belong to its high half too.
    first_msb = next((int(m.group(1), 16) for m in map(_TIME_MSB.search, lines) if m), 0)
    for m, rest in _events(lines):
        if rest is None:
            tr.header[m.group(1)] = m.group(2)
            continue
        if clock is None:
            cps = tr.header.get("TRACE_CYCLES_PER_SEC", "")
            clock = Clock(int(cps) if cps.isdigit() else None)
            clock.msb = first_msb
        cpu, cls, ev = int(m.group("cpu")), m.group("cls"), m.group("ev")
        if cls == "CONTROL" and ev == "TIME":
            hm = re.search(r"msb:0x([0-9a-fA-F]+).*?lsb\(offset\):0x([0-9a-fA-F]+)", rest)
            t = clock.seconds(m.group("t"), int(hm.group(1), 16), int(hm.group(2), 16)) \
                if hm else clock.seconds(m.group("t"))
        else:
            t = clock.seconds(m.group("t"))
        tr.n_events += 1
        tr.first_t = t if tr.first_t is None else min(tr.first_t, t)
        tr.last_t = t if tr.last_t is None else max(tr.last_t, t)
        pid = _num(rest, "pid")
        if cls == "PROCESS" and pid is not None:
            nm = re.search(r"\bname:(\S.*)$", rest)
            if nm:
                tr.names[pid] = nm.group(1).strip()
            if ev.startswith("PROCCREATE"):
                tr.created.setdefault(pid, t)
            elif ev.startswith("PROCDESTROY"):
                tr.destroyed[pid] = t
        elif cls == "THREAD" and ev == "THRUNNING" and pid is not None:
            prev = cur.get(cpu)
            if prev:
                tr.segments.append((cpu, prev[0], prev[1], prev[2], t))
            cur[cpu] = [pid, _num(rest, "tid") or 0, t]
        elif cls == "COMM" and ev == "SND_MESSAGE" and pid is not None:
            run = cur.get(cpu)
            tr.messages.append((t, run[0] if run else None, pid))
        elif cls == "COMM" and ev.startswith("SND_PULSE") and pid is not None:
            tr.pulses[pid] = tr.pulses.get(pid, 0) + 1
    if not tr.n_events:
        raise TraceError("no trace events found: is this traceprinter output?")
    for cpu, (pid, tid, t0) in cur.items():
        if tr.last_t > t0:
            tr.segments.append((cpu, pid, tid, t0, tr.last_t))
    if not tr.segments:
        raise TraceError("no THRUNNING events: was the Thread class filtered out (-F4)?")
    return tr


def pick_window(tr, window_name, window_pid, whole):
    """Return (t0, t1, note) for the traced command, or the whole trace."""
    if whole:
        return tr.first_t, tr.last_t, "whole trace"
    pids = [window_pid] if window_pid is not None else \
        [p for p, n in tr.names.items() if os.path.basename(n) == window_name]
    if not pids:
        return (tr.first_t, tr.last_t,
                "no process named %r in the trace: whole trace shown" % window_name)
    pid = max(pids, key=lambda p: tr.created.get(p, -1.0))
    own = [s for s in tr.segments if s[1] == pid]
    t0 = tr.created.get(pid, own[0][3] if own else tr.first_t)
    t1 = tr.destroyed.get(pid, max((s[4] for s in own), default=tr.last_t))
    return t0, t1, "process %s pid %d, from its creation to its exit" % (tr.name(pid), pid)


def _clip(segs, t0, t1):
    for cpu, pid, tid, a, b in segs:
        a, b = max(a, t0), min(b, t1)
        if b > a:
            yield cpu, pid, tid, a, b


def bursts(segs, gap_s):
    """Merge the segments of one process into bursts separated by more than gap_s."""
    out = []
    for cpu, pid, tid, a, b in sorted(segs, key=lambda s: (s[1], s[3])):
        last = out[-1] if out else None
        if last and last["pid"] == pid and a - last["t1"] <= gap_s:
            last["t1"] = max(last["t1"], b)
            last["runs"] += 1
            last["cpu_s"] += b - a
        else:
            out.append({"pid": pid, "t0": a, "t1": b, "runs": 1, "cpu_s": b - a})
    return sorted(out, key=lambda x: x["t0"])


def summarize(tr, opts):
    t0, t1, note = pick_window(tr, opts.window_name, opts.window_pid, opts.whole)
    t1 += opts.after_ms / 1e3
    segs = list(_clip(tr.segments, t0, t1))
    keep = re.compile(opts.only)
    shown = {s[1] for s in segs if opts.all or keep.search(tr.names.get(s[1], ""))}
    ms = lambda t: (t - t0) * 1e3                                    # noqa: E731
    out = ["TRACE   %d events, %d CPUs, %.3f s from first to last event"
           % (tr.n_events, int(tr.header.get("TRACE_CPU_NUM", "0") or 0), tr.last_t - tr.first_t),
           "WINDOW  %s: %.3f ms" % (note, (t1 - t0) * 1e3)]
    args = tr.header.get("TRACE_TRACELOGGER_ARGS")
    if args:
        out.append("LOGGER  " + args)
    out += ["", "PROCESSES that ran in the window, in order of first run",
            "  pid  name                  runs   cpu ms   first ms    last ms"]
    rows = []
    for pid in shown:
        mine = [s for s in segs if s[1] == pid]
        rows.append((min(s[3] for s in mine), pid, len(mine), sum(s[4] - s[3] for s in mine),
                     max(s[4] for s in mine)))
    for first, pid, runs, cpu_s, last in sorted(rows):
        out.append("%5d  %-20s %6d %8.3f %10.3f %10.3f"
                   % (pid, tr.name(pid), runs, cpu_s * 1e3, ms(first), ms(last)))
    hidden = [s for s in segs if s[1] not in shown]
    if hidden:
        out.append("  (%d other runs by %d other processes hidden; --all shows them, --only "
                   "picks by name)" % (len(hidden), len({s[1] for s in hidden})))
    order = [tr.name(r[1]) for r in sorted(rows)]
    out.append("  first-run order: " + (" > ".join(order) if order else "(none)"))
    out += ["", "TIMELINE of bursts (runs of one process less than %.1f ms apart)" % opts.gap_ms,
            "  start ms     end ms   runs   cpu ms  process"]
    bl = bursts([s for s in segs if s[1] in shown], opts.gap_ms / 1e3)
    for b in bl[:opts.max_rows]:
        out.append("%10.3f %10.3f %6d %8.3f  %s (pid %d)"
                   % (ms(b["t0"]), ms(b["t1"]), b["runs"], b["cpu_s"] * 1e3, tr.name(b["pid"]),
                      b["pid"]))
    if len(bl) > opts.max_rows:
        out.append("  ... %d more bursts (--max-rows)" % (len(bl) - opts.max_rows))
    out += ["", "MESSAGES sent in the window (sender is the thread running on that CPU)",
            "  count  sender               receiver              first ms"]
    edges = {}
    for t, snd, rcv in tr.messages:
        if t0 <= t <= t1 and (opts.all or snd in shown or rcv in shown):
            e = edges.setdefault((snd, rcv), [0, t])
            e[0] += 1
    for (snd, rcv), (n, first) in sorted(edges.items(), key=lambda kv: kv[1][1]):
        out.append("%7d  %-20s > %-20s %9.3f"
                   % (n, tr.name(snd) if snd is not None else "?", tr.name(rcv), ms(first)))
    if not edges:
        out.append("  (none: Communication class filtered out, or no message in the window)")
    return "\n".join(out) + "\n"


def read_text(path, traceprinter):
    if path == "-":
        return sys.stdin.read().splitlines()
    if path.lower().endswith(".kev"):
        exe = traceprinter or shutil.which("traceprinter") or \
            os.path.join(os.environ.get("QNX_HOST", ""), "usr", "bin", "traceprinter")
        if not exe or not os.path.exists(exe) and not shutil.which(exe):
            raise FileNotFoundError("traceprinter not found: source qnxsdp-env.sh, or run "
                                    "traceprinter on the target and pass its text output")
        res = subprocess.run([exe, "-f", path], capture_output=True, check=False)
        if res.returncode != 0 and not res.stdout:
            raise TraceError("traceprinter failed: " + res.stderr.decode(errors="replace")[:200])
        return res.stdout.decode(errors="replace").splitlines()
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().splitlines()


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    ap.add_argument("trace", help="traceprinter text, a .kev file, or - for stdin")
    ap.add_argument("--traceprinter", help="path of the traceprinter program (for .kev input)")
    ap.add_argument("--window-name", default="mv", help="process that bounds the window")
    ap.add_argument("--window-pid", type=int, help="pid that bounds the window")
    ap.add_argument("--whole", action="store_true", help="the whole trace, no window")
    ap.add_argument("--after-ms", type=float, default=0.0, help="extend the window end")
    ap.add_argument("--only", default=DEFAULT_ONLY, help="regex of process names to show")
    ap.add_argument("--all", action="store_true", help="show every process")
    ap.add_argument("--gap-ms", type=float, default=2.0, help="burst gap")
    ap.add_argument("--max-rows", type=int, default=60, help="timeline rows")
    opts = ap.parse_args(argv)
    try:
        tr = parse(read_text(opts.trace, opts.traceprinter))
        sys.stdout.write(summarize(tr, opts))
    except FileNotFoundError as e:
        print("trace_summary: %s" % e, file=sys.stderr)
        return 2
    except (TraceError, OSError) as e:
        print("trace_summary: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
