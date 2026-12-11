# WorldFS — Review Checklist

| Field | Value |
| --- | --- |
| Document | `docs/checklist.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Stable from 2026-12-08 |
| Owner / authority | The user. A change is approved only when the relevant sections here are ticked |
| Edit policy | Stable. Add an item only after a real problem slipped through (log it in section N) |
| Related | `constraints.md`, `models.md`, `testing.md`, `bugs.md`, `competition-rules.md`, `submission.md` |

---

# 0. Purpose

## 0.1 Why this document exists

AI-written diffs look right. They compile, they read well, and the summary says "done". The failures are in what is not said. This checklist exists to catch the specific ways AI changes go wrong on this project, before they are merged.

## 0.2 The failure modes it targets

| Failure mode | What it looks like | Caught by |
| --- | --- | --- |
| Invented QNX API | A plausible function that is not in SDP 8.0 | A7, D2 |
| Linux idiom in QNX code | `epoll`, `inotify`, `/proc/self` | A7, D1 |
| Optimistic "done" | "Tests pass" with no output shown | A4 |
| Weakened test | A tolerance widened, an assert removed, a test skipped | A5 |
| Scope drift | The diff does more than the plan | A1, A2 |
| Silent dependency | A new include, package or tool | A6 |
| Real-time violation | `malloc`, a lock or a `printf` in the loop | B1 |
| Layer bypass | The planner writing to the arm | B3 |
| Dishonest tree | Success replied before verification | B4 |
| Struct change without version bump | Garbage after one process restarts | C1 |
| Hard-coded number | A threshold in a `.c` file | B6 |
| Unsanitised model output | A label used as a path | D5 |
| Overclaim | "Guaranteed" in a README | E3 |
| Stale docs | Handover says ⏳ for something merged | A9 |

## 0.3 How to use it

1. Pick the sections that apply, using the quick-picker in section L.
2. **Section A applies to every change.**
3. Tick only what you have personally verified. "The agent said so" is not verification.
4. If any item fails, the change is not approved. Send it back with the item number.
5. The reviewer is never the author (see `models.md` 2.5).

---

# A. Every change

| # | Check | How to verify |
| --- | --- | --- |
| A1 | A plan was posted before the code, and the diff matches it | Compare the file list in the plan with `git diff --stat` |
| A2 | The change touches one module | `git diff --stat`: one folder under `qnx/` or `host/`, plus tests and docs |
| A3 | No protected file was touched, or it was and the extra review happened | Compare with `constraints.md` section 1; look for the pre-commit hook's output |
| A4 | Checks are green **on the user's machine** | Run `make test-host` yourself; do not trust a pasted "passed" |
| A5 | No test was deleted, skipped, commented out or loosened | `git diff -- tests/`: look for removed asserts, changed tolerances, `skip`, `#if 0` |
| A6 | No new dependency | `git diff` for new `#include <...>` of non-system headers, new `import`, new lines in any requirements file |
| A7 | No invented or Linux-only API | Every new QNX call: find it in `$QNX_TARGET/usr/include` or the 8.0 docs, or see a `VERIFY` marker. `grep` the diff for the Linux-only list in `constraints.md` |
| A8 | Units and frames are stated and SI | New variables with non-SI units carry a suffix |
| A9 | Docs updated: `handover.md`, `diff.md`, `models.md`; `decisions.md` and `bugs.md` if relevant | Open each; the entry exists and is factual |
| A10 | The end-of-task report was given in the standard shape and says which model did what | Read it |
| A11 | Nothing was published | No push to a public remote, no upload |
| A12 | No secret in the diff | `git diff | grep -iE 'key|token|secret|nvapi|AIza'` |
| A13 | The change serves a feature ID | The plan names one |

---

# B. Core logic and configuration

For any change under `qnx/ctrl`, `qnx/safety`, `qnx/armdrv`, `qnx/referee`, `qnx/plan`, `qnx/tree/connect.c`, `queue.c`, `perm.c`, or `qnx/common`.

