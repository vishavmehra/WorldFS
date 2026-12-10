"""tools/trace_summary.py and tools/trace_mv.sh: what can be checked on the host.

The trace text below is written by hand in the traceprinter format of the SDP 8.0 utilities
reference (docs sample lines: PROCCREATE_NAME with ppid/pid/name, THRUNNING pid/tid,
SND_MESSAGE pid, CONTROL TIME msb/lsb). It is not a capture from a real kernel. So a pass here says
the reader follows the documented format; it says nothing about a real trace until one has been
read with it on QNX. trace_mv.sh is run with stand-in programs for tracelogger, traceprinter, mv
and id: that checks the script's flow and the flags it passes, not tracelogger itself.
"""
import importlib.util
import os
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / "tools"
SH = shutil.which("sh")
needs_sh = pytest.mark.skipif(SH is None, reason="no sh on PATH")

spec = importlib.util.spec_from_file_location("trace_summary", TOOLS / "trace_summary.py")
ts = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ts)

CPS = 1_000_000_000          # 1 GHz: one cycle is one nanosecond, so cycles read as times


def line(t_s, cls, ev, rest="", cpu=0):
    return "t:0x%08x CPU:%02d %-8s:%s %s" % (round(t_s * CPS) & 0xFFFFFFFF, cpu, cls, ev, rest)


def proc(t_s, ppid, pid, name):
    return [line(t_s, "PROCESS", "PROCCREATE_NAME"), " ppid:%d" % ppid, " pid:%d" % pid,
            " name:%s" % name]


def run(t_s, pid, tid=1, cpu=0):
    return line(t_s, "THREAD", "THRUNNING", "pid:%d tid:%d " % (pid, tid), cpu)


def sample():
    """One mv: mv sends to wfs-tree, which asks wfs-referee, which asks wfs-plan; wfs-ctrl ticks."""
    out = ["TRACEPRINTER version 1.02", "-- HEADER FILE INFORMATION --",
           "TRACE_CYCLES_PER_SEC:: %d" % CPS, "TRACE_CPU_NUM:: 1",
           "TRACE_TRACELOGGER_ARGS:: tracelogger -c -s 60 -f /dev/shmem/wfs_mv.kev -F1 -F2",
           "-- KERNEL EVENTS --",
           "t:0x%08x CPU:00 CONTROL: BUFFER sequence = 1, num_events = 99" % (1 * CPS),
           "t:0x%08x CPU:00 CONTROL :TIME msb:0x00000000, lsb(offset):0x%08x" % (1 * CPS, 1 * CPS)]
    for pid, name in [(1, "proc/boot/procnto-smp-instr"), (100, "proc/boot/wfs-tree"),
                      (101, "proc/boot/wfs-referee"), (102, "proc/boot/wfs-plan"),
                      (103, "proc/boot/wfs-ctrl"), (110, "usr/sbin/io-sock")]:
        out += proc(1.000, 1, pid, name)
    out += proc(1.010, 50, 200, "usr/bin/mv")
    out += [run(1.0100, 200), line(1.0110, "COMM", "SND_MESSAGE", "rcvid:0x00000010 pid:100"),
            run(1.0112, 100, 3), line(1.0120, "COMM", "SND_MESSAGE", "rcvid:0x00000011 pid:101"),
            run(1.0125, 101), line(1.0130, "COMM", "SND_MESSAGE", "rcvid:0x00000012 pid:102"),
            run(1.0132, 102), run(1.0160, 100, 3)]
    for k in range(4):                      # wfs-ctrl: 0.1 ms of work every millisecond
        out += [run(1.0170 + k * 0.001, 103), run(1.0171 + k * 0.001, 1, 1)]
    out += [run(1.0210, 110), run(1.0212, 1, 1)]
    out += [line(1.0220, "PROCESS", "PROCDESTROY_NAME"), " ppid:50", " pid:200",
            " name:usr/bin/mv", run(1.0230, 1, 1), line(1.0300, "THREAD", "THDEAD", "pid:9 tid:1")]
    return out


def opts(**kw):
    ns = ts.argparse.Namespace(window_name="mv", window_pid=None, whole=False, after_ms=0.0,
                               only=ts.DEFAULT_ONLY, all=False, gap_ms=2.0, max_rows=60)
    ns.__dict__.update(kw)
    return ns


def text(**kw):
    return ts.summarize(ts.parse(sample()), opts(**kw))


