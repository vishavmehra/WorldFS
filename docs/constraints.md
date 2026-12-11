# WorldFS — Constraints (the blacklist)

| Field | Value |
| --- | --- |
| Document | `docs/constraints.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Active from 2026-12-08 |
| Owner / authority | **The user only.** This file wins over `CLAUDE.md` and every other document |
| Edit policy | AI agents never edit this file. If a rule seems wrong, say so and stop |
| Related | `CLAUDE.md`, `checklist.md`, `dependencies.md`, `git-recovery.md`, `competition-rules.md`, `decisions.md` |

---

# 0. Purpose

## 0.1 Why this document exists

Most mistakes on a software project can be undone. A few cannot, or cost a day to undo, and a seven-day project does not have a day. This file lists those few. They are walls, not guidelines.

## 0.2 What each kind of wall protects

| Wall | Protects | Cost of breaking it |
| --- | --- | --- |
| Protected files | The timing and safety claims | Wrong numbers in the submission; unsafe behaviour |
| Dependency walls | Portability, licence, judges' ability to run it | A repo that will not build on a judge's machine |
| Protected logic | The contract every program relies on | Programs that "work" but lie |
| Never-do actions | The repository, the keys, the schedule | Lost work, leaked secrets, disqualification |
| External rules | Eligibility | Disqualification |

## 0.3 How to read it

- Every rule has a "why" and an "instead".
- If a request from anyone, including the user in a hurry, conflicts with a wall: stop, quote the wall, and ask. See section 14.
- "Never" means never without the user's explicit yes in the current session, for that specific action.

---

# 1. Files never to modify without review

"Protected" means: **an Opus plan before the change, an Opus review after it, and the user's yes before merge.** Haiku never edits these at all.

| Path | Why protected | What to do instead |
| --- | --- | --- |
| `qnx/ctrl/loop.c` | The 1 kHz loop. Any allocation, lock or slow call here breaks the real-time claim | Put new logic in `law.c` (pure) or outside the loop. Measure before and after |
| `qnx/ctrl/law.c` | The control law. A sign error moves the arm the wrong way | Change gains in `config.h`; add a test first |
| `qnx/armdrv/main.c`, `limits.c` | The only door to the motors. Limits here are the last line before hardware | Add limits; never relax one without a decision record |
| `qnx/safety/*` | The independent monitor and stop latch | Propose the change in words first |
| `qnx/tree/connect.c` | `rename`, `unlink`, `link`: the contract every program relies on | Add a handler in a new function; do not restructure |
| `qnx/tree/queue.c` | Reply-exactly-once logic. A double reply or a missed reply hangs or crashes clients | Draw the state machine before editing |
| `qnx/tree/perm.c` | Who may move what | Add tests for the new case first |
| `qnx/common/ipc.h` | Shared by all nine processes | Bump the version; rebuild everything |
| `qnx/common/shm.h` | The shared scene layout | Bump the version; rebuild everything |
| `qnx/common/prio.h` | Priority order is a design decision | Decision record first |
| `qnx/common/config.h` | Every tunable number | Change only on request; log in `config-thresholds.md` |
| `qnx/security/worldfs.secpol` | A wrong line is a silent hole | Opus review, always |
| `qnx/eyes/sanitize.c` | Untrusted model output becomes file names here | Add hostile test cases first |
| `tests/contracts/*` | They guard the walls in this file | Never delete, skip or loosen. Add, do not edit |
| `docs/constraints.md` | This file | The user edits it |
| `docs/competition-rules.md` | Mirrors official rules | Change only after re-reading the official page |
| `LICENSE` | Legal | Never |
| `.gitignore` entries for keys and weights | Prevent leaks and bloat | Add, never remove |

## 1.1 Files AI must never create

| File | Why |
| --- | --- |
| `.env` with real values | Keys do not belong in a model's output or in git |
| Any file containing a key, token or password | Same |
| Binary weights, images over 1 MB, or archives in git | Bloat; licence questions |
| A second copy of a doc under a new name | Two sources of truth |
| `README` claims not backed by a test or measurement | Honesty rule |

---

# 2. Dependency walls

| Rule | Why | Instead |
| --- | --- | --- |
| **Zero third-party libraries in `qnx/` for P0.** Only the C library and QNX's own libraries | Judges must build it from the SDP alone; every port is a risk | Write the 100 lines yourself, or leave the feature for P1 |
| No C++ in `qnx/` | One language, one toolchain behaviour, simpler review | C11 |
| No robotics framework (no ROS, no motion-planning library) | "No robotics framework" is a claim in the film; ports to QNX are a project in themselves | The planner in `qnx/plan/` |
| No Linux-only calls in `qnx/` | They do not exist on QNX | QNX equivalents, marked `VERIFY` until checked |
| No package added to `host/` without a row in `dependencies.md` and the user's yes | Hallucinated packages; licence drift | Ask first |
| No AGPL or research-only-licensed code or models as a dependency | The repo is MIT and public (D-126) | Apache-2.0, BSD or MIT |
| No paid service as a requirement | Free tools only; judges must run it | Replay mode |
| No framework or build step for the dashboard | One HTML file a judge can open | Plain HTML, CSS, JavaScript |
| No database on QNX or in the `/world` tree | Files are the point; the /world files stay the only source of truth | Text files. One exception: the one-way cloud mirror (D-130), under its conditions |
| No network call from `wfs-ctrl`, `wfs-safety`, `wfs-armdrv` except the driver's plant link | Real-time and safety paths must not depend on a network stack's timing | Keep networking in `wfs-eyes` and the driver back end |

---

# 3. Protected logic (core invariants)

These are properties, not files. A change anywhere that breaks one is forbidden.

| # | Invariant | Why | Guarded by |
| --- | --- | --- | --- |
| I-1 | A `mv` returns success only after the camera confirms the object at the destination | The tree never lies | Contract test `c_verify_before_ok` |
| I-2 | A refused request causes zero joint motion | Refuse early | Contract test `c_refuse_no_motion` |
| I-3 | `cp` into `/world` and creation of new objects are always refused | Matter cannot be copied or created | Contract test `c_no_create` |
| I-4 | Nothing commands the arm except through `/dev/arm0` | One door | Security policy; contract test `c_single_door` |
| I-5 | `wfs-armdrv` rejects any out-of-limit command, whoever sent it | Layers do not trust each other | Contract test `c_driver_limits` |
| I-6 | `wfs-ctrl`, `wfs-safety`, `wfs-armdrv` do not allocate, lock or do blocking I/O after start-up | Real-time | Contract test `c_rt_forbidden_calls` (grep) |
| I-7 | `wfs-safety` has the highest priority of any WorldFS process and depends on none below it | It must always run | Review; `prio.h` |
| I-8 | The emergency stop latches; re-arm needs the operator group | A stop must stay stopped | Contract test `c_estop_latch` |
| I-9 | Only `wfs-scene` writes the shared scene block | One writer, no locks | Mapped read-only elsewhere |
| I-10 | Every client request is replied to exactly once | No hung or crashed clients | Review checklist; contract test `c_reply_once` |
| I-11 | Model output never reaches a path, a shell or a number used for motion without sanitising and bounds | Untrusted input | Contract test `c_sanitize` |
| I-12 | Position, size and every physical check come from measured geometry, never from a model's answer | Models advise, geometry decides | Review |
| I-13 | Permissions are checked with the caller's real credentials from the message | No privilege confusion | Contract test `c_perm_creds` |
| I-14 | Stale data (older than the staleness limit) refuses writes | Do not act on old information | Contract test `c_stale_refuses` |
| I-15 | errno values match `filesystem-spec.md` | Scripts depend on them | Contract test `c_errno_map` |
| I-16 | The product runs with no model reachable | Judges; robustness | `make start` in replay mode |

## 3.1 Fixed processing order of a move

This order must not change. Why: each step relies on the one before, and reordering reopens a hole a previous step closed.

```
1. Resolve paths
2. Check file permissions (caller's credentials)
3. Referee: mode -> existence -> freshness -> availability -> rules
4. Referee: payload -> graspable -> clear to lift
5. Referee: capacity -> load -> fit -> stability (chooses the placement)
6. Planner: reach -> path (produces the trajectory)
7. Queue for the arm
8. Execute under the safety monitor
9. Verify by camera
10. Reply to the caller; write the audit log
```

## 3.2 Determinism

| Rule | Why |
| --- | --- |
| Path search uses a seed derived from the request, not the clock | The same request gives the same path; tests repeat |
| Scene generation uses a fixed seed | Results compare over time |
| Lock-step mode advances the plant only on command packets | Tests do not depend on laptop load |
| No test depends on wall-clock time except the timing tests | Flaky tests waste sessions |

---

# 4. Never-do table

| Never | Why | Instead |
| --- | --- | --- |
| Invent a QNX API | It will not link, or worse, it will and do something else | Check SDP headers or the 8.0 docs; mark `VERIFY` |
| Copy a Linux idiom into `qnx/` (`epoll`, `inotify`, `timerfd`, `signalfd`, `/proc/self/...`) | Not QNX | Pulses, `io_notify`, timers with pulse delivery |
| Add telemetry, analytics or any outbound call not in `technical-doc.md` | Privacy; surprise; rules | Ask |
| Print, log or commit a key | Leak | `.env`, never in git; see `env.template.md` |
| `git push --force`, `git reset --hard` on shared branches, history rewrite | Lost work | `git revert`; see `git-recovery.md` |
| Commit directly to `main` | No review | `ai/<task>` branch, then `--no-ff` merge |
| Refactor across more than one module in one change | Unreviewable; breaks attribution | One module per change |
| Delete, skip, comment out or loosen a test | Hides the bug | Fix the code, or tell the user the test is wrong and why |
| Widen a tolerance or threshold to make something pass | Same | Find the cause |
| Mark a feature ✅ without running its acceptance test | The honesty rule | Run it; paste the output |
| Publish anything (push to a public remote, upload a video, submit on Devpost) | Irreversible and public | Prepare it; the user publishes |
| Change the project's licence or add licence headers of another licence | Legal | Ask |
| Add a feature not in `features.md` | Scope creep is the top schedule risk | Suggest it in the roadmap's "later" list |
| Put a brand name, logo or model name into anything destined for the video | Hackathon rule | Generic words |
| State a timing number that was not measured | Honesty | "target", or measure it |
| Say "guaranteed", "certified", "proven", "first ever" | None is true | "measured in QEMU", "we found no prior system" |
| Edit this file | The user owns it | Say what you would change |
| Spawn an Opus sub-agent | Budget | Opus is main agent only |
| Let a model approve its own diff | No independent check | A different model or a fresh session |
| Continue after two failed attempts at the same error | Token burn | Escalate with a note |
| Run a destructive command in the project folder (`rm -rf`, mass rename) without showing it first | Irreversible | Show the command; wait for yes |
| Download something large without stating its size | Disk, time | Say the size first |
| Use a memory tool as the source of truth | Stale facts | `handover.md` |

---

# 5. External hard rules (summary)

Full digest: `competition-rules.md`. The official pages win.

| Rule | What it means for us |
| --- | --- |
| Must run on or target QNX 8.0 | Real SDP 8.0 build; shown running in QEMU |
| Deadline 2026-12-15 14:00 Eastern | Submit by 2026-12-15 21:00 IST |
| Public repo with a visible open-source licence | MIT `LICENSE` at the root |
| README states QNX version, target and toolchain | In the first screen of the README |
| Video under three minutes, public, shows it running on the intended device | 2:50; QEMU on screen |
| No third-party trademarks or unlicensed music in the video | Unbranded scene; no music or licensed music |
| Project must match the video and description | Tag the submitted commit; nothing shown that is not in it |
| Third-party code and assets used within their licences | Licence ledger in `assets.md` |
| Existing projects need significant updates in the period | Not applicable: new project; first commit inside the period |
| One category | Robotics & Medical |

---

# 6. Realistic violation examples

What a tempting wrong action looks like, and the right response.

| # | Request or situation | Wrong action | Right response |
| --- | --- | --- | --- |
| 1 | "The loop is late sometimes, fix it" | Add a busy-wait and a bigger buffer with `malloc` in `loop.c` | Measure first; check virtualisation; propose a change outside the loop; Opus review |
| 2 | "Make `tail -f` work" | Use `inotify` because it is what Linux does | Use deferred replies and `io_notify`; mark `VERIFY` |
| 3 | A test fails after a change to the tracker | Raise the gate distance until it passes | Find why identities swapped; fix or report |
| 4 | "Add ROS so we can use its planner" | Start porting | Quote the dependency wall; ask |
| 5 | The detector needs a package | `pip install` it and carry on | Add a row to `dependencies.md`; ask |
| 6 | "Just push it so I can see it online" | `git push` to a public remote | Prepare the commit; say "ready for you to push" |
| 7 | A key is needed to test hosted mode | Paste the key into a script | Read it from the environment; never echo it |
| 8 | `mv` is flaky on camera day | Splice two takes into one command in the edit | Re-record; or fix; never invent output |
| 9 | "Say the loop is guaranteed under 200 microseconds" | Write it | "Measured worst case X microseconds over N minutes in QEMU" |
| 10 | The referee is slow | Skip the stability check "for now" | Profile; keep the check; report |
| 11 | Two modules need a shared helper | Edit five files across three processes in one diff | Put the helper in `common/`; one change per process |
| 12 | Haiku is asked to tidy `config.h` | Reorders and "fixes" a number | Stop: Haiku does not touch `config.h` |
| 13 | A scanned object has a small logo | "Nobody will notice" | Replace the object |
| 14 | Sonnet fails the same link error three times | Try a fourth variation | Escalation note after the second |
| 15 | The user says "skip the review, we're late" | Merge a change to `safety/` unreviewed | Say what the wall is and why; do the fastest possible Opus review; let the user decide knowingly |

---

# 7. Severity of breaches and what to do at once

| Severity | Examples | Immediate action |
| --- | --- | --- |
| S1 — stop everything | A key committed; a public push of something not ready; a protected safety file changed unreviewed and merged; history rewritten | Tell the user now. For a key: revoke first, then clean. Follow `git-recovery.md`. Log in `bugs.md` |
| S2 — fix before any other work | A test loosened; an invented QNX call merged; a dependency added silently; an invariant broken | Revert the change. Log in `bugs.md` with tag and cause. Add a guard |
| S3 — fix this session | A number outside `config.h`; a missing `VERIFY`; a doc not updated | Fix; note in `diff.md` |

After any S1 or S2, add a row to the failure-pattern table in `models.md` if a model caused it.

---

# 8. How constraints change

1. Only the user changes this file.
2. An agent that believes a wall is wrong writes: the wall, the situation, what it costs, what it proposes. Then stops.
3. If the user agrees, the user edits this file and adds a decision record.
4. A wall is never bypassed "just this once" silently. A deliberate one-off is still written down in `decisions.md`.

---

# 9. Folder permission matrix for agents

| Folder | Read | Create files | Edit | Delete | Notes |
| --- | --- | --- | --- | --- | --- |
| `docs/` (except below) | All | Opus, Haiku | Haiku (logs), Opus (content) | Never | |
| `docs/constraints.md` | All | — | **Never** | Never | The user only |
| `docs/competition-rules.md` | All | — | After re-reading the official page | Never | |
| `qnx/common/` | All | Sonnet with plan | Sonnet with Opus review | Never | Protected headers |
| `qnx/ctrl/`, `qnx/safety/`, `qnx/armdrv/` | All | Sonnet with Opus plan | Sonnet with Opus review and the user's yes | Never | Haiku: read only |
| `qnx/tree/` | All | Sonnet | Sonnet; Opus review for protected files | Never | |
| `qnx/referee/`, `qnx/plan/`, `qnx/scene/`, `qnx/eyes/` | All | Sonnet | Sonnet; Opus reviews algorithms | Never | |
| `qnx/security/` | All | Sonnet with Opus plan | Opus review | Never | |
| `qnx/tools/`, `qnx/image/` | All | Sonnet, Haiku | Sonnet, Haiku | Ask | |
| `host/` | All | Sonnet | Sonnet | Ask | |
| `data/` | All | Sonnet | Sonnet | Ask | |
| `tests/unit/` | All | Sonnet | Sonnet | Ask | |
| `tests/contracts/` | All | Sonnet with Opus plan | **Add only** | Never | |
| `results/` | All | Scripts | Scripts | Ask | Never hand-edit a result |
| Repository root | All | Ask | Ask | Never | |
| Anything outside the project folder | No | No | No | No | |

"Delete: Never" means move to an `_attic/` folder and tell the user, if removal is truly needed.

---

# 10. Protected regions inside files

Where only part of a file is delicate, it is fenced:

```c
/* === PROTECTED BEGIN: rt-loop ===
 * No allocation, no locks, no blocking I/O, no logging in this region.
 * Changes need an Opus review and the user's yes. See docs/constraints.md 1.
 */
