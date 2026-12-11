# WorldFS — Testing

| Field | Value |
| --- | --- |
| Document | `docs/testing.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. No test exists yet; counts below are the plan |
| Owner / authority | The user |
| Edit policy | Keep in sync with the code. Contract tests (section 3) are protected: add, never remove or loosen |
| Related | `features.md` (acceptance tests), `filesystem-spec.md` (FS requirements), `constraints.md` (invariants), `checklist.md`, `performance.md`, `datasets.md` |

---

# 0. Purpose

## 0.1 Why this document exists

WorldFS makes claims that a judge can check by running the repository: moves succeed, refusals are correct, the loop is on time, a crash is survived. Each claim needs a test that produces the evidence. And because AI models write most of the code, tests are also the fence that keeps a later change from quietly breaking an earlier one.

## 0.2 What goes wrong without it

| Without | Result |
| --- | --- |
| Unit tests for pure logic | A kinematics sign error is found on day five as "the arm misses by a centimetre" |
| Contract tests | A model removes the camera check to speed things up, and nothing fails |
| A fixed scene set | Results cannot be compared from one day to the next |
| A move set with expected errors | "Refusals work" means "the three I tried by hand" |
| Lock-step mode | Tests pass or fail with laptop load |
| Timing tests | The real-time claim is an opinion |

## 0.3 Principles

1. **Test pure logic on the host.** It takes milliseconds, so it is run constantly.
2. **Test behaviour on QNX.** The filesystem contract can only be tested with real tools on the real target.
3. **Tests state the expected answer in advance.** A test that prints a number for a human to judge is a measurement, not a test.
4. **A failing test is information.** Never delete, skip or loosen one to get green.
5. **Deterministic by default.** Fixed seeds, lock-step plant, replay coprocessor.
6. **Evidence is committed.** Results go in `results/`, with the command that produced them.

---

# 1. Test levels

| Level | What it tests | Runs on | Speed | Count (planned) | Command |
| --- | --- | --- | --- | --- | --- |
| 1. Unit | Pure functions | Host (and QNX) | Milliseconds | About 180 | `make test-host` |
| 2. Contract | Invariants and the errno map | Host and QNX | Seconds | 16 | Part of `make test-host` and `make test` |
| 3. Filesystem conformance | `FS-n` requirements with real tools | QNX | Seconds each | About 120 | `tests/run.sh fs` |
| 4. Scene set | Perception against ground truth | QNX + plant, lock-step | Minutes | 50 scenes | `tests/run.sh scenes` |
| 5. Move set | Moves and refusals | QNX + plant, lock-step | About 30 minutes | 200 moves | `tests/run.sh moves` |
| 6. Resilience | Kill each process | QNX + plant | About 20 minutes | 7 processes × 20 | `tests/run.sh kill` |
| 7. Timing | Loop lateness, stop latency, filesystem round trips | QNX | 25 minutes | 7 measures | `tests/run.sh timing` |
| 8. Manual | The walkthrough script; tools in section 11 of the spec | QNX | 15 minutes | 9 scenes | By hand, logged |

`make test` runs levels 1 to 7 and writes `results/summary.md`.

---

# 2. Layout

```
tests/
  unit/
    test_math3d.c        test_backproject.c   test_plane.c
    test_cluster.c       test_fit.c           test_tracker.c
    test_relations.c     test_mass.c          test_placement.c
    test_stability.c     test_payload.c       test_rules.c
    test_checks.c        test_kin.c           test_ik.c
    test_collide.c       test_rrt.c           test_traj.c
    test_law.c           test_sanitize.c      test_errmap.c
    harness.h            (tiny assert macros; no framework)
  contracts/             (PROTECTED)
    c_rt_forbidden_calls.sh     c_sanitize.c
    c_errno_map.c               c_pure_files.sh
    c_refuse_no_motion.py       c_verify_before_ok.py
    c_no_create.sh              c_single_door.sh
    c_driver_limits.py          c_estop_latch.sh
    c_reply_once.py             c_perm_creds.sh
    c_stale_refuses.sh          c_version_reject.c
    c_no_linux_calls.sh         c_walkthrough_offline.sh
  fs/
    fs_namespace.sh  fs_dir.sh  fs_stat.sh  fs_rename.sh
    fs_create.sh  fs_links.sh  fs_props.sh  fs_control.sh
    fs_errors.sh  fs_concurrency.sh
  scenes/                 generated: scene_NN.xml, scene_NN.truth.json
  gen_scenes.py           fixed seed
  moves.yaml              200 entries
  run.sh                  orchestrates levels 3 to 7
  lib/                    helpers: boot QEMU, run a command on the target, read plant truth
