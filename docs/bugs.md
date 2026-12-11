# WorldFS — Bug Log and Debugging Guide

| Field | Value |
| --- | --- |
| Document | `docs/bugs.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Active log. As of 2026-12-10: BUG-045 to BUG-077 are recorded from the orchestrator log of 2026-12-08 to 2026-12-10; the earlier status below is as of 2026-12-09: BUG-001 to BUG-005 come from tests and lane reports; BUG-024 is reopened (recurred under load, lane L32); BUG-006 to BUG-023 are the security findings of lane L13 (tag `security`); BUG-025 is a tooling incident; BUG-026 is the walkthrough move failing in physics; BUG-027 is a tooling incident (a lane killed every host-test); BUG-028 is a missing event kind; BUG-029 is `.class` serving the shape word. Section 4 holds **anticipated** problems, clearly marked as predictions |
| Owner / authority | Whoever finds a bug logs it. The user sets severity when in doubt |
| Edit policy | Append-only for entries. Never delete an entry; change its status. Fix the cause, then record what the cause was |
| Related | `testing.md`, `checklist.md`, `diff.md`, `git-recovery.md`, `handover.md`, `CLAUDE.md` section 5.1 (when to escalate to Opus) |

---

# 0. Purpose

## 0.1 Why this document exists

In a one-week build with AI agents, the same bug gets "fixed" three times in three sessions, because each session starts with no memory of the last. This file is that memory. It exists so that:

- A failure seen once is recognised the second time.
- A fix that did not work is not tried again.
- The escalation rule (two failed fixes, then Opus) has something to count.
- The "challenges we ran into" section of the submission is true.

## 0.2 What goes here and what does not

| Here | Not here |
| --- | --- |
| Anything that behaved differently from the documents or the tests | Work not yet done (that is `roadmap.md`) |
| A failed test that is not fixed within the same task | A typo fixed on the spot |
| A surprising QNX behaviour, even if not "our" bug | A design question (that is `decisions.md`) |
| A near miss: something that would have been unsafe | A feature idea |

## 0.3 The one rule

**Reproduce before you fix. Record before you forget.** A fix without a reproduction is a guess, and a guess is how a bug comes back.

---

# 1. Severity

| Level | Name | Meaning | Response |
| --- | --- | --- | --- |
| S0 | Unsafe | The arm moved when it should not have; a stop did not stop; success reported for something that did not happen; a secret leaked | Stop all other work. Tell the user. No walkthrough recording until fixed |
| S1 | Blocks the core | `ls` or `mv` does not work; the loop does not hold; a process will not start | Fix before any new feature |
| S2 | Wrong but workable | A wrong error code; a name that flickers; a slow path | Fix this day if cheap; otherwise before product day |
| S3 | Cosmetic | Alignment, wording, a log line | Batch at the end |
| S4 | Note | A surprise worth remembering; no action | Record only |

Contract-test failures (`c_*` in `testing.md`) are S0 or S1 by definition.

---

# 2. Entry template

Copy this. Fill every field; write "unknown" where you do not know.

```markdown
## BUG-NNN — <one line: what is wrong, not what you think the cause is>

| Field | Value |
| --- | --- |
| Found | <date, IST> by <user / Opus / Sonnet / Haiku> |
| Severity | S0–S4 |
| Status | open / investigating / fix-pending-review / fixed / wontfix / cannot-reproduce |
| Area | tree / referee / plan / ctrl / armdrv / safety / scene / eyes / ask / plant / bridge / build / docs / walkthrough |
| Commit seen on | <hash> |
| Test | <test ID that fails, or "none yet"> |

**Expected.** <what the docs or tests say should happen; cite the section or ID>

**Actual.** <what happened; exact output, pasted>

**Reproduce.**
1. <exact commands>
2. …
Happens: always / N of M / once

**Evidence.** <log lines, numbers, a trace file name>

**Attempts.**
| # | Date | By | Hypothesis | Change | Result |
| --- | --- | --- | --- | --- | --- |
| 1 | | | | | |

**Cause.** <filled when known; "unknown" until then>

**Fix.** <commit hash; one sentence>

**Guard.** <the test added so it cannot return silently>

**Lesson.** <one line; copy to `checklist.md` section N if it is a habit worth keeping>
```

---

# 3. Workflow

```mermaid
flowchart TD
    A[Something is wrong] --> B{Unsafe? S0}
    B -- yes --> S[Stop. Tell the user. Set estop.]
    B -- no --> C[Reproduce it]
    S --> C
    C --> D{Reproduced?}
    D -- no --> E[Log as cannot-reproduce with what was tried]
    D -- yes --> F[Log the entry: expected, actual, steps]
    F --> G[Write or find the failing test]
    G --> H[Sonnet: one hypothesis, one change]
    H --> I{Test passes?}
    I -- yes --> J[Opus review if protected file; else Haiku check]
    I -- no --> K{Second failed attempt?}
    K -- no --> H
    K -- yes --> L[Escalate to Opus with the entry and evidence]
    L --> H
    J --> M[Record cause, fix, guard, lesson]
```

## 3.1 Who does what

| Step | Model |
| --- | --- |
| Logging the entry from pasted output | Haiku |
| Reproducing, writing the failing test | Sonnet |
| First and second fix attempts | Sonnet |
| Third attempt onwards: diagnosis and plan | Opus, as the main agent, with the entry |
| Implementing Opus's plan | Sonnet |
| Review of a fix in a protected file | Opus |
| Updating status and the lesson | Haiku |

**An attempt** = a stated hypothesis, a change, and a test run. Rerunning the same thing is not a new attempt. Changing two things at once is one bad attempt.

## 3.2 What to give Opus on escalation

1. The whole bug entry, including both failed attempts.
2. The failing test's output.
3. The smallest relevant code: the function, not the file.
4. What has been ruled out.

Do not give Opus the whole repository to read; that is the token cost the routing rule exists to avoid.

---

# 4. Anticipated problems

**These are predictions, written before any code.** They are here so that when one appears, the first hour is not wasted. When one really happens, create a real entry in section 6 and link back.

## 4.1 Filesystem and resource manager

| ID | Symptom | Likely cause | First things to check |
| --- | --- | --- | --- |
| ANT-01 | `mv` does something other than one rename (copy and delete, or an error before our handler runs) | The tool falls back when it thinks source and target are on different filesystems, or checks the target first (U-01) | Trace the messages `mv` sends; make sure source and target are under the same mount; check what `stat` returns for device IDs |
| ANT-02 | `mv dir existing_dir/` fails with "is a directory" or tries to replace the tote | Rename semantics for a directory target: the tool appends the name only if the target is a directory | Check our `stat` reports places as directories; test with and without a trailing slash |
| ANT-03 | `ls` hangs | A read path is waiting on something slow; or the directory read never signals end | Return zero bytes at end of directory; check no read touches the referee |
| ANT-04 | `ls -l` shows wrong sizes or owners | Attributes not refreshed from the scene; or filled in the wrong structure | Fill attributes in the `stat` handler from the snapshot, every time |
| ANT-05 | Every `mv` blocks every `ls` | The held reply is holding a thread | Park the request (save the receive ID) and return the thread to the pool |
| ANT-06 | A client killed mid-`mv` leaves the queue stuck | No handling of the client's disappearance | Handle the unblock notification; cancel or complete the job by policy (`filesystem-spec.md`) |
| ANT-07 | A reply is sent twice, or never | Two code paths both reply; or an error path forgets | One function owns the reply; `c_reply_once` |
| ANT-08 | A file manager creates junk or shows errors on open | It probes with creates and odd names | Refuse creates quietly with the right code; log what it asked for |
| ANT-09 | Inode numbers change between listings; tools get confused | IDs derived from array positions | Derive from the object's stable ID |
| ANT-10 | Path lookups fail for nested places (`shelf/top`) | Our own path resolution mishandles components | Unit-test the resolver with every path in the spec |

## 4.2 Timing and control

| ID | Symptom | Likely cause | First things to check |
| --- | --- | --- | --- |
| ANT-11 | Rare multi-millisecond lateness spikes | The host paused the emulator | Compare with idle; quiet the host; `performance.md` 14c |
| ANT-12 | Constant lateness near one tick | Timer resolution coarser than the period | The system clock period (U-04) |
| ANT-13 | The arm oscillates or sags | Gains wrong for the model; gravity not compensated | Start with position targets (`roadmap.md` 9d); lower gains; check units (radians) |
| ANT-14 | The arm jumps at the start of a move | The trajectory starts from the planned pose, not the measured one | Start every trajectory at the current measured state |
| ANT-15 | Motion is slow-motion or fast-forward | Plant time and QNX time disagree | Lock-step for tests; for the walkthrough, check the plant runs at real time |
| ANT-16 | The driver reports link timeouts under load | UDP packets delayed by the host | Raise the timeout slightly in config; check loopback, not a slow virtual network |
| ANT-17 | Heartbeat false alarms: safety trips while the loop is fine | The pulse is sent after slow work, or the threshold is one tick | Send the pulse at a fixed point; threshold is two missed |

## 4.3 Perception

| ID | Symptom | Likely cause | First things to check |
| --- | --- | --- | --- |
| ANT-18 | Depth values are nonsense | The renderer returns a non-linear depth buffer | Convert with the near and far planes; compare one pixel with ground truth |
| ANT-19 | Everything is offset by a constant | Camera pose or axis convention wrong | Check one known point by hand; watch for the camera looking along −Z |
| ANT-20 | The bench is not found as a plane | Tolerance too tight for depth noise; too few iterations | Loosen the tolerance; view the inlier count |
| ANT-21 | Two parts become one object | They are closer than the voxel size allows | Space them in the walkthrough; this is a known limit |
| ANT-22 | The arm is seen as an object | The arm mask is missing or misaligned | Mask from forward kinematics with padding; check the timestamp of the joint state used |
| ANT-23 | Names swap between identical parts | Association by distance alone | Keep identical parts apart; known limit |
| ANT-24 | Names flicker | A new label is accepted on every frame | Label once per track; change only on re-identification |
| ANT-25 | An object vanishes while held | Occlusion treated as loss | The "held" state: the gripper owns the object until release |

## 4.4 Processes and communication

| ID | Symptom | Likely cause | First things to check |
| --- | --- | --- | --- |
| ANT-26 | A process cannot find another at start | Start order; name not yet registered | Retry with back-off; the supervisor starts servers first |
| ANT-27 | A restarted helper is not picked up | Clients hold a dead connection | Detect the error on send; reconnect |
| ANT-28 | Readers see a half-written scene | Sequence lock misused | Readers retry on odd or changed sequence; one writer only |
| ANT-29 | A structure differs between processes | Built from different header versions | Version field checked on every message (`c_version_reject`) |
| ANT-30 | Deadlock: two processes each waiting to send to the other | A send cycle | The send hierarchy in `architecture.md`; lower layers answer with pulses, never sends |

## 4.5 Build, host and tools

| ID | Symptom | Likely cause | First things to check |
| --- | --- | --- | --- |
| ANT-31 | A function "does not exist" at link time | A Linux call was assumed | QNX documentation; `// VERIFY IN QNX 8.0` |
| ANT-32 | The image boots without our binaries | The image tool was not told about them | Its options for extra files |
| ANT-33 | The guest cannot reach the host | Emulator network mode; firewall | The gateway address; allow the plant through the firewall |
| ANT-34 | Offscreen rendering fails on Windows | No usable graphics context | Experiment C; fall back to native Ubuntu |
| ANT-35 | Line endings break shell scripts | Windows checkouts | `.gitattributes` with `eol=lf` for scripts |
| ANT-36 | An agent "fixes" a test by changing the expected value | — | `checklist.md` O2; review the test diff |

---

# 5. Debugging playbook

## 5.1 First five minutes

1. **Is it safe?** If the arm did something unexpected: `echo 1 > /world/.wfs/estop`.
2. **Read the system's own account:** `cat /world/.wfs/status`, `cat /world/.wfs/why`, last 20 lines of `log` and `events`.
3. **Which process?** Is it alive? Did it restart?
4. **Can you do it again?** Same command, same scene (reset the plant).
5. **Write down exactly what you typed and saw**, before changing anything.

## 5.2 Narrowing by layer

| Question | How to tell |
| --- | --- |
| Did the request reach the tree? | The audit log has a line for it |
| Did the referee accept? | The event log: "referee ok" or the refusal |
| Was a plan made? | `cat /world/.wfs/plan` |
| Did the loop run it? | Joint motion in the plant; the loop's tick count |
| Did the driver send commands? | The driver's counters |
| Did the plant move? | The simulator window |
| Did perception see the result? | The scene block; `.pos` of the object |
| Was the reply sent? | The prompt returned; the audit log's result |

Find the first "no". The bug is there or just before it.

## 5.3 Tools

| Tool | For |
| --- | --- |
| `pidin` (VERIFY options) | Processes, threads, states, what each is blocked on |
| The event and audit logs | Order of events with monotonic stamps |
| `wfs timing` | Loop health |
| `--truth` mode for `wfs-eyes` | Separating perception bugs from everything else |
| `simulate` mode | Separating planning bugs from motion bugs |
| The lock-step plant | Making a timing-dependent bug repeatable |
| A kernel event trace | Who ran when; message order. Only if available |
| `scratch/` | Minimal reproductions; never committed into `qnx/` |

## 5.4 Rules for debugging code

