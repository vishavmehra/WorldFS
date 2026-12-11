"""tools/evidence/timing_report.py on small made-up snapshots (no QEMU): phases are the difference of
cumulative snapshots, the lateness accounting adds up, '>=' marks the histogram's top bucket."""
import gzip
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "evidence"))
import timing_report as tr  # noqa: E402

CAP = 2000


def snap_text(mono_ns, ring, late_max_ns, first_tick=0):
    """One wfs_timing_dump snapshot; ring is the list of (late_ns, work_ns) of every tick so far."""
    hist = {}
    for late, _ in ring:
        b = min(late // 1000, CAP)
        hist[b] = hist.get(b, 0) + 1
    lines = ["# wfs_timing_dump 1", "mono_ns %d" % mono_ns, "cycles_ns %d" % mono_ns, "version 2",
             "period_us 1000", "head %d" % (first_tick + len(ring)),
             "overruns %d" % sum(1 for late, _ in ring if late > 1_000_000), "ring 65536",
             "hist_max_us %d" % CAP, "overrun_limit_us 1000", "late_max_ns %d" % late_max_ns,
             "ring_first_tick %d" % first_tick, "ring_entries %d" % len(ring)]
    lines += ["H %d %d" % (b, n) for b, n in sorted(hist.items())]
    lines += ["R %d %d" % r for r in ring]
    lines.append("# end")
    return "\n".join(lines) + "\n"


def write_run(tmp_path):
    # 100 ticks in the first 0.15 s (50 pulses lost, lateness 50 ms), then 100 ticks in the next 0.2 s
    ring0 = [(i * 500, 30000) for i in range(100)]
    ring1 = ring0 + [(50_000_000 + i * 1000, 40000) for i in range(100)]
    (tmp_path / "snap0.txt").write_text(snap_text(1_000_000_000, ring0, 99 * 500))
    with gzip.open(tmp_path / "snap1.txt.gz", "wt") as f:      # the big ones are kept compressed
        f.write(snap_text(1_350_000_000, ring1, 50_000_000 + 99 * 1000 + 50_000_000))
    return tmp_path


def test_phase_is_the_difference_of_two_snapshots_and_reads_gzip(tmp_path):
    snaps, rows, checks = tr.analyse(str(write_run(tmp_path)))
    assert set(snaps) == {"snap0", "snap1"}
    idle = rows[0]
    assert idle["phase"] == "idle"
    assert idle["ticks"] == 100
    assert abs(idle["seconds"] - 0.35) < 1e-9
    assert idle["ring_ok"] and idle["ring_n"] == 100
    assert idle["ring_hist_agrees"]
    assert idle["work_med_ns"] == 40000


def test_top_bucket_is_marked_as_a_lower_bound():
    assert tr._cell(2000, 2000) == ">=2000"
    assert tr._cell(1999, 2000) == "1999"


def test_lateness_accounting_is_wall_time_minus_ticks(tmp_path):
    snaps, _, _ = tr.analyse(str(write_run(tmp_path)))
    acc = tr.lateness_accounting(snaps)
    assert len(acc) == 1
    a = acc[0]
    assert abs(a["wall_s"] - 0.35) < 1e-9
    assert abs(a["counted_s"] - 0.1) < 1e-9
    assert abs(a["missing_s"] - 0.25) < 1e-9
    # the made-up late_max values are arbitrary; only the arithmetic of the columns is under test here
    assert abs(a["grew_s"] - ((50_000_000 + 99 * 1000 + 50_000_000) - 99 * 500) / 1e9) < 1e-12
    assert abs(a["resid_ms"] - (a["grew_s"] - a["missing_s"]) * 1000) < 1e-9


def test_nearest_rank_matches_ctrl_timing_c():
    h = {1: 50, 2: 49, 2000: 1}                      # 100 ticks
    assert tr.nearest_rank(h, 1, 2) == 1             # rank 50
    assert tr.nearest_rank(h, 99, 100) == 2          # rank 99
    assert tr.nearest_rank(h, 999, 1000) == 2000     # rank 100