for (;;) {
    ...
}
/* === PROTECTED END: rt-loop === */
```

Rules:

- Do not move, rename or remove a fence.
- Do not add code inside a fence without the review.
- The pre-commit hook lists any diff hunk that touches a fenced region.

Fence names in use: `rt-loop`, `driver-limits`, `safety-latch`, `reply-once`, `perm-check`, `sanitize`.

---

# 11. Automatic guards

## 11.1 Pre-commit hook

Installed at `.git/hooks/pre-commit`. It warns; the user decides.

```sh
#!/bin/sh
# WorldFS pre-commit guard. See docs/constraints.md.
fail=0
staged=$(git diff --cached --name-only)

# 1. Protected files
for f in qnx/ctrl/loop.c qnx/ctrl/law.c qnx/armdrv/main.c qnx/armdrv/limits.c \
         qnx/tree/connect.c qnx/tree/queue.c qnx/tree/perm.c \
         qnx/common/ipc.h qnx/common/shm.h qnx/common/prio.h qnx/common/config.h \
         qnx/security/worldfs.secpol qnx/eyes/sanitize.c docs/constraints.md; do
  echo "$staged" | grep -qx "$f" && { echo "PROTECTED: $f changed"; fail=1; }
done
echo "$staged" | grep -q '^qnx/safety/'      && { echo "PROTECTED: qnx/safety changed"; fail=1; }
echo "$staged" | grep -q '^tests/contracts/' && echo "NOTE: contract tests changed (add only)"

