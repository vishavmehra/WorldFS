# Test results: measured on host, not QNX

Every number here came from the run described below and is a host number. Rows for QNX,
QEMU or the scene and move sets say NOT RUN and carry no number.

| Field | Value |
| --- | --- |
| Date and time | 2026-12-09 12:29:29 +0530 |
| Command | `tools/run_tests.sh --host --out results/host` |
| Git commit | a98185224c8047bf758ab13d0c624f8099773b48 (tree clean, results/ excluded) |
| Machine | Microsoft Windows [Version 10.0.26300.10248]; MINGW64_NT-10.0-26300 3.6.9-b4195d69.x86_64 x86_64 |
| C compiler | gcc.exe (Rev6, Built by MSYS2 project) 16.1.0 [x86_64-w64-mingw32] |
| Python | Python 3.12.10; pytest 9.2.0 |
| make | GNU Make 4.4.1; build jobs NPROC=2 |
| host-test duration | 933 s wall, build/ warm at start |
| py-test duration | 743 s wall |

Durations are wall-clock on a shared laptop and move with whatever else it is running.
host-test has no skip count: a script passes when its host half passes. Lines containing
NOT RUN in the full host-test output (target halves that did not run): 1.

| Metric | Target | Result | Pass/fail |
| --- | --- | --- | --- |
| Level 1 unit: C checks | Every check passes | 2080072 checks in 103 files, 0 failed | PASS |
| Host-test summary (unit, contract, include audit) | 0 failed | 108 passed, 0 failed | PASS |
| Python tests (`py-test`) | 0 failed | 933 passed, 0 failed, 7 skipped, 0 errors | PASS |
| Level 2 contract tests (QNX side) | Pass on QNX | NOT RUN (needs QNX) | NOT RUN |
| Level 3 filesystem conformance, FS-1 to FS-123 | Pass | NOT RUN (needs QNX) | NOT RUN |
| Scene set: detection | 98% | NOT RUN (needs scene set) | NOT RUN |
| Scene set: false objects | Under 2% | NOT RUN (needs scene set) | NOT RUN |
| Scene set: position error, median | 5 mm | NOT RUN (needs scene set) | NOT RUN |
| Scene set: position error, 95th percentile | 12 mm | NOT RUN (needs scene set) | NOT RUN |
| Scene set: size error, median | 4 mm | NOT RUN (needs scene set) | NOT RUN |
| Scene set: shape | 90% | NOT RUN (needs scene set) | NOT RUN |
| Scene set: parent | 98% | NOT RUN (needs scene set) | NOT RUN |
| Scene set: name | 90% hosted | NOT RUN (needs scene set) | NOT RUN |
| Scene set: mass within 20% | 85% | NOT RUN (needs scene set) | NOT RUN |
| Move set: should-succeed that succeed and verify | 90% | NOT RUN (needs scene set) | NOT RUN |
| Move set: should-refuse with expected errno | 100% | NOT RUN (needs scene set) | NOT RUN |
| Move set: joint motion on refusals | Zero | NOT RUN (needs scene set) | NOT RUN |
| Move set: tree matches truth after every entry | 100% | NOT RUN (needs scene set) | NOT RUN |
| Move set: identity preserved on success | 95% | NOT RUN (needs scene set) | NOT RUN |
| Move set: median move duration | Under 10 s | NOT RUN (needs scene set) | NOT RUN |
| Level 6 resilience: kill each process | 0 unsafe motion | NOT RUN (needs QNX) | NOT RUN |
| Level 7 timing: loop lateness, stop latency, round trips | Targets in performance.md | NOT RUN (needs QNX) | NOT RUN |