| Rule | Why |
| --- | --- |
| No `printf` in the control loop, even temporarily | It changes the timing you are trying to observe |
| Debug output goes to the ring log, read afterwards | Same |
| One change per attempt | Otherwise you do not know which change mattered |
| Revert a failed attempt fully before the next | Half-fixes accumulate |
| Do not loosen a threshold to make a symptom go away | `checklist.md` O2 |
| Do not disable a contract test | Ever |

---

# 6. Bug log

Real entries go below, newest last. Number from BUG-001.

## BUG-001 — IK misses a target near a singular pose

| Field | Value |
| --- | --- |
| Found | 2026-12-08 by lane L1 subagent (model not recorded in its report) |
| Severity | S2 |
| Status | open (mitigated, D-93) |
| Area | plan |
| Commit seen on | 7a1e0d8 (damped least squares inverse kinematics) |
| Test | tests/unit/test_ik_roundtrip.c |

**Expected.** Every reachable target is reached within WFS_IK_POS_TOL_M = 0.5 mm (D-62).

**Actual.** Per the L1 report: one of 5 seeds gave 999 of 1000 reached. The one miss ended about 0.68 mm from the target. The host-test output recorded after the L1 merge (results/host/2026-12-08-2300-after-L1.txt) shows "ik roundtrip: 1000 of 1000 reached the target" with worst error 0.0005 m. That run does not reproduce the miss in the report; the seed set of the report run is not recorded.

**Reproduce.**
1. Run tests/unit/test_ik_roundtrip.c. Seed sets are g_lcg in that file: seeds 1-5 (the first sweep) and seeds 1-120 (the mitigation sweep). Seed 83 case 930 is the reproducer, at 4.5 mm.
Happens: 1 of 5 seeds per the L1 report; not seen in the after-L1 run

**Evidence.** L1 report, round-trip sweep. results/host/2026-12-08-2300-after-L1.txt.

**Attempts.**
| # | Date | By | Hypothesis | Change | Result |
| --- | --- | --- | --- | --- | --- |
| 1 | 2026-12-08 | L1 | Singular pose with damping at its floor | Restarts (D-62, WFS_IK_RESTARTS = 32) | Miss rate reduced; one miss remains in the report run |

**Cause.** unknown

**Fix.** Mitigated by D-93: step retry with 4x damping, 64 restarts. 18 misses become 1 in 120,000 targets (LCG seeds 1 to 120). Seed 83 case 930 still misses at 4.5 mm. Fix not complete.

**Guard.** tests/unit/test_ik_roundtrip.c (to be extended with the failing seed)

**Lesson.** A pass count of 1000 of 1000 can hide one seed's miss; record the seed set with every sweep.

---

## BUG-002 — Plant stalls the realtime loop when rendering frames

| Field | Value |
| --- | --- |
| Found | 2026-12-08 by lane L7 on the Windows host |
| Severity | S1 |
| Status | investigating |
| Area | plant |
| Commit seen on | unknown (L7 task 1 build) |
| Test | none yet |

**Expected.** The plant keeps state replies within WFS_ARM_LINK_TIMEOUT_MS = 10 ms, and ticks at 1 kHz in realtime mode.

**Actual.** Measured by L7 on the Windows host:
- a colour plus depth render inside the physics loop takes 74 to 157 ms per frame, against a 66 ms budget at 15 fps;
- the max gap between state replies is 15.7 ms without frames and 62 ms with frames, against WFS_ARM_LINK_TIMEOUT_MS = 10;
- the tick rate is about 930 per s without frames and 818 per s with frames.

**Reproduce.**
1. Start the plant in realtime mode with frame rendering on.
2. Measure the gap between state replies.
Happens: always (on the measured host)

**Evidence.** L7 report, 2026-12-08. Numbers as measured on the Windows host; not measured on QNX.

**Attempts.**
| # | Date | By | Hypothesis | Change | Result |
| --- | --- | --- | --- | --- | --- |
| 1 | 2026-12-08 | L7 | Rendering blocks the physics loop | Render in the loop (baseline) | Stall measured |

**Cause.** Rendering runs inside the physics loop. Effect: the arm link to wfs-armdrv would trip in realtime mode.

**Fix.** Planned: a renderer in a separate process, plus better pacing (L7 task 3). Not yet committed.

**Guard.** none yet; a timing test should fail if a reply gap exceeds the link timeout.

**Lesson.** A render that is fast on its own can still stall a loop it shares a thread with.

---

## BUG-003 — RRT planning may exceed its budget if collision checks are slow

| Field | Value |
| --- | --- |
| Found | 2026-12-08 by lane L2 (planning note) |
| Severity | S2 |
| Status | open |
| Area | plan |
| Commit seen on | not yet (L2 in progress) |
| Test | none yet |

**Expected.** Planning fits WFS_PLAN_BUDGET_MS.

**Actual.** Host measurement (lane L2): one collision check takes about 11 µs with the held capsule and 7 boxes, so the 300 ms budget allows about 27,000 checks. Not measured on QNX. The 50 µs threshold in the L2 note is no longer the limit.

**Reproduce.**
1. Measure one is_free call on the host with the held capsule and 7 boxes (done: about 11 µs).
2. Measure the same on QNX (not done).
Happens: host: measured at about 11 µs; QNX: unknown

**Evidence.** L2 host measurement, about 11 µs per check. No QNX measurement.

**Attempts.**
| # | Date | By | Hypothesis | Change | Result |
| --- | --- | --- | --- | --- | --- |
| 1 | 2026-12-08 | L2 | Collision checks fit the budget | Host measurement | About 11 µs per check; budget allows about 27,000 |

**Cause.** unknown

**Fix.** none yet

**Guard.** none yet

**Lesson.** A host measurement narrows a budget risk but does not close it; measure on the target.

---

## BUG-004 — Fragile moves can overflow the trajectory buffer

| Field | Value |
| --- | --- |
| Found | 2026-12-08 by lane L2 (planning measurement) |
| Severity | S2 |
| Status | investigating |
| Area | plan |
| Commit seen on | not recorded in the L2 report |
| Test | none yet |

**Expected.** A fragile move that needs a detour fits WFS_TRAJ_MAX_SAMPLES = 20000 (D-39).

**Actual.** The simple gear move at fragile speed needs 14310 of 20000 samples. A detour overflows the buffer and returns ERR_TRAJ.

**Reproduce.**
1. Plan a gear move at fragile speed with a detour.
Happens: always for detours at fragile speed (L2 measurement)

**Evidence.** L2 report, sample counts from the planner.

**Attempts.**
| # | Date | By | Hypothesis | Change | Result |
| --- | --- | --- | --- | --- | --- |
| 1 | | | | | |

**Cause.** The fragile speed profile is slow enough that a detour exceeds the sample budget.

**Fix.** Lane L2 is working on via-point blending. Not yet committed.

**Guard.** none yet; a planner test should fail when a fragile detour returns ERR_TRAJ.

**Lesson.** A buffer sized for one speed can overflow at another; check worst-case samples per profile.

---

## BUG-005 — Host-only ESTALE fallback values disagree

| Field | Value |
| --- | --- |
| Found | 2026-12-08 by lane L6 review |
| Severity | S3 |
| Status | open |
| Area | tree |
| Commit seen on | not recorded |
| Test | none yet |

**Expected.** One ESTALE fallback value across the code.

**Actual.** qnx errmap.h uses 116; audit.h uses 1116 (host-only fallback).

**Reproduce.**
1. grep for ESTALE fallback definitions in qnx/.
Happens: always (static)

**Evidence.** The two header values, as reported.

**Attempts.**
| # | Date | By | Hypothesis | Change | Result |
| --- | --- | --- | --- | --- | --- |
| 1 | | | | | |

**Cause.** Two fallback definitions were written separately.

**Fix.** Consolidate after L5 merges.

**Guard.** none yet

**Lesson.** A fallback constant defined twice will drift.

---

## Security findings from lane L13 (BUG-006 to BUG-023)

Lane L13 (Sonnet) reviewed the code read-only overnight and reported 18 findings, SEC-01 to SEC-18. Each has its own entry below, tagged `security`, in a short form (the fields that apply today). L13's words map to the severity scale of section 1 as medium = S2, low = S3, info = S4; L13's word is kept in brackets. The `coproc` and `dashboard` areas are used here because the template's area list predates them. None of the findings has been fixed yet. Each "Fix" line says who owns it; where the report or a decision gave a direction, it is stated.

---

## BUG-006 — SEC-01: A class= deny rule is skipped when the label confidence is low

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S2 (L13: medium) |
| Status | fixed in 0053e78 (merged as 50045e0, 2026-12-09); L10 did not re-run the tests |
| Area | referee |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `qnx/referee/rules.c` (`cond_match`) |
| Owner | L5 |

**Actual.** A `class=` condition is skipped when the label confidence is below WFS_LABEL_CONF_MIN or is NaN, so the deny rule is bypassed and the move goes ahead.

**Fix.** Decided: fail closed, so an uncertain or NaN label still meets the deny, limit and slow rules (D-110). Owner: L5.

**Guard.** none yet

---

## BUG-007 — SEC-02: A name= rule does not match suffixed duplicates

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S2 (L13: medium) |
| Status | fixed in 0053e78 (merged as 50045e0, 2026-12-09); L10 did not re-run the tests |
| Area | referee |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `qnx/referee/rules.c` |
| Owner | L5 |

**Actual.** `name=` does not match suffixed duplicates such as `solvent.2` (D-73), so a deny rule written for `solvent` misses the second one.

**Fix.** Assigned to L5, who chooses the fix. D-110 covers the rules findings as a group.

**Guard.** none yet

---

## BUG-008 — SEC-03: .class and .fragile are owner-writable although rules decide on them

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S2 (L13: medium, design) |
| Status | open, fix assigned to L6 + Opus |
| Area | tree |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `qnx/tree/props.c` (property table), `qnx/tree/perm_logic.c` |
| Owner | L6 + Opus |

**Actual.** `.class` and `.fragile` are writable by the object's owner, but the referee's rules and checks decide on them, so an owner can relabel an object past a deny rule.

**Fix.** Decided: operator-only (D-105). filesystem-spec 5.2 is amended. L6 changes the write check and adds a test; Opus reviews.

**Guard.** none yet

---

## BUG-009 — SEC-04: The rules parser accepts values that can never match

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S3 (L13: low) |
| Status | fixed in 0053e78 (merged as 50045e0, 2026-12-09); L10 did not re-run the tests |
| Area | referee |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `qnx/referee/rules.c` (rules parser) |
| Owner | L5 |

**Actual.** The parser accepts `zone`, `on=`, `class=` and `name=` values that can never match: a trailing `/`, a `/world` prefix, upper case, `//`, and `.` or `..` components. Zones match the exact path only.

**Fix.** Decided (D-110): the parser rejects non-canonical paths, and a closed zone covers its subtree, matched on path components. Owner: L5.

**Guard.** none yet

---

## BUG-010 — SEC-05: parse_unless uses strtoul, which saturates or wraps

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S3 (L13: low) |
| Status | fixed in 0053e78 (merged as 50045e0, 2026-12-09); L10 did not re-run the tests |
| Area | referee |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `qnx/referee/rules.c` (`parse_unless`) |
| Owner | L5 |

**Actual.** `parse_unless` uses `strtoul`. The result saturates on LLP64 and may wrap to uid 0 on LP64.

**Fix.** Assigned to L5, who chooses the fix. D-110 covers the rules findings as a group.

**Guard.** none yet

---

## BUG-011 — SEC-06: WFS_RULE_TEXT_LEN rejects long rule lines and the whole file

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S2 (L13: medium, design) |
| Status | L5 part fixed in 0053e78 (merged as 50045e0, 2026-12-09); the L8 boot glue part is open; L10 did not re-run the tests |
| Area | referee |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `qnx/referee/rules.c` (WFS_RULE_TEXT_LEN), and the glue that loads the rules at boot |
| Owner | L5 + L8 glue |

**Actual.** WFS_RULE_TEXT_LEN of 96 rejects valid long lines, and the whole file is rejected with them. At boot, "no rules" must refuse all moves. This interacts with D-99 ("empty rules mean zero rules"): what the referee does with zero rules at boot is the open point.

**Fix.** Decided (D-110): a rules file that fails to load makes the referee refuse every move, with a `why` that names the file and line, and `WFS_RULE_TEXT_LEN` goes to 256 (CONFIG-REQUEST). L5 changes the parser; L8 changes the boot glue.

**Guard.** none yet

---

## BUG-012 — SEC-07: Status lines can be forged through bytes the cleaners let through

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S2 (L13: medium) |
| Status | open, fix assigned to L6 (C), L15 (dashboard) |
| Area | tree, dashboard |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `qnx/tree/events.c` and `qnx/tree/audit.c` (`clean()`), `host/dashboard/dash_parse.py` |
| Owner | L6 (C), L15 (dashboard) |

**Actual.** `clean()` in `events.c` and `audit.c` passes bytes >= 0x80, and `dash_parse` uses `splitlines()`, which also splits on U+2028 and similar characters. A crafted name can therefore forge a status line.

**Fix.** Assigned to L6 (the C cleaners) and L15 (the dashboard parser); each lane chooses the fix.

**Guard.** none yet

---

## BUG-013 — SEC-08: The dashboard parsers raise on nan, inf or huge numbers

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S2 (L13: medium) |
| Status | open, fix assigned to L15 |
| Area | dashboard |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `host/dashboard/dash_parse.py`, `host/dashboard/bridge.py` |
| Owner | L15 |

**Actual.** The dashboard parsers raise on `nan`, `inf` or huge numbers. The `/api/state` reply is dropped, and the safety state is hidden from the page.

**Fix.** Assigned to L15, who chooses the fix.

**Guard.** none yet