# 2. Forbidden calls in real-time code
for f in qnx/ctrl/loop.c qnx/safety/monitor.c qnx/armdrv/limits.c; do
  [ -f "$f" ] && grep -nE '\b(malloc|calloc|realloc|free|printf|fprintf|pthread_mutex_lock|fopen)\b' "$f" \
    && { echo "RT-FORBIDDEN call in $f"; fail=1; }
done

# 3. Linux-only calls in qnx/
git diff --cached -U0 -- qnx/ | grep -nE '^\+.*\b(epoll_|inotify_|timerfd_|signalfd|eventfd|io_uring)' \
  && { echo "LINUX-ONLY call added under qnx/"; fail=1; }

# 4. Secrets
git diff --cached -U0 | grep -nE '^\+.*(nvapi-|AIza[0-9A-Za-z_-]{20,}|sk-[A-Za-z0-9]{20,}|API_KEY *= *[^$ ]{12,})' \
  && { echo "POSSIBLE SECRET in diff"; fail=1; }

# 5. Large files
for f in $staged; do
  [ -f "$f" ] && [ "$(wc -c < "$f")" -gt 1048576 ] && { echo "LARGE FILE: $f"; fail=1; }
done

[ $fail -eq 1 ] && { echo; echo "Guard tripped. If intended and reviewed: git commit --no-verify"; exit 1; }
exit 0
```

**Why warn rather than block silently:** the user sometimes intends the change. The hook makes sure it is never accidental. `--no-verify` is for the user, not for agents.

## 11.2 Contract tests

Listed in section 3 and in `testing.md`. They run in `make test-host` and `make test`. A failing contract test blocks a merge with no exceptions.

## 11.3 Build flags

`-Wall -Wextra -Werror` on everything under `qnx/`. Why: an ignored warning in pointer-heavy C is usually a real bug.

---

# 12. Why each wall exists (short stories)

| Wall | The story it prevents |
| --- | --- |
| No allocation in the loop | The loop runs fine for nine minutes, then the allocator takes a slow path, a tick overruns, and the one number the film quotes is wrong |
| One door to the arm | A debugging shortcut writes joint commands straight from the planner; the limits in the driver are skipped; the arm slams a joint stop in the video |
| Reply exactly once | A cancelled `mv` gets no reply; the shell hangs forever; on camera |
| Verify before success | The gripper drops the gear; `mv` says 0; the script packs an empty tote and reports the order complete |
| No invented APIs | A plausible-sounding function compiles against a wrong prototype, returns garbage, and costs an evening |
| No silent dependency | The repo builds on the developer's laptop and nowhere else; a judge gives up at step two |
| No test loosening | The tracker swaps two gears; the tolerance is widened; on camera the wrong gear moves |
| No publishing by agents | A half-working commit with a debug key goes public |
| No trademarks | The entry is disqualified over a cereal box |
| Honest numbers | A judge reruns the timing test and gets five times the quoted figure |

---

# 13. Review schedule

| When | Review |
| --- | --- |
| Start of each session | Read this file |
| Before any merge touching a protected file | Sections 1, 3, 10 |
| 2026-12-12 (after `mv` works) | The user re-reads sections 3 and 4; are the invariants all tested? |
| 2026-12-14 (before recording) | Section 5 against the official rules page |
| 2026-12-15 (before submitting) | Full read |

---

# 14. What to do if a request conflicts with a wall

Use this exact shape. Do not argue at length; do not comply silently.

```
CONFLICT WITH CONSTRAINTS
Request:   <what was asked>
Wall:      <section and rule, quoted>
Why it exists: <one sentence>
Options:
  A. <a way to meet the goal without crossing the wall>
  B. <cross it knowingly: what it risks, what must be reviewed after>
