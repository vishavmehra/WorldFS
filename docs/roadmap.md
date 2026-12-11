# WorldFS — Roadmap

| Field | Value |
| --- | --- |
| Document | `docs/roadmap.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. No milestone reached |
| Owner / authority | The user. `handover.md` reports progress against this plan |
| Edit policy | Update when plans change. Record why in `decisions.md`. Never quietly move a date |
| Related | `features.md`, `handover.md`, `models.md`, `walkthrough.md`, `competition-rules.md`, `checklist.md` |

---

# 0. Philosophy

## 0.1 Why this document exists

Seven days, one developer, seventy-five features. Without a plan that says what is built in what order, and what is cut first when time runs out:

- The interesting parts get built and the necessary parts do not.
- Day six arrives with ten half-features and no working `mv`.
- Cutting happens in a panic on the last night, and the wrong things go.

## 0.2 The shape of the plan

| Stage | Meaning | Rule |
| --- | --- | --- |
| **P0-core** | A complete, small, honest product: 15 features | Must ship. Never cut |
| **P0** | Depth and business visibility: 60 more features | Built in priority order; cut in the published order |
| **P1** | The complete product: 29 features | After the deadline |
| **P2** | Ideas | Only if asked |

**Complete beats broad.** A judge who runs the repo and finds five things that all work thinks better of it than one who finds twenty of which eight are broken.

## 0.3 Rules of the road

1. **Vertical first.** Get one thin path from `mv` to motion working before widening anything.
2. **Unknowns first.** The experiments that can change the plan happen on day one.
3. **Cut early.** If a day's exit test fails, cut that evening. Do not carry debt.
4. **Buffer is sacred.** The last day is for recording and submitting. No features.
5. **One feature per session.** Finish, test, log, stop.

---

# 1. Milestones

| ID | Date (IST) | Milestone | Exit criteria |
| --- | --- | --- | --- |
| MS-0 | 2026-12-08 | Documentation pack | All files on disk. *In progress* |
| MS-1 | 2026-12-09 | Ground truth established | QNX boots in QEMU; U-01, U-04, U-05, U-14 answered; a stub `/world` answers `ls`; the arm holds a pose at 1 kHz |
| MS-2 | 2026-12-10 | The arm can do a job | Pick and place of an object whose pose is read from the plant, 5 of 5 |
| MS-3 | 2026-12-11 | The system can see | Tree filled from the camera with stable, named objects |
| MS-4 | 2026-12-12 | The headline works | `mv` end to end with verification and correct errors, at least 4 of 5 |
| MS-5 | 2026-12-13 | It can be trusted | Permissions, emergency stop, staleness, restart; first move 5 of 5 |
| MS-6 | 2026-12-14 | It is a product | Order script, warehouse scenes rehearsed, timing measured, README and evidence file |
| MS-7 | 2026-12-15 21:00 | Submitted | Video public; Devpost form complete; commit tagged |
| MS-8 | 2027-01-14 | Ready for judging | Full P0, if the rules allow changes (U-11); otherwise frozen at MS-7 |

## 1.1 Buffer rule

- The deadline is 2026-12-16 00:30 IST. Our target is 21:00 the evening before: **3.5 hours of buffer.**
- The buffer is for upload failures and form problems. It is not development time.
- Code freeze: 2026-12-15 09:00 IST. After that, only fixes for something that breaks the walkthrough.

---

# 2. Priority lists

## 2.1 P0-core (15) — in build order

| Order | ID | Feature | Day |
| --- | --- | --- | --- |
| 1 | B10 | Simulated plant and camera | 12-09 |
| 2 | B8 | Arm driver | 12-09 |
| 3 | B9 | 1 kHz control loop | 12-09 |
| 4 | R2 | Timing evidence | 12-09 |
| 5 | B1 | Mounted world (static first) | 12-09 |
| 6 | B2 | Property files | 12-10 |
| 7 | B4 | Meaningful `ls -l` | 12-10 |
| 8 | B11 | Geometry perception | 12-11 |
| 9 | B12 | Stable identity | 12-11 |
| 10 | B13 | Naming by model | 12-11 |
| 11 | B3 | Move by `mv` | 12-12 |
| 12 | B7 | Correct error codes | 12-12 |
| 13 | N1 | Permissions with physical effect | 12-13 |
| 14 | N5 | Safety monitor and emergency stop | 12-13 |
| 15 | R5 | Evidence file and docs | 12-14 |

## 2.2 P0 beyond the core — in priority order

Build from the top as time allows. This is also the reverse of the cut order.

| Rank | IDs | Why this rank |
| --- | --- | --- |
| 1 | N3 (verify), N7 (`why`), reduced N2 (payload, capacity, reach) | They make scene 4 of the walkthrough and uphold "the tree never lies" |
| 2 | A5 (containers), W1, W2, W3 | The business scene |
| 3 | N4 (staleness), N6 (audit log) | Trust; needed by scenes 5 and 8 |
| 4 | R6 (replay), C4 (`make start`) | Judges must be able to run it |
| 5 | N10 (restart), R3 (trace), R1 (policy), R4 (boot image) | QNX-specific technology prize |
| 6 | C2 (`wfs` helper), C6 (dashboard) | The video needs them |
| 7 | N8 (modes), A4 (dry run), N9 (queue), N11 (driver limits) | Completeness |
| 8 | M1 (drag; cut, D-136), M4 (agent) | Delight; replaceable by fallbacks |
| 9 | A1, A2 (live streams, events) | Depth |
| 10 | Rest of N2, A3 (rules), A6, A7 | Depth |
| 11 | A8, A9, A10, C3, C7, C8 | Polish |
| 12 | H1 to H7, W4 to W6, C5 | Mostly scripts and docs; Haiku work, can be done in parallel |
| 13 | A11, A12, A13, A14, A15, R7 | Last |

## 2.3 Cut order

Cut from the top when a day's exit test fails. Recorded in `features.md` section 12; repeated here because this is where it is used.

| # | Cut | Keep instead | Cost to the walkthrough |
| --- | --- | --- | --- |
| 1 | M1 graphical drag (cut, D-136) | Terminal file manager or a Python script | Scene 6 is less visual |
| 2 | M4 agent | Nothing | Scene 7 becomes a second user and an inventory query |
| 3 | N10 automatic restart | Manual restart on camera; staleness | Scene 8 slightly weaker |
| 4 | B13 live naming | Replay recordings | None visible |
| 5 | A12 path search | Straight moves at safe height | None in the warehouse scene |
| 6 | A1, A2 | `cat` before and after | Scene 2 slightly weaker |
| 7 | R1 policy, R4 boot image | Start by script; describe the policy | Weaker bonus-prize case |
| 8 | C6 dashboard | The simulator's own viewer and a terminal | Plainer video |
| 9 | W3 camera-checked status | `ls` the tote | Scene 5 slightly weaker |
| 10 | A5 containers | Totes become plain zones on the bench | Scene 5 much weaker. **Last resort** |

**Never cut:** B1, B3, B8, B9, N1, N5, R2, R5. Without them there is no real resource manager, no measured loop, no refusal, no stop and no evidence.

## 2.4 P1 (after the deadline)

Ordered by value for effort. Detail in `features.md` section 9.

| Order | ID | Feature | Why first |
| --- | --- | --- | --- |
| 1 | — | Finish all remaining P0 | Complete the prototype |
| 2 | P1-25 | Codelab | A second prize chance; small effort |
| 3 | P1-13 | Real hardware | The strongest possible evidence |
| 4 | P1-17 | On-target vision | Removes the "AI is off-target" caveat |
| 5 | P1-1, P1-2 | Staging tree and commit | The most impressive next step |
| 6 | P1-5 | Imagination | Fewer failed moves |
| 7 | P1-16 | Mount anywhere | Any OS's file manager |
| 8 | P1-15 | Hive | Multi-site; restores a QNX capability |
| 9 | Rest | — | — |

## 2.5 P2 and "later"

Ideas raised mid-build go in section 9, not into the plan.

---

# 3. Rules for changing the roadmap

| Rule | Why |
| --- | --- |
| A date moves only with a line in `decisions.md` saying why | Slips should be visible |
| A feature moves between P0 and P1 only with the user's yes | Priorities are promises |
| A new feature displaces an existing one of equal size | The total cannot grow |
| A cut is recorded the day it is made | Nobody rebuilds it by accident |
| The cut order is followed unless the user says otherwise | Decisions made calmly beat decisions made at midnight |
| If two days in a row miss their exit test, stop and re-plan with the user | The plan is wrong, not just late |

---

# 4. Day-by-day plan

Times are India Standard Time. Each day has a goal, tasks with a model and a rough share of the day's budget, and an exit test. "O" is Opus, "S" is Sonnet, "H" is Haiku.

## 4.1 Tuesday 2026-12-08 — documentation (in progress)

| Task | Model | Status |
| --- | --- | --- |
| Documentation pack | O | 🟡 |

**Note:** this day was planned for the toolchain. It went to documentation. The toolchain moves to the morning of 12-09.

## 4.2 Wednesday 2026-12-09 — ground truth

**Goal:** know what QNX really does, and have the bottom of the stack running.

| # | Task | Model | Budget | Exit |
| --- | --- | --- | --- | --- |
| 1 | `git init`; first commit; pre-commit hook | H | 2% | Hook trips on a test edit |
| 2 | Install SDP 8.0; build and boot the stock QEMU image | User + H | 5% | A QNX prompt |
| 3 | Experiment B: 1 ms timer lateness, with and without virtualisation | O plan, S write | 8% | U-04, U-05 answered |
| 4 | Experiment A: what `mv` sends to a resource manager | O plan, S write | 10% | U-01, U-02 answered |
| 5 | Experiment C: plant renders colour and depth | S | 5% | U-14 answered |
| 6 | `common/`: `ipc.h`, `prio.h`, `config.h`, `shm.h` | O plan, S, O review | 12% | Compiles for QNX and host |
| 7 | Plant with the arm and the arm UDP bridge | S | 12% | Arm responds to a test command |
| 8 | `wfs-armdrv` with the simulator back end | O plan, S, O review | 15% | AT-B8 |
| 9 | `wfs-ctrl` loop holding a pose; timing ring buffer | O plan, S, O review | 18% | AT-B9 for 60 s |
| 10 | `wfs-tree --static`: a hard-coded tree | O plan, S | 10% | `ls /world` |
| 11 | Bookkeeping | H | 3% | Handover updated |

**Exit test (MS-1):** `ls /world` works; the arm holds a pose with lateness printed; four unknowns answered.
**If behind at 14:00:** skip task 10 until tomorrow morning.
**If U-01 is "no":** stop; tell the user; re-plan scenes 3, 5, 6.

## 4.3 Thursday 2026-12-10 — the arm can do a job

**Goal:** pick and place with poses taken from the plant.

| # | Task | Model | Budget | Exit |
| --- | --- | --- | --- | --- |
| 1 | `kin.c` generated from the arm model; forward kinematics test | O plan, S | 12% | Matches the plant to 0.1 mm |
| 2 | `ik.c` damped least squares | O plan, S, O review | 18% | 1,000 random reachable poses solved |
| 3 | `traj.c` quintic segments under limits | O plan, S | 12% | Limits never exceeded |
| 4 | `grasp.c` top-down grasps; gripper control | S | 12% | Closes on a block |
| 5 | Waypoint pick and place in `wfs-plan`; executed by `wfs-ctrl` | O plan, S, O review | 20% | Moves a block between two given poses |
| 6 | `wfs-scene --truth`: scene from plant ground truth | S | 8% | Scene block filled |
| 7 | B2, B4: property files and `stat` from the scene | S | 12% | AT-B2, AT-B4 (against truth) |
| 8 | Warehouse scene file with our own parts and totes | S | 4% | Loads |
| 9 | Bookkeeping | H | 2% | |

**Exit test (MS-2):** a fixed-sequence pick and place succeeds 5 of 5.
**If behind:** drop task 8 to tomorrow; use blocks.

## 4.4 Friday 2026-12-11 — the system can see

**Goal:** the tree is filled from the camera.

| # | Task | Model | Budget | Exit |
| --- | --- | --- | --- | --- |
| 1 | Frame bridge; `intake.c`, `backproject.c` | S | 10% | Point cloud matches truth |
| 2 | `armmask.c`, `plane.c` | O plan, S | 14% | Table height to 1 mm |
| 3 | `cluster.c`, `fit.c` | O plan, S, O review | 18% | Boxes, cylinders, spheres fitted |
| 4 | `tracker.c`, `names.c`, `relations.c` | O plan, S, O review | 22% | Identities persist; parents correct |
| 5 | Coprocessor server with `replay`; one live mode | S | 14% | A new object is named |
| 6 | `sanitize.c` with hostile tests | S, O review | 5% | Contract test passes |
| 7 | Record answers for the warehouse scene | S | 5% | Replay works offline |
| 8 | Switch the tree from truth to perception | S | 8% | `ls` matches the scene |
| 9 | Bookkeeping | H | 4% | |

**Exit test (MS-3):** `ls -l /world/shelf/upper` shows the right names and masses within 20%; names survive a manual pick and place.
**If behind:** keep `--truth` for positions and use perception only for names; say so in handover; fix tomorrow morning.

## 4.5 Saturday 2026-12-12 — the headline

**Goal:** `mv` end to end.

| # | Task | Model | Budget | Exit |
| --- | --- | --- | --- | --- |
| 1 | Rename handler; request queue; parked clients | O plan, S, O review | 25% | A rename reaches a stub and replies once |
| 2 | Reduced referee: mode, existence, payload, capacity, load | O plan, S, O review | 20% | Unit tests |
| 3 | Placement search | S | 10% | Never overlaps |
| 4 | Wire tree → referee → plan → ctrl → verify | S | 20% | AT-B3 once |
| 5 | Error mapping and `why` | S | 10% | AT-B7 for implemented checks |
| 6 | Verify after move; failure path sets down safely | S, O review | 10% | Forced slip gives `EIO`, tree correct |
| 7 | Rehearse scene 3 | H | 3% | Logged |
| 8 | Bookkeeping | H | 2% | |

**Exit test (MS-4):** `mv` works at least 4 of 5; three refusals return the right errno with zero motion.
**If behind:** this is the day not to cut. Work late on this one if any.

## 4.6 Sunday 2026-12-13 — trust

**Goal:** refusals, permissions, stop, staleness, restart.

| # | Task | Model | Budget | Exit |
| --- | --- | --- | --- | --- |
| 1 | Make scene 3 reliable: 5 of 5 | S, O if stuck | 15% | Rehearsal log |
| 2 | `perm.c`: credentials, three-way check | O plan, S, O review | 15% | AT-N1 |
| 3 | `wfs-safety`: limits, heartbeat, latch; stop file | O plan, S, O review, user | 22% | AT-N5 |
| 4 | Driver limits | S, O review | 6% | AT-N11 |
| 5 | Staleness | S | 6% | AT-N4 |
| 6 | Audit log | S | 5% | AT-N6 |
| 7 | Containers and loaded totes | O plan, S | 12% | AT-A5 |
| 8 | Orders: `.picklist`, `.status` | S | 8% | AT-W1 |
| 9 | Restart via HAM, or a supervisor fallback | S | 8% | AT-N10 |
| 10 | Bookkeeping | H | 3% | |

**Exit test (MS-5):** scenes 3 and 4 rehearse at 5 of 5; the stop works.
**If behind:** cut items 9, then 8 (use `ls`), per the cut order.

## 4.7 Monday 2026-12-14 — product

**Goal:** everything the video and the judges need.

| # | Task | Model | Budget | Exit |
| --- | --- | --- | --- | --- |
| 1 | Order CSV script; scene 5 | H, S | 8% | AT-W2 |
| 2 | `wfs` helper | H | 6% | AT-C2 |
| 3 | Dashboard: 3D view, tree, timing strip, log | S + design skills | 18% | AT-C6 |
| 4 | Timing measurement, 10 minutes idle and loaded | H runs | 5% | `results/timing.csv` |
| 5 | Kernel trace of one `mv` | S | 6% | AT-R3 |
| 6 | Security policy and boot image, if time | O plan, S, O review | 12% | AT-R1, AT-R4 |
| 7 | Scene 6: file manager, or fallback | S | 8% | Rehearsed |
| 8 | Scene 7: `wfs ask`, or fallback | S | 10% | Rehearsed |
| 9 | `make start`; replay mode from a clean clone | H, S | 8% | AT-C4, AT-R6 |
| 10 | README, `qnx-evidence.md`, licence ledger | H, user | 10% | AT-R5 |
| 11 | Final Opus review of protected modules | O | 6% | Approved |
| 12 | Security pass on host services | S + security skills | 3% | Findings logged |

**Exit test (MS-6):** every warehouse scene rehearsed with a chosen primary or fallback; timing numbers written down; a clean clone runs.
**If behind:** cut 6, then 8, then 7 to fallbacks.

## 4.8 Tuesday 2026-12-15 — record and submit

| Time | Task | Who |
| --- | --- | --- |
| 09:00 | Code freeze; tag the commit | User |
| 09:00 to 12:00 | Record all scenes; record narration | User |
| 12:00 to 16:00 | Edit; captions; speed labels | User |
| 16:00 to 17:00 | Checks in `walkthrough.md` 7.4; someone else watches it | User |
| 17:00 to 18:00 | Upload; write the Devpost fields from `submission.md` | User + H |
| 18:00 to 20:00 | `checklist.md` section F; `competition-rules.md` compliance list | User + O |
| 20:00 to 21:00 | Submit. Confirm the submission page shows everything | User |
| 21:00 to 00:30 | Buffer only | — |

**No features today.**

---

# 5. AI budget plan

Shares of the total remaining token budget, to be corrected with real Ccusage figures in `models.md`.

| Block | Share | Opus | Sonnet | Haiku |
| --- | --- | --- | --- | --- |
| 12-09 ground truth | 15% | 3% | 10% | 2% |
| 12-10 motion | 15% | 3% | 11% | 1% |
| 12-11 perception | 17% | 3% | 12% | 2% |
| 12-12 headline | 18% | 4% | 13% | 1% |
| 12-13 trust | 15% | 4% | 10% | 1% |
| 12-14 product | 13% | 2% | 8% | 3% |
| 12-15 submit | 2% | 1% | 0% | 1% |
| Reserve | 5% | — | — | — |

**Guide ratio:** Opus about one fifth of the total, almost all of it plans and reviews. If Opus passes one third on any day, routing has slipped.

---

# 6. Schedule risk register

| ID | Risk | Probability | Impact | Early signal | Response |
| --- | --- | --- | --- | --- | --- |
| R-01 | Toolchain set-up takes most of 12-09 | Medium | High | No QNX prompt by 12:00 | Ask the QNX community channel; meanwhile build host-side pieces |
| R-02 | `mv` does not send a plain rename | Low to medium | Very high | Experiment A | `wfs mv`; re-script the walkthrough |
| R-03 | QEMU timing poor | Medium | Medium | Experiment B | Native Ubuntu; honest numbers |
| R-04 | Inverse kinematics unreliable | Medium | High | Under 95% on random poses | Top-down only; restrict workspace; Opus session |
| R-05 | Perception fails on touching objects | High | Medium | Merged clusters | Space the scene; say so in limits |
| R-06 | Identity swaps | Medium | Medium | Wrong name after a move | Distinct objects in the walkthrough; tighter gate |
| R-07 | The first move is flaky | Medium | Very high | Under 5 of 5 | Bigger object, slower approach, shorter path |
| R-08 | Token budget runs out | Medium | High | Opus share high; long sessions | Enforce routing; one feature per session |
| R-09 | Scope creep | High | High | A feature not in the list is being built | Stop; move to "later" |
| R-10 | Recording day overruns | Medium | High | Not all scenes rehearsed by 12-14 night | Fallbacks pre-chosen; shorter cut |
| R-11 | Laptop or environment failure | Low | Very high | — | Push to the remote every evening |
| R-12 | The developer is exhausted by day five | Medium | High | Errors rising | Sleep beats one more feature |

---

# 7. P0 acceptance at milestones

| Milestone | Tests that must pass |
| --- | --- |
| MS-1 | AT-B8, AT-B9 (60 s), `ls /world` on the static tree |
| MS-2 | Fixed-sequence pick and place 5 of 5; AT-B2, AT-B4 against truth |
| MS-3 | AT-B11, AT-B12 (manual), AT-B13 |
| MS-4 | AT-B3 (4 of 5), AT-B7 (implemented checks) |
| MS-5 | AT-B3 (5 of 5), AT-N1, AT-N5, AT-N4 |
| MS-6 | AT-R2, AT-R5, AT-W2, AT-C4, AT-R6; every warehouse scene rehearsed |
| MS-7 | `checklist.md` section F complete |

## 7.1 If ahead of schedule

Do not invent work. Take the next rank from section 2.2. If all of P0 is done, start the codelab (P1-25).

---

# 8. After the deadline

| Period | Work | Condition |
| --- | --- | --- |
| 2026-12-16 to 2027-01-14 | Finish P0; write the codelab; try real hardware | Only if the rules allow repository changes (U-11). Work on a branch; the submitted tag stays runnable |
| 2027-01-15 to 2027-01-29 | Judging. Be reachable; answer questions promptly | — |
| About 2027-02-04 | Winners announced | — |

---

# 9. "Later" list

Ideas raised mid-build. Not planned. Add freely; build nothing from here without the user's yes.

| Date | Idea | Raised by | Notes |
| --- | --- | --- | --- |
| 2026-12-07 | `/whatif` staging tree with commit | Design session | Now P1-1, P1-2 |
| 2026-12-07 | `/past` time travel | Design session | Now P1-3 |
| 2026-12-07 | Rebuild Qnet as "Hive" | Idea session | Now P1-15 |
| 2026-12-07 | Quotas in kilograms per hour | Design session | Now P1-12 |
| 2026-12-07 | `df` showing free area and load | Design session | `statvfs`, P1 |

Template:

```
| YYYY-MM-DD | <idea> | <who> | <notes> |
```

---

# 9b. Hour-level plan for 2026-12-09

The first build day carries two days' work, so it is planned by the hour. Times are IST.

| Time | Task | Model | Must produce |
| --- | --- | --- | --- |
| 08:00 | `git init`; commit the docs; install the pre-commit hook | Haiku | A first commit |
| 08:15 | Start the SDP install (runs in the background) | User | Download running |
| 08:30 | Experiment C: MuJoCo renders colour and depth | Sonnet | Two image files; U-14 answered |
| 09:15 | Plant: load the arm; step at 1 kHz; UDP bridge skeleton | Sonnet | Arm responds to a test packet |
| 10:30 | SDP installed: build and boot the stock image | User + Haiku | A QNX prompt |
| 10:45 | Experiment B plan (10 minutes), then code | Opus, then Sonnet | Lateness numbers; U-04, U-05 answered |
| 11:45 | Experiment A plan (10 minutes), then code | Opus, then Sonnet | Message lists; U-01, U-02 answered |
| 12:45 | **Checkpoint with the user.** Are the four answers acceptable? | — | Go, or re-plan |
| 13:00 | Break | — | — |
| 13:30 | `common/` headers: plan, write, review | Opus, Sonnet, Opus | Compiles on host and target |
| 14:30 | `wfs-armdrv` with the simulator back end | Opus plan, Sonnet | AT-B8 |
| 16:00 | `wfs-ctrl` holding a pose; timing ring buffer | Opus plan, Sonnet | Arm holds; lateness printed |
| 17:30 | Opus review of the driver and loop | Opus | Approve, or a fix list |
| 18:00 | Fixes | Sonnet | Approved |
| 18:30 | `wfs-tree --static` | Opus plan, Sonnet | `ls /world` |
| 20:00 | Evening test run; commit; push | Haiku | Results committed |
| 20:15 | Handover, diff, models log | Haiku | Updated |

**The 12:45 checkpoint is the most important moment of the week.** If `mv` does not send a rename, or the timer is hopeless, the plan changes there, not on day five.

---

# 9c. Dependency graph of the core slice

```mermaid
flowchart TD
    B10[B10 plant + camera] --> B8[B8 arm driver]
    B8 --> B9[B9 1 kHz loop]
    B9 --> R2[R2 timing evidence]
    B8 --> N5[N5 safety + stop]
    B10 --> B11[B11 geometry]
    B11 --> B12[B12 identity]
    B11 --> B13[B13 naming]
    B1[B1 mounted world] --> B2[B2 properties]
    B1 --> B4[B4 ls -l]
    B12 --> B1
    B9 --> PP[pick and place]
    PP --> B3[B3 mv]
    B12 --> B3
    B1 --> B3
    B3 --> B7[B7 error codes]
    B3 --> N1[N1 permissions]
    N5 --> R5[R5 evidence + docs]
    B7 --> R5
    N1 --> R5
    R2 --> R5
