#!/usr/bin/env python3
"""Turn the raw snapshots of one tools/evidence/run_timing.sh run into results/timing/.

  timing_report.py RAWDIR [--out DIR] [--tag TAG]

RAWDIR holds what the guest sent: snap0, snap1, snap2, snap2b, snap3, snap_end (.txt, the output
of tools/evidence/timing_dump.c), host_env.txt, host_load.txt, qemu_cmdline.txt, console.txt.
A phase is the DIFFERENCE of two cumulative snapshots, so the loop is never reset:

    idle    snap1 - snap0       nothing else running in the guest
    load    snap2 - snap1       busy loops, file listing and arm-device reads at normal priority
    hiload  snap3 - snap2b      two busy loops at priority 50 (the loop runs at 58)

Percentiles are made here, from the run-wide histogram, by nearest rank (rank = ceil(n * p), the
same rule as qnx/ctrl/timing.c), and the C program's own cumulative figures are compared with them.
The ring (the last 65,536 ticks) gives the exact worst lateness and the time series of a phase of
up to 65 s. Writes, under DIR (default: the folder above RAWDIR):

    timing.csv           the columns of docs/testing.md 18b, one row per phase
    timing_phases.csv    the same phases with p50, p99, ticks, seconds, overruns, worst, the ring
    hist_<phase>.csv     lateness bucket (whole microseconds) and tick count, non-zero only
    ring_<phase>.csv.gz  every tick of the phase from the ring: late_ns,work_ns
    lateness.png         tail curves and time series (Pillow; matplotlib is not installed here)
    README.md            what was measured, the numbers, the conditions

Standard library plus Pillow for the picture (the picture is skipped, and said so, without it).
Every number carries where it was measured. Nothing here is a QNX guarantee.
"""
import argparse
import csv
import gzip
import io
import math
import os
import re
import sys

SNAP_NAMES = ("snap0", "snap1", "snap2", "snap2b", "snap3", "snap_end")
PHASES = [("idle", "snap0", "snap1", "L0: nothing else running in the guest"),
          ("load", "snap1", "snap2", "L2-like: two busy loops, a file-listing loop and an "
                                     "arm-device read loop, all at normal priority 10"),
          ("hiload", "snap2b", "snap3", "two busy loops at priority 50 (below the loop's 58)")]


class Snap:
    def __init__(self, path):
        self.path = path
        self.h = {}          # header key -> int
        self.hist = {}       # bucket -> count
        self.s = {}          # "S" lines
        self.ring = []       # (late_ns, work_ns)
        self.ring_first_tick = None
        opener = gzip.open if path.endswith(".gz") else open
        with opener(path, "rt", encoding="utf-8", errors="replace") as f:
            for line in f:
                p = line.split()
                if not p or p[0] == "#":
                    continue
                if p[0] == "H" and len(p) == 3:
                    self.hist[int(p[1])] = int(p[2])
                elif p[0] == "R" and len(p) == 3:
                    self.ring.append((int(p[1]), int(p[2])))
                elif p[0] == "S" and len(p) == 3:
                    self.s[p[1]] = int(p[2])
                elif len(p) == 2 and re.fullmatch(r"-?\d+", p[1]):
                    self.h[p[0]] = int(p[1])
        if "head" not in self.h or not self.hist:
            raise SystemExit("timing_report: %s is not a complete snapshot" % path)
        self.ring_first_tick = self.h.get("ring_first_tick")