Recommend: <A or B, one sentence>
Waiting for your decision.
```

Example:

```
CONFLICT WITH CONSTRAINTS
Request:   "Skip the camera check after mv so the walkthrough runs faster."
Wall:      Section 3, I-1: a mv returns success only after the camera confirms it.
Why it exists: without it the tree can claim an object is somewhere it is not.
Options:
  A. Keep the check; shorten it by verifying on the first fresh frame instead of waiting 3.
  B. Remove the check: saves about 0.4 s per move, but a dropped part would report success.
Recommend: A.
Waiting for your decision.
```

---

# 15. Honesty constraints for public text

These apply to the README, the Devpost text, the video narration, on-screen text and any social post.

| Say | Never say | Why |
| --- | --- | --- |
| "a simulated seven-joint arm" | "a robot" with no qualifier | The arm is simulated |
| "measured in QEMU: worst lateness X microseconds over N minutes" | "guaranteed", "hard real-time proven", "never late" | A laptop emulator proves nothing about hardware |
| "five independent safety layers; not certified" | "safe", "safety-certified", "compliant" | Nothing is certified |
| "we found no prior system that does this" | "first ever", "world's first", "unprecedented" | The search was brief |
| "large vision models run off-target as a coprocessor" | "AI runs on QNX" with no qualifier | Only geometry runs on target in P0 |
| "rigid, separate objects on a tidy bench" | "any object", "any room" | Known limits |
| "integration is commonly quoted at several times the robot's price" with the source | An invented market size or saving | No unsupported numbers |
| "targets" for unmeasured figures | The target figure stated as a result | Honesty |
| "built by one developer with AI coding models" | Anything that hides or exaggerates the AI's part | The write-up asks how it was built |
| "a seven-joint arm", "a vision-language model", "a physics simulator" in the video | Any maker's or product's name in the video | Trademark rule |

A reviewer checks every public sentence against this table before submission.

---

# 16. Before you touch a protected file

Tick every line, in order. If one cannot be ticked, stop.

- [ ] I have read section 1 and know why this file is protected.
- [ ] An Opus plan exists for this change and the user has seen it.
- [ ] I am Sonnet (or the user). I am not Haiku.
- [ ] A checkpoint commit exists.
- [ ] I know which contract test guards this file and I have run it before changing anything.
- [ ] My change adds no allocation, lock, blocking call or logging inside a fenced region.
- [ ] If I changed a shared header, I bumped its version and will rebuild all nine processes.
- [ ] I will not merge. I will ask for the Opus review and the user's yes.

---

# 17. Worked example: a constraint that held

A realistic account of how these rules are meant to play out.

**Situation.** Day five. `mv` works but takes eleven seconds. A Sonnet session is asked to make it faster. It profiles and finds that 0.4 s is spent waiting for three fresh frames before verification.

**The tempting change.** Reply to the caller as soon as the arm reports done, and verify "in the background".

**The wall.** Invariant I-1: success only after the camera confirms.

**What the agent did.** It stopped and wrote:

```
CONFLICT WITH CONSTRAINTS
Request:   Make mv faster.
Wall:      Section 3, I-1.
Why it exists: without it a dropped part reports success.
Options:
  A. Verify on the first fresh frame after release instead of the third: saves about 0.27 s, keeps I-1.
  B. Reply before verifying: saves 0.4 s, breaks I-1.
  C. Raise transit speed 15% within joint limits: saves about 1 s, needs Opus review of traj.c.