| # | Check | How to verify |
| --- | --- | --- |
| B1 | Real-time code has no allocation, lock, blocking I/O or logging | `grep -nE 'malloc|calloc|free|printf|mutex|fopen|MsgSend\b' qnx/ctrl/loop.c qnx/safety/monitor.c`; read fenced regions |
| B2 | `wfs-ctrl` and `wfs-safety` send only pulses to slower processes | Read every send in the diff |
| B3 | Only `wfs-ctrl` and `wfs-safety` open `/dev/arm0` | `grep -rn '/dev/arm0' qnx/` |
| B4 | A move replies success only after verification | Trace the reply paths in `queue.c`; contract test `c_verify_before_ok` passes |
| B5 | Every client request is replied to exactly once on every path | Walk each branch, including errors, unblock and client death; contract test `c_reply_once` |
| B6 | No tunable number outside `config.h` | `git diff` for numeric literals other than 0, 1, 2 and array sizes |
| B7 | A changed number in `config.h` was requested, is inside its safe range, and is logged in `config-thresholds.md` | Open both |
| B8 | The fixed order of checks is unchanged | Compare `checks.c` with `constraints.md` 3.1 |
| B9 | errno values match the spec | Contract test `c_errno_map` passes |
| B10 | A refused request causes zero motion | Contract test `c_refuse_no_motion` passes |
| B11 | Driver limits were not relaxed | `git diff qnx/armdrv/limits.c` |
| B12 | The safety latch still starts stopped and still needs the operator group to re-arm | Read `estop.c`; contract test `c_estop_latch` |
| B13 | Permission checks use credentials from the message | Read `perm.c`; contract test `c_perm_creds` |
| B14 | Path search uses a request-derived seed | Read `rrt.c` |
| B15 | Pure files are still pure | They compile on the host with no QNX headers |
| B16 | Opus reviewed, and the user said yes | Stated in the report |

---

# C. Data and message formats

For any change to `ipc.h`, `shm.h`, a record sent to the plant, the coprocessor JSON, the name table or the audit log format.

| # | Check | How to verify |
| --- | --- | --- |
| C1 | The version constant was bumped | `git diff qnx/common/` |
| C2 | Every process that includes the header was rebuilt and restarted | `make clean && make`; boot |
| C3 | Fixed-width integer types; no pointers; no `long`, `size_t` or `bool` across a process boundary | Read the struct |
| C4 | Layout is the same on x86_64 and aarch64le | Explicit padding or packing; a `static_assert` on size |
| C5 | Readers reject a wrong version gracefully | A test feeds a wrong version |
| C6 | The name table and audit log remain plain text and backward readable | Read an old file with the new code |
| C7 | The coprocessor contract still carries `"v"` and old recordings still load | `make start` in replay mode |
| C8 | `filesystem-spec.md` and `technical-doc.md` were updated | Open them |
| C9 | A decision record exists if meaning changed | `decisions.md` |

---

# D. Platform integration (QNX-specific code)

