#!/usr/bin/env python3
# tests/timing_summary.py <lateness-file> — one row of timing.csv (docs/performance.md, testing.md 18b).
# Input: one wake-up lateness per line, in nanoseconds. Standard library only.
# Percentiles use the nearest-rank method. Overrun = lateness above 1000 us.
import csv, math, sys

def percentile(sorted_vals, p):
    rank = max(1, math.ceil(p / 100.0 * len(sorted_vals)))
    return sorted_vals[rank - 1]

def main(path):
    with open(path, encoding="utf-8") as f:
        late_us = sorted(float(x) / 1000.0 for x in f if x.strip())
    if not late_us:
        raise SystemExit("timing_summary: no samples")
    row = dict(samples=len(late_us),
               median_us=percentile(late_us, 50),
               p99_us=percentile(late_us, 99),
               p999_us=percentile(late_us, 99.9),
               max_us=late_us[-1],
               overruns=sum(1 for v in late_us if v > 1000.0))
    w = csv.DictWriter(sys.stdout, row.keys())
    w.writeheader()
    w.writerow(row)

if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: timing_summary.py <lateness-file>")
    main(sys.argv[1])