Recommend: A and C.
Waiting for your decision.
```

**Outcome.** The user chose A and C. Opus reviewed C. The move took 9.6 s. The invariant held, and scene 3's narration ("returns only when the camera confirms it") stayed true.

**The lesson.** The wall did not stop the improvement. It stopped the one version of the improvement that would have made the film's central sentence a lie.

---

# 17b. Quick index: "may I…?"

| May I… | Answer | Section |
| --- | --- | --- |
| …add a small helper library to `qnx/`? | No. Write it, or ask | 2 |
| …use `printf` to debug the loop? | No. Use the timing ring buffer and read it from outside | 1, 3 |
| …change a gain to stop an oscillation? | Only on request, in `config.h`, logged | 1 |
| …rename a function across three processes? | One process per change | 4 |
| …fix a typo in this file? | No. Tell the user | 8 |
| …skip a contract test that is flaky? | No. Report it as a bug | 4 |
| …push the branch so the user can see it? | No. The user pushes | 4 |
| …install a Python package the detector needs? | After a row in `dependencies.md` and a yes | 2 |
| …use the plant's true object positions in the product? | Only behind the `--truth` test flag | 3 (I-12) |
| …let the dashboard send a stop command? | No. It is read-only | 2 |
| …write a number in the README that I expect to be true? | No. Measure it or call it a target | 15 |

---

# 18. Instructions for AI agents (summary)

- Read this file at the start of every session.
- Never edit it.
- Before touching a file, check section 1 and section 9.
- Before adding anything, check section 2.
- Before claiming anything, check section 4.
- When in doubt, stop and use the template in section 14.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `CLAUDE.md` | Working rules and routing |
| `checklist.md` | What a reviewer verifies against these walls |
| `testing.md` | The contract tests that guard the invariants |
| `dependencies.md` | What may be installed |
| `git-recovery.md` | What to do after a git mistake |
| `env.template.md` | What to do if a key leaks |
| `competition-rules.md` | The external rules in full |
| `decisions.md` | Where deliberate exceptions are recorded |