results/
  summary.md  unit.txt  fs.txt  scenes.csv  moves.csv  kill.csv  timing.csv  trace/
  host/                   host only, no QNX
    unit.txt  py.txt  summary.md  clean_clone.txt  2026-12-*.txt
```

`results/host/` holds the host-only results. `results/summary.md` is the QNX `make test` file, and `results/host/summary.md` is the host-only one.

| File in `results/host/` | Written by | What it holds |
| --- | --- | --- |
| `unit.txt` | `make results-host` | The last 60 lines of `make host-test`, under a header with the command, the full commit hash and "last 60 of N lines" |
| `py.txt` | `make results-host` | The same for `make py-test` |
| `summary.md` | `make results-host` | Starts with "measured on host, not QNX". Records the date with its time zone, the commit hash and whether the tree was clean, the machine, the pass, fail and skip counts, the durations, and NOT RUN rows for QNX, QEMU and the scene and move sets |
| `clean_clone.txt` | `make check-clone` | The clean-clone check: a fresh clone of main and its six steps |
| `2026-12-*.txt` | earlier runs | History. They stay as they are |

`make results-host` writes the first three files. The target was merged to main as f5e12e4 (merge e9a6c05); L10 did not run it.

## 2.1 Why no test framework

A 40-line `harness.h` with `CHECK(cond)`, `CHECK_NEAR(a, b, tol)` and a counter is enough, compiles anywhere including QNX, and adds no dependency.

---

# 3. Contract tests (protected)

These guard the invariants in `constraints.md` section 3. **They are never removed, skipped or loosened.** If one seems wrong, tell the user.

| Test | Invariant | What it does | Pass when |
| --- | --- | --- | --- |
| `c_rt_forbidden_calls` | I-6 | Greps `ctrl/loop.c`, `safety/monitor.c`, `armdrv/limits.c` for allocation, lock, stdio and file calls inside fenced regions | No match |
| `c_pure_files` | P5 | Compiles every `(pure)` file with the host compiler and an empty QNX include path | All compile |
| `c_no_linux_calls` | — | Greps `qnx/` for the Linux-only list | No match |
| `c_sanitize` | I-11 | Feeds `../`, `;rm -rf /`, empty, 300 characters, control bytes, Unicode | Output always matches the name pattern |
| `c_errno_map` | I-15 | Compares `errmap.h` with a table transcribed from `filesystem-spec.md` 8.1 | Identical |
| `c_version_reject` | — | Maps a scene block with a wrong version | Reader refuses and reports unhealthy |
| `c_refuse_no_motion` | I-2 | Runs the 80 should-refuse moves; records joint positions before and after | Maximum change under 0.01 degrees on every joint |
| `c_verify_before_ok` | I-1 | Forces the plant to drop the object after the arm reports done but before verification | `mv` returns `EIO`, not 0 |
| `c_no_create` | I-3 | `cp`, `touch`, `mkdir` in an object, hard link | Each refused with the spec's errno; scene object count unchanged |
| `c_single_door` | I-4 | A process outside the policy opens `/dev/arm0`; and greps that only `ctrl` and `safety` reference it | Refused; grep clean |
| `c_driver_limits` | I-5 | Writes out-of-range commands directly to `/dev/arm0` from a test process allowed to connect | Rejected; reject counter increments; joints do not move |
| `c_estop_latch` | I-8 | Stop; attempt to re-arm as a non-operator; attempt a move | Re-arm refused; move returns `ECANCELED` |
| `c_reply_once` | I-10 | Kills a client mid-`mv`; cancels with a signal; floods 50 concurrent renames | No hung client; no crash; tree process healthy |
| `c_perm_creds` | I-13 | Two users, three permission patterns | Matches the spec table |
| `c_stale_refuses` | I-14 | Stops the frame stream | Writes `ESTALE` within the limit plus 0.5 s; reads succeed |
| `c_walkthrough_offline` | I-16 | Disables the network to the host's outside; runs `make start` and the first move | Works |

## 3.1 Rules for contract tests

| Rule | Why |
| --- | --- |
| Add only | They are the walls |
| A change to one needs the user's yes and a decision record | Same |
| They run on every `make test-host` (host-capable ones) and every `make test` | Cheap insurance |
| A failure blocks any merge | No exceptions |
| They do not depend on timing, except `c_stale_refuses` with a wide margin | No flakiness |

---

# 4. Required unit tests per module

Minimum cases. "Boundary" means each relevant threshold in `config-thresholds.md`, tested just inside and just outside.

| Module | Cases that must exist |
| --- | --- |
| `math3d` | Quaternion multiply and inverse round trip; transform compose and invert; rotation of unit axes |
| `backproject` | Centre pixel; a corner; round trip with projection to 0.1 mm |
| `plane` | Flat table with noise; table plus objects; tilted plane rejected; too few points |
| `cluster` | Two boxes 2 cm apart → 2; touching → 1; below minimum size → 0; 64 objects |
| `fit` | Synthetic box, cylinder, sphere each identified; size within 2 mm; noisy input |
| `tracker` | Stationary; steady motion; two crossing; occluded 3 s keeps identity; lost after timeout; tentative not confirmed on 4 hits; 64 tracks |
| `relations` | On; in; neither (lost+found); stacked three high; overlap exactly 50% |
| `mass` | Each class in the table; unknown class; margin by source |
| `placement` | Empty surface; nearly full; full → none; clearance respected; four orientations; never overlaps |
| `stability` | Cube centre → yes; tall thin near edge → no; on sphere → no; on fragile → no; support smaller than footprint → no |
| `payload` | Light near; light far; heavy near; just under and just over the limit |
| `rules` | Each verb; first deny wins; `unless`; malformed line reports its number and keeps old rules; empty file; comment lines |
| `checks` | Each of the 15 checks failing alone; two failing → first in order wins; all pass |
| `kin` | Forward kinematics at zero and at 20 random poses against plant values; Jacobian against finite differences |
| `ik` | 1,000 random reachable poses solved within tolerance; unreachable → failure; near singular → converges or fails cleanly; seeded continuity |
| `collide` | Clear; touching; penetrating; held object counted |
| `rrt` | Open space → straight line; wall → path around; sealed → failure within budget; same seed → same path |
| `traj` | Limits never exceeded at any sample; zero velocity at ends; speed scale applied; single-segment and multi-segment |
| `law` | Zero error → gravity term only; sign of correction; saturation |
| `sanitize` | See contract test, plus ordinary labels unchanged |
| `errmap` | Every reason code maps; no code maps twice |

---

# 5. Filesystem conformance tests

One or more shell tests per `FS-n` requirement, using the standard tools on the target. Each test prints `PASS FS-n` or `FAIL FS-n <what happened>`.

| File | Requirements | Examples |
| --- | --- | --- |
| `fs_namespace.sh` | FS-1 to FS-14 | Mount exists; starts in `observe`; names match the pattern; inode stable across a move |
| `fs_dir.sh` | FS-15 to FS-29 | Sorted listing; dot entries; `mkdir` zone; `rmdir` rules |
| `fs_stat.sh` | FS-30 to FS-46 | Size is grams; times; `chmod` and `chown` rules; persistence across a `wfs-scene` restart |
| `fs_rename.sh` | FS-47 to FS-58 | Blocks until verified; zero on success; `EEXIST`; into itself; relabel |
| `fs_create.sh` | FS-59 to FS-66 | Discard; `EPERM` on create; `EMLINK` |
| `fs_links.sh` | FS-67 to FS-72 | Link follows object; lost object; `flock` gives `EBUSY`; released on death |
| `fs_props.sh` | FS-73 to FS-80 | Format of each property by regular expression; read-only ones refuse writes; streaming |
| `fs_control.sh` | FS-81 to FS-89 | Stop from any user; per-caller `why`; bad rules keep old; views read-only |
| `fs_errors.sh` | FS-90 to FS-112 | One trigger per errno; first failing check wins; `why` set; `refused` event |
| `fs_concurrency.sh` | FS-113 to FS-123 | Reads during a move; two moves queue; client killed mid-move; audit log lines |

Example:

```sh
# FS-13: st_ino must not change across a successful rename
before=$(ls -di /world/shelf/upper/gear | awk '{print $1}')
mv /world/shelf/upper/gear /world/orders/1043/ || { echo "FAIL FS-13 mv failed"; exit 1; }
after=$(ls -di /world/orders/1043/gear | awk '{print $1}')
[ "$before" = "$after" ] && echo "PASS FS-13" || echo "FAIL FS-13 $before != $after"
```

---

# 6. Scene set

| Item | Detail |
| --- | --- |
| Size | 50 scenes, 4 to 12 objects each |
| Generator | `tests/gen_scenes.py --seed 20261208` |
| Ground truth | Name, class, pose, size, mass, parent place, from the plant |
| Mode | Lock-step plant; replay coprocessor |

| Metric | How computed | Target |
| --- | --- | --- |
| Detection | Objects in truth that have a matching directory | 98% |
| False objects | Directories with no truth object | Under 2% |
| Position error | Distance between `.pose` and truth, median and 95th percentile | 5 mm, 12 mm |
| Size error | Per dimension | 4 mm median |
| Shape | Correct primitive | 90% |
| Parent | Correct place | 98% |
| Name | Label equals truth class | 90% hosted; local reported separately |
| Mass | Within 20% | 85% |

Output: `results/scenes.csv`, one row per object per scene.

## 6.1 Rules for the scene set

- The seed is frozen once the first results are recorded.
- A scene that the generator produces with touching objects is kept; the failure is counted. Do not curate the set to look good.
- If the generator must change, bump a set version and keep old results labelled with theirs.

---

# 7. Move set

`tests/moves.yaml`, 200 entries. Each runs against a named scene, from a fresh reset.

| Group | Count | Composition |
| --- | --- | --- |
| Should succeed | 120 | Shelf to tote 40; tote to tote 15; bench to shelf 20; into containers 15; loaded containers 10; relabel 10; discard 10 |
| Should refuse | 80 | Mode 4; existence 5; permission 8; freshness 4; busy 5; rules 6; payload 6; graspable 5; not empty 5; capacity 6; load 5; fit 5; stability 6; reach 5; path 5 |

For each entry the runner records: errno, duration, joint motion, whether the tree matches plant truth afterwards, inode before and after.

| Metric | Target |
| --- | --- |
| Should-succeed that succeed and verify | 90% |
| Should-refuse with the expected errno | 100% |
| Joint motion on refusals | Zero |
| Tree matches truth after every entry | 100% |
| Identity preserved on success | 95% |
| Median move duration | Under 10 s |

A should-succeed move that fails is acceptable **only** if it fails honestly: an error is returned and the tree matches truth. A move that returns 0 with the object somewhere else is a critical bug.

---

# 8. Resilience tests

For each of `eyes`, `scene`, `plan`, `referee`, `tree`, `ctrl`, `safety`: kill it 10 times while idle and 10 times during a move.

| Process killed | Must hold |
| --- | --- |
| `wfs-eyes` | Reads work; writes `ESTALE` within 2.5 s; restart within 10 s; arm never moves unexpectedly |
| `wfs-scene` | Same; names and inodes unchanged after restart |
| `wfs-plan` | That `mv` returns `EIO`; arm holds; next `mv` works |
| `wfs-referee` | Writes `EIO`; next works after restart |
| `wfs-tree` | `/world` returns; names intact; a move in progress ends at a stable placement |
| `wfs-ctrl` | Brake within 2 ms; latched; operator re-arm restores |
| `wfs-safety` | Driver brakes on monitor silence; latched |

Output: `results/kill.csv` with recovery times.

---

# 9. Timing tests

Detail and method are in `performance.md`. Summary:

| Measure | Samples | Report |
| --- | --- | --- |
| Loop wake-up lateness, idle | 600,000 (10 minutes) | Median, 99.9th percentile, maximum |
| Same, under load | 600,000 | Same |
| Loop work time | Same runs | Median, maximum |
| Overruns | Same runs | Count |
| Stop latency | 1,000 | Maximum |
| `stat` round trip | 100,000 | Median, 99th percentile |
| Refusal latency (permission) | 10,000 | Median, maximum |

Every timing result records: host CPU, cores given to QEMU, QEMU version, whether hardware virtualisation was on, the commit.

**A timing test never "passes" by assertion alone.** The numbers are reported whatever they are. The targets are goals.

---

# 10. Manual tests

| Test | Steps | Logged in |
| --- | --- | --- |
| Warehouse scenes 1 to 9 | `walkthrough.md` section 3, five runs each | `walkthrough.md` rehearsal log |
| Tool compatibility | Each tool in `filesystem-spec.md` section 11 | `handover.md` |
| First ten minutes | `design-doc.md` section 20, following only the README | `user-testing.md` |
| Fresh clone | A clean directory, then the README's host steps (venv, `make models`, `make host-test`, `make start-host`); `make check-clone` repeats them. The QNX steps (`make start`) need the SDP | `checklist.md` F1; `results/judge-run/README-run-2026-12-10.md` |
| File manager | Listing, thumbnails, drag | `handover.md` (U-03) |

---

# 11. What "green" means

| Statement | Means |
| --- | --- |
| "Host green" | `make test-host` exits 0: all unit tests and host-capable contract tests pass |
| "Target green" | `make test` exits 0: levels 1 to 6 pass their targets, contract tests all pass, timing numbers recorded |
| "Feature done" | Its acceptance test in `features.md` section 10 passes on the user's machine |
| "Walkthrough ready" | Every scene 5 of 5 in the rehearsal log |

A merge needs host green. A merge touching `qnx/` needs the relevant target tests. A milestone needs its sign-off list in `checklist.md` section H.

## 11.1 When a test fails

1. Read the failure. Do not rerun hoping it passes.
2. Decide: is the code wrong, or is the test wrong?
3. If the code is wrong: fix the code.
4. If you believe the test is wrong: **stop and tell the user**, with the reason. Do not edit the test.
5. If it fails only sometimes: it is a bug (in the code or the test). Log it in `bugs.md` with tag `DETERMINISM`. Do not add a retry.
6. After two failed fix attempts: escalate (see `models.md`).

---

# 12. Test helpers

| Helper | Does |
| --- | --- |
| `lib/boot.sh` | Starts QEMU with the test image; waits for `/world` |
| `lib/target.sh "<cmd>"` | Runs a command on QNX over SSH; returns its exit status and output |
| `lib/plant.py reset <scene>` | Loads a scene, lock-step |
| `lib/plant.py truth` | Prints ground truth as JSON |
| `lib/plant.py joints` | Prints joint positions |
| `lib/plant.py perturb <object> <dx> <dy>` | Nudges an object |
| `lib/plant.py drop` | Makes the gripper release (for slip tests) |
| `lib/plant.py freeze_frames` | Stops the frame stream (for staleness) |
| `lib/as_user.sh <user> "<cmd>"` | Runs a command as another user on the target |
| `armdrv --loopback` | Echoes commands as state, no plant |
| `wfs-scene --truth` | Scene from plant truth, bypassing perception |
| `wfs-tree --static` | Hard-coded tree |

---

# 13. Coverage expectations

We do not chase a percentage. We require:

| Area | Expectation |
| --- | --- |
| Every `(pure)` function | At least one normal case, one boundary and one bad input |
| Every errno in the spec | Triggered by at least one test |
| Every `FS-n` | At least one test |
| Every invariant I-n | A contract test |
| Every referee check | At least five should-refuse moves |
| Every property file | A format test |
| Every process | A kill test |
| Every warehouse scene | Five rehearsals |

---

# 14. Example tests

## 14.1 A good unit test

```c
/* test_stability.c */
#include "harness.h"
#include "stability.h"

