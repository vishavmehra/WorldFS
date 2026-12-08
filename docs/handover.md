# WorldFS — Handover (living context)

| Field | Value |
| --- | --- |
| Document | `docs/handover.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Live. Last updated 2026-12-08 20:45 IST |
| Owner / authority | Whoever ended the last session. **This file wins over any memory tool** |
| Edit policy | Update at the end of every session. Facts only. "Written" is not "done" |
| Related | `CLAUDE.md`, `roadmap.md`, `features.md`, `bugs.md`, `diff.md`, `models.md` |

---

# 0. Purpose

## 0.1 Why this document exists

Every AI session begins with no memory. This file is the bridge. It answers three questions in under two minutes of reading:

1. Where is the project right now?
2. What should I do next?
3. What must I not waste time rediscovering?

## 0.2 What goes wrong without it

| Failure | What it costs |
| --- | --- |
| A new session re-asks questions the user already answered | The user's patience and time |
| A new session redoes finished work | Tokens |
| A new session builds on something that was "written" but never ran | A day, found out late |
| Two sessions hold different beliefs about what is done | Bugs that look like magic |
| A memory tool supplies a stale fact | Silent wrong decisions |

## 0.3 The honesty rule

- **✅ means the acceptance test passed on the user's machine.** Nothing else earns it.
- "Compiles" is 🟡. "Written" is 🟡. "Should work" is ⏳.
- If you did not run it, say "not run".
- If you are unsure, write "unsure" and why.

## 0.4 Authority

If a memory tool (Mem0, mempalace, Cognee, Agent memory, Beads) disagrees with this file, this file is right and the memory entry is stale. Correct the memory tool if you can; never "correct" this file to match it.

---

# 1. Snapshot

| Area | Status | Note |
| --- | --- | --- |
| Idea and name | ✅ | WorldFS, chosen 2026-12-07 |
| Hackathon category | ✅ | Robotics & Medical |
| Design doc (Claude doc, online) | ✅ | "WorldFS: the physical world as a QNX filesystem" |
| Documentation pack | ✅ | 34 of 34 files written, each at least 500 lines (see section 8). Not yet reviewed by the user |
| Git repository | ✅ | Initialised. Phase 0 commits on `main` (tag `phase0` at 62b6d19). No remote yet |
| QNX SDP 8.0 installed | ⏳ | Not confirmed |
| QNX boots in QEMU on this laptop | ⏳ | Not tried |
| MuJoCo installed on host | ⏳ | Not tried |
| Any code | 🟡 | Main c5298da (tag night1-cp3). Host-tested: host-test 69 passed, 0 failed; py-test 115 passed. Not built for QNX |
| Merged lanes | 🟡 | L1 (IK, BUG-001 mitigated; dashboard b5290e3), L2 (planner), L3 (perception, colour), L4 (tracking, coprocessor protocol), L5 (referee), L6 (tree, sanitising), L7 (plant, demo scene), L9 (tools). L10 records. Glue L8 on draft/qnx-unverified |
| Open | 🟡 | Bugs BUG-001 (mitigated), 002 (plant stall, S1), 003, 004, 005. Decisions D-32 to D-100; open questions in MORNING.md |
| Any feature | ⏳ | 0 of 75 P0; 0 of 15 core |
| API keys | ⏳ | None created |
| Video | ⏳ | Nothing recorded |
| Devpost registration | ⏳ | Not confirmed |

Status icons: ✅ verified · 🟡 partial · ⏳ not started · ❌ broken · 🚫 cut.

---

# 2. Honest timeline

Deadline: **2026-12-15 14:00 US Eastern = 2026-12-16 00:30 IST.** Our target: submitted by 2026-12-15 21:00 IST.

| Date (IST) | Target | Actual |
| --- | --- | --- |
| 2026-12-07 | Idea chosen; design doc | ✅ Done |
| 2026-12-08 | Toolchain and skeletons | ❌ Not done. The day went to documentation. **One build day lost** |
| 2026-12-09 | Arm driver and control loop | — |
| 2026-12-10 | Pick and place from plant truth | — |
| 2026-12-11 | Perception | — |
| 2026-12-12 | `mv` end to end | — |
| 2026-12-13 | Trust features | — |
| 2026-12-14 | Demo moments and evidence | — |
| 2026-12-15 | Record and submit by 21:00 | — |

**Consequence of the lost day:** 2026-12-09 must cover both toolchain set-up and the driver and loop skeletons. If set-up takes more than half a day, apply the cut order in `features.md` section 12 at once rather than hoping to catch up.

**Days remaining as of this update:** 7 calendar days, of which 6 are build days and 1 is recording.

---

# 3. Access and set-up checklist

| # | Item | Needed for | Status | Notes |
| --- | --- | --- | --- | --- |
| 1 | myQNX account | Downloading the SDP | ⏳ | Free |
| 2 | QNX Everywhere licence | Using SDP 8.0 | ⏳ | Free, non-commercial |
| 3 | QNX Software Center installed | Installing packages | ⏳ | |
| 4 | SDP 8.0 installed | Building | ⏳ | Note the install path |
| 5 | QEMU target image built with `mkqnximage` | Running | ⏳ | |
| 6 | Linux host (WSL2 or native Ubuntu) | Everything host-side | ⏳ | Decide which (U-04) |
| 7 | Hardware virtualisation for QEMU | Timing | ⏳ | U-04 |
| 8 | Python 3.10+ and `mujoco` | The plant | ⏳ | |
| 9 | Offscreen rendering works | The camera | ⏳ | U-14 |
| 10 | Arm model cloned | The plant | ⏳ | |
| 11 | Scene objects chosen and vetted | The scene | ⏳ | The user vets for logos |
| 12 | Google AI Studio key | Hosted naming | ⏳ | Optional; replay works without |
| 13 | NVIDIA developer key | Hosted common sense | ⏳ | Optional |
| 14 | Local detector weights | Local naming | ⏳ | Optional |
| 15 | `git init`, first commit, remote | Everything | ⏳ | Public repo needed by the deadline |
| 16 | Pre-commit hook installed | Protecting files | ✅ | Active on `main` (`tools/pre-commit`); lane variant in `tools/hooks-lane/` |
| 17 | Devpost registration for this hackathon | Submitting | ⏳ | Confirm |
| 18 | YouTube account for the video | Submitting | ⏳ | |

---

# 4. Unknowns to confirm

IDs match `technical-doc.md` section 12 and `datasets.md` section 13. Fill "Answer" and "Date" when known.

| ID | Question | Answer | Date |
| --- | --- | --- | --- |
| U-01 | Does QNX 8.0 `mv` send one `rename` for two paths under the same resource manager? | unknown | — |
| U-02 | Does a directory resource manager get enough in `rename` to identify the source? | unknown | — |
| U-03 | What does the Developer Desktop file manager send on drag and drop? | unknown | — |
| U-04 | Can QEMU use hardware virtualisation on this laptop (WSL2 or native)? | unknown | — |
| U-05 | What 1 ms timer resolution is available, and how is the tick set in 8.0? | unknown | — |
| U-06 | Are `ham` and the security-policy tools in the free packages? | unknown | — |
| U-07 | Highest priority for a non-root process? | unknown | — |
| U-08 | Does `name_attach` need a specific ability or policy rule? | unknown | — |
| U-09 | Is the spatial-reasoning model on the free tier for this account? | unknown | — |
| U-10 | Does the open-vocabulary detector fit in 6 GB? | unknown | — |
| U-11 | May the repository change between the deadline and judging? | unknown | — |
| U-12 | Does `io_notify` make `tail -f` wake correctly? | unknown | — |
| U-13 | Exact Creative Commons variant of the scanned-objects set? | unknown | — |
| U-14 | Does offscreen rendering work under WSL2 here? | unknown | — |
| U-15 | Which vision-language models on the NVIDIA catalogue are currently free? | Not needed (D-98): NVIDIA not used | 2026-12-08 |
| U-16 | Does the rendered arm show any logo? | unknown | — |
| U-17 | Is the developer solo, or is a teammate building part of this? | unknown | — |
| U-18 | Does "crossed-out" in the tool list mean installed? | assumed yes | 2026-12-08 |

**Day-one must-answers:** U-01, U-02, U-04, U-05, U-14. Each can change the plan.

---

# 5. Next actions

In order. Do not skip ahead.

| # | Action | Model | Done when |
| --- | --- | --- | --- |
| 1 | Install QNX SDP 8.0 (licence step is the user's); record the path in section 13 | The user | `qcc -V` lists an 8.0 target |
| 2 | Batch the CONFIG-REQUEST defines into `qnx/common/config.h` (one pass, lane L1) | Opus plans; Sonnet | `make host-test` still passes; no define left outside config.h |
| 3 | Verify the glue on QNX: build with `qcc`, check every VERIFY marker, boot QEMU | Opus | A QNX shell prompt and each VERIFY marker answered |
| 4 | Put the L16 photoreal assets into the plant (visual geoms only, D-94) | Sonnet | Plant loads the assets; collision and the 50-scene set unchanged |
| 5 | Finish the L15 dashboard design pass (D-90) | Sonnet; Opus reviews | Dashboard shows FAKE on each measurement-like number in fake mode |
| 6 | Dry move in physics: one `mv` through the plant with no arm hardware | Sonnet | Object reaches the destination in the plant; no stop |
| 7 | Answer the open question (MORNING.md item g): real-camera segment, real arm, or neither | The user | Recorded in decisions.md |

**If action 6 answers "no":** stop and tell the user before anything else. The fallback is `wfs mv` plus programs that call `rename` directly, and the demo script changes.

---

# 6. Blockers and risks

| ID | Risk or blocker | Impact | Mitigation | Status |
| --- | --- | --- | --- | --- |
| R-01 | One build day already lost to documentation | Core slice at risk | Apply cut order early; keep sessions to one feature | Open |
| R-02 | `mv` may not send a plain `rename` (U-01) | The headline changes | Day-one stub; `wfs mv` fallback | Open |
| R-03 | QEMU timing poor without hardware virtualisation (U-04) | Weak timing numbers | Native Ubuntu boot; honest reporting | Open |
| R-04 | Models invent QNX calls | Lost hours | `VERIFY` rule; header grep before merge | Open |
| R-05 | Scope: 75 features | Nothing finished | 15-feature core; cut order | Open |
| R-06 | Offscreen rendering fails under WSL2 (U-14) | No camera | Native Ubuntu; or software rendering | Open |
| R-07 | Free model tiers change | Naming fails | Replay mode is the default | Mitigated by design |
| R-08 | A logo appears in the video | Rule breach | Vet every object; unbranded parts made by us | Open |
| R-09 | Token budget runs out | Work stops | Routing in `models.md`; one feature per session | Open |
| R-10 | Prior art exists that we missed | Weaker novelty claim | Re-search before submission; adjust wording | Open |

---

# 7. Feature status

Summary only. Detail is in `features.md`.

| Group | Total | ✅ | 🟡 | ⏳ | 🚫 |
| --- | --- | --- | --- | --- | --- |
| Core slice | 15 | 0 | 0 | 15 | 0 |
| Other P0 | 60 | 0 | 0 | 60 | 0 |
| P1 | 29 | 0 | 0 | 29 | 0 |

Core slice, one line each:

| ID | Feature | Status | Test |
| --- | --- | --- | --- |
| B1 | Mounted world | ⏳ | AT-B1 not run |
| B2 | Property files | ⏳ | AT-B2 not run |
| B3 | Move by `mv` | ⏳ | AT-B3 not run |
| B4 | Meaningful `ls -l` | ⏳ | AT-B4 not run |
| B7 | Correct error codes | ⏳ | AT-B7 not run |
| B8 | Arm driver | ⏳ | AT-B8 not run |
| B9 | 1 kHz control loop | ⏳ | AT-B9 not run |
| B10 | Simulated plant and camera | ⏳ | AT-B10 not run |
| B11 | Geometry perception | ⏳ | AT-B11 not run |
| B12 | Stable identity | ⏳ | AT-B12 not run |
| B13 | Naming by model | ⏳ | AT-B13 not run |
| N1 | Permissions with physical effect | ⏳ | AT-N1 not run |
| N5 | Safety monitor and emergency stop | ⏳ | AT-N5 not run |
| R2 | Timing evidence | ⏳ | AT-R2 not run |
| R5 | Evidence file and docs | ⏳ | AT-R5 not run |

---

# 8. Inventory of documents

| File | Purpose | Read when | Written? |
| --- | --- | --- | --- |
| `CLAUDE.md` | AI entry point | Every session | ✅ |
| `docs/handover.md` | This file | Every session | ✅ |
| `docs/constraints.md` | The blacklist | Every session | ✅ |
| `docs/mental-model.md` | Plain-English logic | First session | ✅ |
| `docs/design-doc.md` | What and why | Before features | ✅ |
| `docs/technical-doc.md` | How | Before code | ✅ |
| `docs/architecture.md` | Component map | Multi-module work | ✅ |
| `docs/flow.md` | Data flow diagrams | Multi-module work | ✅ |
| `docs/filesystem-spec.md` | The `/world` contract | Touching `wfs-tree` | ✅ |
| `docs/features.md` | Feature catalogue | Any feature | ✅ |
| `docs/datasets.md` | Models and data sources | Assets, keys | ✅ |
| `docs/models.md` | AI routing and log | Every task | ✅ |
| `docs/demo.md` | The video plan | Demo work | ✅ |
| `docs/roadmap.md` | Day-by-day plan | Planning | ✅ |
| `docs/competition-rules.md` | Rules digest | Submission | ✅ |
| `docs/decisions.md` | Decision log | "Why is it like this?" | ✅ |
| `docs/checklist.md` | Verify before approving | Reviews | ✅ |
| `docs/testing.md` | Test strategy | Tests | ✅ |
| `docs/config-thresholds.md` | Every tunable number | Tuning | ✅ |
| `docs/business-case.md` | Evidence and markets | Pitch | ✅ |
| `docs/submission.md` | Devpost package | Submission | ✅ |
| `docs/ui-design.md` | Dashboard design | Dashboard | ✅ |
| `docs/assets.md` | Assets and licences | Scene, video | ✅ |
| `docs/performance.md` | Budgets and measurement | Timing | ✅ |
| `docs/dependencies.md` | Approved packages | Installing | ✅ |
| `docs/env.template.md` | Keys explained | Keys | ✅ |
| `docs/bugs.md` | Bug ledger | Bugs | ✅ |
| `docs/diff.md` | Change audit trail | After changes | ✅ |
| `docs/git-recovery.md` | Safe git recipes | Git trouble | ✅ |
| `docs/glossary.md` | One term, one meaning | Naming | ✅ |
| `docs/content.md` | Command, error and rule catalogue | Text changes | ✅ |
| `docs/prompts.md` | Run-time model prompts | Coprocessor, agent | ✅ |
| `docs/user-testing.md` | Testing with people | Before recording | ✅ |
| `qnx-evidence.md` | QNX mechanism map | Submission | ✅ |

---

# 9. How to update this file

At the end of every session:

1. Update the "Last updated" line in the header, with time and time zone.
2. Update section 1 (snapshot) and section 7 (features) with facts.
3. Add a row to section 2 if a day closed.
4. Fill any answered unknown in section 4.
5. Rewrite section 5 (next actions) so the first row is the true next step.
6. Add to section 14 anything learned that would save a later session time.
7. Rewrite section 15 (today's brief).
8. Append to section 16 (session log).

Rules:

- Never delete a row from the unknowns or risks. Mark it answered or closed.
- Never raise a status without naming the test that passed.
- Keep it short. If a section grows past a screen, move history to `diff.md`.

---

# 10. Context a new session needs

So nothing is re-asked.

| Question | Answer |
| --- | --- |
| What is this? | A QNX resource manager that mounts a physical scene as files; `mv` moves an object with a simulated arm |
| Who is building it? | One developer (Vishav) with AI models. Team status: U-17 |
| What is it for? | QNX Global Hackathon 2026, Robotics & Medical |
| Deadline? | 2026-12-16 00:30 IST. Our target 2026-12-15 21:00 IST |
| Real robot? | No. Simulated in MuJoCo on the host |
| Real QNX? | Yes. SDP 8.0 in QEMU x86_64 |
| What may cost money? | Nothing. Free tools and free tiers only |
| What machine? | Windows laptop, RTX 2060 6 GB, 32 GB RAM. Linux via WSL2 or native Ubuntu (undecided) |
| Raspberry Pi 5? | Not owned as far as known. Not planned |
| Preferred language for docs? | Plain English, short sentences |
| What does the user care about most? | Winning; a demo that is fun and also shows business value; honest claims; maximum use of the token budget |
| Which model does what? | Opus plans and reviews; Sonnet implements; Haiku small tasks. `models.md` |
| What must never be claimed? | Certified; guaranteed timing; a real robot; "first ever" |
| What is the product's old name? | "Poltergeist" for a few hours on 2026-12-07. Dropped. Do not use it |
| What are processes called? | `wfs-tree`, `wfs-referee`, `wfs-plan`, `wfs-ctrl`, `wfs-armdrv`, `wfs-safety`, `wfs-scene`, `wfs-eyes`, `wfs-ask` |
| Where is the control folder? | `/world/.wfs/` |

---

# 11. Session protocols

## 11.1 Start of session

1. Read `CLAUDE.md`, this file, `constraints.md`.
2. Say in one line what you understand the task to be and which feature ID it serves.
3. Check section 4 for unknowns that affect the task.
4. Post a plan (format in `CLAUDE.md` 5.3).

## 11.2 End of session

1. Run the checks; paste results.
2. Update this file per section 9.
3. Append to `diff.md`; add a row to `models.md`.
4. Give the end-of-task report.

## 11.3 Half-done task template

```
HALF-DONE TASK
Feature:      <ID>
Plan:         <the approved plan, verbatim>
Done so far:  <files and what works>
Not done:     <what is left>
State:        <branch; last commit; do tests pass?>
Next step:    <one concrete action>
Watch out:    <anything surprising>
```

Current half-done tasks: none.

---

# 12. Status of each system

| System | Exists on disk | Builds for QNX | Runs in QEMU | Host unit tests | Notes |
| --- | --- | --- | --- | --- | --- |
| `common/` | ✅ | ⏳ | — | ✅ | Headers on `main`. Layout test 113 checks, 0 failed (host). Not built for QNX: no `qcc` |
| `wfs-tree` | ⏳ | ⏳ | ⏳ | ⏳ | |
| `wfs-referee` | ⏳ | ⏳ | ⏳ | ⏳ | |
| `wfs-plan` | ⏳ | ⏳ | ⏳ | ⏳ | |
| `wfs-ctrl` | ⏳ | ⏳ | ⏳ | ⏳ | |
| `wfs-armdrv` | ⏳ | ⏳ | ⏳ | — | |
| `wfs-safety` | ⏳ | ⏳ | ⏳ | ⏳ | |
| `wfs-scene` | ⏳ | ⏳ | ⏳ | ⏳ | |
| `wfs-eyes` | ⏳ | ⏳ | ⏳ | ⏳ | |
| `wfs-ask` | ⏳ | ⏳ | ⏳ | — | |
| Plant | ⏳ | — | — | — | Host only |
| Coprocessor | ⏳ | — | — | — | Host only |
| Dashboard | ⏳ | — | — | — | Host only |
| Boot image | ⏳ | — | ⏳ | — | |

---

# 13. Accounts, links and IDs (no secrets)

| Item | Value |
| --- | --- |
| Project folder | `D:\Development\AI ML\WorldFS` |
| Design doc (online) | "WorldFS: the physical world as a QNX filesystem", in the user's Claude artifacts |
| Hackathon page | `qnx.devpost.com` |
| Rules page | `qnx.devpost.com/rules` |
| Repository URL | not created |
| SDP install path | not installed |
| QEMU image path | not built |
| Video URL | not recorded |
| Devpost submission URL | not created |

**Never write a key, token or password in this file.** See `env.template.md`.

---

# 14. Things learned so far

| # | Lesson | Source |
| --- | --- | --- |
| 1 | QNX's own porting guide says much Linux software builds on QNX unchanged; that does not make QNX APIs the same as Linux's | Research, 2026-12-07 |
| 2 | Qnet is discontinued in QNX 8.0; `io-pkt` is replaced | QNX discontinuation notice |
| 3 | Interrupt service routines are gone in 8.0; `ClockPeriod()` can no longer change the tick at run time | QNX migration notes |
| 4 | QNX 8.0 still ships a High Availability Manager and security policies | QNX 8.0 documentation |
| 5 | The resource manager connect table has `rename`, `unlink`, `mknod`, `link`, `readlink`, `open`, `unblock`, `mount`; the I/O table has `read`, `write`, `stat`, `notify`, `devctl`, `chmod`, `chown`, `utime`, `lseek`, `lock`, and more | QNX 8.0 library reference |
| 6 | The organisers say a repo that only names QNX in its README does not qualify; entries must point to files and functions | Hackathon update post |
| 7 | Other entries already publish latency percentiles in QEMU; numbers are expected | Search of public repos |
| 8 | Past QNX judges praised completeness, documentation and product thinking | QNX blog on a university hackathon |
| 9 | Devices-as-files is old (Plan 9); we found no system where perceived objects are files and `rename` causes motion; the search was brief | Research, 2026-12-07 |
| 10 | The user rejects ideas that feel like "a feature"; wants a whole product that is fun and visibly commercial | Conversation |

---

# 15. Today's brief for the next session

> **Goal:** finish the remaining 21 documentation files, then stop writing docs.
> **Then:** `git init`, install the SDP, boot QEMU, and answer U-01 with a stub resource manager.
> **Do not:** start any feature before U-01, U-04 and U-05 are answered.
> **Watch:** one build day is already gone. If the toolchain is not working by midday on 2026-12-09, tell the user and apply the cut order.

## 15.1 Definition of "on track"

| By end of | We are on track if |
| --- | --- |
| 2026-12-09 | QNX boots; a stub `/world` answers `ls`; the arm holds a pose at 1 kHz; U-01 answered |
| 2026-12-10 | The arm picks and places an object whose pose comes from the plant |
| 2026-12-11 | The tree is filled from the camera with named objects |
| 2026-12-12 | `mv` works end to end at least once |
| 2026-12-13 | Refusals, permissions and the emergency stop work |
| 2026-12-14 | Scenes 2 to 5 rehearse at 5 of 5; timing measured |
| 2026-12-15 21:00 | Submitted |

If a row is missed, cut that evening. Do not carry the debt forward.

---

# 16. Session log

Newest first. One entry per session.

| Date (IST) | Model | Goal | Outcome | Left undone |
| --- | --- | --- | --- | --- |
| 2026-12-08 (second session) | Opus | Documentation pack, batches 2 to 4 | 21 more files written: roadmap, competition-rules, decisions, checklist, testing, config-thresholds, business-case, submission, ui-design, assets, performance, dependencies, env.template, bugs, diff, git-recovery, glossary, content, prompts, user-testing, and `qnx-evidence.md`. All 34 files are in the project folder, each at least 500 lines | No code. No `git init`. Nothing technical verified. Section 17 questions unanswered |
| 2026-12-08 20:45 | Opus | Documentation pack, batch 1 | 13 files written to the project folder | 21 files; no code |
| 2026-12-07 23:50 | Opus | Idea search; design and technical doc | WorldFS chosen; online doc written; renamed from an earlier working name; business case added | Everything else |

Template:

```
| YYYY-MM-DD HH:MM | <model> | <goal> | <outcome, factual> | <left undone> |
```

---

# 17. Open questions for the user

| # | Question | Why it matters |
| --- | --- | --- |
| 1 | Are you solo on WorldFS, or is someone else building part of it? | Splitting the plant and dashboard from the QNX side would recover the lost day |
| 2 | WSL2 or native Ubuntu? | Timing and rendering both depend on it |
| 3 | Do you have, or can you borrow, a Raspberry Pi 5? | Real timing numbers |
| 4 | Is the crossed-out tool list the installed list? | `CLAUDE.md` section 7 depends on it |
| 5 | Have you registered on Devpost for this hackathon? | Submission |
| 6 | How many hours a day can you give this until the 15th? | Whether the core slice is realistic |

---

# 18. Day-one experiments, specified

These three small programs answer the unknowns that can change the plan. Each is throwaway code in `scratch/`, not part of the product.

## 18.1 Experiment A: what does `mv` send? (U-01, U-02)

| Item | Detail |
| --- | --- |
| Build | A resource manager of about 60 lines that attaches at `/probe` as a directory, serves two fake sub-directories `a` and `b` each holding one fake entry, and logs every connect and I/O message type it receives with its path fields |
| Run | `mv /probe/a/x /probe/b/`, `mv /probe/a/x /probe/a/y`, `rm -r /probe/a/x`, `cp -r /probe/a/x /probe/b/`, `ls -l /probe/a`, `touch /probe/a/x`, `ln -s /probe/a/x /probe/b/l` |
| Record | For each command: the ordered list of messages received |
| Pass | `mv` across directories produces exactly one rename message that identifies both source and destination |
| If fail | Tell the user at once. Fallback: `wfs mv`, plus programs that call `rename()` directly |
| Model | Opus plans (10 minutes); Sonnet writes; Haiku runs and records |

## 18.2 Experiment B: how good is a 1 ms timer here? (U-04, U-05)

| Item | Detail |
| --- | --- |
| Build | A 40-line program: create a timer that delivers a pulse every 1 ms; at each pulse read the cycle counter; record lateness against the ideal tick into an array; after 60 s print median, 99.9th percentile, maximum |
| Run | Three times: idle; with a CPU-bound loop at low priority; with QEMU started with and without hardware virtualisation |
| Record | The nine sets of numbers, with the QEMU command line used |
| Pass | Worst lateness under 200 microseconds with virtualisation on |
| If fail | Try native Ubuntu instead of WSL2; pin QEMU to cores; otherwise report honest numbers and soften the wording in `demo.md` |

## 18.3 Experiment C: can the plant render? (U-14)

| Item | Detail |
| --- | --- |
| Build | A 30-line Python script: load the arm model, step once, render one colour and one depth image offscreen, save both |
| Pass | Two image files; depth values in plausible metres |
| If fail | Try the other rendering back ends; try native Ubuntu; as a last resort generate depth from the simulator's geometry directly |

## 18.4 Recording results

Write each result into section 4 (the unknown's answer and date), section 14 (what was learned), and `decisions.md` if it changes a design choice.

---

# 19. How to tell the user bad news

Use this shape. Say it early; never bury it in a long report.

```
PROBLEM
What:      <one sentence>
Evidence:  <the output or number>
Impact:    <which feature or demo scene is affected>
Options:   A. <...>   B. <...>
Recommend: <A or B, and why in one sentence>
Need from you: <a decision / nothing>
```

Example:

```
PROBLEM
What:      QEMU has no hardware virtualisation under WSL2 on this laptop.
Evidence:  Timer test: worst lateness 4,100 microseconds (target 200).
Impact:    The timing claim in demo scene 8.
Options:   A. Boot native Ubuntu from a USB drive for timing runs and recording.
           B. Keep WSL2; report the slower numbers honestly; drop "never noticed".
Recommend: A. It costs about an hour and keeps the strongest scene.
Need from you: a decision.
```

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `CLAUDE.md` | Rules and routing |
| `roadmap.md` | The plan this file reports against |
| `features.md` | Feature detail and acceptance tests |
| `bugs.md` | What went wrong and how it was fixed |
| `diff.md` | What changed, commit by commit |
| `models.md` | Who did what |
| `constraints.md` | What not to touch |