---

## BUG-014 — SEC-09: A __proto__ name breaks the dashboard's plain objects

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S3 (L13: low) |
| Status | open, fix assigned to L15 |
| Area | dashboard |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `host/dashboard/app.js` |
| Owner | L15 |

**Actual.** `app.js` keeps names in plain objects. A name of `__proto__` breaks them, and the poll stops.

**Fix.** Assigned to L15, who chooses the fix.

**Guard.** none yet

---

## BUG-015 — SEC-10: On Windows a second process can bind the same loopback port

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S3 (L13: low) |
| Status | coproc part fixed in 73844b8 (merged as 5905d34, 2026-12-09); the dashboard part (L15) is open; L10 did not re-run the tests |
| Area | coproc, dashboard |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `host/coproc/server.py` (`allow_reuse_address`), `host/dashboard/bridge.py` |
| Owner | L17 (coproc), L15 (dashboard) |

**Actual.** On Windows, `allow_reuse_address` lets a second process bind the same loopback port. This affects the coprocessor and the dashboard.

**Fix.** Assigned to L17 (coprocessor) and L15 (dashboard); each lane chooses the fix. Coprocessor half: candidate commit 4e6fb84 on lane/L17 ("coprocessor refuses a second bind"), not yet reviewed or merged.

**Guard.** none yet

---

## BUG-016 — SEC-11: The coprocessor server has no connection cap and no request deadline

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S3 (L13: low) |
| Status | fixed in 73844b8 (merged as 5905d34, 2026-12-09); L10 did not re-run the tests |
| Area | coproc |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `host/coproc/server.py` |
| Owner | L17 |

**Actual.** The coprocessor server has no cap on connections or threads and no per-request deadline.

**Fix.** Assigned to L17, who chooses the fix. Candidate commit 4e6fb84 on lane/L17 ("caps connections and request time", with SEC-10), not yet reviewed or merged.

**Guard.** none yet

---

## BUG-017 — SEC-12: valid_command accepts a trailing newline

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S3 (L13: low) |
| Status | fixed in 2d420a0 (merged as 5905d34, 2026-12-09); L10 did not re-run the tests |
| Area | coproc |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `host/coproc/replay.py` (`valid_command`) |
| Owner | L17 |

**Actual.** `valid_command` ends its pattern with `$`, so a trailing newline passes.

**Fix.** Assigned to L17, who chooses the fix. Candidate commit 50a4365 on lane/L17 ("patterns end with \Z, not $"), not yet reviewed or merged.

**Guard.** none yet

---

## BUG-018 — SEC-13: The name table accepts the reserved name by-class and duplicate names

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S3 (L13: low) |
| Status | open, fix assigned to L6 |
| Area | scene |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `qnx/scene/names.c` |
| Owner | L6 |

**Actual.** `names.c` accepts the reserved name `by-class` and accepts duplicate names.

**Fix.** Assigned to L6, who chooses the fix.

**Guard.** none yet

---

## BUG-019 — SEC-14: The plant frame server has no client cap and can stall or die

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S3 (L13: low) |
| Status | open, fix assigned to L7 |
| Area | plant |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `host/plant/bridges.py` (`FrameServer`) |
| Owner | L7 |

**Actual.** `FrameServer` has no client cap. Blocking sends stall the broadcast, and `EMFILE` kills the accept loop.

**Fix.** Assigned to L7, who chooses the fix.

**Guard.** none yet

---

## BUG-020 — SEC-15: The plant accepts any loopback ArmCmd with no authentication or range check

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S4 (L13: info) |
| Status | open, fix assigned to L7 |
| Area | plant |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `host/plant/bridges.py` (the arm command listener) |
| Owner | L7 |

**Actual.** The plant accepts any `ArmCmd` that arrives on loopback, with no authentication and no range check.

**Fix.** Document it (L13). The listener is loopback only. Owner: L7.

**Guard.** none yet

---

## BUG-021 — SEC-16: int overflow at absurd image widths

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S4 (L13: info) |
| Status | open, fix assigned to L3, with L8 for the glue |
| Area | eyes |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `qnx/eyes/crop.c`, `qnx/eyes/color.c` |
| Owner | L3, with L8 for the glue |

**Actual.** `crop.c` and `color.c` overflow an `int` at absurd widths.

**Fix.** Validate the width and height at the glue (L13). Owner: L3, with L8 for the glue.

**Guard.** none yet

---

## BUG-022 — SEC-17: Coprocessor labels are untrusted

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S4 (L13: info) |
| Status | open, fix assigned to L4 and L8 |
| Area | coproc, eyes |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | every consumer of coprocessor labels; the gate is `qnx/eyes/sanitize.c` (D-87) |
| Owner | L4 and L8 |

**Actual.** Labels from the coprocessor are untrusted input. Every consumer must sanitise them.

**Fix.** Add the point to the glue checklist (L13): every path from a label to a name goes through `sanitize_make_name` (D-87). Owners: L4 and L8.

**Guard.** none yet

---

## BUG-023 — SEC-18: The dashboard keeps bidi and zero-width characters; offline mode raises; no CORP header

| Field | Value |
| --- | --- |
| Found | 2026-12-09 (report received) from lane L13 (Sonnet, security review) |
| Severity | S4 (L13: info) |
| Status | open, fix assigned to L15 |
| Area | dashboard |
| Commit seen on | not recorded in the L13 report |
| Test | none yet |
| Tag | security |
| File | `host/dashboard/app.js`, `host/dashboard/dash_offline.py`, `host/dashboard/bridge.py` |
| Owner | L15 |

**Actual.** The dashboard does not strip bidi or zero-width characters. Offline mode raises on a non-finite `t`. The server sends no Cross-Origin-Resource-Policy header.

**Fix.** Assigned to L15, who chooses the fix.

**Guard.** none yet

---

## BUG-024 — main py-test is red: the frame client gets 0 frames after the render-process merge

| Field | Value |
| --- | --- |
| Found | 2026-12-09 by Opus (orchestrator), after the merge of lane L7's render process |
| Severity | S2 |
| Status | reopened (2026-12-09: recurred 3 times under heavy host load, about 17 agents; 871197f was not sufficient). Under investigation by lane L32 |
| Area | plant |
| Commit seen on | 4d46d80 (merge: lane L7 render process out of the physics loop) |
| Test | `tests/py/test_plant_realtime.py::test_frame_client_cannot_stall_the_state_replies[read]` |

**Expected.** The frame client receives frames while the plant's state replies stay within WFS_ARM_LINK_TIMEOUT_MS (the property BUG-002 was about).

**Actual.** The test got 0 frames, with `ConnectionRefused` raised at the frame client. The py-test result on main was green before this merge.

**Reproduce.**
1. On main at 4d46d80, run `mingw32-make py-test PYTHON="D:/Development/AI ML/WorldFS/.venv/Scripts/python.exe"`.
Happens: 3 of 3 runs

**Evidence.** The test name and the two symptoms above, as reported by Opus. No log file was attached to this report.

**Attempts.**
| # | Date | By | Hypothesis | Change | Result |
| --- | --- | --- | --- | --- | --- |
| 1 | 2026-12-09 | L7 | The frame client imports numpy and pytest first, which took 6.7, 4.9 and 6.9 s on a loaded host (L7's measurement). The test slept 1 s, measured for 4 s and killed the plant, so the client connected after the plant was gone | 2d0dc52: the client prints "connected" and the harness waits for that line. The assertions are unchanged | Merged to main as 871197f. No py-test run on main after it is recorded yet |

**Cause.** The test, not the plant: its fixed 1 s wait was shorter than the client's start-up time (per L7's commit message). Why it passed before the render merge is not recorded. Not confirmed by a second run.

**Same bug, other name.** The orchestrator also calls this "the flaky `test_plant_realtime [read]` frame-client start". It is this entry, not a second one: one test, one cause, one fix (2d0dc52). No separate entry is made.

**Fix.** 2d0dc52 (lane L7), merged as 871197f. Close this entry when a py-test run on main is green and recorded in `results/host/`.

**Recurrence (2026-12-09, reopened).** The test failed three times on 2026-12-09 under heavy host load (about 17 agents). Each time the `[read]` frames were (1,0) while the state path was fine (max gap 101.8 ms). The test passes when run alone. So the fixed wait was not the whole cause, and 871197f did not cover the load case. Under investigation by lane L32. Do not loosen the test; the state path numbers are the evidence to keep.

**Guard.** The test itself, which now waits for the client's "connected" line instead of a sleep. It must not be loosened or skipped.

**Lesson.** A fixed sleep before measuring is a race on a loaded host. Wait for a real signal.

**Cause found (2026-12-10, lane L32).** The first render after a client connects costs about ten times a steady render: 0.7 to 0.9 s of CPU, and 5 to 13 s of wall time on the loaded host. The frame client's first frames, `(1,0)`, were lost in that render, while the state path stayed within its limit. The fixed waits were not the whole story; the first render was.

**Fix (2026-12-10).** A warm-up render before the plant prints `ready` (lane L32, commit 25d8d78, merged as 3cbf988). A regression test was added. `make py-test-realtime` is the realtime target; `py-test` is unchanged.

**Cost.** The plant starts about 11 s later under heavy load. The 90 s start cap is unchanged. Residual gap and rate failures on a loaded host are the measured noise floor: a control run without rendering gives gaps of 101 to 190 ms and 665 to 768 frames per second.

**Status.** Fixed in 3cbf988. Close the entry when a py-test run under load is recorded in `results/host/`.

---

## BUG-025 — The session crashed when VS Code closed, and every lane had to be resumed

| Field | Value |
| --- | --- |
| Found | 2026-12-09, about 00:42 IST, by Opus (orchestrator) |
| Severity | S4 |
| Status | fixed (all lanes resumed from their transcripts) |
| Area | build |
| Commit seen on | not applicable |
| Test | none |

**Expected.** Lanes keep running when the editor window closes.

**Actual.** The session crashed around 00:42 IST when VS Code closed. Opus resumed all lanes from their transcripts. No lost work was reported to lane L10.

**Reproduce.** Not attempted. Happens: once

**Evidence.** The orchestrator state file (outside git), entry "01:06 update".

**Cause.** unknown. The crash coincided with VS Code closing.