```

Two chains run mostly in parallel until they meet at B3: **motion** (B10 → B8 → B9 → pick and place) and **perception** (B10 → B11 → B12 → B1). That is why day two is motion on plant truth and day three is perception: neither waits for the other.

---

# 9d. Decision points

Moments where the plan forks. Each has a date, a question and what each answer means.

| Date | Question | If yes | If no |
| --- | --- | --- | --- |
| 12-09 12:45 | Does `mv` send one rename? (U-01) | Continue | `wfs mv`; scenes 5 and 6 carry "any program" |
| 12-09 12:45 | Worst lateness under 200 µs with virtualisation? | Continue | Native Ubuntu for timing; or soften the claim |
| 12-09 12:45 | Does the plant render depth? | Continue | Native Ubuntu; or geometric depth |
| 12-09 20:00 | Does the arm hold a pose under torque control? | Continue | Position targets (decision Q-3) |
| 12-10 20:00 | Pick and place 5 of 5? | Continue | Top-down only; smaller workspace; day three starts with a fix |
| 12-11 20:00 | Tree filled from the camera? | Continue | Keep truth for positions; perception for names only |
| 12-12 20:00 | `mv` at least 4 of 5? | Continue | **Stop adding. Everything on 12-13 morning goes to this** |
| 12-13 20:00 | Scenes 3 and 4 at 5 of 5? | Continue to product day | Cut scenes 6 and 7 to fallbacks now |
| 12-14 22:00 | Every scene rehearsed? | Record tomorrow | Record the scenes that work; use the 60-second cut plus extras |

---

# 9e. What each milestone adds to each criterion

| Milestone | Technological implementation | Design | Potential impact | Innovation and AI |
| --- | --- | --- | --- | --- |
| MS-1 | A resource manager exists; a measured loop exists | — | — | — |
| MS-2 | Kinematics and control of our own | — | — | — |
| MS-3 | Perception on QNX; shared memory | Names nobody typed | — | AI populates the tree |
| MS-4 | The full message path | `mv` works; errors are right | — | The central idea is real |
| MS-5 | Safety, permissions, restart | Reasons, modes | Access control, audit | — |
| MS-6 | Trace, policy, timing numbers | Helper, dashboard, docs | The order scene | The agent; the file manager |

A submission made at MS-4 would score on two criteria. At MS-5, three. MS-6 is the first point where all four are carried. That is why product day is not optional polish.

---

# 10. Instructions for AI agents

- Start each session by finding today's row in section 4 and the task you are on.
- Do not start tomorrow's work today unless today's exit test has passed.
- If a task's exit cannot be met, say so before the session ends and name the cut you recommend from section 2.3.
- Never move a date. Propose it; the user decides.
- New ideas go in section 9.
- Report progress against the exit test, not against effort.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `features.md` | What each ID means and its acceptance test |
| `handover.md` | Actual progress against this plan |
| `models.md` | Routing and the real budget figures |
| `walkthrough.md` | What must be ready to record |
| `checklist.md` | Sign-off lists for each milestone |
| `competition-rules.md` | The dates this plan serves |
| `decisions.md` | Why the plan changed, when it does |