def test_parse_reads_names_header_and_the_multiline_process_events():
    tr = ts.parse(sample())
    assert tr.names[100] == "proc/boot/wfs-tree" and tr.names[200] == "usr/bin/mv"
    assert tr.header["TRACE_CYCLES_PER_SEC"] == str(CPS)
    assert tr.created[200] == pytest.approx(1.010) and tr.destroyed[200] == pytest.approx(1.022)
    assert tr.name(200) == "mv" and tr.name(777) == "pid777"


def test_the_window_is_the_mv_process_and_processes_are_in_order_of_first_run():
    out = text()
    assert "process mv pid 200" in out and "12.000 ms" in out
    order = [ln for ln in out.splitlines() if ln.startswith("  first-run order")][0]
    assert order == "  first-run order: mv > wfs-tree > wfs-referee > wfs-plan > wfs-ctrl"
    assert "io-sock" not in out.split("TIMELINE")[0].split("first-run order")[0]


def test_the_ctrl_ticks_are_one_burst_and_cpu_time_is_the_run_length():
    out = text()
    ctrl = [ln for ln in out.splitlines() if "wfs-ctrl (pid 103)" in ln]
    assert len(ctrl) == 1 and " 4 " in ctrl[0]
    row = [ln for ln in out.splitlines() if ln.lstrip().startswith("103 ")][0]
    assert row.split()[2:5] == ["4", "0.400", "7.000"]      # 4 runs, 0.4 ms, first at 7.000 ms


def test_messages_name_the_sender_from_the_thread_running_on_that_cpu():
    out = text()
    msgs = out.split("MESSAGES")[1]
    for snd, rcv in [("mv", "wfs-tree"), ("wfs-tree", "wfs-referee"), ("wfs-referee", "wfs-plan")]:
        assert any(ln.split()[1:4] == [snd, ">", rcv] for ln in msgs.splitlines() if ">" in ln)


def test_all_shows_the_hidden_processes_and_only_picks_by_name():
    assert "io-sock" not in text().split("MESSAGES")[0].split("TIMELINE")[1]
    assert "io-sock" in text(all=True)
    assert "other runs" in text() and "io-sock" in text(only="io-sock").split("TIMELINE")[1]


def test_whole_and_a_missing_window_process_use_the_whole_trace():
    assert "whole trace" in text(whole=True)
    out = text(window_name="no-such-process")
    assert "no process named 'no-such-process'" in out


def test_the_clock_joins_the_two_halves_and_follows_a_wrap():
    c = ts.Clock(CPS)
    assert c.seconds("0xfffffff0", time_msb=2, time_offset=0xfffffff0) == pytest.approx(
        (2 * 2 ** 32 + 0xfffffff0) / CPS)
    assert c.seconds("0x00000010") == pytest.approx((3 * 2 ** 32 + 0x10) / CPS)     # wrapped
    assert c.seconds("0x00000008") == pytest.approx((3 * 2 ** 32 + 8) / CPS)   # small step back
    assert c.seconds("0x0000000500000020") == pytest.approx((5 * 2 ** 32 + 0x20) / CPS)
    assert ts.Clock(None).seconds("1.002.003us") == pytest.approx(1.002003)
    with pytest.raises(ts.TraceError):
        ts.Clock(None).seconds("0x10")


def test_a_trace_with_no_running_events_or_no_events_is_refused():
    with pytest.raises(ts.TraceError, match="THRUNNING"):
        ts.parse([ln for ln in sample() if "THRUNNING" not in ln])
    with pytest.raises(ts.TraceError, match="no trace events"):
        ts.parse(["TRACE_CPU_NUM:: 1", "not a trace"])


def test_main_exit_codes(tmp_path, capsys):
    good = tmp_path / "t.txt"
    good.write_text("\n".join(sample()) + "\n")
    assert ts.main([str(good)]) == 0
    assert "first-run order: mv > wfs-tree" in capsys.readouterr().out
    bad = tmp_path / "bad.txt"
    bad.write_text("nothing here\n")
    assert ts.main([str(bad)]) == 1
    assert ts.main([str(tmp_path / "missing.txt")]) == 2
    kev = tmp_path / "t.kev"
    kev.write_bytes(b"\0")
    assert ts.main([str(kev), "--traceprinter", str(tmp_path / "no-such-traceprinter")]) == 2
    assert "traceprinter not found" in capsys.readouterr().err


# ---- tools/trace_mv.sh with stand-in programs -------------------------------------------------

