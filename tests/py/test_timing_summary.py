"""tests/timing_summary.py: nearest-rank percentiles are exact integer ranks.

ceil(p / 100.0 * n) in floating point gave 1000, 9991 and 99901 at p99.9 for n = 1000, 10000 and
100000 where the exact ranks are 999, 9990 and 99900. The ranks are pinned here so the float
version cannot come back. The samples are 1..n microseconds, so the value of a rank is the rank.
"""
import csv
import importlib.util
import subprocess
import sys
from pathlib import Path

import pytest

SCRIPT = Path(__file__).resolve().parents[1] / "timing_summary.py"
spec = importlib.util.spec_from_file_location("timing_summary", SCRIPT)
ts = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ts)


@pytest.mark.parametrize("n, p50, p99, p999", [
    (1000, 500, 990, 999),
    (10000, 5000, 9900, 9990),
    (100000, 50000, 99000, 99900),
])
def test_ranks_are_exact_at_the_documented_sample_counts(n, p50, p99, p999):
    vals = [float(i) for i in range(1, n + 1)]
    assert ts.percentile(vals, 50) == p50
    assert ts.percentile(vals, 99) == p99
    assert ts.percentile(vals, 99.9) == p999


@pytest.mark.parametrize("n, p, rank", [
    (1, 99.9, 1),               # a rank is never below 1
    (1500, 99.9, 1499),         # ceil(1498.5)
    (1500, 99, 1485),           # exactly 1485
    (999, 99.9, 999),           # ceil(998.001): the top sample
    (10, 50, 5),
    (11, 50, 6),
])
def test_ranks_round_up_and_stay_in_range(n, p, rank):
    vals = [float(i) for i in range(1, n + 1)]
    assert ts.percentile(vals, p) == rank


def test_a_percentile_that_is_not_a_whole_tenth_is_refused():
    with pytest.raises(ValueError):
        ts.percentile([1.0, 2.0, 3.0], 99.95)


def test_the_script_writes_the_same_ranks_from_a_lateness_file(tmp_path):
    f = tmp_path / "late.txt"
    f.write_text("\n".join(str(i * 1000) for i in range(1, 10001)) + "\n")      # ns, 1..10000 us
    out = subprocess.run([sys.executable, str(SCRIPT), str(f)], capture_output=True, text=True,
                         timeout=60)
    assert out.returncode == 0, out.stderr
    row = list(csv.DictReader(out.stdout.splitlines()))[0]
    assert (float(row["median_us"]), float(row["p99_us"]), float(row["p999_us"]),
            float(row["max_us"])) == (5000.0, 9900.0, 9990.0, 10000.0)
    assert row["samples"] == "10000" and row["overruns"] == "9000"