static void tall_thin_near_edge_is_refused(void) {
    wfs_place_t shelf = make_surface(0.80, 0.25);
    wfs_object_t vial = make_cylinder(0.0125, 0.06, 0.030 /*kg*/);
    wfs_pose_t   p    = pose_at(0.39, 0.0, 0.0);          /* 1 cm from the edge */
    CHECK(!stability_on_surface(&vial, &shelf, &p));
}

static void cube_in_the_middle_is_accepted(void) {
    wfs_place_t shelf = make_surface(0.80, 0.25);
    wfs_object_t cube = make_box(0.05, 0.05, 0.05, 0.1);
    wfs_pose_t   p    = pose_at(0.0, 0.0, 0.0);
    CHECK(stability_on_surface(&cube, &shelf, &p));
}
```

Why it is good: one behaviour per test; the name states the expectation; the numbers have comments; no I/O.

## 14.2 A bad test

```c
static void test_stability(void) {
    for (int i = 0; i < 100; i++) {
        double x = rand() / (double)RAND_MAX;
        printf("%f -> %d\n", x, stability_on_surface(&o, &s, pose_at(x, 0, 0)));
    }
}
```

Why it is bad: random without a seed; prints for a human to judge; asserts nothing; fails nothing.

## 14.3 A good behaviour test

```python
# c_refuse_no_motion.py (excerpt)
for m in refusals:
    plant.reset(m.scene)
    before = plant.joints()
    rc, _ = target(m.cmd)
    after = plant.joints()
    assert rc == errno_of(m.expect), f"{m.id}: got {rc}"
    assert max(abs(a - b) for a, b in zip(after, before)) < 0.01, f"{m.id}: arm moved"