def nearest_rank(hist, p_num, p_den):
    """Lateness bucket (whole microseconds) of the ceil(n * p) th smallest tick; the overflow
    bucket is reported as its own lower bound."""
    n = sum(hist.values())
    rank = max(1, min(n, -(-n * p_num // p_den)))
    seen = 0
    for b in sorted(hist):
        seen += hist[b]
        if seen >= rank:
            return b
    return None


def diff_hist(a, b):
    d = {}
    for k in set(a) | set(b):
        v = b.get(k, 0) - a.get(k, 0)
        if v < 0:
            raise SystemExit("timing_report: a bucket went down between snapshots (the loop restarted?)")
        if v:
            d[k] = v
    return d


def ring_slice(snap, start_head, end_head):
    """The ring entries of ticks start_head .. end_head - 1, or None when the ring no longer
    holds all of them."""
    first = snap.ring_first_tick
    if first is None or first > start_head or snap.h["head"] < end_head:
        return None
    off = start_head - first
    return snap.ring[off:off + (end_head - start_head)]


def pct(vals, p_num, p_den):
    s = sorted(vals)
    n = len(s)
    return s[max(1, min(n, -(-n * p_num // p_den))) - 1]


def load_env(raw):
    env = {}
    path = os.path.join(raw, "host_env.txt")
    if os.path.exists(path):
        for line in open(path, encoding="utf-8", errors="replace"):
            m = re.match(r"^([a-z_]+): (.*)$", line.rstrip())
            if m:
                env.setdefault(m.group(1), m.group(2))
    return env


def host_load_summary(raw):
    path = os.path.join(raw, "host_load.txt")
    vals, qemus = [], []
    if os.path.exists(path):
        for line in open(path, encoding="utf-8", errors="replace"):
            m = re.match(r"^(\d+) ([\d.]+) ([\d.]+) ([\d.]+) qemu=(\d+)", line)
            if m:
                vals.append(float(m.group(2)))
                qemus.append(int(m.group(5)))
    if not vals:
        return None
    return dict(n=len(vals), load1_min=min(vals), load1_max=max(vals),
                load1_mean=sum(vals) / len(vals), qemu_min=min(qemus), qemu_max=max(qemus))


PROBE_FILES = [("idle", "probe_idle.txt", "wfs-safety and wfs-armdrv running, nothing else"),
               ("load", "probe_load.txt", "the same, with the L2-like load at priority 10"),
               ("hiload", "probe_hiload.txt", "the same, with two busy loops at priority 50")]
KV = re.compile(r"(\w+)=([-\d.]+)")


def read_probes(raw):
    """tick_probe output: the 1000 us pulse timer in each condition, and the spin (stall) test.
    Returns ({condition: dict}, stall dict or None). Missing files are skipped."""
    pulses = {}
    for name, fn, desc in PROBE_FILES:
        p = os.path.join(raw, fn)
        if not os.path.exists(p):
            continue
        rec = {"desc": desc}
        for line in open(p, encoding="utf-8", errors="replace"):
            if line.startswith("TICK ") or line.startswith("TICKGAPS "):
                rec.update({k: float(v) for k, v in KV.findall(line)})
        if "pulses" in rec:
            pulses[name] = rec
    stall = None
    p = os.path.join(raw, "probe_stall.txt")
    if os.path.exists(p):
        for line in open(p, encoding="utf-8", errors="replace"):
            if line.startswith("STALL "):
                stall = {k: float(v) for k, v in KV.findall(line)}
    return pulses, stall


def kvm_from_cmdline(raw):
    path = os.path.join(raw, "qemu_cmdline.txt")
    if not os.path.exists(path):
        return None, None
    c = open(path, encoding="utf-8", errors="replace").read()
    kvm = 1 if re.search(r"enable-kvm|accel[ =]kvm", c) else 0
    m = re.search(r"-smp (?:cpus=)?(\d+)", c)
    return kvm, int(m.group(1)) if m else None


def analyse(raw):
    snaps = {}
    for name in SNAP_NAMES:
        # The big ones are kept gzip-compressed in the repository (the commit hook refuses 1 MB files).
        for ext in (".txt", ".txt.gz"):
            p = os.path.join(raw, name + ext)
            if os.path.exists(p):
                snaps[name] = Snap(p)
                break
    rows = []
    for name, a, b, desc in PHASES:
        if a not in snaps or b not in snaps:
            continue
        sa, sb = snaps[a], snaps[b]
        hist = diff_hist(sa.hist, sb.hist)
        ticks = sb.h["head"] - sa.h["head"]
        secs = (sb.h["mono_ns"] - sa.h["mono_ns"]) / 1e9
        over = sb.h["overruns"] - sa.h["overruns"]
        n = sum(hist.values())
        r = dict(phase=name, desc=desc, snap_from=a, snap_to=b, ticks=ticks, seconds=secs,
                 rate_hz=ticks / secs if secs else 0.0, hist_samples=n, overruns=over,
                 hist=hist, p50=nearest_rank(hist, 1, 2), p99=nearest_rank(hist, 99, 100),
                 p999=nearest_rank(hist, 999, 1000), hist_max_bucket=max(hist),
                 over_limit=hist.get(sb.h["hist_max_us"], 0), hist_cap=sb.h["hist_max_us"],
                 late_max_run_ns=sb.h["late_max_ns"])
        ring = ring_slice(sb, sa.h["head"], sb.h["head"])
        r["ring_ok"] = ring is not None
        if ring:
            late = [x[0] for x in ring]
            work = [x[1] for x in ring]
            r.update(ring=ring, ring_n=len(ring), late_max_ns=max(late),
                     late_p50_ns=pct(late, 1, 2), late_p99_ns=pct(late, 99, 100),
                     late_p999_ns=pct(late, 999, 1000), late_min_ns=min(late),
                     work_med_ns=pct(work, 1, 2), work_max_ns=max(work),
                     late_over_1ms=sum(1 for v in late if v > sb.h["overrun_limit_us"] * 1000),
                     ring_hist_agrees=_ring_hist(late) == hist)
        rows.append(r)
    # The C program's own cumulative figures against the same arithmetic done here.
    checks = []
    for name, s in snaps.items():
        if "hist_p50_us" not in s.s:
            continue
        ok = (nearest_rank(s.hist, 1, 2) == s.s["hist_p50_us"] and
              nearest_rank(s.hist, 99, 100) == s.s["hist_p99_us"] and
              nearest_rank(s.hist, 999, 1000) == s.s["hist_p999_us"] and
              sum(s.hist.values()) == s.s["hist_samples"])
        checks.append((name, ok))
    return snaps, rows, checks


def lateness_accounting(snaps):
    """Per segment between consecutive snapshots: the wall time that passed, the time the ticks the
    loop handled account for (ticks x period), the difference (time the loop's pulses did not cover),
    and by how much the loop's own worst lateness (64-bit, never reset) grew. The loop measures
    lateness from its start, so the two must agree if lateness is only lost ticks adding up."""
    out = []
    prev = None
    for name in SNAP_NAMES:
        if name not in snaps:
            continue
        if prev is not None:
            a, b = snaps[prev].h, snaps[name].h
            wall = (b["mono_ns"] - a["mono_ns"]) / 1e9
            counted = (b["head"] - a["head"]) * b["period_us"] / 1e6
            grew = (b["late_max_ns"] - a["late_max_ns"]) / 1e9
            out.append(dict(frm=prev, to=name, wall_s=wall, counted_s=counted, missing_s=wall - counted,
                            grew_s=grew, resid_ms=(grew - (wall - counted)) * 1000.0))
        prev = name
    return out


def clock_agreement(snaps):
    """The guest's two time sources, read back to back by tools/evidence/timing_dump.c in every
    snapshot: CLOCK_MONOTONIC (mono_ns) and the cycle counter scaled to ns (cycles_ns), which is what
    qnx/ctrl/loop.c reads. Their offset is whatever the boot left; what matters is whether it drifts."""
    rows = []
    base = None
    for name in SNAP_NAMES:
        s = snaps.get(name)
        if s is None or "mono_ns" not in s.h or "cycles_ns" not in s.h:
            continue
        off = s.h["cycles_ns"] - s.h["mono_ns"]
        if base is None:
            base = (s.h["mono_ns"], off)
        rows.append(dict(snap=name, mono_s=s.h["mono_ns"] / 1e9, offset_s=off / 1e9,
                         change_us=(off - base[1]) / 1e3, since_s=(s.h["mono_ns"] - base[0]) / 1e9))
    return rows


def read_prios(raw):
    """Priority and policy per thread as pidin showed them in the guest, from raw/pidin_*.txt."""
    out = []
    for fn in ("pidin_ctrl.txt", "pidin_safety.txt", "pidin_armdrv.txt"):
        p = os.path.join(raw, fn)
        if not os.path.exists(p):
            continue
        for line in open(p, encoding="utf-8", errors="replace"):
            t = line.split()
            if len(t) >= 4 and t[0].isdigit() and t[1].isdigit() and re.fullmatch(r"\d+[a-z]", t[3]):
                out.append((os.path.basename(t[2]), int(t[1]), t[3]))
    return out


def _worst_gap(pulses):
    if not pulses:
        return "unknown (no pulse probe in this run)"
    return "%.0f ms" % (max(p["max_us"] for p in pulses.values()) / 1000.0)


def accounting_table(acc):
    lines = ["| From | To | Wall time | Ticks x 1 ms | Wall time not covered by ticks | Growth of the "
             "worst lateness | Difference |",
             "| --- | --- | --- | --- | --- | --- | --- |"]
    for a in acc:
        lines.append("| %s | %s | %.3f s | %.3f s | %.3f s | %.3f s | %+.1f ms |" % (
            a["frm"], a["to"], a["wall_s"], a["counted_s"], a["missing_s"], a["grew_s"], a["resid_ms"]))
    return "\n".join(lines)


def _ring_hist(late_ns):
    d = {}
    for v in late_ns:
        b = min(v // 1000, 2000)
        d[b] = d.get(b, 0) + 1
    return d


def _cell(bucket, cap):
    return ">=%d" % bucket if bucket >= cap else "%d" % bucket


def write_csvs(out, rows, env, kvm, cores, cmd, commit):
    cond_tag = "QEMU on the laptop, KVM %s" % ("on" if kvm else "off")
    with open(os.path.join(out, "timing.csv"), "w", newline="") as f:
        f.write("# command: %s\n# commit: %s\n" % (cmd, commit))
        f.write("# every row: measured in QEMU on the laptop (%s); not a QNX guarantee\n" % cond_tag)
        f.write("# median_us and p999_us: '>=N' means the tick fell in the histogram's top bucket (every tick of "
                "these phases did), so only the lower bound N is known\n")
        f.write("# max_us: the loop's own run-wide worst lateness (64-bit, never reset) at the end of the phase\n")
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["measure", "condition", "samples", "median_us", "p999_us", "max_us", "overruns",
                    "host_cpu", "qemu_cores", "kvm", "commit"])
        for r in rows:
            w.writerow(["loop_lateness_%s" % r["phase"], "%s; %s; %.1f s" % (cond_tag, r["desc"], r["seconds"]),
                        r["hist_samples"], _cell(r["p50"], r["hist_cap"]), _cell(r["p999"], r["hist_cap"]),
                        "%.1f" % (r["late_max_run_ns"] / 1000.0),
                        r["overruns"], env.get("host_cpu", ""), cores if cores is not None else "",
                        kvm if kvm is not None else "", commit])
    with open(os.path.join(out, "timing_phases.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["phase", "ticks", "seconds", "ticks_per_s", "hist_samples", "p50_us", "p99_us",
                    "p999_us", "worst_us_run_wide_64bit", "ring_limit_us_hit", "overruns_over_1ms",
                    "ticks_late_over_1ms_ring", "work_median_us", "work_max_us"])
        for r in rows:
            ok = r.get("ring_ok")
            w.writerow([r["phase"], r["ticks"], "%.3f" % r["seconds"], "%.2f" % r["rate_hz"],
                        r["hist_samples"], _cell(r["p50"], r["hist_cap"]), _cell(r["p99"], r["hist_cap"]),
                        _cell(r["p999"], r["hist_cap"]),
                        "%.1f" % (r["late_max_run_ns"] / 1000.0),
                        1 if ok and r["late_max_ns"] / 1000.0 >= SAT_US - 1 else 0, r["overruns"],
                        r["late_over_1ms"] if ok else "",
                        "%.1f" % (r["work_med_ns"] / 1000) if ok else "",
                        "%.1f" % (r["work_max_ns"] / 1000) if ok else ""])
    for r in rows:
        with open(os.path.join(out, "hist_%s.csv" % r["phase"]), "w", newline="") as f:
            f.write("# lateness bucket in whole microseconds (rounded down); the bucket %d holds every "
                    "tick at or above it\n" % 2000)
            w = csv.writer(f, lineterminator="\n")
            w.writerow(["bucket_us", "ticks"])
            for b in sorted(r["hist"]):
                w.writerow([b, r["hist"][b]])
        if r.get("ring_ok"):
            buf = io.StringIO()
            buf.write("late_ns,work_ns\n")
            for late, work in r["ring"]:
                buf.write("%d,%d\n" % (late, work))
            with gzip.GzipFile(os.path.join(out, "ring_%s.csv.gz" % r["phase"]), "wb", mtime=0) as g:
                g.write(buf.getvalue().encode())


# ---- the picture ---------------------------------------------------------------------------------
COLORS = {"idle": (31, 119, 180), "load": (214, 39, 40), "hiload": (44, 160, 44)}


def _bar_panel(d, font, box, title, groups, ymax, nominal, fmt):
    """Grouped bars: groups = [(label, [(series name, value)])]; series colour by name."""
    bx0, by0, bx1, by1 = box
    d.text((bx0, by0 - 22), title, fill="black", font=font)
    d.rectangle([bx0, by0, bx1, by1], outline="black")
    for k in range(0, 5):
        yy = by1 - (by1 - by0) * k / 4
        d.line([bx0, yy, bx1, yy], fill=(225, 225, 225))
        d.text((bx0 - 62, yy - 8), fmt % (ymax * k / 4), fill="black", font=font)
    if nominal is not None:
        yy = by1 - (by1 - by0) * nominal / ymax
        d.line([bx0, yy, bx1, yy], fill=(90, 90, 90), width=2)
    gw = (bx1 - bx0) / max(1, len(groups))
    for gi, (label, bars) in enumerate(groups):
        gx = bx0 + gi * gw
        bw = gw * 0.8 / max(1, len(bars))
        for bi, (name, val) in enumerate(bars):
            xa = gx + gw * 0.1 + bi * bw
            ya = by1 - (by1 - by0) * min(val, ymax) / ymax
            d.rectangle([xa + 2, ya, xa + bw - 2, by1], fill=COLORS.get(name, (0, 0, 0)))
            d.text((xa + 3, max(by0 + 2, ya - 18)), fmt % val, fill="black", font=font)
        d.text((gx + gw * 0.1, by1 + 6), label, fill="black", font=font)
    lx = bx0 + 8
    for name in ("idle", "load", "hiload"):
        d.rectangle([lx, by1 + 30, lx + 12, by1 + 42], fill=COLORS[name])
        d.text((lx + 16, by1 + 28), name, fill="black", font=font)
        lx += 90


def draw_plot(out, rows, pulses=None):
    try:
        from PIL import Image, ImageDraw, ImageFont
    except ImportError:
        return "not written: Pillow is not installed"
    W, H = 1500, 1100
    img = Image.new("RGB", (W, H), "white")
    d = ImageDraw.Draw(img)
    try:
        font = ImageFont.load_default(size=15)
        big = ImageFont.load_default(size=19)
    except TypeError:
        font = big = ImageFont.load_default()
    d.text((20, 12), "wfs-ctrl 1 kHz loop and a bare timer pulse, QEMU on the laptop, KVM on (not a QNX guarantee)",
           fill="black", font=big)

    # top panels: (A) ticks handled / pulses delivered per second against the nominal 1000,
    # (B) how the gaps between bare timer pulses are spread
    x0, y0, x1, y1 = 90, 70, 1440, 520
    _bar_panel(d, font, (x0, y0, 650, y1), "events per second (nominal 1000)",
               [("wfs-ctrl ticks handled", [(r["phase"], r["rate_hz"]) for r in rows]),
                ("bare timer pulses delivered", [(k, v["rate_hz"]) for k, v in (pulses or {}).items()])],
               1000.0, nominal=1000.0, fmt="%.0f")
    gap_groups = []
    for label, keys in (("under 1.1 ms", ("lt1100",)), ("1.1 to 3 ms", ("lt1500", "lt2000", "lt3000")),
                        ("3 to 10 ms", ("lt5000", "lt10000")), ("10 ms or more", ("ge10000",))):
        gap_groups.append((label, [(k, 100.0 * sum(v[q] for q in keys) / max(1.0, sum(
            v[q] for q in ("lt1100", "lt1500", "lt2000", "lt3000", "lt5000", "lt10000", "ge10000"))))
            for k, v in (pulses or {}).items()]))
    _bar_panel(d, font, (740, y0, x1, y1), "share of the gaps between bare timer pulses (percent; 1 ms is correct)",
               gap_groups, 100.0, nominal=None, fmt="%.0f%%")

    # lower panels: the ring of each phase over time
    pw = (x1 - x0 - 40) // 3
    top = 620
    for i, r in enumerate(rows):
        px0 = x0 + i * (pw + 20)
        d.rectangle([px0, top, px0 + pw, top + 380], outline="black")
        col = COLORS.get(r["phase"], (0, 0, 0))
        d.text((px0 + 6, top - 24), "%s: lateness of each tick, from the loop's ring (it stops at 4.29 s)" % r["phase"], fill=col, font=font)
        if not r.get("ring_ok"):
            d.text((px0 + 10, top + 10), "the ring no longer holds this whole phase", fill="black", font=font)
            continue
        late = [v[0] / 1000.0 for v in r["ring"]]
        top_us = max(100.0, max(late) * 1.05)
        for k in range(0, 5):
            yy = top + 380 - 380 * k / 4
            d.line([px0, yy, px0 + pw, yy], fill=(225, 225, 225))
            d.text((px0 + 4, yy - 16), "%d us" % (top_us * k / 4), fill="black", font=font)
        n = len(late)
        step = max(1, n // pw)
        for j in range(0, n, step):
            seg = late[j:j + step]
            v = max(seg)
            xx = px0 + pw * j / n
            d.line([xx, top + 380, xx, top + 380 - 380 * v / top_us], fill=col)
        d.text((px0 + 6, top + 384), "%.1f s, %d ticks; per-column maximum" % (r["seconds"], n), fill="black",
               font=font)
    img.save(os.path.join(out, "lateness.png"))
    return "written"


SAT_US = 4294967     # the 32-bit nanosecond limit of the loop's ring and of `/world/.wfs/timing`


def _us(ns):
    v = ns / 1000.0
    return ">= %d (record limit)" % SAT_US if v >= SAT_US - 1 else "%.0f" % v


def md_table(rows):
    lines = ["| Phase | Ticks | Seconds | Ticks per s | Loop work, median | Loop work, worst | "
             "Lateness, median | Lateness, worst (run-wide, at the end of the phase) | "
             "Overruns (late > 1 ms) |",
             "| --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    for r in rows:
        ok = r.get("ring_ok")
        work_med = "%.0f us" % (r["work_med_ns"] / 1000) if ok else "n/a"
        work_max = "%.0f us" % (r["work_max_ns"] / 1000) if ok else "n/a"
        med = (_us(r["late_p50_ns"]) + " us") if ok else (_cell(r["p50"], r["hist_cap"]) + " us")
        worst = "%.0f us" % (r["late_max_run_ns"] / 1000.0)
        lines.append("| %s | %d | %.1f | %.1f | %s | %s | %s | %s | %d of %d |" % (
            r["phase"], r["ticks"], r["seconds"], r["rate_hz"], work_med, work_max, med, worst,
            r["overruns"], r["ticks"]))
    return "\n".join(lines)


def pulse_table(pulses):
    lines = ["| Condition | Pulses | Seconds | Pulses per s | Gap median | Gap p99 | Gap worst | "
             "Gaps under 1.1 ms | Gaps 1.1 to 3 ms | Gaps 3 to 10 ms | Gaps 10 ms or more |",
             "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    for name, p in pulses.items():
        lines.append("| %s | %d | %.1f | %.1f | %.0f us | %.0f us | %.0f us | %d | %d | %d | %d |" % (
            name, p["pulses"], p["seconds"], p["rate_hz"], p["p50_us"], p["p99_us"], p["max_us"],
            p["lt1100"], p["lt1500"] + p["lt2000"] + p["lt3000"], p["lt5000"] + p["lt10000"], p["ge10000"]))
    return "\n".join(lines)


def read_text(path):
    return open(path, encoding="utf-8", errors="replace").read().rstrip() if os.path.exists(path) else None


def write_readme(out, rows, checks, env, hl, kvm, cores, plot_state, raw_rel, commit, pulses, stall, raw,
                 acc=None, clk=None, prios=None):
    kvm_word = "on" if kvm else ("off" if kvm == 0 else "unknown")
    L = []
    L.append("# Loop timing, measured in QEMU on the laptop\n")
    L.append("**Every number on this page was measured in QEMU on the laptop, KVM %s.** It is not a QNX "
             "guarantee, not a hard real-time result and not a certification claim. QEMU shares the "
             "laptop's CPUs with everything else running on it, and the measurements below show that "
             "the laptop, not the loop, decides most of what is reported.\n" % kvm_word)
    L.append("## Headline\n")
    for r in rows:
        L.append("* **%s**: wfs-ctrl ran %.0f ticks per second, not 1000; %d of its %d ticks counted as "
                 "overruns; its own work per tick had a median of %s." % (
                     r["phase"], r["rate_hz"], r["overruns"], r["ticks"],
                     ("%.0f us and a worst of %.0f us" % (r["work_med_ns"] / 1000, r["work_max_ns"] / 1000))
                     if r.get("ring_ok") else "n/a"))
    if pulses:
        rates = ", ".join("%s %.0f" % (k, v["rate_hz"]) for k, v in pulses.items())
        L.append("* A bare 1000 us timer pulse, with no wfs-ctrl, was delivered at (pulses per s): %s." % rates)
    if stall:
        L.append("* A spin test with no WorldFS process running (nothing but the QNX kernel and system "
                 "services) lost the CPU %d times in %.0f s for more than 1 ms, for up to %.1f ms at a time "
                 "(%.0f%% of the time inside jumps over 5 us). The same kind of test in plain WSL on the same "
                 "machine is in `diagnosis.md`." % (stall["gt1ms"], stall["seconds"], stall["worst_us"] / 1000,
                                                    stall["stalled_share_pct"]))
    if acc:
        worst_resid = max(abs(a["resid_ms"]) for a in acc)
        tot_missing = sum(a["missing_s"] for a in acc)
        tot_grew = sum(a["grew_s"] for a in acc)
        L.append("* The loop's worst lateness grew by %.1f s while the wall-clock time its ticks did not cover "
                 "was %.1f s; in each of the %d segments of the run the two agree to within %.1f ms (section 1, "
                 "second table). The lateness `wfs-ctrl` reports is the running total of pulses that never "
                 "arrived, not the delay of any one wake-up." % (tot_grew, tot_missing, len(acc), worst_resid))
    L.append("* So the guest does not get a steady CPU on this laptop, a pulse timer loses ticks inside the "
             "stalls, and `wfs-ctrl` (which counts pulses and measures lateness from its start) adds every "
             "lost tick to the lateness of every later tick. Its lateness, its histogram and "
             "`/world/.wfs/timing` therefore report the laptop's accumulated scheduling gaps. The 32-bit "
             "ring and the status file are at their limit about 35 s after the stack starts (section 4). "
             "They are not a measurement of the loop's own jitter. The loop's own work time (it does not "
             "accumulate) and the pulse gaps are the usable figures.\n")
    L.append("## What was run\n")
    L.append("`wfs-armdrv --loopback`, `wfs-safety` and `wfs-ctrl` on the QNX 8.0 x86_64 evidence image "
             "(`tools/evidence/build_image.sh`; kernel `procnto-smp-instr`), started by "
             "`tools/evidence/guest/ev_timing.sh` (run from this repository's copy, at priority 55). Nothing "
             "else ran in the guest in the idle phase: no `wfs-tree`, no scene, no plant. The loop is "
             "`qnx/ctrl/loop.c`: a periodic timer pulse every 1000 us, SCHED_FIFO priority 58. Its "
             "lateness is the time the loop woke minus (start time + (tick number + 1) x period) "
             "(`docs/performance.md` 2.4); `tick` counts the pulses it has handled.\n")
    L.append("The three phases are the difference of snapshots of the loop's own record "
             "(`tools/evidence/timing_dump.c` reads the shared-memory block `/wfs_timing`; the loop is never "
             "stopped or reset in between). Percentiles are nearest-rank like `qnx/ctrl/timing.c`. "
             "Idle: nothing else. Load: two busy loops, a file-listing loop and an arm-device read loop, "
             "all at priority 10. Hiload: two busy loops at priority 50 (below the loop's 58).\n")
    L.append("## 1. wfs-ctrl, three phases\n")
    L.append(md_table(rows) + "\n")
    L.append("Lateness is in whole microseconds. 'record limit' is 4,294,967 us, the most the loop's 32-bit "
             "nanosecond ring (and the `/world/.wfs/timing` file, which clamps to 32 bits) can hold: the true "
             "median was larger. The histogram's top bucket is 2000 us and every tick of every phase fell "
             "in it, so the histogram says only 'at least 2000 us'. The worst column is the loop's own "
             "64-bit worst lateness (`late_max_ns`), which is never reset, so it is the worst since the "
             "loop started, read at the end of each phase. 'Loop work' is the time from the wake-up to the "
             "end of that tick's work, which does not accumulate.\n")
    for r in rows:
        L.append("* **%s**: %s." % (r["phase"], r["desc"]))
    L.append("")
    if checks:
        allok = all(ok for _, ok in checks)
        L.append("Check: the percentiles that the C code in the guest computed for the whole run so far, in "
                 "each snapshot (%s), %s the same arithmetic done on the host from the raw histogram.\n"
                 % (", ".join(n for n, _ in checks), "equal" if allok else "DO NOT EQUAL"))
    ring_rows = [r for r in rows if r.get("ring_ok")]
    if ring_rows:
        L.append("Check: for each phase the ring's per-tick values, bucketed, %s the histogram difference.\n"
                 % ("equal" if all(r["ring_hist_agrees"] for r in ring_rows) else "do not all equal"))
    if acc:
        L.append("Where the lateness comes from. The loop measures lateness from its own start: tick n is due "
                 "at start + (n + 1) x 1 ms. A pulse the loop never receives therefore delays every later tick "
                 "by 1 ms for good. Between consecutive snapshots (the loop was never reset):\n")
        L.append(accounting_table(acc) + "\n")
        L.append("The last column is the growth of the worst lateness minus the uncovered wall time; it is "
                 "zero to within a few ms in every segment. So the seconds of lateness are the sum, from the "
                 "start, of pulses the loop never received (the wall clock produced more than it counted); "
                 "they are not seconds of delay in any one wake-up. The single gaps between pulses, measured "
                 "separately in section 2, were at most %s.\n" % _worst_gap(pulses))
    if clk:
        L.append("Clock check. `qnx/ctrl/loop.c` takes its time from the cycle counter (`ClockCycles()`), its "
                 "timer runs on CLOCK_MONOTONIC. `timing_dump` reads both back to back in every snapshot; the "
                 "difference between the two readings is a constant left by the boot, and what matters is "
                 "whether it moves:\n")
        L.append("| Snapshot | CLOCK_MONOTONIC | Cycle counter minus CLOCK_MONOTONIC | Change since the first snapshot |")
        L.append("| --- | --- | --- | --- |")
        for c in clk:
            L.append("| %s | %.3f s | %.6f s | %+.1f us after %.1f s |" % (
                c["snap"], c["mono_s"], c["offset_s"], c["change_us"], c["since_s"]))
        L.append("")
        L.append("So the two clocks agreed to within %.0f us over %.0f s in this guest (the cycle counter "
                 "is the loop's time base; both are read inside the guest, so this says nothing about whether "
                 "the guest's clock follows the host's wall clock).\n" % (max(abs(c["change_us"]) for c in clk), clk[-1]["since_s"]))
    if pulses:
        L.append("## 2. The timer pulse alone (tools/evidence/tick_probe.c, wfs-ctrl stopped)\n")
        L.append("`tick_probe` does what `wfs-ctrl` does (a CLOCK_MONOTONIC timer with a pulse event every "
                 "1000 us, `MsgReceivePulse`, SCHED_FIFO 58) and writes down when each pulse arrived. A gap is "
                 "the time between two pulses; 1000 us is correct.\n")
        L.append(pulse_table(pulses) + "\n")
        for name, p in pulses.items():
            L.append("* **%s**: %s." % (name, p["desc"]))
        L.append("")
    if stall:
        L.append("## 3. CPU stalls with no timer in use\n")
        L.append("`tick_probe stall` spins on the cycle counter for %.0f s with `wfs-safety`, `wfs-armdrv` and "
                 "`wfs-ctrl` stopped and counts every jump over 5 us:\n" % stall["seconds"])
        L.append("```\n" + (read_text(os.path.join(raw, "probe_stall.txt")) or "").strip() + "\n```\n")
        L.append("A jump over 1 ms is the guest not running at all. See `diagnosis.md` for the same test in a "
                 "plain WSL process.\n")
    for k in (1, 2):
        t = read_text(os.path.join(raw, "wfs_timing_file_%d.txt" % k))
        if t:
            if k == 1:
                L.append("## 4. What `/world/.wfs/timing` and `/world/.wfs/status` say\n")
                L.append("The whole stack (nine processes, `wfs-armdrv --loopback`) started with `wfs-start`; "
                         "the file read twice, as the guest printed it:\n")
            L.append("```\n" + t + "\n```\n")
    if any(os.path.exists(os.path.join(raw, "wfs_timing_file_%d.txt" % k)) for k in (1, 2)):
        L.append("That file is rendered by `wfs-tree` from the same record as section 1, so it shows the same "
                 "saturation.\n")
    L.append("## Conditions\n")
    L.append("| Item | Value |\n| --- | --- |")
    L.append("| Where | %s on a laptop, inside WSL2 on Windows 11 |" % env.get("qemu_version", "QEMU (version not recorded)"))
    L.append("| Host CPU | %s |" % env.get("host_cpu", "?"))
    L.append("| KVM | %s (QEMU command line in `%s/qemu_cmdline.txt`) |" % (kvm_word, raw_rel))
    L.append("| Cores given to the guest | %s |" % (cores if cores is not None else "?"))
    L.append("| Source measured | %s |" % commit)
    L.append("| Measured | %s |" % env.get("date", "?"))
    if hl:
        L.append("| Host load while it ran | WSL load average (1 min) %.2f to %.2f, mean %.2f over %d samples; "
                 "%d to %d QEMU processes on the machine (ours included) |"
                 % (hl["load1_min"], hl["load1_max"], hl["load1_mean"], hl["n"], hl["qemu_min"], hl["qemu_max"]))
    L.append("| Host load, other | `%s/host_env.txt` and `host_load.txt`: other lanes' builds and QEMUs were "
             "running on the same machine, so this is **not** a quiet-host measurement |" % raw_rel)
    L.append("")
    L.append("## Files\n")
    L.append("| File | What it holds |\n| --- | --- |")
    L.append("| `diagnosis.md` | the first timer and stall measurements, with the same test in a plain WSL process |")
    L.append("| `timing.csv` | the columns of `docs/testing.md` 18b, one row per wfs-ctrl phase |")
    L.append("| `timing_phases.csv` | the same with p99, ticks, seconds, worst, loop work time |")
    L.append("| `timing_pulse.csv` | the pulse probe, one row per condition, and the stall test |")
    L.append("| `hist_<phase>.csv` | the raw histogram of the phase: lateness bucket and tick count |")
    L.append("| `ring_<phase>.csv.gz` | every tick of the phase, as `late_ns,work_ns`, from the ring |")
    L.append("| `lateness.png` | tail curves and the ring over time (%s) |" % ("Pillow picture" if plot_state == "written" else plot_state))
    L.append("| `raw/` | what the guest sent unchanged: `snap*.txt` (the three largest gzip-compressed, the commit hook "
             "refuses 1 MB files), `probe_*.txt`, the console transcript, `pidin` lists, host record |")
    L.append("")
    if prios:
        L.append("## Priorities as `pidin` showed them in the guest\n")
        L.append("| Process | Thread | Priority and policy (`f` = FIFO, `r` = round robin) |\n| --- | --- | --- |")
        for name, tid, pr in prios:
            L.append("| %s | %d | %s |" % (name, tid, pr))
        L.append("")
        L.append("The loop thread of `wfs-ctrl` is at 58 FIFO as `qnx/common/prio.h` says. `wfs-safety` and "
                 "`wfs-armdrv` show 58 as well, where `prio.h` has 62 and 60. Why was not looked into (the "
                 "calls that set the priority return success in the source); it means the safety monitor and the "
                 "driver did not outrank the loop in this guest. Read from `raw/pidin_*.txt`.\n")
    L.append("## Limits, stated plainly\n")
    L.append("* A phase of %s s is far short of the 600,000 ticks (10 minutes) `docs/testing.md` 9 asks for a "
             "published figure. These are trial-length numbers.\n" % ", ".join("%d" % round(r["seconds"]) for r in rows))
    L.append("* One run each. `docs/performance.md` 9.2 asks for three runs and the worst of them.\n")
    L.append("* The rates in section 1 and section 2 were measured minutes apart on a shared host and are not "
             "comparable one to one. The shorter runs in `diagnosis.md` (3 s, 20 s and a run with nothing "
             "else going) delivered 871 to 947 pulses per s, against 362 to 549 here. The spread is itself "
             "the finding: the delivered rate followed what else the laptop was doing.\n")
    L.append("* The load is not the full L2 of `docs/performance.md` 3: there is no perception, no `wfs-tree` "
             "and no coprocessor client in this guest during the phases.\n")
    L.append("* The host was shared with other work (other lanes' QEMUs and builds), so every figure says as "
             "much about the laptop as about QNX. A quiet machine, or a QNX board, is needed before the "
             "loop's own jitter can be stated.\n")
    L.append("* The lateness the loop records is anchored to its start; with lost pulses it accumulates. That "
             "is a property of `qnx/ctrl/loop.c` worth a decision (a protected file; not changed here).\n")
    with open(os.path.join(out, "README.md"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(L) + "\n")


def write_pulse_csv(out, pulses, stall):
    with open(os.path.join(out, "timing_pulse.csv"), "w", newline="") as f:
        f.write("# tick_probe in the QNX guest, QEMU on the laptop; not a QNX guarantee\n")
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["measure", "condition", "pulses_or_seconds", "rate_hz", "gap_mean_us", "gap_p50_us",
                    "gap_p99_us", "gap_max_us", "gaps_lt1100", "gaps_lt1500", "gaps_lt2000", "gaps_lt3000",
                    "gaps_lt5000", "gaps_lt10000", "gaps_ge10000"])
        for name, p in pulses.items():
            w.writerow(["pulse_1000us", name, int(p["pulses"]), "%.1f" % p["rate_hz"], "%.1f" % p["mean_us"],
                        "%.1f" % p["p50_us"], "%.1f" % p["p99_us"], "%.1f" % p["max_us"], int(p["lt1100"]),
                        int(p["lt1500"]), int(p["lt2000"]), int(p["lt3000"]), int(p["lt5000"]),
                        int(p["lt10000"]), int(p["ge10000"])])
        if stall:
            w.writerow([])
            w.writerow(["stall_test", "seconds", "jumps_gt5us", "gt50us", "gt500us", "gt1ms", "gt4ms",
                        "worst_us", "stalled_share_pct"])
            w.writerow(["stall_test", "%.3f" % stall["seconds"], int(stall["jumps_gt5us"]), int(stall["gt50us"]),
                        int(stall["gt500us"]), int(stall["gt1ms"]), int(stall["gt4ms"]),
                        "%.1f" % stall["worst_us"], "%.3f" % stall["stalled_share_pct"]])


def main():
    ap = argparse.ArgumentParser(description=__doc__.strip().splitlines()[0])
    ap.add_argument("raw")
    ap.add_argument("--out", default=None)
    ap.add_argument("--commit", default=None)
    a = ap.parse_args()
    raw = os.path.abspath(a.raw)
    out = os.path.abspath(a.out) if a.out else os.path.dirname(raw)
    os.makedirs(out, exist_ok=True)
    env = load_env(raw)
    snaps, rows, checks = analyse(raw)
    if not rows:
        sys.exit("timing_report: no complete phase in %s" % raw)
    kvm, cores = kvm_from_cmdline(raw)
    if a.commit:
        commit_txt = a.commit
    elif env.get("commit"):
        dirty = env.get("commit_dirty_files", "0")
        commit_txt = env["commit"][:12] + ("-dirty" if dirty not in ("0", "") else "")
    else:
        commit_txt = "not recorded"
    cmd = "sh tools/evidence/run_timing.sh; python3 tools/evidence/timing_report.py results/timing/raw"
    write_csvs(out, rows, env, kvm, cores, cmd, commit_txt)
    pulses, stall = read_probes(raw)
    plot_state = draw_plot(out, rows, pulses)
    pulses, stall = read_probes(raw)
    write_pulse_csv(out, pulses, stall)
    write_readme(out, rows, checks, env, host_load_summary(raw), kvm, cores, plot_state,
                 os.path.relpath(raw, out).replace(os.sep, "/"), commit_txt, pulses, stall, raw,
                 lateness_accounting(snaps), clock_agreement(snaps), read_prios(raw))
    print(md_table(rows))
    print("c-vs-host percentile check:", checks)
    print("plot:", plot_state)


if __name__ == "__main__":
    main()
