# WorldFS — AI Models: Routing, Budget and Attribution

| Field | Value |
| --- | --- |
| Document | `docs/models.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Active from 2026-12-08. The attribution log has one row per merged change and per lane in progress, up to 2026-12-09 |
| Owner / authority | The user sets the routing. Agents follow it |
| Edit policy | Sections 1 to 4 and 7 to 9: ask before changing. Sections 5 and 6: append rows |
| Related | `CLAUDE.md` section 5.1, `roadmap.md`, `checklist.md`, `bugs.md`, `prompts.md` |

This file is about the AI models that **build** WorldFS. The vision models that WorldFS **uses** at run time are in `datasets.md`.

---

# 0. Purpose

## 0.1 Why this document exists

The user has a limited token budget and wants the most out of it. Three models are available, at very different costs and strengths. Without written routing:

- **The expensive model does cheap work.** Opus renames variables and updates logs, and the budget is gone by day three.
- **The cheap model does delicate work.** Haiku edits the control loop, the timing claim quietly breaks, and nobody knows who touched it.
- **A model reviews its own code.** It approves the same mistake it made.
- **Nobody can say what was AI-built.** The Devpost write-up asks how it was built, and honesty matters.

## 0.2 The three goals

| Goal | How this file serves it |
| --- | --- |
| Budget | Routing rules that send each kind of work to the cheapest model that can do it well |
| Debugging | An attribution log, so a misbehaving subsystem can be traced to who wrote it |
| Honesty | A record that supports a truthful "How we built it" |

---

# 1. Models available

| Model | Role on this project | Strengths | Failure modes seen in practice | Relative cost |
| --- | --- | --- | --- | --- |
| **Opus** | Planner and reviewer. Main agent only | Hard reasoning; system design; spotting subtle concurrency, timing and maths errors; judging trade-offs | Over-engineers when asked to implement; expensive context | Highest |
| **Sonnet** | Implementer | Writes correct code from a clear plan; good at tests; fast | Invents plausible QNX calls; drifts from the plan on long tasks; optimistic "done" | Medium |
| **Haiku** | Small tasks | Fast and cheap; fine for mechanical edits, summaries, running commands | Misses subtle constraints; should not make judgement calls | Lowest |

"Cost" is relative. Check real usage with Ccusage (section 4).

---

# 2. Routing rules

## 2.1 The rule in one table

| Work type | Model | Why |
| --- | --- | --- |
| Plan a feature before any code | **Opus** | A good plan saves many implementation tokens |
| Review a finished diff | **Opus** | Fresh, stronger eyes catch what the implementer missed |
| Hard reasoning: real-time design, kinematics, concurrency, security policy | **Opus** | This is what it is for |
| An error that came back after two failed fixes | **Opus** | Stop the loop; think properly |
| Implement from an approved plan | **Sonnet** | The bulk of the work |
| Write tests | **Sonnet** | Needs understanding of the code |
| Debug a first-time failure | **Sonnet** | Usually simple |
| Host-side Python (plant, coprocessor) | **Sonnet** | Ordinary code |
| Dashboard HTML, CSS, JavaScript | **Sonnet** | Ordinary code |
| Rename, reformat, move files | **Haiku** | Mechanical |
| Update `handover.md`, `diff.md`, `bugs.md`, this log | **Haiku** | Bookkeeping |
| Run a command and report its output | **Haiku** | No reasoning needed |
| Search the code and summarise | **Haiku** | Cheap reading |
| Boilerplate from an existing template | **Haiku** | Copy with small changes |
| Cookbook scripts, manual page, README sections | **Haiku** | Simple writing |

## 2.2 Opus rules (strict)

1. **Opus is only ever the main agent.** Never spawn Opus as a sub-agent. *Why:* a sub-agent starts cold and re-reads context; at Opus prices that is the most expensive way to work.
2. **Opus does not write routine code.** It writes plans and reviews. If Opus finds itself typing more than about 20 lines of implementation, it should stop and hand a plan to Sonnet. *Why:* its tokens are better spent on judgement.
3. **Opus is used when:** (a) a feature needs a plan; (b) a diff needs review; (c) the reasoning is hard; (d) the same error has returned twice.
4. **Opus is not used when:** the task is a small fix, a doc update, a rename, running tests, or anything a table row above gives to Sonnet or Haiku.
5. **Opus plans are short.** Three to six lines plus a file list and a verification command. *Why:* a long plan costs tokens to write and tokens to read.
6. **Opus reviews are focused.** It reads the diff and the files the diff touches, not the whole repository.

## 2.3 Sonnet rules

1. Sonnet implements only from a plan that names files and a verification command.
2. Sonnet does not plan features. If there is no plan, it asks for one.
3. Sonnet does not approve its own diff for a protected module.
4. After two failed attempts at one error, Sonnet stops and writes the escalation note (section 2.6).
5. Sonnet marks every QNX call it has not verified with a `VERIFY` comment.

## 2.4 Haiku rules

1. Haiku never edits `qnx/ctrl/`, `qnx/safety/`, `qnx/armdrv/`, `qnx/tree/connect.c` or `qnx/common/ipc.h`.
2. Haiku never changes a number in `config.h`.
3. Haiku does not decide anything. If a task needs a choice, it stops and asks.
4. Haiku's bookkeeping must be factual: what changed, which commit, which test passed.

## 2.5 Who reviews what

| Diff touches | Reviewer | Why |
| --- | --- | --- |
| `qnx/ctrl/`, `qnx/safety/`, `qnx/armdrv/` | Opus, then the user | The timing and safety claims |
| `qnx/tree/connect.c`, `qnx/tree/queue.c`, `qnx/tree/perm.c` | Opus | The contract every program relies on |
| `qnx/common/ipc.h`, `shm.h`, `prio.h`, `config.h` | Opus | Shared by all nine processes |
| `qnx/security/` | Opus | A wrong policy is a silent hole |
| `qnx/referee/`, `qnx/plan/` | Opus for the algorithm; Sonnet may review style | Maths errors hide well |
| Other `qnx/` code | A different Sonnet session, or Opus if anything looks odd | Never the author |
| `host/`, `tests/`, scripts | Sonnet (a different session) | Lower risk |
| `docs/` | Haiku for format; the user for content | — |

**Rule:** no model approves its own work. A review must come from a different model or, at minimum, a fresh session with no memory of writing the code.

## 2.6 Escalation

When Sonnet (or Haiku) hits the same error twice:

```
ESCALATION TO OPUS
Feature:    <ID>
Error:      <exact text, 5 lines max>
Attempt 1:  <what was changed> -> <what happened>
Attempt 2:  <what was changed> -> <what happened>
Suspect:    <one sentence>
Files:      <the 1-3 files that matter>
```

Opus reads only that note and the named files. *Why:* the note is a few hundred tokens; re-reading the failed session is thousands.

When Opus is stuck: it tells the user and proposes the smallest experiment that would tell it more. It does not keep trying variations.

---

# 3. Task cards

Short prompt templates. Use them as written; fill the brackets.

## 3.1 Opus: plan a feature

```
Read CLAUDE.md sections 2-5, docs/handover.md, and docs/features.md row <ID>.
Read only these code files: <list>.
Write a plan for feature <ID> in this exact format:
  Change / Files / Why / Verify / Risk