```

---

# 15. Anti-patterns

| Anti-pattern | Why it is harmful | Instead |
| --- | --- | --- |
| A retry loop around a flaky test | Hides a real nondeterminism | Find the cause |
| `sleep 2` to "let things settle" | Slow and still flaky | Wait on a condition with a timeout |
| A tolerance chosen so the current output passes | The test now tests nothing | Derive the tolerance from the requirement |
| Testing through the plant what could be tested purely | Slow; hard to diagnose | Unit test the pure function |
| A test that needs a hosted model | Fails offline; costs quota | Replay |
| A test that depends on another test's leftovers | Order-dependent | Reset the scene per test |
| Asserting on a full text dump | Breaks on any wording change | Assert on the fields that matter |
| One giant test | A failure tells you little | Many small ones |
| Commenting out a failing test "for now" | It never comes back | Fix, or tell the user |

---

# 16. Continuous running

There is no hosted CI in P0 (no budget, and the QNX toolchain needs a licence on the runner). Instead:

| When | Run |
| --- | --- |
| Before every commit | `make test-host` (the pre-commit hook reminds; it does not run it for you) |
| Before a merge touching `qnx/` | The relevant target tests |
| Every evening | `make test`; commit `results/` |
| Before recording | `make test` on the tagged commit |

---

# 17. Ownership

| Thing | Written by | Reviewed by |
| --- | --- | --- |
| Unit tests | Sonnet, with the code | Opus for algorithm modules |
| Contract tests | Sonnet from an Opus plan | Opus; the user |
| Filesystem tests | Sonnet | A different Sonnet session |
| Scene and move sets | Sonnet | The user spot-checks 10 entries |
| Running tests and reporting | Haiku | — |
| Results commits | Haiku | — |

---

# 18. Definition of "tested"

A piece of code is tested when:

- [ ] Its pure parts have unit tests covering normal, boundary and bad input.
- [ ] Any invariant it touches has a passing contract test.
- [ ] Any `FS-n` it implements has a passing conformance test.
- [ ] Its feature's acceptance test passes on the user's machine.
- [ ] The results are committed.

---

# 18b. Result file formats

So results from different days can be compared by a script.

| File | Columns |
| --- | --- |
| `results/scenes.csv` | `set_version, scene, object_id, truth_class, label, detected, pos_err_mm, size_err_mm, shape_ok, parent_ok, mass_truth_g, mass_est_g` |
| `results/moves.csv` | `id, scene, cmd, expect, got, ok, dur_ms, joint_motion_deg, tree_matches_truth, inode_before, inode_after` |
| `results/kill.csv` | `process, phase (idle/move), trial, writes_refused_after_ms, recovered_after_ms, unsafe_motion (0/1), names_intact (0/1)` |
| `results/timing.csv` | `measure, condition, samples, median_us, p999_us, max_us, overruns, host_cpu, qemu_cores, kvm (0/1), commit` |
| `results/summary.md` | A table of each metric, its target, its result, and pass or fail; the date; the commit |

Every file starts with a comment line giving the command that produced it and the commit hash.

---

# 18c. Test IDs

| Prefix | Meaning | Defined in |
| --- | --- | --- |
| `AT-<feature>` | Acceptance test for a feature | `features.md` section 10 |
| `FS-<n>` | Filesystem requirement | `filesystem-spec.md` |
| `c_<name>` | Contract test | Section 3 here |
| `M-<nnn>` | An entry in the move set | `tests/moves.yaml` |
| `scene_<nn>` | A scene in the scene set | `tests/scenes/` |
| `test_<module>_<topic>` | A unit test file | `tests/unit/` |

When a test fails, quote its ID in the bug entry.

---

# 19. Instructions for AI agents

- Write the test in the same change as the code.
- Never edit a file under `tests/contracts/` except to add a new test.
- Never change an expected value or tolerance to make a test pass.
- When you report "tests pass", paste the count and the last lines of output.
- If the test count went down, say so and why.
- Use the helpers in section 12; do not invent new ways to reach the target.
- Timing results are reported as measured, never adjusted.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `features.md` | Acceptance tests per feature |
| `filesystem-spec.md` | The `FS-n` requirements |
| `constraints.md` | The invariants |
| `performance.md` | How timing is measured |
| `datasets.md` | The scene and move sets as data |
| `checklist.md` | What a reviewer verifies |
| `bugs.md` | Where failures are recorded |