**Fix.** Opus resumed every lane from its transcript (SendMessage with the lane's agent id).

**Guard.** BRIEF-COMMON rule 9: every lane commits after each passing test, so a crash costs at most one step.

**Lesson.** Commit after every passing test, so a crash leaves a resume point in git as well as in the transcript.

---

## BUG-026 — The walkthrough move fails in physics: the planner refuses it

| Field | Value |
| --- | --- |
| Found | 2026-12-09 by lane L16 (Sonnet), host dry run of the walkthrough move |
| Severity | S1 (the warehouse's first ten seconds depend on it) |
| Status | open; cause fixed in the scene by lane L7 (commit ed72c76, on main); closes only on a passing physics run |
| Area | plan |
| Commit seen on | 2c56f17 on lane/L16 (the dry-run harness) |
| Test | `test_walkthrough_move_in_physics` (red) |

**Expected.** `mv /world/shelf/upper/gear /world/orders/1042/` (D-114) is planned and executed in the lock-step plant, and the gear ends inside the tote (fixed criteria in the harness).

**Actual.** The planner refuses the walkthrough move on this tree. L16's commit message says the evidence is in the test message and the lane report. No test output is attached to this entry.

**Reproduce.** Run the dry-run harness on lane/L16 (`tests/dry/`). Happens: as reported by L16 at 2c56f17. A later L16 commit (9318cdb) rehearses the whole script and adds start-pose noise runs.

**Evidence.** L16 commit messages 2c56f17 and 9318cdb. The failing output itself is in L16's report, which L10 has not seen.

**Attempts.**
| # | Date | By | Hypothesis | Change | Result |
| --- | --- | --- | --- | --- | --- |
| 1 | 2026-12-09 | L7 and L2 | unknown | Fixes are in flight in both lanes; no commit is tied to this entry yet | Not yet merged or re-checked |

**Cause.** The scene. Commit ed72c76 (lane L7) resized the warehouse scene so a gear fits a tote and a hand fits a gear row.

**Fix.** Fixed in the scene by lane L7 (ed72c76). L16 re-runs the harness. This entry must not be closed on a paper rehearsal (D-114): only a passing physics run closes it.

**Guard.** `test_walkthrough_move_in_physics`. It must not be loosened.

**Lesson.** A move that is approved on paper can still fail in physics. Keep the two kinds of result apart.

---

## BUG-027 — A lane killed every host-test on the machine and broke the merge gate on main

| Field | Value |
| --- | --- |
| Found | 2026-12-09 by Opus (orchestrator) |
| Severity | S2 (a gate stopped working; no product behaviour was wrong) |
| Status | fixed (rule added to the lane brief) |
| Area | build |
| Commit seen on | not applicable |
| Test | none |

**Expected.** Many lanes run `mingw32-make host-test` at the same time, and the orchestrator's merge runs one on main. Each run finishes or is stopped by its owner.

**Actual.** One lane killed every host-test process on the machine. The merge gate on main broke as a result (the coordinator's report; the brief says "a merge gate"). The brief does not say which lane did it, or the command used, and lane L10 has no log of it.

**Reproduce.** Not attempted. Happens: once, on the night of 2026-12-08 to 09.

**Evidence.** BRIEF-COMMON.md, "Rule added 2026-12-09 02:22 (Opus)": "A lane killed every host-test on the machine once tonight and broke a merge gate."

**Cause.** A lane stopped processes it had not started (the brief's wording: "Never kill a process you did not start"). The exact command is not recorded.

**Fix.** The no-kill rule in BRIEF-COMMON.md: stop only the process id your own command started, or let it finish. Opus added it at 02:22 on 2026-12-09.

**Guard.** The rule in the brief. There is no test for it; it depends on every lane reading the brief.

**Lesson.** On a shared machine, stop a process by the id your own command started, never by name.

---

## BUG-028 — The events code has no refused kind, so FS-111 is not met

| Field | Value |
| --- | --- |
| Found | 2026-12-09 by lane L10 while reconciling the spec with content.md (D-115), after lane L11's script comment |
| Severity | S2 (a required event is never written; nothing else breaks) |
| Status | open, routed to L6 (owner of `qnx/tree`) |
| Area | tree |
| Commit seen on | c4b5db0 (main) |
| Test | `tests/fs/fs_errors.sh`, FS-111 (not run: no QNX yet) |

**Expected.** Every refusal emits a `refused` event on `/world/.wfs/events` (FS-111, content.md 7.1: `10:42:19.553 refused bench/motor EFBIG`).

**Actual.** `event_kind_e` in `qnx/tree/events.h` has ten kinds (appear, vanish, moved, nudged, renamed, state, mode, stop, clear, proc) and no `refused`. The kinds `low`, `short`, `stale` and `fresh` are missing too (OP-7 in the spec).

**Reproduce.** `grep -i refused qnx/tree/events.h qnx/tree/events.c` finds nothing on main (c4b5db0) and on lane/L6. Happens: always.

**Evidence.** The grep above, and the comment in `tests/fs/fs_errors.sh` ("content.md 7.1 has no such kind and lane L6 (qnx/tree/events.h) none either").

**Fix.** Add the kind and its word to `events.h` and `events.c`, with a host test. The line format is already fixed.

**Guard.** none yet. FS-111 in `fs_errors.sh` will fail on QNX until the kind exists.

---

## BUG-029 — `.class` serves the shape word, not the object's class

| Field | Value |
| --- | --- |
| Found | 2026-12-09 by lane L10, after the coordinator's ruling that content.md shows `.class` as `gear` |
| Severity | S2 (a wrong value in a property file; nothing else breaks) |
| Status | open, routed to L6 (owner of `qnx/tree`) |
| Area | tree |
| Commit seen on | d4726df (main), c3429b3 (the commit that wrote it) |
| Test | `tests/unit/test_tree_props.c` pins the shape word (`expect(PROP_CLASS, &o, 0, "cylinder\n")`) |

**Expected.** `/world/shelf/upper/gear/.class` reads `gear`: the object's class, as in filesystem-spec 5.2 and content.md 5 (D-115). The object record has a `cls` field (`qnx/common/shm.h`).

**Actual.** In `qnx/tree/props.c`, `PROP_CLASS` shares a case with `PROP_SHAPE` and prints `props_shape_word(o->shape)`, so `.class` reads `cylinder`, `box`, `sphere` or `other`. The unit test expects exactly that, because content.md's earlier example was `cylinder`.

**Reproduce.** `grep -n -A3 "case PROP_CLASS" qnx/tree/props.c`. Happens: always.

**Evidence.** The grep above and `test_tree_props.c` lines 48 to 84.

**Fix.** Print `cls` for `PROP_CLASS` and change the test to match. This is a change to the test's expected text, made because the wrong text was the cause; the test is not loosened.

**Guard.** The updated `test_tree_props.c`.

---

## BUG-030 — SEC-20: A drip of bytes in the hosted reply's header phase is not cut off at the deadline

| Field | Value |
| --- | --- |
| Found | 2026-12-09, in the L13 review (SEC-20); the body-phase part was fixed by L17, and the header-phase part was accepted as a residual by the coordinator |
| Severity | not given in the ruling; S4 proposed by L10 |
| Status | accepted residual, P0 (coordinator ruling). No fix is planned |
| Area | coproc |
| Commit seen on | 5905d34 (main) |
| Test | `tests/py/test_coproc_hosted_probes.py` `test_sec20_a_drip_feed_is_cut_off_at_about_twice_the_timeout` covers the body phase only |
| Tag | security |
| File | `host/coproc/hosted.py` (`post_json`, `_read_body`) |
| Owner | L17 |

**Expected.** A reply that is dripped byte by byte is cut off at the whole-reply deadline, 2 times `WFS_MODEL_TIMEOUT_S` (`DEADLINE_FACTOR`), in every phase.

**Actual.** `_read_body` checks the deadline between body chunks, which stops a body drip (fixed in 5731acc). The coordinator's ruling names the header phase as the part that stays open. From reading `post_json` on main: `urllib` returns from `open()` only after the status line and the headers are read, and its socket timeout restarts on every byte, so a peer that drips the headers is bounded by neither. This is a reading of the code, not a test, and not a reproduction.

**Why accepted.** Not stated in the ruling.

**Guard.** none for the header phase.

---

## BUG-031 — SEC-49: The dashboard bridge has no thread cap and no whole-request deadline

| Field | Value |
| --- | --- |
| Found | 2026-12-09, SEC-49 (the coordinator's relay; the report itself was not read by L10) |
| Severity | not given in the ruling; S4 proposed by L10 |
| Status | accepted residual, P1 (coordinator ruling). Loopback only |
| Area | dashboard |
| Commit seen on | 5905d34 (main) |
| Test | none |
| Tag | security |
| File | `host/dashboard/bridge.py` |
| Owner | L15 |

**Expected.** A connection that sends its request slowly is dropped after a fixed total time, and the number of threads is bounded.

**Actual.** From grep on main (`ThreadingHTTPServer`, `daemon_threads`, `timeout`; the whole file was not read): the bridge is a `ThreadingHTTPServer` bound to `127.0.0.1` with `daemon_threads = True`, so each connection gets a thread and nothing in those lines caps the number. The handler's `timeout = 10` is a socket timeout that restarts on every byte, so a client that sends a byte every few seconds keeps its thread. Only a process on the same machine can connect.

**Why accepted.** Not stated in the ruling beyond "loopback only".

**Guard.** none.

---

## BUG-032 — SEC-57: An out-of-bounds stack write in plane.c

| Field | Value |
| --- | --- |
| Found | 2026-12-09, SEC-57 from the security findings the coordinator relayed (the report itself was not read by L10; found on a host build; none of SEC-57 to SEC-62 was run on QNX) |
| Severity | S2 (medium, as relayed) |
| Status | open, fix assigned to L3 |
| Area | eyes |
| Commit seen on | not recorded in the relay |
| Test | none yet |
| Tag | security |
| File | `qnx/eyes/plane.c` |
| Owner | L3 |

**Expected.** No write past the end of a stack buffer, whatever the input.

**Actual.** An out-of-bounds write to the stack in `qnx/eyes/plane.c`. The relay gave neither the function nor the input that triggers it.

**Guard.** none yet. A host test that reaches the write and a build with the address sanitiser would be the first thing to add; that is a suggestion, not part of the relay.

**Info only, no bug number.** SEC-58 (L3): double-to-int casts of an out-of-range or NaN value in `cluster.c:33-35` (`point_key`), `fit.c:117` (`find_rim`) and `frame.c:40-41` are undefined behaviour in C11. Each is range-checked right after, so nothing breaks today. Fix: compare in double, then cast. (File and line numbers as relayed.)

---

## BUG-033 — SEC-61: A padding leak

| Field | Value |
| --- | --- |
| Found | 2026-12-09, SEC-61 from the security findings the coordinator relayed (the report itself was not read by L10; found on a host build; none of SEC-57 to SEC-62 was run on QNX) |
| Severity | S3 (low, as relayed) |
| Status | open, fix assigned to L3 |
| Area | eyes |
| Commit seen on | not recorded in the relay |
| Test | none yet |
| Tag | security |
| File | `qnx/eyes/plane.c` (`plane_find_supports`); the struct is `wfs_plane_t` in `qnx/eyes/geom.h` (the relay says `plane_t`) |
| Owner | L3 |

**Expected.** Bytes that are padding between struct fields are zeroed before a struct leaves its module.

**Actual.** `wfs_plane_t` is `{ double n[3]; double d; uint32_t inliers; }`. Bytes 36 to 39 of it are padding, and `plane_find_supports` copies the struct out with those bytes as they were. The offsets are the relay's; they agree with the layout above (24 + 8 + 4 = 36, rounded up to 40 by the alignment of `double`), which is my arithmetic, not a measurement.

**Guard.** none yet.

---

## BUG-034 — SEC-62: framerec does not check the quaternion norm

| Field | Value |
| --- | --- |
| Found | 2026-12-09, SEC-62 from the security findings the coordinator relayed (the report itself was not read by L10; found on a host build; none of SEC-57 to SEC-62 was run on QNX) |
| Severity | S3 (low, as relayed) |
| Status | open, fix assigned to L14 |
| Area | eyes |
| Commit seen on | not recorded in the relay |
| Test | none yet |
| Tag | security |
| File | `qnx/eyes/framerec.c` (the relay says "framerec"; the file name is the one on main) |
| Owner | L14 |

**Expected.** A frame record whose camera quaternion is not of unit length, or is not finite, is refused.

**Actual.** The frame-record parser does not check the quaternion's norm. The exact failure mode was not relayed.

**Guard.** none yet.

**Info only, no bug numbers.** Both are in `qnx/eyes/plane_ray.c` and are classed info only.
- SEC-59 (L14): `plane_box_footprint` returns `PLANE_OK` with `width_m = inf` when the camera is about 1e155 m up, because the squared coordinates overflow.
- SEC-60 (L14): `plane_pixel_ray` with a quaternion of about 3e-162 underflows and returns a ray of length 0.915, not a unit ray.

---

## BUG-035 — A merge script died under load and left two broken test binaries

| Field | Value |
| --- | --- |
| Found | 2026-12-09 at about 06:30 IST, by Opus (orchestrator), from the merge script's output; recorded by L10 |
| Severity | S3 (blocked one host-test run; no product behaviour was wrong) |
| Status | fixed (delete the two `.exe` files and rerun; no code change). The rerun is not recorded in this entry |
| Area | build |
| Commit seen on | not recorded |
| Test | `test_scene_verify` and `test_segments_move` (host-test) |

**Expected.** Each test program is linked completely before it runs. A failed link leaves no executable behind.

**Actual.** The merge script died with `fork: retry: Resource temporarily unavailable` (Git Bash on Windows, many agents running). It left two half-written test binaries, `test_scene_verify.exe` and `test_segments_move.exe`. The next host-test failed on both with `cannot execute binary file: Exec format error`. The exact transcript was relayed, not pasted into this entry.

**Reproduce.** Not attempted. Happened once, under load, while about ten lanes ran host tests at the same time.

**Evidence.** Opus's message of 2026-12-09 (relayed to L10 in the batch 9 brief).

**Cause.** Probable: the process limit of Git Bash on Windows was reached while the merge script forked, so the link step was cut short. Not confirmed.

**Fix.** Delete the two `.exe` files and run `mingw32-make host-test` again. Lanes now run host-test with `NPROC=2` to put less load on the machine.

**Guard.** None in code. A half-written binary can be recognised by `Exec format error`; the fix is to delete it. A future improvement is to link to a temporary name and rename on success. Not done.

**Lesson.** Under load on Windows, a binary that exists is not proof that its link finished. Delete and rebuild before reading a failure as a code fault.

---

## Security findings from lane L13, task 7 (BUG-036 to BUG-042)

Found by L13's fuzz run on the host, with gcc UBSan. No memory-safety, undefined-behaviour or bounds defect was found in the JPEG decoder, `framerec` or the `wfs-ask` grammar, across about 3.9 million fuzz inputs in this task and 4.5 million earlier. There is no QNX number for any of these. Only the owner lanes' descriptions are known here; the L13 task 7 report holds the detail.

## Security findings from lane L13, task 7 (BUG-036 to BUG-042)

Found by L13 task 7 on the host with gcc 16.1 and UBSan in trap mode, with guard pages: 3,935,400 inputs in the final run plus 4,460,400 earlier, and 0 crashes. Coverage: `grammar.c` 100%, `framerec.c` 100%, `jpeg.c` 99.67%, `jpeg_huff.c` 99.03%. No memory-safety, undefined-behaviour or bounds defect was found in the JPEG decoder, `framerec` or the `wfs-ask` grammar. Repro: `C:/Users/ASUS/AppData/Local/Temp/claude/s/420824918698/scratchpad/L13-task7/probe`. These are host results; there is no QNX number.

## BUG-036 — SEC-86: the two CANNOT parsers disagree on the reason text

| Field | Value |
| --- | --- |
| Found | 2026-12-09, L13 task 7 (host, gcc UBSan) |
| Severity | low |
| Status | open, fix assigned to L11 (confirmed) |
| Area | ask |
| Commit seen on | not recorded |
| Test | none yet |
| Tag | security |

**Actual.** `qnx/ask/grammar.c:121-125`. `ask_is_cannot` returns the raw reason bytes (ESC, `%n`, any length, edge spaces, trailing newline), while `ask_parse_reply` refuses the same text.

**Fix.** Delete `ask_is_cannot` if it has no caller. Otherwise give it `cannot_head`'s rules: 1 to 100 characters, 0x20 to 0x7e, no edge space. The glue prints a reason only through `%s`.

**Evidence.** Confirmed by L13 task 7. Host only.

## BUG-037 — SEC-87: a refused frame record leaves bad values in its output

| Field | Value |
| --- | --- |
| Found | 2026-12-09, L13 task 7 (host, gcc UBSan) |
| Severity | low |
| Status | open, fix assigned to L3 (confirmed) |
| Area | eyes |
| Commit seen on | not recorded |
| Test | none yet |
| Tag | security |

**Actual.** `qnx/eyes/framerec.c:80-148`. After a refusal, `out->hdr` still holds bad values (`color_len` = 4294967295, a NaN pose), though the header comment says `out` is zeroed.

**Fix.** `memset` `out` on every error path, and add a whole-struct test.

**Evidence.** Confirmed by L13 task 7. Host only.

## BUG-038 — SEC-88: NULL arguments crash the grammar

| Field | Value |
| --- | --- |
| Found | 2026-12-09, L13 task 7 (host, gcc UBSan) |
| Severity | info |
| Status | open, fix assigned to L11 (confirmed; segfault, exit 139) |
| Area | ask |
| Commit seen on | not recorded |
| Test | none yet |
| Tag | security |

**Actual.** `grammar.c:81` and `124`. `ask_parse_line(NULL, ...)`, a NULL `why`, and `ask_is_cannot(NULL, ...)` crash. Programmer error only; a model cannot reach it.

**Fix.** Add NULL guards.

**Evidence.** Confirmed by L13 task 7. Host only.

## BUG-039 — SEC-89: the decoder's size can differ from the record header's

| Field | Value |
| --- | --- |
| Found | 2026-12-09, L13 task 7 (host, gcc UBSan) |
| Severity | info |
| Status | open, fix assigned to L8 glue (suspected) |
| Area | eyes |
| Commit seen on | not recorded |
| Test | none yet |
| Tag | security |

**Actual.** `jpeg.c:454-458`. The decoder returns the JPEG's own width and height, which can differ from the record header's 640x480.

**Fix.** The glue refuses on a mismatch, and ignores `rgb` after any error.

**Evidence.** Suspected by L13 task 7; not confirmed. Host only.

## BUG-040 — SEC-90: no named record ceiling in framerec

| Field | Value |
| --- | --- |
| Found | 2026-12-09, L13 task 7 (host, gcc UBSan) |
| Severity | info |
| Status | open, fix assigned to L3 (confirmed) |
| Area | eyes |
| Commit seen on | not recorded |
| Test | none yet |
| Tag | security |

**Actual.** `framerec.h` has no named record ceiling. At 640x480 a record may be 1,536,104 bytes.

**Fix.** Add `FRAMEREC_MAX_RECORD_BYTES` and a test.

**Evidence.** Confirmed by L13 task 7. Host only.

## BUG-041 — SEC-91: a failure partway through a command list leaves earlier commands applied

| Field | Value |
| --- | --- |
| Found | 2026-12-09, L13 task 7 (host, gcc UBSan) |
| Severity | info |
| Status | open, fix assigned to L8 glue (suspected) |
| Area | ask |
| Commit seen on | not recorded |
| Test | none yet |
| Tag | security |

**Actual.** `wfs-ask` runs `CMDS k` one command after another, so a failure partway leaves the earlier commands applied. "Never partly applied" holds only at parse level.

**Fix.** Stop at the first failure and report "n of k done".

**Evidence.** Suspected by L13 task 7; not confirmed. Host only.

## BUG-042 — SEC-92: extreme intrinsics and pose are accepted

| Field | Value |
| --- | --- |
| Found | 2026-12-09, L13 task 7 (host, gcc UBSan) |
| Severity | info |
| Status | open, optional fix assigned to L3 (confirmed; no downstream defect) |
| Area | eyes |
| Commit seen on | not recorded |
| Test | none yet |
| Tag | security |

**Actual.** `framerec.c:140-147` accepts extreme finite intrinsics and pose (for example fx = 1e-45, camera position 1e300). In 3 million probe cases, `plane_box_footprint` never returned `PLANE_OK` with a non-finite output.

**Fix.** Optional: bound them with `config.h` numbers.

**Evidence.** Confirmed by L13 task 7; accepted with no downstream defect. Host only.

---

## BUG-043 — The packing gap ignores gripper finger width

| Field | Value |
| --- | --- |
| Found | 2026-12-09 by lane L2 (walkthrough step 8b) |
| Severity | not rated in the lane report |
| Status | open; the walkthrough uses another part; the real fix is P1 |
| Area | referee |
| Commit seen on | 3b834c7, 8d6af67 (lane L2) |
| Test | none yet |

**Actual.** The referee's packing gap ignores gripper finger width, so a packed part may not be pickable again (walkthrough step 8b).

**Fix.** Not done. The walkthrough uses another part. The real fix is P1.

**Evidence.** Lane L2 report.

---

## BUG-044 — The dry harness Object mirror was stale; bench_world.h placed spheres at half height

| Field | Value |
| --- | --- |
| Found | 2026-12-09 by lane L2 |
| Severity | not rated in the lane report |
| Status | closed |
| Area | dry harness |
| Commit seen on | 3b834c7, 8d6af67 (lane L2) |
| Test | none recorded |

**Actual.** The dry harness's Object mirror was stale (cls 32 bytes against 36 bytes), and bench_world.h placed spheres at half height. Both caused the 4b and apple misdiagnoses.

**Fix.** Closed. The lane report does not record the change.

**Evidence.** Lane L2 report.

---

## BUG-045 — The SDP has no devb-virtio, so the aarch64le image boots from RAM

| Field | Value |
| --- | --- |
| Found | 2026-12-10 by lane L31 (aarch64le mjtest) |
| Severity | not rated in the lane report |
| Status | worked around; open as a gap in the SDP |
| Area | build (ports/, QEMU image) |
| Commit seen on | cf95fe8 (lane L31) |
| Test | the aarch64le guest runs its test from a RAM image |

**Actual.** The QNX SDP 8.0 install has no `devb-virtio`, so a disk-backed aarch64le image cannot be built from it.

**Fix.** Workaround: a RAM image with `io-sock` and `devs-vtnet_mmio`, fixed guest address 10.0.2.15 (lane L31 round 2, 5cb4d8d, approved 2026-12-10 09:20). This does not fix the SDP. The disk path stays open until a driver is found.

**Evidence.** Lane L31 reports. The guest ran a 1000-tick free-space test. These are QEMU numbers, not hardware.

---

## BUG-046 — The QEMU guest start-up deadlocks; plant_probe is the workaround

| Field | Value |
| --- | --- |
| Found | 2026-12-10 by lane L20 (QEMU bring-up), 05:50 |
| Severity | not rated in the lane report |
| Status | open; workaround in use; root cause not recorded |
| Area | QNX start-up, tree and plant |
| Commit seen on | draft commits 184bb7e, af759a6 (lane L8d) |
| Test | the first `mv` run in QEMU |

**Actual.** The first start of the draft processes in the QEMU guest deadlocked during start-up.

**Fix.** Workaround: `plant_probe`, a start-up step that waits for the plant before the tree proceeds. The log does not record a root cause. Re-check on the merged port before the walkthrough.

**Evidence.** Lane L20 report, 2026-12-10 05:50.

---

## BUG-047 — The brake hold re-aims the wrist, and joint 4 sags in QEMU

| Field | Value |
| --- | --- |
| Found | 2026-12-10 by lane L20 (first `mv` on QEMU) |
| Severity | S2 (blocks the first real move) |
| Status | fix in Opus batch OB1 (branch `ai/opus-batch1`, 10:22); confirm it is on main |
| Area | armdrv (protected) |
| Commit seen on | the draft armdrv brake code |
| Test | the QEMU `mv` run; no host test pins the sag |

**Actual.** When the brake is re-aimed, the hold target moves with it, and joint 4 (`q[3]`) sags.

**Fix.** `PROTECTED-armdrv.patch`: the brake hold target is latched at brake onset. Applied by Opus in OB1. Protected file; Opus reviews only.

**Evidence.** Lane L20 report. The patch is `scratchpad/PROTECTED-armdrv.patch`.

---

## BUG-048 — The control loop runs near 750 ticks per second in QEMU, and the watchdog counts ticks

| Field | Value |
| --- | --- |
| Found | 2026-12-10 by lane L20 (05:50) and by the lane L36 review (06:00) |
| Severity | S2 |
| Status | open; configuration request raised; the lateness histogram landed in L36 |
| Area | ctrl, safety |
| Commit seen on | the port branch `ai/port-rt` |
| Test | none on the host; QEMU measurement |

**Actual.** In QEMU, on a loaded laptop, the loop ran at about 750 ticks per second. The safety heartbeat counts ticks, so a slow loop makes the safety monitor latch.

**Fix.** Open. The lateness histogram (L36, approved 06:00) measures the loop. The heartbeat must count time, not ticks. That is a configuration and code change still to make. Measure again on an unloaded host before any claim.

**Evidence.** Lane L20: 621 to 740 ticks per second under load (2026-12-09 21:37). Lane L36 (2026-12-10 06:00).

---

## BUG-049 — Property writes and some queue states return ENOSYS in the draft tree

| Field | Value |
| --- | --- |
| Found | 2026-12-10 by lane L20 (05:50) |
| Severity | S2 |
| Status | open; the port has the read paths; the writes need an IPC message |
| Area | tree |
| Commit seen on | draft commits 184bb7e, af759a6 |
| Test | QEMU run; no host test covers the write path |

**Actual.** Writes to `.class`, `.mass` and `.fragile`, and some queue states, returned `ENOSYS`.

**Fix.** Open. Lane L34 found that the write message for `.class`, `.mass` and `.fragile`, and the zone create and remove messages, need new IPC messages (IPC-REQUEST). Opus decides the message layout.

**Evidence.** Lane L20 and lane L34 reports.

---

## BUG-050 — Process priorities in QEMU do not match prio.h

| Field | Value |
| --- | --- |
| Found | 2026-12-10 by lane L20 (05:50), from `pidin` |
| Severity | S3 |
| Status | open |
| Area | build, all processes |
| Commit seen on | the QEMU run on draft commits |
| Test | none |

**Actual.** `pidin` showed the safety monitor at priority 58, where `qnx/common/prio.h` says 62, and the referee and planner at 10.

**Fix.** Open. Check each process's start priority against `prio.h` after the port.

**Evidence.** Lane L20 report.

---

## BUG-051 — The dashboard bridge started without `--camera`

| Field | Value |
| --- | --- |
| Found | 2026-12-10 04:52 by the orchestrator, when lane L33 read the start script |
| Severity | S3 (the dashboard does not start from `make start-host`) |
| Status | fixed by Opus in batch OB1 (branch `ai/opus-batch1`, 2026-12-10 10:22) |
| Area | host, tools |
| Commit seen on | the start script: `tools/start_host.sh` in the 04:52 note; `tools/start_host.sh` by the fix |
| Test | a smoke test is queued in lane L32's second run |

**Actual.** The start script ran `bridge.py --frames` without a camera option, so the dashboard did not start.

**Fix.** Opus added `--camera simulated` to the bridge line in `tools/start_host.sh` (OB1). Check the OB1 branch is on main before the walkthrough.

**Evidence.** Orchestrator log, 04:52 and 10:22 entries.

---

## BUG-052 — A stale `// SOURCES:` line hid undefined references in four contract tests

| Field | Value |
| --- | --- |
| Found | 2026-12-10 00:55 by the orchestrator (post-merge host RED). The same cause showed in lane L27 (04:28) and lane L25 (05:08) |
| Severity | S2 (the host gate was red) |
| Status | fixed on main (0e13f55) |
| Area | tests |
| Commit seen on | the contract tests added in L22 (692cdbb) |
| Test | the four contract tests; host-test 163/0 after the fix |

**Actual.** The `// SOURCES:` line of four contract tests lacked `rules_form.c`, `upright.c` and `inputs.c`, which the referee had gained. The link failed with `collect2` errors that the harness did not count as a failure. One test also pinned 200, 80 and 70 moves, where main has 209.

**Fix.** One line added to the four `SOURCES` lines. The pins are now 200+9, 80+5 and 70+5, exact. The pins were out of date; the tests were not loosened.

**Guard.** The `SOURCES` lines are checked by `host-test`. A link failure is a failure.

---

## BUG-053 — Imagination tests and the trace test broke after IPC v2

| Field | Value |
| --- | --- |
| Found | 2026-12-10 09:58 by the orchestrator (post26 py-test RED) |
| Severity | S3 |
| Status | fixed on main (e9d6440) |
| Area | host tests, plant |
| Commit seen on | the port merge (69f4472) |
| Test | `tests/py` imagination tests and `test_trace_summary` |

**Actual.** Three imagination tests pinned `IPC_VERSION` 1 after the port brought version 2. The trace test set `WFS_TRACE_SETTLE_S=0`, raced the stop, and passed 2 of 3 runs alone.

**Fix.** The format test pins version 2; the "other version" test sends `IPC_VERSION - 1`, an older peer. The trace test uses the script's default settle time of 1 s (5 of 5 passes). No assertion was weakened.

---

## BUG-054 — The lateness collector test restarted its stand-in too early

| Field | Value |
| --- | --- |
| Found | 2026-12-10 03:45, py-test under load |
| Severity | S3 |
| Status | fixed on main (4d83ff8) |
| Area | tests, ctrl |
| Commit seen on | post22b |
| Test | `test_lateness_collector_fails_on_a_gap_and_on_a_restart` |

**Actual.** The stand-in counter restarted at a fixed tick count, about 1.4 s, before the shell reached its first poll under load.

**Fix.** The restart waits for the collector's first logged poll line. Assertions unchanged. Passed 8 of 8 under load, twice.

---

## BUG-055 — `gen_moves` failed, and committed scenes were stale after the apple friction change

| Field | Value |
| --- | --- |
| Found | 2026-12-10 05:40, py-test (post22c) |
| Severity | S3 |
| Status | fixed on main (e03167d) |
| Area | tests, scene generator |
| Commit seen on | L2 `194e22a` |
| Test | the generator tests (14 pass after the fix) |

**Actual.** `gen_moves` raised `NameError` on `FRUIT_ROLLING_M`: the eval namespace did not hold the constant. The 50 committed scenes were made before the apple friction change.

**Fix.** `gen_moves` passes the constants from `scene.py`. Scenes and `moves_cases.gen.h` regenerated; counts 200 and 9 unchanged.

---

## BUG-056 — Three review findings in the tree port

| Field | Value |
| --- | --- |
| Found | 2026-12-10 09:25 by Opus, line review of `ai/port-tree` (lane L34) |
| Severity | S2 (the first two) |
| Status | fixed (ee44d47, e2c7d6c) |
| Area | tree |
| Commit seen on | `ai/port-tree` |
| Test | host-test 174/0 after the fix; the QNX build is clean |

**Actual.** (1) `tree_conn_unblock` replied `EINTR` even when the request was not queued (judge phase, or already answered). That gives a double reply and can reuse a `rcvid`. (2) `fill_judge` read `c->mode` without the lock. (3) `tl_path_split` returned empty outputs on `EINVAL`, and its callers ignored the result.

**Fix.** (1) Reply only when `tree_move_unblock` found and orphaned the job (ee44d47, one-shot protected allow, revoked). (2) Read under the lock (ee44d47). (3) Outputs cleared on `EINVAL` (e2c7d6c).

---

## BUG-057 — The real-time path in `hw_backend.c` used nanosleep, stdio and snprintf

| Field | Value |
| --- | --- |
| Found | 2026-12-10 04:28 by the contract `c_rt_forbidden_calls` (lane L30) |
| Severity | S2 (a rule in the constitution) |
| Status | fixed (5612943; round 2 in 45aa820) |
| Area | armdrv hardware link |
| Commit seen on | L30 hardware link |
| Test | `c_rt_forbidden_calls`; `tests/py/test_hwemu_stream.py` |

**Actual.** `hw_backend.c` called `nanosleep` twice and `fprintf`; `hw_cal.c` called `snprintf`; the word `nanosleep` in a comment was caught by the scan too.

**Fix.** A timer-pulse bus thread with a one-shot absolute re-arm, no stdio, and a bounded builder in place of `snprintf`.

---

## BUG-058 — Stdio calls on the runtime stop and re-arm paths of the safety monitor

| Field | Value |
| --- | --- |
| Found | 2026-12-09 22:58 by lane L22 (draft `safety/main.c`) |
| Severity | S2 |
| Status | fixed in the port by lane L36 (waiver contract 6f6aaf4); approved 2026-12-10 06:00 |
| Area | safety, armdrv, ctrl |
| Commit seen on | the draft `safety/main.c` |
| Test | `c_rt_forbidden_calls` scans all ctrl, safety and armdrv sources |

**Actual.** `fprintf` ran on the runtime stop and re-arm paths.

**Fix.** Start-up messages stay, under the `rt-startup-only` waiver marker, which applies only in `main()` before the loops. Runtime paths log through slog2 without stdio. The waiver is a contract rule, not a file exclusion.

---

## BUG-059 — The timing ring is too small for a long run

| Field | Value |
| --- | --- |
| Found | 2026-12-09 22:58 by lane L22 |
| Severity | S3 |
| Status | fixed in the port: a counting histogram (lane L36, approved 2026-12-10 06:00) |
| Area | ctrl (protected) |
| Commit seen on | the draft timing ring, 65536 samples |
| Test | the timing contracts (TT-5 to TT-8) |

**Actual.** The ring keeps 65536 samples; a 600k-sample run overflows it.

**Fix.** A single-writer counting histogram with relaxed stores and nearest-rank ceiling ranks. The ring keeps the last 65536 samples by design. The histogram is the source for the summary.

---

## BUG-060 — `timing_summary.py` picked off-by-one percentile ranks

| Field | Value |
| --- | --- |
| Found | 2026-12-09 22:58 by lane L22 |
| Severity | S3 |
| Status | fixed (587ba8d: exact integer ranks, 11 tests) |
| Area | tests, timing |
| Commit seen on | L22 |
| Test | 11 tests added with the fix |

**Actual.** The summary used floating-point ranks and was off by one at some percentiles.

**Fix.** Integer ranks, computed exactly.

---

## BUG-061 — The `c_rt_forbidden_calls` contract passed without `loop.c`

| Field | Value |
| --- | --- |
| Found | 2026-12-09 16:52 by the orchestrator (gap audit C) |
| Severity | S2 (a contract that could not fail) |
| Status | fixed (L22, 692cdbb, approved 22:58) |
| Area | tests |
| Commit seen on | main at that time |
| Test | `c_rt_forbidden_calls` |

**Actual.** The scan ran over no files when `loop.c` was missing, so it passed.

**Fix.** The scan covers every ctrl, safety and armdrv source and fails when it finds none.

---

## BUG-062 — A py-test run crashed in pytest's capture teardown

| Field | Value |
| --- | --- |
| Found | 2026-12-10 02:05 (post22, under load) |
| Severity | S4 (environment) |
| Status | environment; no code change; rerun |
| Area | tooling |
| Commit seen on | the merge run |
| Test | the whole `tests/py` run ("no tests ran") |

**Actual.** `WinError 6` (invalid handle) in pytest's capture teardown; the run counted no tests. A foreground collect of the same tests passed (1771).

**Fix.** Run the suite with stdin from `/dev/null`, and rerun. Not a code fault.

---

## BUG-063 — A failing test passed the merge gate

| Field | Value |
| --- | --- |
| Found | 2026-12-09 19:30 (post17) |
| Severity | S2 (the gate said green on a red run) |
| Status | fixed: the shared `merge_hdr.sh` reads the summary line and checks make's exit status |
| Area | build, merge scripts |
| Commit seen on | the merge scripts |
| Test | the merge scripts' own run |

**Actual.** make's error line was the last line of output, and the check looked at that line only, so a failing realtime test was missed.

**Fix.** The check reads the summary line and make's exit status.

---

## BUG-064 — The `pt` pattern counted `xfailed` as a failure

| Field | Value |
| --- | --- |
| Found | 2026-12-09 16:05 (post13) |
| Severity | S4 |
| Status | fixed |
| Area | tooling |
| Commit seen on | the merge scripts |
| Test | the merge scripts |

**Actual.** The failure pattern matched `xfailed`, an expected failure, as a failure.

**Fix.** The pattern was corrected. The expected-failure marker for PARK stayed until L1 landed it.

---

## BUG-065 — `test_wfs_tools` shared its `/tmp` folders across lanes

| Field | Value |
| --- | --- |
| Found | 2026-12-09 17:31 (118 errors in one lane's py run) |
| Severity | S3 |
| Status | fix assigned to lane L21 (a `mktemp` folder for each run); the 19:45 approval does not confirm it, so re-check |
| Area | tests, tools |
| Commit seen on | L21 |
| Test | `tests/py/test_wfs_tools.py` |

**Actual.** Runs in different lanes wrote to the same `/tmp/wfstools-*` folders and removed each other's files.

**Fix.** A `mktemp` folder for each run. Confirm on main.

---

## BUG-066 — The first QNX build of main and of the draft failed

| Field | Value |
| --- | --- |
| Found | 2026-12-09 16:46, the first `qcc` build on SDP 8.0 |
| Severity | S1 (nothing built for QNX) |
| Status | fixed: all 11 processes build for x86_64 and aarch64le on main (e9d6440) |
| Area | build, QNX port |
| Commit seen on | main 9e7f88d (16 errors); draft b005301 (353 errors) |
| Test | the QNX build, both arches, `errors: 0 warnings: 0` |

**Actual.** On main, 16 errors: `NULL` undeclared (missing `stddef.h`) and return-type errors. On the draft, 353: missing POSIX includes in the glue, struct forward declarations, a nested comment.

**Fix.** Lane L8 fixed the includes and linked the draft. The port (lanes L34 to L37) moved the process glue onto main. Build helper: `scratchpad/qnxmake.sh`; logs in `~/qnxbuild/`.

---

## BUG-067 — A Gemini quota error (HTTP 429) stopped the live vision runs

| Field | Value |
| --- | --- |
| Found | 2026-12-09 04:00 (429 at the vision API); again on a probe, noted at 06:12 |
| Severity | S4 (external quota) |
| Status | worked around: retries after the quota reset; live eval recorded (lane L19, 21 calls, commit 74bc234) |
| Area | coproc, vision |
| Commit seen on | lane L19 |
| Test | `host/coproc/recordings/detect.json` (replay) |

**Actual.** The Gemini API returned 429 on a probe and on a later run.

**Fix.** Calls are capped (25 maximum per run, 6 s apart). Live runs wait for the quota. The replay recording is the test input.

---

## BUG-068 — A push to origin was rejected: origin had a commit we did not have

| Field | Value |
| --- | --- |
| Found | 2026-12-09 23:05 (post20) |
| Severity | S4 |
| Status | fixed: origin merged into local main (466e46f); push succeeded; the merge scripts now fetch and merge before they push |
| Area | git, merge scripts |
| Commit seen on | origin: the LICENSE copyright line, changed on GitHub |
| Test | none |

**Actual.** The user changed the LICENSE copyright line on GitHub. The push was rejected.

**Fix.** Fetch and merge origin before the push. Never force.

---

## BUG-069 — The watchdog judged a restart live only on the old tick

| Field | Value |
| --- | --- |
| Found | 2026-12-09 04:06, Opus review of lane L6 |
| Severity | S2 |
| Status | fixed (ca6966c; line-reviewed OK at 06:12) |
| Area | ctrl, safety (protected) |
| Commit seen on | L6 |
| Test | the watchdog tests in `tests/unit` |

**Actual.** After the watchdog expired, a restart was judged live only on the old tick, so a live restart could be refused.

**Fix.** The watchdog accepts any tick after expiry.

---

## BUG-070 — NaN and inf inputs failed open in the referee and the safety gate

| Field | Value |
| --- | --- |
| Found | 2026-12-09 14:10 and 14:46, Opus review (lanes L5 and L1) |
| Severity | S1 (a stop could be missed) |
| Status | fixed: L1 8137584 (payload; `hold_cmd` returns `int`); L5 ac040a1 and 5b52bf9 (`inputs.c` NaN entry gate) |
| Area | referee, safety |
| Commit seen on | L1 and L5 |
| Test | the NaN tests in `tests/unit`; host-test 127/0 at the merge |

**Actual.** NaN and inf values in the fresh-check, load, grasp and stability checks passed.

**Fix.** NaN and inf fail closed. `hold_cmd` returns `int`; the output is zeroed on refusal.

---

## BUG-071 — The straight-stage check slack refused gear.3 to order 1044

| Field | Value |
| --- | --- |
| Found | 2026-12-09 19:55 by lane L2 (step 5.4 regression) |
| Severity | S2 (walkthrough step) |
| Status | fixed (ab8a860: derived slack; the 15 mm margin unchanged) |
| Area | plan, referee |
| Commit seen on | L2 `ce5b276`, then `ab8a860` |
| Test | the walkthrough move test; it now requires all 10 script steps to plan |

**Actual.** A fixed 3 mm slack in the straight-stage check refused a legal move.

**Fix.** Slack derived from the inter-check displacement bound, plus a 1 kHz re-check over all walkthrough moves (Opus ruling b).

---

## BUG-072 — Walkthrough step 6 (apple to bin) was blocked on main as well as on the branch

| Field | Value |
| --- | --- |
| Found | 2026-12-09 19:55 (lane L2) |
| Severity | S2 (walkthrough step) |
| Status | fixed by the scene and the rulings (5.6 vial first, 8b apple to upper shelf); see BUG-026 |
| Area | scene, plan |
| Commit seen on | L2 |
| Test | the warehouse-scene move tests |

**Actual.** Step 6 was refused on main too, so the fault was not only on the branch.

**Fix.** The root cause was the scene, handled with BUG-026. The order of the vial and oil-bottle steps was ruled by Opus.

---

## BUG-073 — The ENOSPC beat was lost after the tote was resized

| Field | Value |
| --- | --- |
| Found | 2026-12-09 19:55 (lane L2) |
| Severity | S3 (walkthrough step 4b) |
| Status | open; a fix was proposed in the lane report |
| Area | scene, walkthrough |
| Commit seen on | L2 |
| Test | none |

**Actual.** After the tote was resized, the step that shows ENOSPC lost its beat.

**Fix.** Open. Proposed in the L2 report; not yet applied.

---

## BUG-074 — Hardware interface: 7 joints or the 5-joint kit, an open question for the user

| Field | Value |
| --- | --- |
| Found | 2026-12-10 (lane L30 report) |
| Severity | not rated |
| Status | open; the user decides |
| Area | datasets, hardware |
| Commit seen on | `docs/datasets.md` |
| Test | none |

**Actual.** The lane L30 hardware interface is 7-joint. `docs/datasets.md` describes a 5-joint kit.

**Fix.** Open. The user decides which kit to build for.

---

## BUG-075 — Security findings SEC-19 to SEC-30: owned by lanes, recorded here so none is lost

| Field | Value |
| --- | --- |
| Found | 2026-12-08 and 2026-12-09, by the security review lanes (L9b, L17, L6) |
| Severity | mixed (S2 to S4 in the lane reports) |
| Status | assigned; the log does not record each fix. Details are in the lane reports |
| Area | mixed |
| Commit seen on | the review branches |
| Test | the lanes' own tests |

**Actual.** The log names these IDs and owners but not their content. Recorded items: SEC-23, the pre-commit secret hook missed `sk-ant` and PEM keys (urgent, 2026-12-09 16:28); lane L18 was to add a BLOCK and WARN pattern set (13:28). SEC-10, 11, 19 to 22 and 30 went to lane L17. SEC-24 to 28 went to lane L9b. SEC-29 went to lane L6.

**Fix.** Not recorded in the log. Check each lane's report before a status is claimed.

---

## BUG-076 — Security findings SEC-46 to SEC-85: status by group, from the log

| Field | Value |
| --- | --- |
| Found | 2026-12-09 and 2026-12-10, in the security review lanes' reports |
| Severity | mixed |
| Status | by group, below; the log is the only record |
| Area | mixed |
| Commit seen on | the commits named per group |
| Test | the lanes' tests; see each group |

**Status by group.**

| IDs | Owner | Status in the log |
| --- | --- | --- |
| SEC-46 | L4 | done (2026-12-09 04:06) |
| SEC-47 | L5 | assigned (04:06); not recorded as done |
| SEC-48 to SEC-56 | L18 (cloud) | assigned (2026-12-09 06:12); the cloud lane's credential scan found none (13:28) |
| SEC-57 to SEC-62 | see BUG-032 to BUG-034 | BUG-032 to BUG-034 cover SEC-57, 61 and 62 |
| SEC-63, 64, 65 | L5 | fixed in ac040a1 (2026-12-09 14:10) |
| SEC-66, 67, 69 | L4 | assigned (13:15); not recorded as done |
| SEC-68 | L17 | fixed in eb5ba09 (strict class table, 13:31) |
| SEC-70 to SEC-77 | L17 | fixed in eb5ba09 and 0df7aa7 (13:31, 13:35) |
| SEC-78 | L5 | fixed in ac040a1 (14:10) |
| SEC-79, 80, 81, 85 | L6 | fixed in 90f1c99 (13:25; SEC-85 test expectation made stricter) |
| SEC-82, 83, 84 | not named in the log | not recorded |
| SEC-86 to SEC-92 | L11, L8, L3, L4 | see BUG-036 to BUG-042 |

**Fix.** Use this table as the index. Confirm each "assigned" line against its lane report before a claim is made.

---

## BUG-077 — The first real `mv` on QEMU was refused with EHOSTUNREACH

| Field | Value |
| --- | --- |
| Found | 2026-12-10 05:50 by lane L20 (first real `mv` on QEMU) |
| Severity | S1 for the walkthrough |
| Status | open at the log's last entry. L2's planner fixes are in ab8a860 (2026-12-10 00:58); the QEMU run on the merged port is not yet recorded |
| Area | plan, scene, tree |
| Commit seen on | the draft planner (before L2) |
| Test | the walkthrough move tests (host); QEMU run again on the merged port |

**Actual.** The move was refused: "no collision-free path within 0.30 s" (EHOSTUNREACH). The shelf gear was not perceived from the replay labels.

**Fix.** Planner fixes in L2 (ab8a860). Re-run the QEMU move on the merged port. Not confirmed at the log's last entry.

---

# 7. Index

Keep this table in step with section 6.

| ID | Title | Sev | Status | Area | Found | Fixed in |
| --- | --- | --- | --- | --- | --- | --- |
| BUG-001 | IK misses a target near a singular pose | S2 | open (mitigated, D-93) | plan | 2026-12-08 | — |
| BUG-002 | Plant stalls the realtime loop when rendering frames | S1 | investigating | plant | 2026-12-08 | — |
| BUG-003 | RRT planning may exceed its budget if collision checks are slow | S2 | open (host measured) | plan | 2026-12-08 | — |
| BUG-004 | Fragile moves can overflow the trajectory buffer | S2 | investigating | plan | 2026-12-08 | — |
| BUG-005 | Host-only ESTALE fallback values disagree | S3 | open | tree | 2026-12-08 | — |
| BUG-006 | SEC-01: A class= deny rule is skipped when the label confidence is low | S2 | fixed in 0053e78 (merged 50045e0), not re-run by L10 | referee | 2026-12-09 | — |
| BUG-007 | SEC-02: A name= rule does not match suffixed duplicates | S2 | fixed in 0053e78 (merged 50045e0), not re-run by L10 | referee | 2026-12-09 | — |
| BUG-008 | SEC-03: .class and .fragile are owner-writable although rules decide on them | S2 | open, fix assigned | tree | 2026-12-09 | — |
| BUG-009 | SEC-04: The rules parser accepts values that can never match | S3 | fixed in 0053e78 (merged 50045e0), not re-run by L10 | referee | 2026-12-09 | — |
| BUG-010 | SEC-05: parse_unless uses strtoul, which saturates or wraps | S3 | fixed in 0053e78 (merged 50045e0), not re-run by L10 | referee | 2026-12-09 | — |
| BUG-011 | SEC-06: WFS_RULE_TEXT_LEN rejects long rule lines and the whole file | S2 | L5 part fixed in 0053e78 (merged 50045e0); the L8 boot glue part is open | referee | 2026-12-09 | — |
| BUG-012 | SEC-07: Status lines can be forged through bytes the cleaners let through | S2 | open, fix assigned | tree | 2026-12-09 | — |
| BUG-013 | SEC-08: The dashboard parsers raise on nan, inf or huge numbers | S2 | open, fix assigned | dashboard | 2026-12-09 | — |
| BUG-014 | SEC-09: A __proto__ name breaks the dashboard's plain objects | S3 | open, fix assigned | dashboard | 2026-12-09 | — |
| BUG-015 | SEC-10: On Windows a second process can bind the same loopback port | S3 | coproc part fixed in 73844b8 (merged 5905d34); dashboard part open | coproc | 2026-12-09 | — |
| BUG-016 | SEC-11: The coprocessor server has no connection cap and no request deadline | S3 | fixed in 73844b8 (merged 5905d34), not re-run by L10 | coproc | 2026-12-09 | — |
| BUG-017 | SEC-12: valid_command accepts a trailing newline | S3 | fixed in 2d420a0 (merged 5905d34), not re-run by L10 | coproc | 2026-12-09 | — |
| BUG-018 | SEC-13: The name table accepts the reserved name by-class and duplicate names | S3 | open, fix assigned | scene | 2026-12-09 | — |
| BUG-019 | SEC-14: The plant frame server has no client cap and can stall or die | S3 | open, fix assigned | plant | 2026-12-09 | — |
| BUG-020 | SEC-15: The plant accepts any loopback ArmCmd with no authentication or range check | S4 | open, fix assigned | plant | 2026-12-09 | — |
| BUG-021 | SEC-16: int overflow at absurd image widths | S4 | open, fix assigned | eyes | 2026-12-09 | — |
| BUG-022 | SEC-17: Coprocessor labels are untrusted | S4 | open, fix assigned | coproc | 2026-12-09 | — |
| BUG-023 | SEC-18: The dashboard keeps bidi and zero-width characters; offline mode raises; no CORP header | S4 | open, fix assigned | dashboard | 2026-12-09 | — |
| BUG-024 | main py-test is red: the frame client gets 0 frames after the render-process merge | S2 | fixed by a warm-up render (L32, 2026-12-10); close after a loaded py-test run is recorded | plant | 2026-12-09 | 3cbf988 (warm-up render; 871197f was not sufficient) |
| BUG-025 | The session crashed when VS Code closed, and every lane had to be resumed | S4 | fixed | build | 2026-12-09 | — |
| BUG-026 | The walkthrough move fails in physics: the planner refuses it | S1 | open; cause fixed in the scene (L7, ed72c76); gear to 1042 plans; needs a passing physics run | plan | 2026-12-09 | ed72c76 |
| BUG-027 | A lane killed every host-test on the machine and broke the merge gate on main | S2 | fixed | build | 2026-12-09 | the no-kill rule in BRIEF-COMMON.md |
| BUG-028 | The events code has no refused kind, so FS-111 is not met | S2 | open, routed to L6 | tree | 2026-12-09 | — |
| BUG-029 | `.class` serves the shape word, not the object's class | S2 | open, routed to L6 | tree | 2026-12-09 | — |
| BUG-030 | SEC-20: A drip of bytes in the hosted reply's header phase is not cut off at the deadline | S4 (proposed) | accepted residual, P0 | coproc | 2026-12-09 | — |
| BUG-031 | SEC-49: The dashboard bridge has no thread cap and no whole-request deadline | S4 (proposed) | accepted residual, P1 (loopback only) | dashboard | 2026-12-09 | — |
| BUG-032 | SEC-57: An out-of-bounds stack write in plane.c | S2 | open, fix assigned | eyes | 2026-12-09 | — |
| BUG-033 | SEC-61: A padding leak | S3 | open, fix assigned | eyes | 2026-12-09 | — |
| BUG-034 | SEC-62: framerec does not check the quaternion norm | S3 | open, fix assigned | eyes | 2026-12-09 | — |
| BUG-035 | A merge script died under load and left two broken test binaries; host-test then failed with Exec format error | S3 | fixed (delete the two .exe files and rerun; no code change) | build | 2026-12-09 | — |
| BUG-036 | SEC-86: the two CANNOT parsers disagree on the reason text | low | open, fix assigned | ask | 2026-12-09 | — |
| BUG-037 | SEC-87: a refused frame record leaves bad values in its output | low | open, fix assigned | eyes | 2026-12-09 | — |
| BUG-038 | SEC-88: NULL arguments crash the grammar | info | open, fix assigned | ask | 2026-12-09 | — |
| BUG-039 | SEC-89: the decoder's size can differ from the record header's | info | open, fix assigned (L8 glue) | eyes | 2026-12-09 | — |
| BUG-040 | SEC-90: no named record ceiling in framerec | info | open, fix assigned | eyes | 2026-12-09 | — |
| BUG-041 | SEC-91: a failure partway through a command list leaves earlier commands applied | info | open, fix assigned (L8 glue) | ask | 2026-12-09 | — |
| BUG-042 | SEC-92: extreme intrinsics and pose are accepted | info | open, optional fix | eyes | 2026-12-09 | — |
| BUG-043 | The packing gap ignores gripper finger width, so a packed part may not be pickable again | not rated | open; walkthrough uses another part; real fix is P1 | referee | 2026-12-09 | — |
| BUG-044 | The dry harness Object mirror was stale, and bench_world.h placed spheres at half height | not rated | closed | dry harness | 2026-12-09 | — |
| BUG-045 | The SDP has no devb-virtio, so the aarch64le image boots from RAM | not rated | worked around (RAM image) | build | 2026-12-10 | 5cb4d8d (workaround) |
| BUG-046 | QEMU guest start-up deadlocks; plant_probe is the workaround | not rated | open; workaround in use | tree, plant | 2026-12-10 | — |
| BUG-047 | Brake hold re-aims the wrist; joint 4 sags in QEMU | S2 | fix in OB1; confirm on main | armdrv | 2026-12-10 | OB1 (ai/opus-batch1) |
| BUG-048 | Control loop near 750 ticks/s in QEMU; watchdog counts ticks | S2 | open; config request; histogram landed | ctrl, safety | 2026-12-10 | — |
| BUG-049 | Property writes and some queue states return ENOSYS in the draft tree | S2 | open; IPC-REQUEST | tree | 2026-12-10 | — |
| BUG-050 | Process priorities in QEMU do not match prio.h | S3 | open | build | 2026-12-10 | — |
| BUG-051 | Dashboard bridge started without --camera | S3 | fixed (OB1) | host, tools | 2026-12-10 | OB1 (ai/opus-batch1) |
| BUG-052 | Stale SOURCES line hid undefined references in four contract tests | S2 | fixed | tests | 2026-12-10 | 0e13f55 |
| BUG-053 | Imagination and trace tests broke after IPC v2 | S3 | fixed | host tests, plant | 2026-12-10 | e9d6440 |
| BUG-054 | Lateness collector test restarted its stand-in too early | S3 | fixed | tests, ctrl | 2026-12-10 | 4d83ff8 |
| BUG-055 | gen_moves NameError; committed scenes stale after apple friction change | S3 | fixed | tests, scene | 2026-12-10 | e03167d |
| BUG-056 | Three review findings in the tree port (EINTR double reply, unlocked read, path split) | S2 | fixed | tree | 2026-12-10 | ee44d47, e2c7d6c |
| BUG-057 | hw_backend.c used nanosleep, stdio and snprintf on the real-time path | S2 | fixed | armdrv | 2026-12-10 | 5612943, 45aa820 |
| BUG-058 | Stdio calls on the safety monitor's runtime stop and re-arm paths | S2 | fixed in the port (waiver contract) | safety | 2026-12-09 | 6f6aaf4 |
| BUG-059 | Timing ring too small for a long run | S3 | fixed (counting histogram) | ctrl | 2026-12-09 | L36 histogram |
| BUG-060 | timing_summary.py off-by-one percentile ranks | S3 | fixed | timing | 2026-12-09 | 587ba8d |
| BUG-061 | c_rt_forbidden_calls passed without loop.c | S2 | fixed | tests | 2026-12-09 | 692cdbb |
| BUG-062 | py-test crashed in pytest capture teardown (WinError 6) | S4 | environment; rerun | tooling | 2026-12-10 | — |
| BUG-063 | Failing test passed the merge gate (make error line last) | S2 | fixed | build | 2026-12-09 | merge_hdr.sh |
| BUG-064 | pt pattern counted xfailed as a failure | S4 | fixed | tooling | 2026-12-09 | — |
| BUG-065 | test_wfs_tools shared /tmp folders across lanes | S3 | fix assigned to L21; re-check | tests | 2026-12-09 | — |
| BUG-066 | First QNX build of main and the draft failed | S1 | fixed; both arches build | build | 2026-12-09 | e9d6440 |
| BUG-067 | Gemini quota error (429) stopped live vision runs | S4 | worked around | coproc | 2026-12-09 | 74bc234 |
| BUG-068 | Push rejected: origin had a commit we did not have | S4 | fixed | git | 2026-12-09 | 466e46f |
| BUG-069 | Watchdog judged a restart live only on the old tick | S2 | fixed | ctrl, safety | 2026-12-09 | ca6966c |
| BUG-070 | NaN and inf inputs failed open in referee and safety gate | S1 | fixed | referee, safety | 2026-12-09 | 8137584, ac040a1 |
| BUG-071 | Straight-stage check slack refused gear.3 to order 1044 | S2 | fixed | plan, referee | 2026-12-09 | ab8a860 |
| BUG-072 | Walkthrough step 6 (apple to bin) blocked on main as well as the branch | S2 | fixed (scene and rulings) | scene, plan | 2026-12-09 | see BUG-026 |
| BUG-073 | ENOSPC beat lost after the tote was resized | S3 | open | scene, walkthrough | 2026-12-09 | — |
| BUG-074 | Hardware interface: 7 joints or the 5-joint kit | not rated | open; user decides | datasets, hardware | 2026-12-10 | — |
| BUG-075 | Security findings SEC-19 to SEC-30 (owners recorded, content in lane reports) | mixed | assigned | mixed | 2026-12-09 | — |
| BUG-076 | Security findings SEC-46 to SEC-85: status by group | mixed | by group | mixed | 2026-12-09 | see table |
| BUG-077 | First real mv on QEMU refused with EHOSTUNREACH | S1 | open; planner fixes in ab8a860 | plan, scene, tree | 2026-12-10 | — |

---

# 8. Near misses

Things that would have been S0 if not caught. Logged even when no code was wrong.

| Date | What nearly happened | What caught it | Change made |
| --- | --- | --- | --- |
| 2026-12-10 05:35 | A global `IPC_VERSION` bump to 2 would have broken the plant link: `bridges.py` hard-coded version 1 | Opus review of the judge-request change (commit cb697e0) | `bridges.py` `IPC_VERSION` set to 2; the version test re-pinned, and a version mutation now sends an older peer |
| 2026-12-10 06:07 | Lane L26's tests failed after the PARK change in lane L2 | The lane merged local main before its own merge | The lane merged local main; host 0 failed |
| 2026-12-09 21:14 | A re-recorded replay dropped frame 00 recall from 73.7 to 57.9 | Opus review of the re-record (efa613b) | Re-record parked, not merged; a note records that the eval frames predate the mesh change |

---

# 9. Recurring patterns

When three bugs share a cause, write the pattern here and add a check to `checklist.md`.

| Pattern | Bugs | Root habit | Prevention |
| --- | --- | --- | --- |
| Race on a fixed wait under load | BUG-024, BUG-053, BUG-054 | A sleep or a settle time stands in for a real signal | Wait for the signal the process prints; never loosen the assertion |
| Stale file lists hide link or contract failures | BUG-052, BUG-066, BUG-035 | A `SOURCES` line or a build list falls behind a merged change | Each new source file adds itself to every list that links it; `host-test` fails on a link error |

---

# 10. Known limitations (not bugs)

Behaviours that are by design or out of scope. Do not log these as bugs; do state them honestly in the README.

| Limitation | Why | Where stated |
| --- | --- | --- |
| Touching or stacked identical parts merge or swap identity | Geometry-only segmentation | README; `design-doc.md` |
| Transparent and shiny objects | Depth cameras see them badly; the simulation hides this | README |
| No force control: nothing is pressed, inserted or screwed | Scope | README |
| One arm, one camera | Scope | README |
| Timing is measured in an emulator | No hardware | README; video |
| Estimated mass can be wrong | A model's guess, with a margin | `why` output says "estimated" |
| A killed tree process loses queued moves | Held replies live in that process | `filesystem-spec.md` |
| No undo | The world has no undo | Manual page |

---

# 11. Examples of good and bad entries

**Bad**

> BUG-00X — mv broken. Fixed it.

No expected behaviour, no reproduction, no cause. Next week nobody knows what happened.

**Good**

> ## BUG-00X — `mv` into a tote returns success before the object is released
>
> Found 2026-12-12 14:10 by Sonnet · S0 · fixed · tree · commit `abc1234` · test `c_verify_before_ok`
>
> **Expected.** Reply only after verification (`filesystem-spec.md` FS-71).
> **Actual.** Prompt returned while the gripper was still closed; `ls` showed the gear in the tote.
> **Reproduce.** Reset plant; `mv /world/shelf/gear /world/orders/1042/`; watch. Always.
> **Attempts.** 1: thought verification timed out early; raised timeout; no change. 2: found the tree replied on "trajectory done", not on "verified".
> **Cause.** Two completion pulses shared one code; the handler treated both as final.
> **Fix.** `def5678`: distinct pulse codes; reply only on `PULSE_VERIFIED`.
> **Guard.** `c_verify_before_ok` now asserts the gripper is open and the object is seen before the reply.
> **Lesson.** One pulse code per meaning.

(This example is invented to show the format.)

---

# 11b. Three worked investigations

Invented walk-throughs of likely problems, to show the method. None has happened.

## Walk-through 1: "`mv` returns at once and nothing moves"

1. **Safe?** Yes; nothing moved.
2. **System's account.** `cat /world/.wfs/mode` prints `observe`.
3. **Expected?** In `observe` mode a rename is refused with "Read-only file system". Here it *succeeded*.
4. **Layer.** The audit log shows the request and "ok". The event log shows no referee line.
5. **First "no".** The tree replied without asking the referee.
6. **Hypothesis 1.** The mode check returns early with success instead of an error.
7. **Test.** `c_refuse_no_motion` covers motion, not the reply code. Add a case: in `observe`, rename returns `EROFS`.
8. **Change.** One line in the rename handler.
9. **Result.** The new case passes; nothing else changed.
10. **Severity.** S0 before the fix (success reported for something that did not happen).
11. **Lesson.** Every early return in the rename handler sets an error explicitly.

## Walk-through 2: "The loop is late whenever I run `ls -lR`"

1. **Evidence.** L1 lateness: median 19 µs, but spikes of 400 µs once a second, in step with the listing script.
2. **This must not happen.** The tree runs at priority 15; the loop at 50.
3. **Hypotheses.** (a) The tree, serving a client, inherits a high priority. (b) The loop and the tree share a lock. (c) The driver is serving the tree.
4. **Check (a).** What priority is the shell running the script? If someone started it from a high-priority shell, inheritance raises the tree above the loop. `pidin` shows the script at priority 10. Not (a).
5. **Check (c).** Does any read handler send to `/dev/arm0`? Search: `.state` for the gripper reads the driver directly. **Found.** The driver, at 55, serves the tree's request and delays the loop's.
6. **Change.** The tree reads gripper state from the scene block, never from the driver.
7. **Result.** Spikes gone over ten minutes.
8. **Guard.** A contract test: no connection from `wfs-tree` to the arm device (`c_single_door`).
9. **Lesson.** "Reads never touch anything at or above the loop's priority."

## Walk-through 3: "The gear is listed twice after a move"

1. **Evidence.** `ls /world/orders/1042` shows `gear`; `ls /world/shelf` also shows `gear`.
2. **Scene block.** Two tracks: ID 3 at the shelf (state `occluded`), ID 9 in the tote (state `visible`).
3. **Reading.** While carried, the object was hidden; on release it was seen far from its last position, outside the tracking gate, so a new track was made and the old one kept as occluded.
4. **Expected.** The "held" state: the object's identity travels with the gripper (`flow.md`).
5. **Hypothesis.** `wfs-scene` is not told which object is held.
6. **Change.** On grasp, the controller reports the held ID; `wfs-scene` pins that track to the gripper pose and, on release, associates the nearest new cluster to it.
7. **Result.** One gear. Inode unchanged before and after (`moves.csv` columns).
8. **Lesson.** Identity is not only a vision problem; the system knows what it is holding.

---

# 11c. Symptom index

Look up what you see; jump to the likely item.

| You see | Look at |
| --- | --- |
| `mv: cannot move … Not a directory` or `Is a directory` | ANT-02 |
| `mv` copies, or says "cross-device" | ANT-01 |
| The prompt never returns | ANT-06, ANT-07; is the emergency stop set? |
| The prompt returns too early | Section 11's example; `c_verify_before_ok` |
| `ls` is slow or hangs | ANT-03, ANT-05 |
| Sizes are 0 or change every listing | ANT-04 |
| A name changes while nothing moves | ANT-24 |
| Two objects with one name's history | ANT-23 |
| An object in two places | Walk-through 3 |
| The arm shakes | ANT-13 |
| The arm jumps at the start | ANT-14 |
| Safety trips with no cause | ANT-17 |
| "Stale file handle" on everything | Perception stopped; is `wfs-eyes` alive? Is the camera port right? |
| All objects named `object-<n>` | Coprocessor unreachable; `env.template.md` section 11 |
| "No such file or directory" for `/world` | `wfs-tree` is not running or failed to attach |
| Works once, fails after a restart | ANT-27 |
| Different results on each run of a test | The plant is in real-time mode; use lock-step |
| Link errors naming a function | ANT-31 |
| Scripts fail with `\r` errors | ANT-35 |

---

# 11d. Things to record about QNX surprises

A surprise about QNX is valuable even when it is not our bug: it may answer an unknown in `handover.md`, and it may belong in the codelab.

| Record | Example |
| --- | --- |
| The exact call and arguments | The attach call with its flags |
| What the documentation says | Quote the page title, not the text |
| What happened | The return value and `errno` |
| The smallest program that shows it | In `scratch/` |
| What we do instead | The working form |
| Which unknown it answers | U-number |

Tag such entries S4 with area `build` or the process name, and add "QNX-NOTE" to the title so they can be found for the write-up.

---

# 11e. Minimal reproduction skeletons

When a problem might be QNX behaviour and not ours, cut it down to one file in `scratch/`.

```c
/* scratch/repro_rename.c — does our rename handler get called, and with what?
 * Build: qcc -Vgcc_ntox86_64 -o repro_rename repro_rename.c   (VERIFY target name)
 * Run:   ./repro_rename &   then:  mv /repro/a /repro/b
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/resmgr.h>

/* VERIFY IN QNX 8.0: exact handler signature and the layout of the extra data */
static int on_rename(resmgr_context_t *ctp, io_rename_t *msg,
                     RESMGR_HANDLE_T *h, io_rename_extra_t *extra)
{
    fprintf(stderr, "rename: from '%s' to '%s'\n", extra->path, msg->connect.path);
    return ENOSYS;          /* refuse; we only want to see the message */
}

int main(void)
{
    /* attach "/repro" as a directory; register on_rename in the connect
     * function table; run the dispatch loop. Fill in from the SDP's
     * resource-manager example, not from memory. */
    return 0;
}
```

```sh
# scratch/repro_timer.sh — is the timer's resolution good enough? (U-04)
# Runs the tick-lateness test at three periods and prints one line each.
for us in 1000 2000 5000; do
  ./tick_test --period-us $us --seconds 30 | tail -1
done
```

Rules for reproductions: one file; no project headers; prints what it sees; answers one question. Paste its output into the bug entry. Delete nothing from `scratch/` until the week is over (it is ignored by Git).

---

# 11f. Daily bug review

Five minutes at the end of each day, by the main agent with the user.

| Question | Action |
| --- | --- |
| Any S0 open? | It is tomorrow's first task; nothing else starts |
| Any S1 open? | Before any new feature |
| Any entry with two failed attempts not yet escalated? | Escalate now |
| Any "fixed" entry with no guard test? | Reopen |
| Any three entries that look alike? | Section 9 |
| Any entry worth a line in the README's limitations? | Section 10 |

---

# 12. For the submission

On 2026-12-14, pick two real entries for the "challenges" paragraph in `submission.md`. Choose ones that:

- were hard and are fixed;
- say something about QNX or about the physical-world problem;
- can be explained in two sentences.

Do not invent a challenge. If the build went smoothly, say what was learned instead.

---

# 13. Instructions for AI agents

- When a test fails and you do not fix it within the task, add an entry before you end the session.
- Before attempting a fix, read the entry's "Attempts" table. Do not repeat a failed hypothesis.
- State your hypothesis in the entry **before** you change code.
- After two failed attempts on the same entry, stop and hand it to Opus with the material in 3.2. Do not make a third attempt yourself.
- Never mark an entry "fixed" without a passing test named in "Guard".
- Never weaken or delete a test to close an entry.
- If you see unsafe behaviour (S0), set the emergency stop if you can, tell the user at once, and do nothing else until told.
- Section 4 is prediction. Do not cite an ANT item as if it had happened.
- Logging and status updates are Haiku work.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `testing.md` | Test IDs and how to run them |
| `checklist.md` | Section N (lessons) and O2 (red flags) |
| `diff.md` | What changed recently, when hunting a regression |
| `git-recovery.md` | Reverting a bad change |
| `handover.md` | Open unknowns that may explain a surprise |
| `filesystem-spec.md` | What "expected" means for file operations |
| `performance.md` | Reading timing problems |
| `CLAUDE.md` | The escalation rule |