Maximum 6 lines plus the file list.
List any QNX call whose existence in SDP 8.0 you are not certain of.
Do not write the implementation.
```

## 3.2 Opus: review a diff

```
Review this diff for feature <ID>. Files: <list>.
Check, in order:
 1. Does it match the plan?
 2. Protected-module rules (CLAUDE.md 4.1): allocation, locks, blocking calls.
 3. Any QNX call that may not exist in SDP 8.0.
 4. Units, frames, struct versions.
 5. Does the verification command actually test the change?
Reply: APPROVE, or a numbered list of required changes (max 8), most serious first.
Do not rewrite the code.
```

## 3.3 Opus: break an error loop

```
Read the escalation note below and only the files it names.
State the most likely root cause in two sentences.
Give one change to try, and how to tell if it worked.
If you cannot tell, say what single measurement would decide it.
<note>
```

## 3.4 Sonnet: implement

```
Implement this approved plan exactly. Do not widen the scope.
<plan>
Rules: C11; no new dependencies; numbers go in config.h; every unverified QNX
call gets a // VERIFY IN QNX 8.0 comment; add or update the host unit test.
When done: run <verify command>, paste its output, and give the end-of-task report.
If the same error occurs twice, stop and write an escalation note.
```

## 3.5 Sonnet: write tests

```
Write host unit tests for <file>. Cover: normal case, each boundary in
config-thresholds.md for this module, and one hostile input.
Do not change <file>. If a test reveals a bug, report it; do not fix it.
```

## 3.6 Haiku: bookkeeping

```
Update docs/handover.md, docs/diff.md and the attribution log in docs/models.md
for this finished task. Facts only:
  commit <hash>, feature <ID>, files <list>, test <AT-id> result <pass/fail>,
  implemented by <model>, reviewed by <model>.