class Stand:
    """A bin directory of stand-in programs and the environment that finds them first."""

    def __init__(self, tmp, uid="0", tracelogger_exits=False):
        self.bin, self.out, self.src = tmp / "bin", tmp / "out", tmp / "gear"
        self.bin.mkdir()
        self.out.mkdir()
        self.src.write_text("x")
        self.put("id", 'echo %s\n' % uid)
        self.put("mv", 'echo "$@" > %s/mv.args\nexit 7\n' % self.bin.as_posix())
        body = 'echo "$@" > %s/tl.args\n' % self.bin.as_posix()
        if tracelogger_exits:
            body += 'echo "tracelogger: kernel is not instrumented" >&2\nexit 1\n'
        else:
            body += ('while [ $# -gt 0 ]; do [ "$1" = -f ] && f=$2; shift; done\n'
                     'echo events > "$f"\ntrap "exit 0" INT TERM\n'
                     'while :; do sleep 1; done\n')
        self.put("tracelogger", body)
        sample_file = tmp / "sample.txt"
        sample_file.write_text("\n".join(sample()) + "\n")
        self.put("traceprinter", 'while [ $# -gt 0 ]; do [ "$1" = -o ] && o=$2; shift; done\n'
                                 'cp %s "$o"\n' % sample_file.as_posix())
        self.env = dict(os.environ, PATH=self.bin.as_posix() + os.pathsep + os.environ["PATH"],
                        WFS_TRACE_DIR=self.out.as_posix(), WFS_TRACE_SETTLE_S="0",
                        WFS_TRACE_TAIL_S="0", WFS_TRACE_MAX_S="5", WFS_TRACE_STOP_S="1")

    def put(self, name, body):
        with open(self.bin / name, "w", newline="\n") as f:
            f.write("#!/bin/sh\n" + body)
        os.chmod(self.bin / name, 0o755)

    def run(self, *args, **env):
        return subprocess.run([SH, (TOOLS / "trace_mv.sh").as_posix(), *args], capture_output=True,
                              text=True, timeout=60, env=dict(self.env, **env))


@needs_sh
def test_trace_mv_runs_the_mv_between_start_and_stop_and_makes_the_text(tmp_path):
    s = Stand(tmp_path)
    p = s.run(s.src.as_posix(), "/world/orders/1042/")
    assert p.returncode == 0, p.stdout + p.stderr
    assert "mv exit status 7" in p.stdout                       # the mv's own status is printed
    assert (s.bin / "mv.args").read_text().split() == [s.src.as_posix(), "/world/orders/1042/"]
    flags = (s.bin / "tl.args").read_text().split()
    assert flags == ["-c", "-s", "5", "-f", (s.out / "wfs_mv.kev").as_posix(), "-F1", "-F2", "-A",
                     "WFS_SCENARIO=mv"]
    assert (s.out / "wfs_mv.kev").read_text().strip() == "events"
    assert (s.out / "wfs_mv.txt").read_text().startswith("TRACEPRINTER")
    assert ts.main([(s.out / "wfs_mv.txt").as_posix(), "--whole"]) == 0


@needs_sh
def test_trace_mv_stops_when_tracelogger_is_gone_and_before_the_mv(tmp_path):
    s = Stand(tmp_path, tracelogger_exits=True)
    # The script's default wait (1 s): with the stand's 0 the check could run before the stub had
    # exited, a race the default exists to avoid.
    p = s.run(s.src.as_posix(), "d", WFS_TRACE_FILTERS="2 4 6", WFS_TRACE_WIDE="1",
              WFS_TRACE_SETTLE_S="1")
    assert p.returncode == 1 and "kernel is not instrumented" in p.stderr
    flags = (s.bin / "tl.args").read_text().split()           # the filter and wide settings
    assert flags[5:9] == ["-F2", "-F4", "-F6", "-w"]
    assert not (s.bin / "mv.args").exists()                     # the mv never ran


@needs_sh
@pytest.mark.parametrize("env,args,msg", [({}, ["/no/such/object", "d"], "does not exist"),
                                          ({"WFS_TRACE_MAX_S": "x"}, None, "whole seconds")])
def test_trace_mv_refuses_a_missing_source_and_a_bad_limit(tmp_path, env, args, msg):
    s = Stand(tmp_path)
    p = s.run(*(args or [s.src.as_posix(), "d"]), **env)
    assert p.returncode == 2 and msg in p.stderr


@needs_sh
def test_trace_mv_needs_root(tmp_path):
    s = Stand(tmp_path, uid="1000")
    p = s.run(s.src.as_posix(), "d")
    assert p.returncode == 2 and "needs root" in p.stderr