| # | Check | How to verify |
| --- | --- | --- |
| D1 | No Linux-only call | `grep -nE 'epoll|inotify|timerfd|signalfd|eventfd|io_uring|/proc/self' -r qnx/` |
| D2 | Each QNX call exists in SDP 8.0 with this signature | Find the prototype in the SDP headers; remove the `VERIFY` marker only then |
| D3 | Each QNX call's return value is checked | Read the diff |
| D4 | Resource manager handlers return the right status (the framework's "no reply yet" versus an errno versus a reply) | Read each handler's return paths |
| D5 | Model output is sanitised before use as a name, path or number | Contract test `c_sanitize`; read `coproc_client.c` |
| D6 | The security policy still restricts `/dev/arm0` attach and connect | Read `worldfs.secpol`; AT-R1 |
| D7 | Nothing new runs as root | `pidin` user column after boot |
| D8 | The fallback tier in `technical-doc.md` 7.2 was not changed silently | If tier changed: decision record and handover note |
| D9 | It builds for both x86_64 and aarch64le | `make` for both |
| D10 | It ran on QNX, not only on the host | The report shows target output |
| D11 | Host and target are not confused: nothing under `host/` is included from `qnx/` | `grep -rn 'host/' qnx/` |

---

# E. Content and text

For `why` messages, the manual page, README, docs, Devpost text, narration and on-screen text.

| # | Check | How to verify |
| --- | --- | --- |
| E1 | Plain English, short sentences | Read aloud |
| E2 | Every number is measured, or labelled a target | Trace each number to `results/` |
| E3 | No "guaranteed", "certified", "proven", "first ever" | `grep -rniE 'guarantee|certif|proven|first ever|world.s first' README.md docs/ ` and judge each hit |
| E4 | Simulation is stated wherever the arm is mentioned | Read |
| E5 | No brand, product or company name in anything destined for the video | Read the script and on-screen text list in `walkthrough.md` |
| E6 | `why` sentences follow the patterns in the spec and include numbers | Trigger each refusal |
| E7 | Terms match `glossary.md` | Spot-check five terms |
| E8 | Dates as `YYYY-MM-DD`; deadlines with a time zone | `grep` |
| E9 | Links work | Click each |
| E10 | Third-party assets are credited per `assets.md` | Compare |

---

# F. Pre-launch (before submitting)

| # | Check | How to verify |
| --- | --- | --- |
| F1 | A fresh clone on a clean directory builds and runs with one command | Do it, on the tagged commit |
| F2 | It runs with the network off (replay mode) | Disable the network; `make start` |
| F3 | The README's first ten lines state QNX SDP 8.0, the target and the toolchain | Read |
| F4 | `LICENSE` is unmodified MIT and the host detects it | Look at the repository page |
| F5 | `qnx-evidence.md`: every file and line exists | Open ten rows at random; then all |
| F6 | The licence ledger covers every third-party file in the repo | Walk `host/plant/models/` |
| F7 | No key, weight file or large binary in git history | `git log --stat`; a secret scan |
| F8 | Timing numbers in the README match `results/timing.csv` | Compare |
| F9 | Every warehouse scene was recorded from the tagged commit | Check the commit in the terminal prompt or boot banner |
| F10 | Video under 3:00, public, on an allowed platform, plays in a private window | Do it |
| F11 | No trademark or unlicensed music in the video | Watch every frame once for this alone |
| F12 | The caption "QNX 8.0 in QEMU. Simulated arm and scene." is present throughout | Watch |
| F13 | Devpost fields complete; category is Robotics & Medical | Read the preview |
| F14 | Description claims only what the commit does | Read with `features.md` open |
| F15 | The compliance list in `competition-rules.md` section 10 is fully ticked | Open it |
| F16 | Someone who has not seen the project watched the video and could say what it does | Ask them |
| F17 | The self-scoring rubric is filled in; no row at 3 or below is ignored | Open it |

---

# G. Launch day and after

| # | Check | When |
| --- | --- | --- |
| G1 | Submitted before 21:00 IST | 2026-12-15 |
| G2 | The submission page shows the video, the repo link and the right category | Immediately after |
| G3 | The repo link opens for a logged-out browser | Immediately after |
| G4 | A screenshot of the submitted page and time is saved | Immediately after |
| G5 | The tag is pushed and protected from accidental change | Immediately after |
| G6 | Nothing is changed on the submitted commit or video | Until U-11 is answered |
| G7 | Keys created for the hackathon are reviewed; unused ones revoked | Within a day |
| G8 | Notifications are on for questions from organisers | Through 2027-01-29 |

---

# H. Milestone sign-off

Each milestone in `roadmap.md` is reached only when its row is fully ticked by the user.

| Milestone | Sign-off items |
| --- | --- |
| MS-1 | QNX boots; U-01, U-04, U-05, U-14 written in handover; `ls /world` on the static tree; AT-B8; AT-B9 for 60 s; first commit pushed |
| MS-2 | Fixed-sequence pick and place 5 of 5; kinematics test; IK test; trajectory limits test |
| MS-3 | AT-B11; AT-B13; names survive a pick and place; `sanitize` contract test |
| MS-4 | AT-B3 at 4 of 5; three refusals with zero motion; reply-once contract test |
| MS-5 | AT-B3 at 5 of 5; AT-N1; AT-N5; AT-N4; Opus review of `safety/` and `perm.c`; the user's yes |
| MS-6 | Every scene rehearsed; `results/timing.csv`; clean clone runs; README and evidence file |
| MS-7 | Section F and section G1 to G5 |

---

# I. How to verify common claims

Agents make these claims. Here is how to check each without trusting the claim.

| Claim | Verify by |
| --- | --- |
| "Tests pass" | Run `make test-host` yourself. Count the tests; compare with yesterday's count (a dropped test is a red flag) |
| "It builds for QNX" | `make clean && make`; zero warnings |
| "It works on the target" | Boot; run the acceptance test's exact steps |
| "This QNX function exists" | `grep -rn '<name>' $QNX_TARGET/usr/include` |
| "No behaviour change" | The contract tests and the move test set give identical results before and after |
| "The loop is unaffected" | Run the 60-second timing test before and after; compare the worst case |
| "Only one file changed" | `git diff --stat` |
| "I didn't touch the tests" | `git diff --stat -- tests/` is empty |
| "The number is the same" | `git diff qnx/common/config.h` is empty |
| "It's just a refactor" | Then the diff should contain no new logic; read for it |
| "Fixed the flaky test" | Run it 20 times |
| "The model named it correctly" | Look at the thumbnail and the label together |
| "Zero motion on refusal" | Record joint positions before and after; the difference is under the noise floor |
| "Docs are updated" | Open them |

---

# J. Review conversation templates

## J1. Sending a change back

```
NOT APPROVED
Items failed: <e.g. A5, B6>
A5: tests/unit/test_tracker.c line 88 — gate changed from 0.08 to 0.15. Restore it; fix the cause.
B6: qnx/scene/tracker.c line 142 — literal 0.3. Move to config.h and document.
Re-submit with: the same plan, these two fixes, and the test output pasted.
```

## J2. Approving

```
APPROVED
Sections checked: A, B, C
Verified myself: make test-host (212 passed), make (0 warnings), AT-B3 on target (5 of 5)
Notes: none
Reviewer: <model or user>   Author: <model>
```

## J3. Asking for evidence

```
Before I review: paste (1) git diff --stat, (2) the last 20 lines of make test-host,
(3) the target output for <AT-id>. No summary, just the output.
```

## J4. Escalating a disagreement

```
The author and reviewer disagree on <item>.
Author's position: <one sentence>
Reviewer's position: <one sentence>
What would settle it: <a measurement or a doc reference>
Asking the user to decide.
```

---

# K. Agent self-check

An implementing agent pastes this, filled in, at the end of its report. A blank or a "not run" is acceptable; a false tick is not.

```
SELF-CHECK
[ ] Plan posted and followed (A1)                     files: ____
[ ] One module (A2)
[ ] Protected files untouched, or reviewed (A3)       which: ____
[ ] make test-host run by me                          result: ____ passed / ____ failed
[ ] Target build run by me                            warnings: ____
[ ] Acceptance test run by me                         id: ____ result: ____
[ ] No tests removed or loosened (A5)
[ ] No new dependency (A6)
[ ] Every new QNX call verified or marked VERIFY (A7) markers added: ____
[ ] No number outside config.h (B6)
[ ] Version bumped if a shared struct changed (C1)
[ ] handover / diff / models updated (A9)
[ ] I am not approving my own work
Model: ____
```

---

# L. Quick-picker

| The change touches | Use sections |
| --- | --- |
| Anything | A |
| `qnx/ctrl`, `safety`, `armdrv` | A, B, D |
| `qnx/tree` | A, B, D |
| `qnx/referee`, `plan`, `scene`, `eyes` | A, B (relevant rows), D |
| `qnx/common/*.h` | A, B, C |
| `qnx/security`, `ha`, `image` | A, D |
| `host/` | A; C if a contract changed |
| `tests/` | A, especially A5 |
| `data/` | A; B7 if it changes behaviour |
| `docs/`, README | A9, E |
| Walkthrough script, narration, on-screen text | E |
| The submission | F, G |

## L1. Doc-change checklist

| # | Check |
| --- | --- |
| 1 | The header block's status and date are current |
| 2 | The change does not contradict `design-doc.md` or `technical-doc.md` |
| 3 | IDs (features, decisions, bugs, unknowns) are used, not invented |
| 4 | Append-only files were appended, not edited |
| 5 | `constraints.md` and `competition-rules.md` were not edited by an agent |
| 6 | Unmeasured numbers say "target" |

---

# M. The ten-second version

When there is truly no time, check these five. They catch most of the damage.

1. **Did I run the tests myself?**
2. **Did any test or tolerance change?**
3. **Is every new QNX call real?**
4. **Did it touch the loop, the driver, safety, or a shared header?**
5. **Does anything now claim more than was measured?**

If any answer worries you, do the full section.

---

# N. Common findings log

When a review catches something, record it. Patterns here become new checklist items or guards.

| Date | Item | Finding | Model | Guard added |
| --- | --- | --- | --- | --- |
| — | — | Nothing reviewed yet | — | — |

Template:

```
| YYYY-MM-DD | <item id> | <what was found> | <author model> | <guard, or "none"> |
```

Review this table on 2026-12-12 and 2026-12-14. Any finding seen twice becomes a pre-commit check or a contract test.

---

# O. Worked example: one review, start to finish

**Change:** feature N4, staleness. Author: Sonnet. Reviewer: Opus.

1. **Quick-picker:** touches `qnx/tree/io.c` and `qnx/referee/checks.c` → sections A, B, D. Two modules: A2 fails at once unless the plan justified it. The plan did: one check in the referee, one property in the tree. Accepted, noted.
2. **A4:** reviewer asks for output (template J3). `make test-host`: 214 passed. Yesterday: 213. One added. Good.
3. **A5:** `git diff -- tests/` shows only additions.
4. **A7:** one new call, to read the monotonic clock. Found in the SDP headers. No marker needed.
5. **B6:** the diff has `2000000000` in `checks.c`. That is the staleness limit in nanoseconds as a literal. **Fail.**
6. **B9, B10:** contract tests pass.
7. **D10:** target output shows `Stale file handle` 2.1 s after frames stop. Good.

Result (template J1):

```
NOT APPROVED
Items failed: B6
B6: qnx/referee/checks.c line 61 — literal 2000000000. Use WFS_STALE_LIMIT_NS from config.h
    and add it to config-thresholds.md.
Everything else verified. Re-submit with that fix and the test output.
```

Sonnet fixes it in two minutes. Opus approves with template J2. Haiku logs it. The finding goes in section N; if literals in `checks.c` recur, the pre-commit hook gains a grep.

---

# O2. Red flags in an agent's report

Phrases that should make a reviewer look harder. None proves a problem; each has preceded one.

| The report says | What it often hides | Ask for |
| --- | --- | --- |
| "Tests should pass" | They were not run | The output |
| "I've updated the tests to reflect the new behaviour" | An expectation was changed to match a bug | The test diff, line by line |
| "Minor refactor while I was there" | Scope drift into another module | `git diff --stat` |
| "Simplified the check" | A check was removed | The before and after |
| "Adjusted the tolerance" | A2 or A5 failure | Why the old value failed |
| "Temporarily disabled" | It will stay disabled | Re-enable now, or a bug entry |
| "Works on my end" | The agent has no end; it did not run on the target | Target output |
| "Uses the standard QNX API for this" | Possibly invented | The header it is declared in |
| "Equivalent to the Linux call" | A Linux idiom was assumed | The QNX documentation page |
| "Added a small helper library" | A dependency | Section A6 |
| "Cleaned up the loop" | A protected region was edited | The fenced region's diff |
| "Should be safe" | Not verified | The contract tests |
| "As discussed" | Nothing was discussed | The plan |
| A very long summary for a small change | The diff is larger than the plan | `git diff --stat` |
| No numbers anywhere | Nothing was measured | The acceptance test result |

---

# O3. Day-one experiment checklist

For the three experiments in `handover.md` section 18.

| # | Check |
| --- | --- |
| 1 | The experiment code is in `scratch/`, not in `qnx/` |
| 2 | The QEMU command line used is written down |
| 3 | Whether hardware virtualisation was on is written down |
| 4 | Experiment A: the ordered message list for each of the seven commands is recorded verbatim |
| 5 | Experiment A: the answer to U-01 is a plain yes or no, with the evidence |
| 6 | Experiment B: nine sets of numbers (three loads × three runs), each with median, 99.9th percentile, maximum |
| 7 | Experiment C: two image files exist; depth values are plausible metres |
| 8 | Each answer is in `handover.md` section 4 with a date |
| 9 | Anything surprising is in `bugs.md` or `decisions.md` |
| 10 | If any answer is bad, the user was told before any further work |

---

# O4. Recording-day checklist

For 2026-12-15. Tick in order.

## Before recording

- [ ] The submitted commit is tagged; `git status` is clean.
- [ ] `make test` ran last night on this commit; results committed.
- [ ] `make start` from a clean clone works.
- [ ] The plant is reset to the starting state in `walkthrough.md` 1.4.
- [ ] Coprocessor in replay mode.
- [ ] Timing numbers for the narration are written on paper, copied from `results/timing.csv`.
- [ ] Every object, the arm and the desktop checked for logos.
- [ ] Terminal: large font, dark theme, clean prompt, history cleared.
- [ ] Notifications off. No other windows. Clock hidden if it shows anything personal.
- [ ] Microphone test recorded and played back.
- [ ] Laptop on mains power; nothing heavy running.

## While recording

- [ ] One take per scene; every take kept.
- [ ] Commands typed, not pasted.
- [ ] Two seconds of stillness at each end.
- [ ] A failed take is re-recorded whole, not spliced.
- [ ] Fallback scenes recorded too, in case the primary does not cut well.

## After recording

- [ ] `walkthrough.md` section 7.4 checks, all ticked.
- [ ] Section F of this file, items F9 to F12.
- [ ] The raw takes are backed up somewhere other than the laptop.

---

# O5. Per-module review pointers

The detailed review lists for protected modules are in `models.md` section 12. Use them with section B here.

| Module | Use `models.md` list | Plus contract tests |
| --- | --- | --- |
| `qnx/ctrl/loop.c` | 12.1 | `c_rt_forbidden_calls` |
| `qnx/armdrv/` | 12.2 | `c_driver_limits`, `c_single_door` |
| `qnx/safety/` | 12.3 | `c_estop_latch` |
| `qnx/tree/connect.c`, `queue.c` | 12.4 | `c_reply_once`, `c_verify_before_ok`, `c_refuse_no_motion`, `c_errno_map` |
| `qnx/common/ipc.h`, `shm.h` | 12.5 | `c_version_reject` |
| `qnx/tree/perm.c` | Section B13 here | `c_perm_creds` |
| `qnx/eyes/sanitize.c` | Section D5 here | `c_sanitize` |

---

# O6. Checklist health

This checklist is only useful if it stays short enough to be used.

| Rule | Why |
| --- | --- |
| An item is added only after a real slip, logged in section N | Speculative items get skipped, then all items get skipped |
| An item that has never failed by 2026-12-14 is a candidate for automation, not deletion | If it can be a grep, make it one |
| The ten-second version (section M) is never longer than five items | It is for emergencies |
| A reviewer who skips a section says so in the approval | Honesty about what was and was not checked |

---

# P. Instructions for AI agents

- Authors: fill the self-check in section K honestly. "Not run" is fine. A false tick is a breach.
- Reviewers: verify by doing, not by reading the author's summary.
- Reviewers: list failed items by number, most serious first, at most eight.
- Do not rewrite the author's code in a review. Say what is wrong and where.
- Never approve your own work.
- Do not add items to this checklist. Log findings in section N; the user decides.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `constraints.md` | The walls these checks enforce |
| `models.md` | Who may review what |
| `testing.md` | The tests and contract tests referred to here |
| `bugs.md` | Where a caught problem is recorded |
| `competition-rules.md` | The compliance list for section F |
| `submission.md` | The launch package |
| `config-thresholds.md` | Safe ranges for B7 |