Do not change any other section. Do not rephrase existing entries.
```

## 3.7 Haiku: run and report

```
Run: <command>
Report: exit status, the last 20 lines of output, and any line containing
"error", "warning" or "FAIL". Do not interpret. Do not fix anything.
```

---

# 4. Budget tracking

## 4.1 What to record

At the end of every session, run Ccusage and add a row to the log in section 4.3.

## 4.2 Warning signs

| Sign | Likely cause | Response |
| --- | --- | --- |
| An Opus session with more than a few hundred lines of code output | Opus is implementing | Stop; hand a plan to Sonnet |
| A session that read more than 8 docs | Reading by habit | Re-read `CLAUDE.md` section 1 |
| The same file read three times in one session | No notes kept | Summarise once, refer to the summary |
| Three fix attempts on one error | Escalation rule ignored | Escalate now |
| Long tool output pasted into context | Raw logs | Use Rtk or ask Haiku for the last 20 lines |
| Sonnet session over an hour on one feature | Plan too big | Split the feature |

## 4.3 Session usage log

| Date | Session goal | Model(s) | Tokens (from Ccusage) | Outcome | Worth it? |
| --- | --- | --- | --- | --- | --- |
| 2026-12-07 | Idea search, design doc | Opus | not recorded | WorldFS chosen; design doc written | Yes |
| 2026-12-08 | Documentation pack, first files | Opus | not recorded | `CLAUDE.md`, design, technical, features, datasets, models, walkthrough | — |
| 2026-12-09 | L1 NaN and inf fail closed in the payload; config values and PARK_A (2914cfa) | `qnx/referee/payload.c`, `qnx/armdrv/limits.c`, `qnx/common/config.h` (protected, line review) | — | Sonnet | Opus | merged d1e82c6 | BUG-070 |
| 2026-12-09 | L3 framerec and perception checks (SEC-92 bounds dropped as info) | `qnx/eyes/`, `host/` | — | Sonnet | Opus | merged b134958 (064978b) | Opus resolved one header conflict with L1 |
| 2026-12-09 | L4 seqlock and mass bounds; final gate and dup header refused (a6f3f42) | `qnx/scene/`, `host/coproc/`, `tests/` | — | Sonnet | Opus | merged f162e72 | 127/0 host, 28 vectors |
| 2026-12-09 | L5 NaN entry gate, op and upright checks, motor fill 0.72 | `qnx/referee/`, `qnx/safety/` inputs | — | Sonnet | Opus | merged 45c798a (ac040a1, b004f76) | Opus required the 0.72 change |
| 2026-12-09 | L7 scene fixes, PARK_A, GSO gear and tray as visual meshes | `data/`, `host/plant/`, `tests/moves.yaml` | — | Sonnet | Opus | merged a1cc49b (528f5ef, 5318a3f) | Four scans rejected for branding or fit; the replay re-record was parked |
| 2026-12-09 | L11 wfs ask: NULL guards, SEC-86 removed (fdcc702) | `qnx/tools/`, `qnx/ask/` | — | Sonnet | Opus | merged 74d2631 | BUG-036 to BUG-038 |
| 2026-12-09 | L15 dashboard judge items, UI passes 4 and 5 | `host/dashboard/`, `tests/py/` | — | Sonnet | Opus | merged post20 (e96f4f9) | Judge gate passed on pass 4 |
| 2026-12-09 | L17 hosted coprocessor class-table parity, BOM and label grammar, fragile required | `host/coproc/`, `tests/vectors/` | — | Sonnet | Opus | merged c6e026f (0df7aa7, eb5ba09) | SEC-68 to SEC-77 |
| 2026-12-09 | L19 live vision eval, 21 calls, recall 91.8 %, precision 100 % (host-rendered frames) | `host/coproc/recordings/detect.json`, `host/camera/` | — | Sonnet | Opus | approved 74bc234 (merge not confirmed in the log) | Not a real camera |
| 2026-12-09 | L21 `wfs dry`, `undo`, `inventory`, `report`; cookbook H2 and H7 | `qnx/tools/wfs`, `qnx/tools/cookbook/` | — | Sonnet | Opus | merged post20 (873d2d4, 9c86548, 43b7f5e) | Undo reads `.history` (D-133) |
| 2026-12-09 | L22 contract suite: nine contracts, rt-forbidden scans, TT-5 to TT-8, TR kill | `tests/contracts/`, `tests/run.sh` | — | Sonnet | Opus | merged e2c2c38 (692cdbb, 587ba8d) | Found BUG-058 to BUG-061 |
| 2026-12-09 | L23 locks, places, links and zones (pure) | `qnx/tree/`, `data/worldfs.places` | — | Sonnet | Opus | merged post19c (1c4d818) | 3634 round-trip checks |
| 2026-12-09 | L24 props `.history`, `.picklist`, `.status`, `.min`, `.image.jpg`; thumbnails | `qnx/tree/props_*.c`, `qnx/eyes/` | — | Sonnet | Opus | merged 3714aef (4267ad9); 521d8d5 in post20 | Opus added the shm thumbs block and the quality ladder |
| 2026-12-10 | L2 planner: straight-stage slack, friction, scene 8 rulings | `qnx/plan/`, `tests/moves.yaml` | — | Sonnet | Opus | merged 194e22a (ab8a860) | 21 commits; BUG-071 |
| 2026-12-10 | L16 dry move harness, tests only | `tests/dry/` | — | Sonnet | Opus | merged ea0dd81 (a43aff0) | 7 commits; env skips only |
| 2026-12-10 | L31 MuJoCo on QNX (`ports/`), `wfs-plant` prototype | `ports/mujoco-qnx/`, `ports/` | — | Sonnet | Opus | merged 940aa39; round 2 in post26 (5cb4d8d) | D-138 to D-140; BUG-045 |
| 2026-12-10 | L32 BUG-024: warm-up render, regression test, `make py-test-realtime` | `host/plant/`, `tests/py/`, `Makefile` | — | Sonnet | Opus | merged 3cbf988 (25d8d78) | Load debugging; no test weakened |
| 2026-12-10 | L25 `/whatif`, `/past`, `wfs commit`, `wfs restore`, imagination (round 2) | `qnx/whatif/`, `qnx/imagine/`, `qnx/tools/wfs-commit`, `host/plant/imagine_link.py` | — | Sonnet | Opus | merged 2c7672c; round 2 7c7b747 | Round 3 running; D-141 proposals pending |
| 2026-12-10 | L26 audit seal (HMAC, FIPS and RFC 4231 vectors), ACLs, rules lint, `wfs audit verify`, weigh | `qnx/tree/audit*`, `qnx/tools/wfs-lint`, `qnx/tools/wfs_audit_verify.c` | — | Sonnet | Opus | merged f69057a; round 2 9603974 | D-142 open; 34 files |
| 2026-12-10 | L27 door and power, two-arm handoff, rooms, kitchen worlds; actuator hook | `host/plant/actuate_cmd.py`, `qnx/referee/actuate*`, `qnx/tree/props_actuate.*` | — | Sonnet | Opus | merged 5fdf808; round 2 4156607 | D-143, D-148 |
| 2026-12-10 | L30 hardware link (`--hw`), timer-pulse bus, emulated board | `qnx/armdrv/hw_*`, `host/hwemu/`, `tests/py/test_hwemu_stream.py` | — | Sonnet | Opus | merged d285f4e; round 2 45aa820 | D-144 proposals; the QNX `--hw` patch is in batch OB1 |
| 2026-12-10 | L33 walkthrough and visible-wording rename (1d5dc6c) | `make start`, `warehouse_scene.xml`, `site.rules`, `walkthrough.md` | — | Sonnet | Opus (rename pass pending) | not merged | The rename waits for batch OB1 |
| 2026-12-10 | Ports L34 tree, L35 eyes, scene and ask, L36 ctrl, safety, armdrv and supervisor, L37 plan and referee | `qnx/tree/`, `qnx/eyes/`, `qnx/scene/`, `qnx/ask/`, `qnx/ctrl/`, `qnx/safety/`, `qnx/armdrv/`, `qnx/supervisor/`, `qnx/plan/`, `qnx/referee/` | — | Sonnet | Opus (line review of protected files) | merged to main by ai/port-tree (69f4472); main e9d6440 | All 11 programs build for both arches. Not yet run end to end on QNX. BUG-056 to BUG-058 |
| 2026-12-10 | L10 records: handover, bugs, decisions, dependencies, env, ui-design, worldfs(7), models (this batch) | `docs/`, `qnx/tools/wfs`, `qnx/tools/man/worldfs.7`, `tests/py/test_wfs_tools.py` | — | Haiku | Opus | this batch, lane/L10b (see git log) | Help text and ui-design 2.6 are now the same text; the test is an exact match |

Template:

```
| YYYY-MM-DD | <goal> | <models> | <tokens> | <outcome> | <yes / no / partly + why> |
```

## 4.4 Rough budget by day

A plan, to be corrected with real figures.

| Day | Opus | Sonnet | Haiku |
| --- | --- | --- | --- |
| 2026-12-09 | Plan: tree skeleton, arm driver, loop | Implement both skeletons | Set-up commands, logs |
| 2026-12-10 | Review loop and driver. Plan: kinematics | Implement inverse kinematics, pick and place | Logs |
| 2026-12-11 | Plan: perception pipeline. Review kinematics | Implement geometry and tracker | Scene generation runs |
| 2026-12-12 | Plan: rename path end to end. Review perception | Implement rename, reduced referee, verify | Logs |
| 2026-12-13 | Review rename path. Plan: safety | Implement monitor, stop, permissions, staleness | Logs |
| 2026-12-14 | Final review of protected modules | Walkthrough moments, order script, dashboard | README, evidence file, cookbook |
| 2026-12-15 | Only if something breaks | Fixes | Submission text, checklists |

**Rule of thumb:** per feature, Opus should spend roughly one tenth of what Sonnet spends. If the ratio is near one to one, routing has gone wrong.

---

# 5. Attribution log

One row per merged change. Haiku writes it; the facts come from the end-of-task report.

| Date | Feature | Files | Planned by | Implemented by | Reviewed by | Commit | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 2026-12-08 | — (docs) | `CLAUDE.md`, `docs/design-doc.md`, `docs/technical-doc.md`, `docs/features.md`, `docs/datasets.md`, `docs/models.md`, `docs/walkthrough.md` | Opus | Opus | The user (pending) | not committed | Documentation only. No code exists |
| 2026-12-08 | — (docs) | The remaining 27 files of the pack: `qnx-evidence.md` and, under `docs/`, handover, constraints, mental-model, architecture, flow, filesystem-spec, roadmap, competition-rules, decisions, checklist, testing, config-thresholds, business-case, submission, ui-design, assets, performance, dependencies, env.template, bugs, diff, git-recovery, glossary, content, prompts, user-testing | Opus | Opus | The user (pending) | not committed | Documentation only. Written and self-checked by one model, so not independently reviewed: the user's read is the review |
| 2026-12-08 | — (Phase 0) | `qnx/common/ipc.h`, `shm.h`, `prio.h`, `arm_limits.gen.h`, `Makefile`, `tests/unit/ut.h`, `tests/unit/test_common_layout.c`, `tests/contracts/c_no_linux_calls.sh`, `c_rt_forbidden_calls.sh` | Opus | Sonnet | Opus | 62b6d19 | Shared headers, Makefile and test harness. Opus plan (D-33); Opus line-by-line review: APPROVE WITH NITS. `config.h` is a separate row below |
| 2026-12-08 | — (Phase 0) | `README.md`, `LICENSE`, `NOTICE`, `.env.example` | — | Haiku | — | 62b6d19 | Written by Haiku. No review recorded in the end-of-task reports |
| 2026-12-08 | — (Phase 0) | Shared `.venv` and arm model set-up (not in git: `.venv` and `host/plant/models/` are ignored, D-45, D-47) | — | Haiku | — | not committed | Set-up only; no review recorded |
| 2026-12-08 | — (Phase 0) | `qnx/common/math3d.h`, `qnx/plan/kin.h`, `qnx/plan/ik.h` | Opus | Opus | — | e643432 | Frozen interfaces for lanes L1 to L5 (D-49) |
| 2026-12-08 | — (Phase 0) | `qnx/common/config.h`, `tools/pre-commit`, `tools/check_includes.sh` | Opus | Opus | — | 62b6d19 | Extracted verbatim from the docs. `config.h` is protected; no separate review recorded |
| 2026-12-08 | L1 maths, kinematics, IK | `qnx/common/math3d.c`, `matn.c`, `qnx/plan/kin.c`, `ik.c`, generated arm model | — | Sonnet | Opus | merged 4fe0f74 | Merged to main. Opus reviewed the diff |
| 2026-12-08 | L4 tracking, relations, scene model, seqlock, coprocessor replay | `qnx/scene/`, `host/coproc/` replay | — | Sonnet | Opus | not merged | Opus reviewed; waiting for merge (order in D-71) |
| 2026-12-08 | L2 planning steps 1 to 4 | `qnx/plan/` (path, RRT, collision steps) | — | Sonnet | Opus | not merged | Opus reviewed; waiting for merge |
| 2026-12-08 | L7 plant task 1 | `host/plant/` | — | Sonnet | Opus | not merged | Opus reviewed; waiting for merge |
| 2026-12-08 | L9 tools | `tests/timing_summary.py`, `tools/run_tests.sh` | — | Haiku | Opus | not merged | Opus reviewed; waiting for merge |
| 2026-12-08 | L10 records | `docs/decisions.md`, `docs/bugs.md`, `docs/models.md`, `docs/handover.md`, `docs/diff.md`, `MORNING.md`, `results/host/` | — | Haiku | Opus | pending merge | Records only. Opus reviewed |
| 2026-12-08 | L6 tree logic, eyes sanitising | `qnx/tree/`, `qnx/eyes/sanitize.c` | — | Sonnet | Opus | merged 6440676 | Merged to main; Opus reviewed |
| 2026-12-08 | L3 perception | `qnx/eyes/` | — | Sonnet | Opus | merged a935ef1 | Merged to main; Opus reviewed |
| 2026-12-08 | L4 tracking, relations, scene model, version gate | `qnx/scene/`, `host/coproc/` | — | Sonnet | Opus | merged ab133c0 | Merged to main; Opus reviewed |
| 2026-12-08 | L1 dashboard | `host/dashboard/` | — | Sonnet | Opus | merged b5290e3 | Merged to main; Opus reviewed. Ownership moves to L15 (D-90) |
| 2026-12-08 | L3 colour names and crop | `qnx/eyes/` colour and PNG crop | — | Sonnet | Opus | merged d949f8e | Merged to main; Opus reviewed |
| 2026-12-08 | L10 records batch 2 | `docs/`, `MORNING.md`, `results/host/` | — | Haiku | Opus | merged f5cd7c9 | Merged to main; Opus reviewed |
| 2026-12-08 | L5 referee: payload, rules, placement, stability, why | `qnx/referee/` | — | Sonnet | Opus | merged 0f8c7ff | Merged to main; Opus reviewed |
| 2026-12-08 | L4 coprocessor line protocol (C side), stub colour words | `host/coproc/`, `qnx/scene/`, `qnx/eyes/` | — | Sonnet | Opus | merged a239261 | Merged to main; Opus reviewed |
| 2026-12-09 | L1 IK step acceptance and 64 restarts (BUG-001 mitigated) | `qnx/plan/ik.c` | — | Sonnet | Opus | merged b8d3b00 | Merged to main; Opus reviewed |
| 2026-12-09 | L2 planner: collision, RRT-Connect, quintic trajectory | `qnx/plan/` | — | Sonnet | Opus | merged d14b70c | Merged to main; Opus reviewed |
| 2026-12-09 | L7 host plant, warehouse scene, scene loader | `host/plant/`, `host/`, `data/` | — | Sonnet | Opus | merged eca5859 | Merged to main; Opus reviewed |
| 2026-12-09 | L9 tools: contracts, single door, run_tests host mode, man pages | `tests/`, `tools/`, `qnx/tools/` | — | Haiku | Opus | merged c5298da | Merged to main; Opus reviewed |
| 2026-12-09 | L14 JPEG decoder and frame record | `qnx/eyes/jpeg.c`, `jpeg_huff.c`, `framerec.c`, tests `test_jpeg_*.c`, `test_framerec_parse.c` | — | Sonnet | Opus | not merged (lane/L14 35cf6a9) | Approved to merge after a rebase (D-86, D-108). Later commits on the lane for the real camera (JPEG-only frames, `plane_ray`) came after that review |
| 2026-12-09 | L9 WSL and QNX install helpers | `tools/qnx_check.sh`, `tools/setup_wsl.sh`, `tools/qnx_install_wsl.sh`, `tools/check_models.sh`, `Makefile` targets | — | Haiku | Opus | qnx-check merged deb0ca6; the rest on lane/L9 (2d29760) | Read-only checks and a hash-verified installer stage. The user still has to download the installer (D-95) |
| 2026-12-09 | L13 security review | None: read-only. Findings are recorded as BUG-006 to BUG-023 | Opus | Sonnet | Opus | not applicable | 18 findings with owner lanes. An L6 commit cites SEC-29, so the report may hold more |
| 2026-12-09 | L2 contact stages, flat grasp, via-point blending | `qnx/plan/collide.c`, `grasp.c`, `segments.c`, `traj.c`, `arm_capsules.gen.h`, tests | — | Sonnet | Opus | not merged (lane/L2 5ad36e0) | Waits for review nits and a rebase. Aimed at BUG-004; the walkthrough move still fails in physics (BUG-026) |
| 2026-12-09 | L18 cloud mirror (D-101, D-112) | `host/cloud/`, `cloud/`, `tests/cloud/` (lane/L18) | Opus | Sonnet | Opus (pending: phase gate) | not merged | In progress. No cloud resource created. The user approves resources first |
| 2026-12-09 | L19 real-camera source (D-104) | `host/camera/`, `data/camera/`, `tests/py/test_camera_*.py` (lane/L19) | Opus | Sonnet | Opus (pending) | not merged | In progress. No live capture yet |
| 2026-12-09 | L7 render process out of the physics loop (BUG-002) | `host/plant/` (render), tests | — | Sonnet | Opus | merged 4d46d80 | 4 files, +399 -33. py-test was red from here (BUG-024) |
| 2026-12-09 | L1 `kin_compute_gravity`, one gravity torque for the referee and the controller | `qnx/plan/kin.c`, tests | — | Sonnet | Opus | merged a8ce72f | Tests compare against MuJoCo (1000 q, with and without a payload) |
| 2026-12-09 | L9 `WFS_DASH_PORT`, `config-requests`, `worktrees`, `qnx-check` | `tools/`, `Makefile` | — | Sonnet | Opus | merged deb0ca6 | Supersedes the qnx-check part of the L9 helper row above. Implementer recorded as Sonnet on the coordinator's instruction of 2026-12-09; no commit records the model (the earlier L9 rows say Haiku) |
| 2026-12-09 | L10 records batch 3 (D-96 to D-100, spec amendments, results, MORNING) | `docs/`, `MORNING.md`, `results/host/` | — | Sonnet | Opus | merged d810dc6 | 23 files, +1307 -57. Implementer recorded as Sonnet on the coordinator's instruction of 2026-12-09; no commit records the model |
| 2026-12-09 | L7 frame-client test waits for a real connected signal (BUG-024 fix) | `tests/py/` | — | Sonnet | Opus | merged 871197f | 1 file. Fix 2d0dc52; no green run on main is recorded |
| 2026-12-09 | L3 `frame_find_objects`: depth plus rgb to detections, arm mask from capsules | `qnx/eyes/`, tests | — | Sonnet | Opus | merged a104d27 | 8 files, +1015 -4 |
| 2026-12-09 | L4 held-object tracking, move verification, LABEL full extents | `qnx/scene/`, `qnx/eyes/`, `host/coproc/` | — | Sonnet | Opus | merged 2ee5d66 | 15 files, +1445 -49 |
| 2026-12-09 | L5 200-entry move set through the real referee, `why_format_reach`, `why_format_path` | `qnx/referee/`, `tests/moves.yaml`, `tests/gen_moves.py` | — | Sonnet | Opus | merged f0ea67f | 8 files, +3307 |
| 2026-12-09 | L14 JPEG decoder, JPEG-only frame records, pixel rays and desk-plane footprint (D-86, D-108, D-113) | `qnx/eyes/` (`jpeg*.c`, `framerec.c`, `plane_ray`), tests | — | Sonnet | Opus | merged 37947d4 | Supersedes the L14 row above (it said not merged). 15 files, +7318 |
| 2026-12-09 | L11 filesystem conformance scripts FS-1 to FS-123, `fsprobe`, `run_fs.sh` | `tests/fs/`, `tests/lib/`, `tests/py/test_fs_scripts.py` | — | Sonnet | Opus | merged c4b5db0 | Never run: no QNX yet. 14 files, +3326 |
| 2026-12-09 | L19 real-camera host side: sources, calibration, frame server, snap (D-104) | `host/camera/`, `data/camera/`, `tests/py/test_camera_*.py` | — | Sonnet | Opus | merged 3f7fe51 | Supersedes the L19 row above (it said not merged). 9 files, +2040. No live capture has run |
| 2026-12-09 | L1 control core, armdrv limits, config batch (44 defines into `config.h`), fragile grip force | `qnx/ctrl/`, `qnx/armdrv/`, `qnx/common/config.h`, tests | — | Sonnet | Opus | merged d4726df | Protected files. 32 files, +2493 -135. Opus reviewed every protected-file change (D-107) |
| 2026-12-09 | L4 DETECT verb, C side (request line, DETS head, DET line parsers, fuzz) | `qnx/eyes/coproc_*.c`, tests | — | Sonnet | Opus | merged 940ae0e | 6 files, +1272 -10. Grammar matches `prompts.md` section 7 |
| 2026-12-09 | L11 `tests/lib/boot.sh` draft, dash-safe regex in `fs_errors` | `tests/lib/`, `tests/fs/` | — | Sonnet | Opus | merged f312645 | Draft; unverified until QNX exists. 3 files |
| 2026-12-09 | L9 pre-commit key shapes and renamed protected files (SEC-23, SEC-24), SEC-25 to SEC-28, clean-clone check, WSL helpers | `tools/`, `Makefile`, `results/host/clean_clone.txt` | — | Sonnet | Opus | merged 2b1f9b9 | Also merges the L9 WSL and QNX install helpers (supersedes that row's commit column). 15 files, +627 -17. Implementer recorded as Sonnet on the coordinator's instruction of 2026-12-09; no commit records the model |
| 2026-12-09 | L10 records batch 4 (D-101 to D-116, config-thresholds rows for 44 defines, FS-55 before FS-54, `rm` is not discard in P0, MORNING) | `docs/`, `MORNING.md` | — | Sonnet | Opus | merged 6ef8d4e | 18 files, +1457 -170. Written by Sonnet (lane L10b), nothing was run |
| 2026-12-09 | L5 rules SEC fixes (SEC-01, 02, 04, 05, 06), fail-closed rules (D-110), move set follows FS-54 | `qnx/referee/rules.c`, tests, `tests/moves.yaml` | — | Sonnet | Opus | merged 50045e0 | 19 files, +1327 -309 |
| 2026-12-09 | L1 `grip_payload_for_object` (held payload from the scene) and three `config.h` requests | `qnx/ctrl/` | — | Sonnet | Opus (see notes) | not merged (lane/L1 d63fc29, 03:18) | Opus review pending |
| 2026-12-09 | L2 planner follow-ups: contact stages, flat grasp, via blending, collision-aware IK seeds, a bound on RRT runs | `qnx/plan/` | — | Sonnet | Opus (see notes) | not merged (lane/L2 d88fd17, 6 commits ahead of main when written) | Approved with nits and a rebase request earlier; the later commits are not reviewed |
| 2026-12-09 | L3 `frame_find_objects` outputs the tracker's `wfs_detection_t` | `qnx/eyes/` | — | Sonnet | Opus (see notes) | not merged (lane/L3 b21f1b6, 5 ahead) | Opus review pending |
| 2026-12-09 | L4 follow-ups: `coproc_sizes_from_shape` finite check (SEC-46) and `height_unknown` scene block version 2 | `qnx/scene/`, `qnx/common/shm.h` (protected), `qnx/eyes/` | — | Sonnet | Opus (see notes) | not merged (lane/L4 214f1db; version 2 is merged as 2b6c475) | Opus reviewed `height_unknown` as an explicit flag; the rest pending |
| 2026-12-09 | L6 tree logic follow-ups: EROFS views, `refused` event kind (BUG-028), safety core | `qnx/tree/`, `qnx/safety/` | — | Sonnet | Opus (see notes) | not merged (lane/L6 e4cdc10, 13 ahead) | Opus review pending. Owns next actions 12 to 14 |
| 2026-12-09 | L7 realistic look for the warehouse scene on unchanged collision shapes | `host/plant/`, `data/` | — | Sonnet | Opus (see notes) | not merged (lane/L7 915fd52, 2 ahead) | Opus review pending |
| 2026-12-09 | L8 QNX glue drafts for ctrl, armdrv, safety, tree | `qnx/ctrl/`, `qnx/armdrv/`, `qnx/safety/`, `qnx/tree/` (protected) | — | Sonnet | Opus (see notes) | never merged (draft/qnx-unverified ac8a86e, 22 ahead) | Approved as a draft with rulings on `libimg`, `devctl.h` and socket timeouts. Not built: no QNX. Merges only after QNX verifies it |
| 2026-12-09 | L9 later results and tools | `tools/`, `results/host/` | — | Sonnet | Opus (see notes) | not merged (lane/L9 afdace5, 7 ahead) | Opus review pending. First recorded run on the lane: host-test 71 passed, py-test 115 passed (lane L9 f5e12e4, not main) |
| 2026-12-09 | L12 host chain tests, perception to names | `tests/` | — | Sonnet | Opus (see notes) | not merged (lane/L12 f54ab77, 13 ahead) | The green set was approved; the RED commits are held until L3 fixes land |
| 2026-12-09 | L13 security review | none | — | Sonnet | Opus (see notes) | no commits (read-only; report only) | 18 findings recorded as BUG-006 to BUG-023. See the L13 row above |
| 2026-12-09 | L14 end-to-end host chain for the real-camera path (DET text, frame_rgb, tracker, names, scene) | `tests/` | — | Sonnet | Opus (see notes) | not merged (lane/L14 415b86f, 5 ahead) | The RGB lane's design was approved (height unknown as an explicit flag); this tip is not reviewed |
| 2026-12-09 | L15 dashboard remake against the judge gate (D-106) | `host/dashboard/` | — | Sonnet | Opus (see notes) | not merged (lane/L15 00f528d, 6 ahead) | Judge pass 1 failed and a fix list went to the lane; the gate needs three passes |
| 2026-12-09 | L16 dry move in physics and the paper rehearsal of `docs/walkthrough.md` | `tests/` | — | Sonnet | Opus (see notes) | not merged (lane/L16 a6580a0, 3 ahead) | The dry-run harness was approved but held. The walkthrough move fails in physics (BUG-026) |
| 2026-12-09 | L17 hosted coprocessor: Gemini for LABEL, Claude for ASK, DETECT, `record.py` | `host/coproc/` | — | Sonnet | Opus (see notes) | not merged (lane/L17 bcebc78, 12 ahead) | Opus review pending. Keys read by reference (D-103) |
| 2026-12-09 | L18 cloud mirror (D-101, D-112): writer, REST helpers, hosted read-only page, rules, emulator tests | `host/cloud/`, `cloud/`, `tests/cloud/` | — | Sonnet | Opus (see notes) | not merged (lane/L18 25277f6, 6 ahead) | Opus review pending: phase gate. No cloud resource created. Supersedes the L18 row above |
| 2026-12-09 | L12 host chain tests 1 to 5 (static scene, uncommanded jump, arm occlusion, noise and dropout, three gears keep their names), real arm capsules, header dependencies in the Makefile | `tests/unit/chain_*.h`, `test_chain_*.c`, `Makefile` | — | Sonnet | Opus | merged ae5e7f9 | 7 files, +943 -1 |
| 2026-12-09 | L4 `height_unknown` (scene block version 2), `coproc_proto.c` split into `coproc_label.c`, `coproc_detect.c`, `coproc_common.c`, timing shm name in `shm.h` | `qnx/common/shm.h` (protected), `qnx/scene/`, `qnx/eyes/`, tests | — | Sonnet | Opus | merged 2b6c475 | 19 files, +1029 -504. Opus reviewed `height_unknown` as an explicit flag |
| 2026-12-09 | L10 records: D-116 (`rmdir` on an object is EPERM), features B6, OP-10, FS-124 and D-117, DEP-23, user-testing 14c, D-118 and FS-125 | `docs/` and `MORNING.md` | — | Sonnet | Opus | a116c66 is on main (merged after 6ef8d4e); 60c6e31, 3ca670b and 5d02294 approved for merge batch post8 | Written by Sonnet (lane L10b). Nothing was run. a116c66 is on main; the other three wait for post8 |
| 2026-12-09 | L10 records pass: D-117 extension 2 (OP-11), D-119, OP-12, handover refresh to main 2b6c475, attribution rows L1 to L19, diff entries for every merge since c5298da, config rows, `results/host/` in testing.md | `docs/`, `MORNING.md` | — | Sonnet | Opus (pending) | the commit holding this row, on lane/L10 | Written by Sonnet (lane L10b). Nothing was run |
| 2026-12-09 | L19 camera segment hardening from the L13 review (SEC-39 to SEC-43), vision eval on rendered frames with a hosted DETECT recording | `host/camera/`, `data/camera/`, `tests/py/` | — | Sonnet | Opus | merged e46b50c | 34 files, +9807 -69. No result file |
| 2026-12-09 | L17 coprocessor hosted mode (Gemini LABEL and DETECT, Claude ASK), DETECT verb, `record.py`, SEC-10, 11, 12, 19 to 22 and 30 | `host/coproc/`, `tests/py/`, `docs/prompts.md` | — | Sonnet | Opus | merged 5905d34 | 17 files, +4016 -37. No result file |
| 2026-12-09 | L9 parallel host tests, arm model pin (SEC-27), `eol=lf` for hooks and `qnx/tools`, `devctl.h` allowed, laptop README block | `Makefile`, `tools/`, `.gitattributes`, `README.md`, `docs/assets.md`, `tests/contracts/c_tool_guards.sh` | — | Sonnet | Opus | merged 788a68e | 8 files, +75 -17. A `tests/contracts` file is among them. No result file |
| 2026-12-09 | L9 `make results-host` writes `results/host` (unit, py, summary with commit and machine) | `Makefile`, `tools/run_tests.sh`, `tests/contracts/c_tool_guards.sh` | — | Sonnet | Opus | merged e9a6c05 | 3 files, +99 -29. A `tests/contracts` file is among them. No result file |
| 2026-12-09 | L10 records: D-121 (scenes 5 and 7 agree), D-122 (`EFBIG` for a fragile object over the cap, closes OP-12), FS-126, BUG-030 (SEC-20) and BUG-031 (SEC-49) as accepted residuals, BUG-015 to 017 marked fixed, merge entries for e46b50c, 5905d34, 788a68e and e9a6c05, handover to main e9a6c05 | `docs/` and `MORNING.md` | — | Sonnet | Opus (pending) | the commit holding this row, on lane/L10 | Written by Sonnet (lane L10b). Nothing was run |
| 2026-12-09 | L10 records follow-ups: `{limit_g}` confirmed, fragile-mass check after the payload check (FS-110, D-122 extension), scene 8 path (D-121 extension), action 16 to L17 | `docs/` | — | Sonnet | Opus (pending) | the commit holding this row, on lane/L10 (after 7b94fe1) | Written by Sonnet (lane L10b). Nothing was run |
| 2026-12-09 | L18 cloud mirror (D-101, D-112): writer, REST helpers, hosted read-only page, Firestore rules, emulator rehearsals, SEC-31 to SEC-37 | `host/cloud/`, `cloud/`, `tests/cloud/` | — | Sonnet | Opus | merged a697d3e | 24 files, +2330. Nothing deployed. No result file |
| 2026-12-09 | L12 chain test 6 (the referee judges the scene the chain produced) and four RED chain tests | `tests/unit/` | — | Sonnet | Opus | merged bfc9b10 | 5 files, +351. How the RED tests are gated was not checked. No result file |
| 2026-12-09 | L10 records through 3d611af: D-116 to D-122, OP-9 to OP-12, FS-124 to FS-126, BUG-030 and BUG-031, handover, diff entries, attribution rows | `docs/`, `MORNING.md` | — | Sonnet | Opus | merged d9e6302 | 19 files, +820 -119. Documents only |
| 2026-12-09 | L10 records: OP-13, BUG-032 to BUG-034, user to-do 7 in MORNING.md, merge entries for a697d3e, bfc9b10 and d9e6302 | `docs/`, `MORNING.md` | — | Sonnet | Opus (pending) | the commit holding this row, on lane/L10 (after 3d611af) | Written by Sonnet (lane L10b). Nothing was run |
| 2026-12-09 | L4 `coproc_sizes_from_shape` fails when a doubled radius is not finite (SEC-46) | `qnx/eyes/coproc_label.c`, `coproc_proto.h`, `tests/unit/test_coproc_proto.c` | — | Sonnet | Opus | merged d4600df | 3 files, +47 -6. No result file |
| 2026-12-09 | L12 chain test 6 and four RED chain tests: merge bfc9b10 reverted | `tests/unit/` | — | Sonnet | Opus | reverted by 5b1ec08 | The RED tests came in under chain test 6 and `chain_referee` fails to link without `rules_match.c`. L12 re-lands them with the link fix by reverting the revert |
| 2026-12-09 | L10 records: SEC-58 to SEC-60 text and the `wfs_plane_t` padding, D-123 (fovy 55), dependencies 2.1 rows (`devctl.h`, `sys/poll.h`), the revert 5b1ec08, merge d4600df | `docs/`, `MORNING.md` | — | Sonnet | Opus (pending) | the commit holding this row, on lane/L10 (after 0f38d36) | Written by Sonnet (lane L10b). Nothing was run |
Template:

```
| YYYY-MM-DD | <ID> | <files> | <model> | <model> | <model or user> | <hash> | <notes> |
```

---

# 6. Failure patterns by model

Append when a pattern is seen twice. This is how routing improves.

| Model | Pattern | Seen in | Guard |
| --- | --- | --- | --- |
| Sonnet | Writes a Linux call (`epoll`, `inotify`, `timerfd`) in QNX code | Expected; not yet seen | Pre-commit grep; `VERIFY` rule |
| Sonnet | Invents a QNX function name that sounds right | Expected | Check against SDP headers before merge |
| Sonnet | Says "tests pass" without running them | Expected | End-of-task report must paste output |
| Sonnet | Widens a tolerance to make a test pass | Expected | Contract tests are protected; review checks numbers |
| Haiku | Rephrases existing log entries while adding one | Expected | Task card says "do not rephrase" |
| Opus | Proposes a larger redesign than asked | Expected | Plan limit of 6 lines; the user approves scope |
| Any | Adds `malloc` or `printf` inside the control loop | Expected | Contract test greps `loop.c` |
| Any | Forgets to bump a struct version | Expected | Review checklist item |

Template:

```
| <model> | <pattern> | <B-xx or date> | <guard added> |
```

---

# 7. Build plan by subsystem

| Subsystem | Plan | Implement | Review | Context to give | Day |
| --- | --- | --- | --- | --- | --- |
| `common/` (ipc, shm, prio, config) | Opus | Sonnet | Opus | technical-doc sections 3, 4 | 12-09 |
| `tree/` skeleton (static tree) | Opus | Sonnet | Opus | filesystem-spec; technical-doc 6.1 | 12-09 |
| `armdrv/` | Opus | Sonnet | Opus + user | technical-doc 6.2; config | 12-09 |
| `ctrl/` | Opus | Sonnet | Opus + user | technical-doc 5.15, 5.16 | 12-09 |
| `host/plant/` | — | Sonnet | Sonnet | technical-doc 6.4; datasets | 12-09 |
| `plan/` (kin, ik, grasp, traj) | Opus | Sonnet | Opus | technical-doc 5.11 to 5.14 | 12-10 |
| `eyes/` geometry | Opus | Sonnet | Opus (algorithms) | technical-doc 5.1 to 5.4 | 12-11 |
| `scene/` | Opus | Sonnet | Opus | technical-doc 5.5, 5.6 | 12-11 |
| `host/coproc/` | — | Sonnet | Sonnet | technical-doc 6.3; datasets | 12-11 |
| `tree/connect.c` rename path | Opus | Sonnet | Opus | flow.md; filesystem-spec | 12-12 |
| `referee/` reduced | Opus | Sonnet | Opus | technical-doc 5.7 to 5.10 | 12-12 |
| `safety/` | Opus | Sonnet | Opus + user | design-doc 15 | 12-13 |
| `tree/perm.c` | Opus | Sonnet | Opus | filesystem-spec permissions | 12-13 |
| `supervisor/`, `security/` | Opus | Sonnet | Opus | technical-doc 7 | 12-13 |
| Dashboard | — | Sonnet | Sonnet + design skills | ui-design | 12-14 |
| Order script, cookbook, `wfs` helper | — | Haiku | Sonnet | design-doc 16, 21 | 12-14 |
| README, evidence file | — | Haiku | The user | competition-rules | 12-14 |

---

# 8. Working well with models

## 8.1 Context packing

Give a model the least it needs.

| Task | Give | Do not give |
| --- | --- | --- |
| Implement one function | The plan, the header it implements, one similar file as a style example | The whole repo |
| Review a diff | The diff, the plan, the touched files | Unrelated modules |
| Fix a failing test | The test, the function, the failure output | The session that wrote it |
| Bookkeeping | The end-of-task report | Any code |

## 8.2 Prompt anti-patterns

| Anti-pattern | Why it fails | Instead |
| --- | --- | --- |
| "Implement the filesystem" | No boundary; the model invents scope | One handler, named file, named test |
| "Make it faster" | No measure | "Reduce X from A to B, measured by C" |
| "Fix the bug" with no output | The model guesses | Paste the exact error |
| "Use best practices" | Means nothing | State the rule you want followed |
| Asking for code and a review in one prompt | Self-approval | Two sessions |
| Pasting 500 lines of log | Burns tokens | Last 20 lines plus error lines |

## 8.3 Cross-model review prompts

When Opus reviews Sonnet's work, add: *"Assume the author believes this is correct. Look specifically for: a QNX call that may not exist; a blocking call in a real-time path; a unit mismatch; a struct change without a version bump."*

## 8.4 Hand-offs between sessions

A session that stops mid-task writes this into `handover.md`:

```
HALF-DONE TASK
Feature:      <ID>
Plan:         <the approved plan, verbatim>
Done so far:  <files and what works>
Not done:     <what is left>
State:        <branch name; last commit; do tests pass?>
Next step:    <one concrete action>
Watch out:    <anything surprising found>
```

## 8.5 Signs a model is out of its depth

| Sign | Do |
| --- | --- |
| The explanation of a fix changes each attempt | Escalate |
| It proposes disabling a check or test | Stop; escalate |
| It cannot say how to verify the change | Stop; ask Opus for a verification plan |
| It cites a QNX function with no header or doc reference | Treat as invented until checked |
| It produces very long code for a small ask | Re-scope |

## 8.6 Decision tree

```
Is it bookkeeping, a rename, or running a command?  -> Haiku
Is there an approved plan with files and a test?    -> Sonnet implements
Is it a new feature with no plan?                   -> Opus plans, then Sonnet
Has the same error failed twice?                    -> Opus, with an escalation note
Does the diff touch a protected module?             -> Opus reviews, then the user
Otherwise                                           -> Sonnet
```

---

# 9. Honesty rules and what to claim publicly

## 9.1 Rules

- The attribution log records the truth, including when the AI was wrong.
- Never say a human wrote what a model wrote, or the reverse.
- Never claim a test passed that was not run.
- A model's review does not replace the user's sign-off on protected modules.

## 9.2 For the "How we built it" section

A truthful shape, to be filled from the log:

> WorldFS was built by one developer working with AI coding models under a written routing policy: a stronger model planned and reviewed, a mid-sized model implemented, a small model kept the logs. Every QNX call the models wrote was checked against the SDP 8.0 headers before merge, because models trained mostly on Linux code readily invent QNX functions. The control loop, safety monitor and arm driver were reviewed line by line by the developer.

Adjust to what actually happened. Do not publish that paragraph if the line-by-line review did not happen.

---

# 10. Instructions for AI agents

- State which model you are at the start of your end-of-task report.
- If the task is outside your row in section 2.1, say so and stop.
- Never spawn an Opus sub-agent.
- Never approve your own diff.
- Add your row to the attribution log, or ask Haiku to.
- If routing seems wrong for a task, say why and ask the user; do not re-route yourself.

---

# 11. Worked example: one feature through the routing

Feature B9, the 1 kHz control loop. This shows who does what and roughly what each costs.

| Step | Model | Reads | Produces | Size |
| --- | --- | --- | --- | --- |
| 1. Plan | Opus | `CLAUDE.md` 2 to 5; `technical-doc.md` 5.15, 5.16; `config-thresholds.md` control section | A 6-line plan; a list of 3 QNX calls to verify | Small |
| 2. Verify calls | Haiku | The SDP headers, by `grep` | "timer_create: found in `<time.h>`; SIGEV_PULSE_INIT: found in `<sys/siginfo.h>`" or "not found" | Tiny |
| 3. Implement | Sonnet | The plan; `ipc.h`; `config.h`; `armdrv` header | `loop.c`, `law.c`, `timing.c`, `test_law.c` | Medium |
| 4. Run checks | Haiku | — | Test output, last 20 lines | Tiny |
| 5. Review | Opus | The diff and the three files | APPROVE, or up to 8 numbered changes | Small |
| 6. Fix | Sonnet | The review list | A second diff | Small |
| 7. Sign-off | The user | The diff | Yes or no | — |
| 8. Bookkeeping | Haiku | The end-of-task report | Rows in handover, diff, this log | Tiny |

What went right in this shape: Opus spoke twice, briefly. Sonnet did the typing. Haiku did everything mechanical. Nobody reviewed their own work.

What the wrong shape looks like: Opus reads ten documents, writes all three files itself, runs the tests, fixes its own bugs and updates the logs. The same result at several times the cost, with no independent review.

---

# 12. Review checklists for protected modules

Opus uses these when reviewing. They are short on purpose.

## 12.1 `qnx/ctrl/loop.c`

- [ ] No `malloc`, `calloc`, `realloc`, `free` after start-up.
- [ ] No mutex, semaphore or condition variable in the loop body.
- [ ] No `printf`, `fprintf`, `syslog`, file write or socket call in the loop body.
- [ ] No blocking `MsgSend` to a process with lower priority.
- [ ] The heartbeat is a pulse, not a message that waits for a reply.
- [ ] The timing record writes only to a pre-allocated ring buffer.
- [ ] Every array index is bounded.
- [ ] The trajectory sample lookup cannot read past the end.
- [ ] What happens on tick overrun is defined and counted.

## 12.2 `qnx/armdrv/`

- [ ] Every command field is range-checked before it leaves the process.
- [ ] A rejected command is counted and never partially applied.
- [ ] No path exists for another process to bypass the limits.
- [ ] Loss of the plant link results in a safe state and a status flag.
- [ ] Record layouts are packed, versioned and little-endian.

## 12.3 `qnx/safety/`

- [ ] It depends on no process of lower priority to do its job.
- [ ] The stop latches; re-arm needs the operator group.
- [ ] Two missed heartbeats stop the arm.
- [ ] Limits come from `config.h`, not literals.
- [ ] It keeps working if `wfs-tree` is dead.

## 12.4 `qnx/tree/connect.c` and `queue.c`

- [ ] Permission is checked on object, source place and destination place.
- [ ] A refused request causes zero motion.
- [ ] The client is replied to exactly once on every path, including errors and unblock.
- [ ] A client that is killed while waiting is handled (unblock handler).
- [ ] The queue cannot grow without bound.
- [ ] errno values match `filesystem-spec.md`.

## 12.5 `qnx/common/ipc.h` and `shm.h`

- [ ] The version constant was bumped if any layout changed.
- [ ] No pointer is ever sent between processes.
- [ ] Fixed-width integer types only.
- [ ] Every process that includes the header was rebuilt.

---

# 13. Questions and answers

| Question | Answer |
| --- | --- |
| Can Sonnet plan a tiny feature itself? | If the feature is not marked S+O in `features.md` and touches one non-protected file, yes: Sonnet posts the plan and proceeds on the user's yes |
| Can Opus fix a one-line bug it finds during review? | It names the line and the fix; Sonnet or Haiku applies it. This keeps the "no self-approval" rule clean |
| What if only Opus is available in a session? | Say so. Do the planning and review work; leave implementation notes for a Sonnet session. Do not quietly implement |
| What if Haiku is asked to judge something? | It stops and asks |
| Who decides routing disputes? | The user |
| Is a sub-agent ever right? | For cheap parallel searches by Haiku or Sonnet, if the user asks. Never Opus |
| How do I know a session cost too much? | Compare its Ccusage figure with similar rows in section 4.3 |

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `CLAUDE.md` | The short version of the routing and all working rules |
| `roadmap.md` | Which subsystem is built on which day |
| `checklist.md` | What a reviewer verifies |
| `bugs.md` | Where failure patterns are first recorded |
| `prompts.md` | Prompts for the run-time vision and agent models |
| `datasets.md` | The run-time models WorldFS uses |
| `submission.md` | The public "How we built it" text |
