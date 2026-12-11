# WorldFS — Decision Log

| Field | Value |
| --- | --- |
| Document | `docs/decisions.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Active. Latest entry D-148, 2026-12-10 |
| Owner / authority | The user makes decisions. Agents record them |
| Edit policy | **Append only.** Never rewrite a past decision. To change one, add a new entry that supersedes it |
| Related | `design-doc.md`, `technical-doc.md`, `architecture.md`, `constraints.md`, `roadmap.md` |

---

# 0. Purpose

## 0.1 Why this document exists

Code shows what was decided. It never shows why, or what was rejected. Without a record:

- A later session "fixes" a deliberate choice. Someone sees `cp` being refused and helpfully implements it.
- The same argument is had three times.
- A judge asks "why not FUSE on Linux?" and the answer has to be reinvented.
- When a decision turns out wrong, nobody knows what assumption to revisit.

## 0.2 What belongs here

| Belongs | Does not belong |
| --- | --- |
| A choice between real alternatives | A bug fix (that is `bugs.md`) |
| Anything a future reader might want to undo | A routine change (that is `diff.md`) |
| A deliberate exception to a rule | A tunable number's value (that is `config-thresholds.md`), unless the choice of *what to tune* is the decision |
| A scope change: adding, cutting or moving a feature | Opinions with no decision |

## 0.3 How to use it

- Before changing something that looks odd, search this file for it.
- Before proposing an alternative, check the rejected-ideas table (section 4).
- When you make a choice someone could reasonably question, add an entry in the same session.

---

# 1. Decision principles

When a choice is not obvious, apply these in order. The first that separates the options wins.

| # | Principle | Example |
| --- | --- | --- |
| 1 | Obey the rules and tell the truth | Label the simulation; no trademarks |
| 2 | Keep the tree honest | Verify before success |
| 3 | Keep the arm safe | Layers that do not trust each other |
| 4 | Let more existing programs work unchanged | Standard operations with ordinary meanings |
| 5 | Use the QNX mechanism | Resource manager, not a custom socket protocol |
| 6 | Choose what can be finished | Top-down grasps before general grasping |
| 7 | Choose what can be explained in one sentence | Primitives, not learned shape models |
| 8 | Choose what can be measured | A timing ring buffer, not a claim |
| 9 | Choose the smaller change | Extend a table, not a new process |

---

# 2. Entry format

```
## D-xx — <short title>
Date:      YYYY-MM-DD
Status:    accepted | superseded by D-yy | proposed
Area:      product | filesystem | architecture | perception | motion | safety | AI | process | scope | tooling
Context:   <the situation and the forces>
Options:   A. ...   B. ...   C. ...
Decision:  <what we chose>
Why:       <the reasons, citing principles>
Consequences: <what this costs or commits us to>
Revisit if: <the condition that would reopen it>
```

Rules for a good entry:

- Write the options fairly. A rejected option should sound reasonable.
- "Why" must name a reason someone could disagree with, not a tautology.
- "Revisit if" is the most useful field. It tells a future reader when the decision stops being right.

---

# 3. Decisions

## D-01 — Build WorldFS for the QNX hackathon
Date: 2026-12-07 · Status: accepted · Area: product
Context: About forty ideas were considered across AI safety, porting, live update, perception interfaces, security and swarms. The user wanted something that depends on QNX, is fun, and has visible business value.
Options: A. An AI safety layer for robot control. B. An automatic Linux-to-QNX porting tool. C. Live software update for vehicles. D. A fleet of simulated machines. E. The physical world as a filesystem.
Decision: E.
Why: It is built on QNX's signature mechanism, the resource manager, used somewhere QNX engineers would not expect (principle 5). It shows its point in five seconds. It has a clear buyer.
Consequences: We must build perception, motion and a filesystem in a week.
Revisit if: The day-one experiment shows `rename` cannot be received as designed and no fallback is acceptable.

## D-02 — The name is WorldFS
Date: 2026-12-07 · Status: accepted · Area: product
Context: A playful working name was used briefly. The user preferred a name with obvious meaning.
Options: A. A playful name. B. WorldFS.
Decision: B.
Why: It follows the naming habit of real filesystems (`procfs`, `sysfs`), so engineers understand it at once. It says what it is.
Consequences: Process prefix `wfs-`; control folder `.wfs`; helper `wfs`.
Revisit if: A trademark conflict is found.

## D-03 — Category: Robotics & Medical
Date: 2026-12-07 · Status: accepted · Area: product
Options: A. Robotics & Medical. B. Low-level Software. C. Developer Tooling.
Decision: A.
Why: The product is a robot system. The resource managers are the means, not the end.
Consequences: We are judged against other robotics entries.
Revisit if: Never, after submission.

## D-04 — Objects are directories, not regular files
Date: 2026-12-07 · Status: accepted · Area: filesystem
Context: Each object could be a plain file or a directory.
Options: A. Plain file; properties as extended attributes. B. Directory; properties as dot-files inside.
Decision: B.
Why: A tote is both a movable object and a container (principle 4). Dot-files are readable with `cat`; extended attributes need special tools. `ls` shows contents, `ls -a` shows properties.
Consequences: `rm` needs `-r`; standard tools treat objects as directories. See open point OP-1 in the spec.
Revisit if: `rm -r` or file managers behave badly with property files inside objects.

## D-05 — File size is mass in grams
Date: 2026-12-07 · Status: accepted · Area: filesystem
Options: A. Size is the byte length of a description. B. Size is volume. C. Size is mass.
Decision: C.
Why: It makes `du`, `find -size` and the "File too large" error coherent with one rule (principle 4). Mass is what limits the arm.
Consequences: Disk tools round to blocks; exact grams are in `.mass`.
Revisit if: A common tool misbehaves with small sizes.

## D-06 — `cp` and creation in `/world` are refused
Date: 2026-12-07 · Status: accepted · Area: filesystem
Context: Someone will want `cp` to "do something".
Options: A. `cp` triggers a 3D printer or orders stock. B. `cp` silently does nothing. C. Refuse with `EPERM`.
Decision: C.
Why: The tree must never show matter that does not exist (principle 2). A refusal is honest and memorable.
Consequences: Tools that copy-then-delete instead of renaming will fail. That is correct behaviour.
Revisit if: Never for P0. A printer integration would be a separate, explicit feature.

## D-07 — A move reports success only after camera verification
Date: 2026-12-07 · Status: accepted · Area: filesystem
Options: A. Reply when the arm finishes. B. Reply after the camera confirms.
Decision: B.
Why: Principle 2. Scripts chain on exit status.
Consequences: Each move takes one or two frames longer. Invariant I-1.
Revisit if: Never.

## D-08 — Standard errno values, with a separate `why` file
Date: 2026-12-07 · Status: accepted · Area: filesystem
Options: A. Custom error codes. B. Standard errno only. C. Standard errno plus a human-readable reason file.
Decision: C.
Why: Programs need standard codes (principle 4). People need numbers and reasons. Custom codes would break every existing tool.
Consequences: Several physical causes share one errno (`ENOSPC` covers capacity, load, fit and stability). The `why` file disambiguates.
Revisit if: A script needs to tell those causes apart programmatically; then add a machine-readable line to `why`.

## D-09 — Nine separate processes
Date: 2026-12-07 · Status: accepted · Area: architecture
Options: A. One process with threads. B. Three processes (interface, logic, control). C. One process per responsibility.
Decision: C.
Why: Crash isolation is the warehouse's proof of the microkernel (principle 5). Each process is small enough to review. Priorities are per process.
Consequences: More message definitions; version fields on everything; a start order.
Revisit if: Message overhead between tree, referee and planner proves a problem (unlikely at human request rates).

## D-10 — The referee is a process, not a library
Date: 2026-12-07 · Status: accepted · Area: architecture
Options: A. Link the checks into `wfs-tree`. B. A separate `wfs-referee`.
Decision: B, provisionally (AQ-1).
Why: A bad rule file or a bug in a check must not take down the filesystem. Clearer story.
Consequences: One extra message round trip per write.
Revisit if: By 2026-12-12 the extra process is costing build time we do not have. Then link the pure `checks.c` into the tree and note it here.

## D-11 — Shared memory with a sequence lock for the scene
Date: 2026-12-07 · Status: accepted · Area: architecture
Options: A. Every reader asks `wfs-scene` by message. B. Shared memory with a mutex. C. Shared memory with a sequence lock, one writer.
Decision: C.
Why: Readers never block the writer and never take a kernel lock. The safety monitor can read it without risk.
Consequences: Readers must retry on a torn read. The block has a fixed maximum size (64 objects).
Revisit if: The scene outgrows the fixed size.

## D-12 — Geometry on QNX; naming off-target
Date: 2026-12-07 · Status: accepted · Area: perception
Options: A. All vision on a GPU machine. B. All vision on QNX. C. Split.
Decision: C.
Why: Control and physics must not depend on a network or a GPU (principle 3). Large models cannot run in QEMU. "Models advise, geometry decides."
Consequences: We must say plainly that large models run off-target.
Revisit if: A small on-target detector is ready (P1-17).

## D-13 — Primitive shapes (box, cylinder, sphere)
Date: 2026-12-07 · Status: accepted · Area: perception
Options: A. Full meshes. B. Learned shape models. C. Fitted primitives.
Decision: C.
Why: Stability, grasp and collision checks are simple and explainable on primitives (principles 6, 7). The warehouse objects are well approximated.
Consequences: Odd shapes are handled poorly; we mark them ungraspable.
Revisit if: A buyer's parts are not primitive-like.

## D-14 — Geometric planning, not learned policies
Date: 2026-12-07 · Status: accepted · Area: motion
Options: A. A learned vision-language-action model. B. A motion-planning framework. C. Our own inverse kinematics, waypoints and RRT-Connect.
Decision: C.
Why: Explainable, measurable, no large dependency, no training (principles 6, 7, 8). "No robotics framework" is a claim we can make.
Consequences: We write and test kinematics ourselves.
Revisit if: Inverse kinematics is still unreliable on 2026-12-11; then restrict the workspace rather than add a framework.

## D-15 — Simulated arm in MuJoCo, behind `/dev/arm0`
Date: 2026-12-07 · Status: accepted · Area: motion
Options: A. Buy a small arm. B. Simulate on the host. C. Simulate on QNX.
Decision: B, with the driver interface designed so hardware is a back-end swap.
Why: No hardware cost or delivery risk; the rules allow QEMU with no hardware. The device boundary keeps the QNX side honest.
Consequences: Everything says "simulated". Link timing is not real-time; lock-step for tests.
Revisit if: Hardware becomes available after the deadline (P1-13).

## D-16 — Five safety layers that do not trust each other
Date: 2026-12-07 · Status: accepted · Area: safety
Options: A. One thorough check in the planner. B. Layers: permissions, referee, planner, driver limits, independent monitor.
Decision: B.
Why: A bug in one layer must not reach the motors (principle 3).
Consequences: Limits are stated in more than one place; they come from one header.
Revisit if: Never.

## D-17 — The emergency stop is a file
Date: 2026-12-07 · Status: accepted · Area: safety
Options: A. A dedicated command. B. A signal. C. Writing `1` to `.wfs/estop`.
Decision: C.
Why: Works from any terminal, script or remote login with no client (principle 4). The write inherits the caller's priority (principle 5).
Consequences: Anyone who can traverse `.wfs` can stop the arm. That is intended. Re-arming is restricted.
Revisit if: Never. A physical stop is still required on real hardware.

## D-18 — The product must run with no model reachable
Date: 2026-12-07 · Status: accepted · Area: AI
Options: A. Require a hosted API. B. Require a local GPU. C. Replay recordings by default; hosted and local as options.
Decision: C.
Why: Judges must be able to run it. Free tiers change. A site may forbid uploads.
Consequences: We maintain recordings; unknown objects are treated as fragile.
Revisit if: Never.

## D-19 — The language agent gets no robot API
Date: 2026-12-07 · Status: accepted · Area: AI
Options: A. Give the model a tool schema for robot actions. B. Give it only the directory listing and let it write shell.
Decision: B.
Why: The point is that it needs none. It then passes the same permissions and physics as a person.
Consequences: The agent can only do what a shell user can.
Revisit if: Never.

## D-20 — Model routing: Opus plans and reviews, Sonnet implements, Haiku does small tasks
Date: 2026-12-08 · Status: accepted · Area: process
Context: The user wants the token budget maximised.
Options: A. Use the strongest model for everything. B. Use the cheapest that works, ad hoc. C. Written routing.
Decision: C, as specified by the user: Opus only as main agent, only for planning, review, hard reasoning and repeated errors.
Why: Opus tokens are best spent on judgement. No model should approve its own work.
Consequences: More hand-offs; task cards in `models.md`.
Revisit if: Hand-off overhead exceeds the saving, judged from Ccusage figures.

## D-21 — Zero third-party libraries on the QNX side for P0
Date: 2026-12-08 · Status: accepted · Area: tooling
Options: A. Port a maths library and a JSON library. B. Write the small amount needed.
Decision: B.
Why: A judge builds from the SDP alone. Every port is a schedule risk.
Consequences: A minimal JSON reader for the coprocessor reply; our own 3D maths.
Revisit if: P1 on-target vision (ONNX Runtime).

## D-22 — Warehouse scene is a parts-kitting bench
Date: 2026-12-07 · Status: accepted · Area: product
Context: The first scene idea was fruit and a bowl. The user asked for visible business value while keeping it fun.
Options: A. A kitchen table. B. A laboratory rack. C. A kitting bench with order totes.
Decision: C, keeping one apple for a light moment.
Why: Rigid, separate objects; an obvious business mapping (order = directory); each awkward item triggers a rule a real site needs.
Consequences: We model our own unbranded parts.
Revisit if: Never for the hackathon.

## D-23 — Documentation before code, costing one build day
Date: 2026-12-08 · Status: accepted · Area: process
Context: The user asked for a full documentation pack on 2026-12-08, the day planned for the toolchain.
Options: A. Start coding; document later. B. Write the pack first.
Decision: B, by the user's instruction.
Why: Many AI sessions will build this; they need a shared source of truth.
Consequences: Six build days instead of seven. The cut order may be needed early. Recorded as risk R-01.
Revisit if: The toolchain is not working by midday on 2026-12-09.

## D-24 — Fifteen-feature core slice
Date: 2026-12-07 · Status: accepted · Area: scope
Options: A. Aim for all of P0. B. Define a minimum that still scores on every criterion.
Decision: B: B1, B2, B3, B4, B7, B8, B9, B10, B11, B12, B13, N1, N5, R2, R5.
Why: They give a real resource manager, a measured loop, a refusal, a stop and the evidence file.
Consequences: Everything else is cut in a published order.
Revisit if: Never shrink it. Grow it only if ahead.

## D-25 — Apache-2.0 licence
Date: 2026-12-08 · Status: accepted · Area: tooling
Context: The rules require a visible open-source licence.
Options: A. MIT. B. Apache-2.0. C. GPL.
Decision: B.
Why: Permissive, includes a patent grant, and matches the licences of the simulator and several models we depend on. A copyleft licence would complicate a later commercial path.
Consequences: Dependencies under AGPL or research-only terms are excluded.
Revisit if: Never for the hackathon.

## D-26 — Dashboard with no framework and no build step
Date: 2026-12-08 · Status: accepted · Area: tooling
Options: A. A component framework with a bundler. B. One HTML file with plain CSS and JavaScript.
Decision: B.
Why: A judge can open it. No package tree, no supply-chain risk, no build to break on recording day. The dashboard is display only.
Consequences: The 3D view is hand-written WebGL or a small single-file library vendored with its licence.
Revisit if: The dashboard grows into a product surface (P1).

## D-27 — Persisted data is plain text
Date: 2026-12-08 · Status: accepted · Area: architecture
Context: The name table, audit log and rules must survive restarts.
Options: A. A binary format. B. An embedded database. C. Text files.
Decision: C.
Why: Readable with `cat`; diffable; no dependency; consistent with the product's own idea.
Consequences: Writes are whole-file with an atomic rename, or append-only.
Revisit if: The audit log's size becomes a problem.

## D-28 — Tests run the plant in lock-step
Date: 2026-12-08 · Status: accepted · Area: process
Options: A. Real-time plant for tests. B. A plant that advances one step per command packet.
Decision: B for tests; real-time only for the walkthrough.
Why: Results must not depend on laptop load. A flaky test wastes sessions.
Consequences: Timing tests are separate and measure only the QNX side's own loop.
Revisit if: Never.

## D-29 — Stock parts are modelled by us; scanned objects only when unbranded
Date: 2026-12-08 · Status: accepted · Area: product
Context: The video may not show third-party trademarks; scanned object sets include retail products.
Options: A. Use scanned objects freely and blur logos. B. Make our own simple parts; use scanned objects only after vetting.
Decision: B.
Why: No licence or trademark question; simple shapes suit primitive fitting.
Consequences: Less visual realism. One scanned fruit for colour.
Revisit if: Never for the video.

## D-30 — The world starts in `observe` mode and the safety latch starts stopped
Date: 2026-12-08 · Status: accepted · Area: safety
Options: A. Start ready to act. B. Start read-only and stopped; an operator enables both.
Decision: B.
Why: Nothing should be able to move at boot without a deliberate act. A read-only start is also a complete, safe product (a camera-only digital twin).
Consequences: Two extra commands before the first move; `make start` issues them.
Revisit if: Never.

---

# 4. Rejected ideas

So they are not proposed again without new information.

| Idea | Rejected because | Would reconsider if |
| --- | --- | --- |
| FUSE on Linux, then "port" | FUSE is not QNX's mechanism; the story and the criteria are about QNX | Never |
| A custom command (`worldfs move ...`) as the main interface | Breaks "nothing new to learn" | Never as the main interface |
| A REST API as the main interface | Same; and needs a client | As a P1 bridge |
| ROS on QNX | A large port; "no robotics framework" is a selling point | P1 bridge |
| A learned manipulation policy | Training, GPU, unexplainable failures | Never for P0 |
| Running the large vision model inside QEMU | Far too slow | A small on-target model in P1 |
| A database for the scene | Files are the point; shared memory is faster | Never |
| A web app instead of a terminal | The terminal is the proof | The dashboard is display only |
| `cp` that triggers manufacturing | Dishonest tree; scope | A separate explicit feature |
| Objects as plain files with extended attributes | Totes; tool support | — |
| One big process | No isolation story | — |
| Writing `.pose` to move an object | Two ways to do one thing; position is measured, not declared | — |
| Multiple arms in P0 | Scope | P1-14 |
| A mobile base | Scope | P1-8 |
| Voice as a P0 feature | Scope; noise in a video | P1-24 |
| Cloth, liquids, transparent objects | Open research | — |
| Claiming hard real-time guarantees | Not true in QEMU | Real hardware and proper analysis |
| A kitchen and fruit as the main scene | Reads as a toy | Kept as one apple |
| A playful product name | The user preferred a meaningful one | — |

---

# 5. How to use the log

| Situation | Do |
| --- | --- |
| You want to change something recorded here | Add a new entry that supersedes the old one. Set the old one's status to "superseded by D-yy" (the only edit allowed to an old entry) |
| You made a choice during implementation | Add an entry before the session ends |
| You are unsure whether something is a decision | If a reasonable person might undo it, it is |
| A decision's "revisit if" has come true | Tell the user; propose a new entry |
| You disagree with a decision | Say so with a reason; do not act against it |

## 5.1 Index by area

| Area | Decisions |
| --- | --- |
| Product | D-01, D-02, D-03, D-22 |
| Filesystem | D-04, D-05, D-06, D-07, D-08 |
| Architecture | D-09, D-10, D-11 |
| Perception | D-12, D-13 |
| Motion | D-14, D-15 |
| Safety | D-16, D-17 |
| AI | D-18, D-19 |
| Process | D-20, D-23 |
| Tooling | D-21 |
| Scope | D-24 |

## 5.2 Index by feature

| Feature | Decisions that shaped it |
| --- | --- |
| B1, B2, B4 | D-04, D-05 |
| B3 | D-07, D-09 |
| B7, N7 | D-08 |
| B8, B9 | D-15 |
| B11 to B13 | D-12, D-13, D-18 |
| N2 | D-10, D-13 |
| N5 | D-16, D-17 |
| M4 | D-19 |
| M7 | D-06 |

---

# 6. Open questions that will become decisions

| ID | Question | Options | Needed by | Depends on |
| --- | --- | --- | --- | --- |
| Q-1 | If `mv` does not send one rename, what is the primary command? | `wfs mv`; a wrapper named `mv` earlier in the path; only programs that call `rename` | 2026-12-09 | U-01 |
| Q-2 | WSL2 or native Ubuntu as the host? | WSL2 (convenient); native (timing, rendering) | 2026-12-09 | U-04, U-14 |
| Q-3 | Torque control or position control at the driver? | Torque with gravity compensation (the design); position targets to the simulator's own servos (simpler) | 2026-12-09 | First loop test |
| Q-4 | Name service or fixed channels? | `name_attach`; IDs passed at start | 2026-12-09 | U-08 |
| Q-5 | End of file versus streaming on property reads | See spec OP-2 | 2026-12-13 | Test with `tail` |
| Q-6 | Which hosted model, if any, for naming? | The spatial-reasoning model; a general vision-language model; local only | 2026-12-11 | U-09, U-10 |
| Q-7 | HAM or our own supervisor? | HAM; a parent process | 2026-12-13 | U-06 |
| Q-8 | Dashboard 3D view: our own WebGL, or the simulator's viewer captured? | Own (consistent look); viewer (free) | 2026-12-14 | Time |
| Q-9 | Is the referee merged into the tree? | See D-10 | 2026-12-12 | Time |
| Q-10 | Does a teammate take the host side? | — | 2026-12-09 | U-17 |

---

# 7. Later decisions (append below)

Add new entries here, continuing the numbering from D-31.

<!-- Append new decisions under this line. Do not edit entries above. -->


## D-32 — File names follow technical-doc section 2
Date:      2026-12-08
Status:    accepted
Area:      architecture
Context:   The master prompt and technical-doc section 2 gave different names for the same modules. Decided by Opus on the user's behalf during the overnight build.
Options:   A. The master prompt's synonyms. B. technical-doc section 2's names.
Decision:  B. fk.c -> qnx/plan/kin.c (ik.c stays); track.c -> qnx/scene/tracker.c; relate.c -> qnx/scene/relations.c; reason.c -> qnx/referee/why.c; qnx/eyes/geom/* -> qnx/eyes/{backproject,armmask,plane,cluster,fit}.c with qnx/eyes/geom.h; tree/names.c -> qnx/scene/names.c; mat* -> qnx/common/math3d.c/h and matn.c/h. Master-prompt names stay where the doc has none (resolve.c, perm_logic.c, queue_logic.c, props.c, events.c, audit.c, conf.c, logring.c, scene_model.c, mass.c, path.c, segments.c).
Why:       technical-doc is the design authority; one name per file.
Consequences: Lanes use the technical-doc names. Any old master-prompt name in a lane brief is wrong.
Revisit if: technical-doc section 2 is revised.

## D-33 — The protected shared headers were written under the master prompt's authority
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   config.h, ipc.h, shm.h and prio.h were created tonight: Opus plan, Sonnet implementation, Opus line-by-line review (APPROVE WITH NITS). They were committed on main before the pre-commit hook was installed.
Options:   Not recorded in the brief.
Decision:  Accept the headers as committed (62b6d19) and record them as the one-time bootstrap.
Why:       The hook blocks protected files and --no-verify is forbidden, so this is the only route that does not bypass the hook.
Consequences: The history of these four files has no hook check. Later changes go through the hook and Opus review.
Revisit if: A later review finds a defect in a shared header.

## D-34 — Lane hook variant with a worktree-scoped allow key
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   Lanes L6 and L8 must write protected files without --no-verify. Opus reviews every such change.
Options:   Not recorded in the brief.
Decision:  tools/hooks-lane/pre-commit is the canonical hook, except that a worktree-scoped git config key wfs.allowProtected lets the named protected files through with a printed notice. It is set only in the L6 worktree (qnx/eyes/sanitize.c) and the L8 worktree (ctrl, armdrv, safety and tree glue). main never has it.
Why:       Those lanes must write protected files without --no-verify, and the notice keeps each pass visible.
Consequences: Any commit in those worktrees can pass the protected-file check. Opus must review every such commit.
Revisit if: The key is found on main, or a lane needs it outside L6 and L8.

## D-35 — Shared layouts: uint32_t enums, explicit padding, pinned sizes
Date:      2026-12-08
Status:    accepted
Area:      architecture
Context:   Shared-memory and message structs are read by processes built for x86_64 and aarch64le.
Options:   Not recorded in the brief.
Decision:  Enums are stored as uint32_t. Padding is written as _padN fields. Every size is pinned by _Static_assert: object 256 bytes, place 184, pose 56, scene block 22,296.
Why:       Identical bytes on both targets (checklist C3 and C4).
Consequences: Adding a field changes a pinned size and forces a version bump (section 4.5 of CLAUDE.md).
Revisit if: A target ABI is found to differ from the assumed layout.

## D-36 — HOLD_NOTIFY is a pulse, not an acknowledged message
Date:      2026-12-08
Status:    accepted
Area:      architecture
Context:   technical-doc 4.2 lists HOLD_NOTIFY as a message with an ack.
Options:   A. A message with an ack, as 4.2 lists. B. A pulse with no reply (WFS_PULSE_HOLD; value = held bit plus object id).
Decision:  B.
Why:       technical-doc 4.3 forbids wfs-ctrl from blocking on a slower process.
Consequences: The 4.2 table is wrong on this row; the doc needs a fix.
Revisit if: The held state needs a reply that a pulse cannot carry.

## D-37 — Two new message types: rename and setattr
Date:      2026-12-08
Status:    accepted
Area:      architecture
Context:   The spec needs a user rename and chmod/chown. The 4.2 message table has neither.
Options:   Not recorded in the brief.
Decision:  Add WFS_MSG_RENAME_REQ (tree to scene, user rename, architecture 6.1) and WFS_MSG_SETATTR_REQ (tree to scene, chmod/chown, FS-36 and FS-39).
Why:       The spec requires both, and the table omits them.
Consequences: ipc.h grows; the message version rules in CLAUDE.md section 4.5 apply.
Revisit if: The spec drops chmod/chown or user rename.

## D-38 — The plant frame header is 104 bytes
Date:      2026-12-08
Status:    accepted
Area:      perception
Context:   technical-doc 6.4 says "16-byte header", but its listed fields do not fit in 16 bytes.
Options:   Not recorded in the brief.
Decision:  The header is 104 bytes. It carries magic, version, encodings, size, sequence, time, lengths, the intrinsics and the camera pose, so wfs-eyes needs no calibration file.
Why:       The listed fields do not fit in 16 bytes, and a self-describing frame removes a calibration file that could go stale.
Consequences: technical-doc 6.4 needs correcting (doc nit in MORNING.md).
Revisit if: A calibration file becomes necessary for a real camera.

## D-39 — Trajectories pass by handle through a shared buffer
Date:      2026-12-08
Status:    accepted
Area:      architecture
Context:   technical-doc 4.3 says trajectories pass by handle. Messages must stay small.
Options:   Not recorded in the brief.
Decision:  wfs_traj_buf_t at /wfs_traj: 2 slots of 20,000 samples (20 s at 1 kHz), 7,040,056 bytes.
Why:       Passing by handle keeps messages small, as 4.3 requires.
Consequences: The buffer size is fixed at start-up. Plans longer than 20 s must be split.
Revisit if: A plan needs more than 20 s of samples.

## D-40 — Unit-test harness is tests/unit/ut.h
Date:      2026-12-08
Status:    accepted
Area:      tooling
Context:   The master prompt names ut.h as the test harness.
Options:   Not recorded in the brief.
Decision:  tests/unit/ut.h provides CHECK, CHECK_NEAR, CHECK_EQ_INT, CHECK_STR_EQ and UT_DONE.
Why:       The master prompt names it, so no second framework is needed.
Consequences: Tests depend only on this 35-line header.
Revisit if: A test needs a feature the header lacks.

## D-41 — Host build uses mingw32-make, and tests declare their sources
Date:      2026-12-08
Status:    accepted
Area:      tooling
Context:   There is no `make` on the developer's PATH on Windows.
Options:   Not recorded in the brief.
Decision:  GNU make runs as mingw32-make. Each test names its linked sources on a `// SOURCES:` first line. host-test prints one summary line.
Why:       Lanes never need to edit the Makefile to add a test.
Consequences: A test with a wrong SOURCES line fails to link, which is visible at once.
Revisit if: A test needs a build step beyond linking its sources.

## D-42 — Lane L10 works on its own branch
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   Ten agents share one machine.
Options:   A. Commit directly to main. B. Commit to lane/L10, which Opus merges.
Decision:  B.
Why:       Only Opus writes main, so ten agents cannot race on it.
Consequences: Opus must merge every lane branch.
Revisit if: The lanes are run in sequence rather than in parallel.

## D-43 — Replay mode uses the prompts.md section 7 line protocol
Date:      2026-12-08
Status:    accepted
Area:      AI
Context:   technical-doc 6.3 specifies an HTTP JSON contract. The master prompt names a line protocol.
Options:   A. technical-doc 6.3 HTTP JSON. B. The prompts.md section 7 line protocol.
Decision:  B for tonight's replay mode.
Why:       The master prompt names it, and the HTTP contract can wrap it later.
Consequences: The coprocessor speaks a different wire format from the final design until the wrapper exists.
Revisit if: The HTTP contract is needed for the walkthrough.

## D-44 — Pure files may include standard and common headers only
Date:      2026-12-08
Status:    accepted
Area:      tooling
Context:   Pure-logic files must build on the host. QNX headers would break that.
Options:   Not recorded in the brief.
Decision:  Pure files may include the C standard headers stdint, stddef, stdbool, string, math, float, limits, errno, ctype, stdio (for snprintf), stdlib (for strtod, strtol, qsort) and stdatomic (for the seqlock), plus qnx/common headers. Never a QNX header.
Why:       The master prompt's rule. tools/check_includes.sh enforces the list.
Consequences: A pure file that needs a QNX call belongs in a glue file.
Revisit if: A pure module needs a standard header not on the list.

## D-45 — Shared venv and arm model are set up in Phase 0
Date:      2026-12-08
Status:    accepted
Area:      tooling
Context:   L1 needs NumPy and the arm model for gen_kin.py. Git worktrees do not share ignored files.
Options:   A. Lane L7 sets them up. B. Phase 0 sets them up in the main folder.
Decision:  B. The shared .venv (Python 3.12.10 with mujoco 4.1.0, numpy 2.5.5, PyYAML 6.0.4 and Pillow 13.0.0; pytest 9.2.0 for development) and the arm model are in the main folder. Lanes use absolute paths into it.
Why:       Lanes cannot see each other's ignored files, and one shared install avoids ten installs.
Consequences: Lanes depend on the main folder existing. Nothing is installed by lanes.
Revisit if: Lanes move to separate machines.

## D-46 — Contract tests grep whole files, and match digits in names
Date:      2026-12-08
Status:    accepted
Area:      tooling
Context:   The first draft of the forbidden-call contract checked only the loop body.
Options:   A. Check the loop body. B. Check the whole of loop.c, monitor.c and limits.c.
Decision:  B. c_no_linux_calls matches names with digits (epoll_create1, inotify_init1, signalfd4).
Why:       Simpler and stricter, and it matches the canonical hook's check 2.
Consequences: A helper placed in one of these files cannot call a forbidden name, even outside the loop.
Revisit if: A legitimate name in these files is blocked, and the fix is a rename, not a relaxed check.

## D-47 — host/plant/models/ is gitignored and fetched by script
Date:      2026-12-08
Status:    accepted
Area:      tooling
Context:   The arm model's meshes are up to about 4 MB each. No file over 1 MB may enter git.
Options:   Not recorded in the brief.
Decision:  host/plant/models/ is gitignored. The arm model is fetched by a script run as `make models`.
Why:       It keeps the 1 MB limit and the repository small.
Consequences: A fresh clone must run `make models` before the plant starts.
Revisit if: The model is needed offline in the submission.

## D-48 — The arm model licence is Apache-2.0
Date:      2026-12-08
Status:    accepted
Area:      tooling
Context:   docs/datasets.md gives the licence of the fetched arm model as BSD-3-Clause. The fetched LICENSE file says Apache-2.0.
Options:   A. Keep the datasets.md claim. B. Record the file's licence.
Decision:  B. The LICENSE is copied to assets/LICENSES/ (franka_emika_panda-LICENSE).
Why:       Record the actual licence, not the doc's.
Consequences: datasets.md needs a fix (doc nit in MORNING.md, for the user).
Revisit if: The upstream licence changes.

## D-49 — Frozen interfaces let lanes code before L1 lands
Date:      2026-12-08
Status:    accepted
Area:      architecture
Context:   Lanes L2 to L5 depend on the kinematics and math interfaces that L1 implements.
Options:   Not recorded in the brief.
Decision:  qnx/common/math3d.h (static inline basics), qnx/plan/kin.h and qnx/plan/ik.h were written by Opus in Phase 0 and are frozen.
Why:       This removes the main cross-lane dependency.
Consequences: Changing these headers needs Opus approval and a version review.
Revisit if: L1 finds an interface that cannot be implemented as written.

## D-50 — Time parametrisation is quintic rest-to-rest per segment
Date:      2026-12-08
Status:    accepted
Area:      motion
Context:   The master prompt says trapezoidal. technical-doc section 2 names traj.c.
Options:   A. Trapezoidal profile, as the master prompt says. B. Quintic rest-to-rest per path segment, as technical-doc 2 names.
Decision:  B.
Why:       A trapezoid has unbounded jerk at its corners and would break the jerk limit in the 1 kHz limit test. The quintic honours the speed, acceleration and jerk limits.
Consequences: The master prompt and technical-doc disagree; the nit is in MORNING.md.
Revisit if: The quintic cannot meet the cycle time on the target.

## D-51 — Path and RRT planners take callbacks
Date:      2026-12-08
Status:    accepted
Area:      motion
Context:   qnx/plan/path.c and rrt.c need collision checks and a clock. Both must stay host-testable.
Options:   Not recorded in the brief.
Decision:  path.c and rrt.c take collision checks as callbacks. rrt.c also takes a clock callback.
Why:       They stay pure and testable on the host, without kin or OS clocks.
Consequences: Callers must supply the callbacks. Tests supply stubs.
Revisit if: The callback cost shows up in the planning budget.

## D-52 — Tunables a lane needs go through CONFIG-REQUEST defines
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   config.h is frozen and protected tonight. Lanes sometimes need a tunable that it lacks.
Options:   Not recorded in the brief.
Decision:  A lane puts `#define WFS_<AREA>_<NAME> <value> /* CONFIG-REQUEST: move to config.h */` in its own module header. Opus batches these into config.h once, through lane L1.
Why:       config.h is frozen tonight, and this avoids editing it from ten lanes.
Consequences: Some values live outside config.h until the batch lands.
Revisit if: The batch is not done before the final review.

## D-53 — Lane subagents do not edit docs
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   Ten lane branches would conflict on the shared docs.
Options:   Not recorded in the brief.
Decision:  Lane subagents do not edit docs/. L10 records bugs and decisions from their reports.
Why:       This avoids merge conflicts across ten branches.
Consequences: Lane reports must carry bugs and decisions in full.
Revisit if: The lanes are merged into one branch.

## D-54 — Contract tests created tonight
Date:      2026-12-08
Status:    accepted
Area:      tooling
Context:   The master prompt's exit criteria name these contract tests.
Options:   Not recorded in the brief.
Decision:  c_rt_forbidden_calls.sh and c_no_linux_calls.sh were created in Phase 0 (Sonnet). c_sanitize.c and c_reply_once.c were created by lane L6.
Why:       Contract tests are add-only, so each new one is a permanent guard.
Consequences: Contract tests are never deleted or weakened (CLAUDE.md section 4.4).
Revisit if: A contract test is found to be wrong; fix it by adding a corrected test, not by removing it.

## D-55 — Enumerator names follow technical-doc 3.1
Date:      2026-12-08
Status:    accepted
Area:      architecture
Context:   glossary section 12 gives STATE_<VALUE> as its example. technical-doc 3.1 defines ST_* and SHAPE_* names.
Options:   A. STATE_<VALUE>, as glossary 12. B. ST_RESTING, SHAPE_BOX and so on, as technical-doc 3.1.
Decision:  B.
Why:       The data-model doc defines these names; the glossary example is the odd one out.
Consequences: The glossary inconsistency is on the doc-nit list in MORNING.md.
Revisit if: The glossary is revised to match.

## D-56 — Camera frames use the OpenCV convention
Date:      2026-12-08
Status:    accepted
Area:      perception
Context:   Lanes L3 and L7 both handle camera frames. MuJoCo's camera frame differs.
Options:   Not recorded in the brief.
Decision:  The frame header's cam_pose and wfs-eyes use OpenCV (x right, y down, z forward). The plant converts from MuJoCo's camera frame.
Why:       One convention, shared by both lanes, so neither converts twice.
Consequences: The conversion lives in the plant; a wrong conversion shows up as mirrored or flipped depth.
Revisit if: A camera frame shows a flip or mirror in the dashboard.


## D-57 — GitHub remote is private; only the orchestrator pushes
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   A private repository, vishavmehra/WorldFS, was created at the user's request on 2026-12-08 at 22:35 IST.
Options:   Not recorded in the brief.
Decision:  Only the orchestrator (Opus) pushes, and only `main` and checkpoint tags, after each merge. Lane and draft branches stay local. No force push. Making the repository public is the user's decision.
Why:       Lane and draft branches are not reviewed work, so they should not reach a remote. A single pusher keeps `main` the one published history.
Consequences: Lane branches exist only on this machine. A lost checkout loses them unless a checkpoint tag exists.
Revisit if: The user asks for public visibility, or lanes need a shared remote.

## D-58 — Tracker association is greedy nearest-neighbour inside the gate
Date:      2026-12-08
Status:    accepted
Area:      perception
Context:   Lane's choice (L4 report). technical-doc 5.5 mentions the Hungarian method.
Options:   A. Hungarian assignment, as 5.5 mentions. B. Greedy nearest-neighbour inside the gate, with the cost weights in config.h.
Decision:  B. File: qnx/scene/tracker.c.
Why:       Greedy association is simpler and cheap per frame, and the scene has few objects.
Consequences: Two objects that cross can swap identities. The doc's Hungarian reference is not implemented.
Revisit if: Identity swaps show up in the scene set.

## D-59 — Mass prior is shape volume times class density times fill factor
Date:      2026-12-08
Status:    accepted
Area:      perception
Context:   Lane's choice (L4 report). Mass is needed before a weighing sensor exists.
Options:   Not recorded in the brief.
Decision:  mass = shape volume × class density × fill factor (qnx/scene/mass.c). An unknown class uses density 1000 kg/m³, fill 0.50 and fragile=1. These are CONFIG-REQUESTs pending config.h.
Why:       A prior from shape and class gives a usable mass for the referee without any measurement.
Consequences: Mass is an estimate. The referee's weight limits inherit the estimate's error.
Revisit if: A real weighing sensor or measured class data replaces the prior.

## D-60 — Scene-model names are stand-ins until the name table is wired in
Date:      2026-12-08
Status:    accepted
Area:      scope
Context:   Lane's choice (L4 report). The name table in qnx/tree/names.c is not yet connected to the scene.
Options:   Not recorded in the brief.
Decision:  qnx/scene/scene_model.c names objects "obj<id>". This is a PLACEHOLDER until the wfs-scene glue wires in the name table.
Why:       A stable stand-in lets the scene run before the name table is connected.
Consequences: Users see "obj<id>" names in the tree until the glue lands.
Revisit if: The name table is wired in, which replaces this stand-in.

## D-61 — Tool point is the fingertip midpoint, 0.219258 m from link 7
Date:      2026-12-08
Status:    accepted
Area:      motion
Context:   Lane's choice (L1 report). The gripper needs one point for planning.
Options:   Not recorded in the brief.
Decision:  The tool point is the midpoint between the fingertips, 0.219258 m from link 7. Hand frame: z is the approach direction out of the gripper, y is the jaw closing axis. Hand mass and centre of mass are generated into qnx/plan/arm_model.gen.h.
Why:       One point at the jaw midpoint makes grasp poses easy to state.
Consequences: Any grasp offset is measured from this point. Changing the gripper model changes the constant.
Revisit if: The gripper hardware or model changes.

## D-62 — IK is damped least squares with restarts
Date:      2026-12-08
Status:    accepted
Area:      motion
Context:   Lane's choice (L1 report).
Options:   Not recorded in the brief.
Decision:  Damped least squares. Task damping falls with the error, from WFS_IK_LAMBDA down to WFS_IK_DAMP_MIN. A null-space pull goes toward mid-range. Steps are clipped to WFS_IK_STEP_MAX_RAD. Up to WFS_IK_RESTARTS = 32 deterministic restarts: the seed, then mid-range, then fixed pseudo-random configurations. The three constants are CONFIG-REQUESTs.
Why:       Damping keeps steps stable near singular poses, and fixed restarts keep results repeatable.
Consequences: Some near-singular targets still miss (see bugs.md, IK near-singular misses). Restarts add worst-case time.
Revisit if: The planning budget cannot absorb the worst-case restarts.

## D-63 — Collision model uses fat capsules and a golden-section distance search
Date:      2026-12-08
Status:    accepted
Area:      motion
Context:   Lane's choice (L2 report). The planner needs fast collision checks on the host and on the target.
Options:   Not recorded in the brief.
Decision:  The arm is modelled as capsules, "fat" capsules that include the margin. Capsule-to-box distance uses a golden-section search. Self-collision uses an allowed-pair matrix (in progress). Constants WFS_RRT_MAX_NODES 4000, WFS_RRT_MAX_PATH 512, WFS_TRAJ_GRIP_DWELL_MS 400 and WFS_GRASP_TILT_MAX_RAD 0.2 are CONFIG-REQUESTs.
Why:       Capsules are cheap to test, and margins built into the shape avoid a separate clearance pass.
Consequences: Capsules are conservative, so some feasible paths may be refused. The RRT budget risk is in bugs.md.
Revisit if: Measured check cost or refusal rate is too high.

## D-64 — Coprocessor protocol additions for replay mode
Date:      2026-12-08
Status:    accepted
Area:      AI
Context:   Lane's choice (L4 report). The replay protocol of D-43 needed error replies and lookup rules.
Options:   Not recorded in the brief.
Decision:  The cache files carry "v":1 and "stub":true.
 - A bad request gets the reply line "ERR <reason>". Reasons: unknown request, malformed request, line too long, payload too large. It never echoes client text.
 - PONG token format: "PONG <mode> rp1=1,rp3=1,rp4=1".
 - LABEL lookup: sha256 of the PNG bytes first, then the stub key "<class> <color>".
 - ASK lookup: the last non-empty payload line, with "Request:" stripped, lower-cased and whitespace collapsed.
 - Limits: idle timeout 120 s, line cap 1024 bytes, payload cap 1 MiB.
Why:       Error replies that never echo client text avoid reflecting input back, and explicit lookup keys make replay deterministic.
Consequences: prompts.md section 7 does not describe these yet. Updating that design doc is the user's decision; listed in MORNING.md.
Revisit if: The user updates prompts.md, or the HTTP contract of D-43 is adopted.

## D-65 — Plant steps once per 1 ms tick, with no substeps and no clock
Date:      2026-12-08
Status:    accepted
Area:      motion
Context:   Lane's choice (L7 report).
Options:   Not recorded in the brief.
Decision:  One mj_step per 1 ms tick: the model timestep is WFS_CTRL_PERIOD_US, with no substeps. Lock-step advances one tick per valid command and reads no clock. TORQUE mode zeroes the position actuators' gain and bias and writes qfrc_applied, clipped to the actuator force range. The gripper is driven through qfrc_applied. The plant has no randomness, so it takes no seed.
Why:       One step per tick makes the plant deterministic and testable in lock-step.
Consequences: Real-time pacing needs the separate renderer planned under the plant realtime stall (bugs.md).
Revisit if: Physics needs substeps for stability at the chosen timestep.

## D-66 — Warehouse-scene doc conflicts resolved for the plant
Date:      2026-12-08
Status:    accepted
Area:      scope
Context:   Lane's choice (L7 report). assets.md and walkthrough.md disagree on several objects and the bench layout.
Options:   Not recorded in the brief.
Decision:
 - Gear mass: 0.310 kg (assets.md) over walkthrough.md's "near 140" g.
 - Ball-bearing: a sphere of radius 16.5 mm (walkthrough.md) over assets.md's cylinder.
 - Bench: 0.8 m along x and 1.2 m along y, the reverse of the assets.md 13b sketch.
 - Sizes for bracket, sensor-box and oil-bottle were chosen by L7.
 - Class-table fill factors were tuned to plant masses as datasets.md says: gear 0.45 to 0.70, vial 0.20 to 0.24, solvent 0.85 to 1.00.
Why:       The plant needs one consistent scene; the conflicts had to be settled to build it.
Consequences: The user must confirm these, listed in MORNING.md. Docs stay inconsistent until then.
Revisit if: The user rules differently on any line.

## D-67 — Overhead camera with a fixed convention
Date:      2026-12-08
Status:    accepted (the fovy of 45 degrees is superseded by D-123: 55 degrees)
Area:      perception
Context:   Lane's choice (L7 report). The plant needs one camera model for the perception lanes.
Options:   Not recorded in the brief.
Decision:  Overhead at (0.32, 0, 1.1) m with fovy 45 degrees. Image up is world +x; image right is world -y. The principal point is ((W-1)/2, (H-1)/2). Depth outside 0.3 to 2.0 m is written as 0. Frame t_ns is simulated time since reset. World, bench and arm-base frames coincide.
Why:       A fixed overhead view matches the scene layout, and a stated convention avoids a mirrored image (see D-56).
Consequences: Depth beyond the range is zero, so callers must treat zero as no data.
Revisit if: A real camera mount differs from this pose.
Extension (2026-12-09, D-123): the field of view is 55 degrees, not 45. Everything else in this entry stands. The intrinsics come from the frame header, not from a constant.

## D-68 — Scene set has 50 scenes of 4 to 12 objects
Date:      2026-12-08
Status:    accepted
Area:      scope
Context:   The master prompt said 40 scenes. testing.md section 6 defines the metrics on the set.
Options:   A. 40 scenes, as the master prompt says. B. 50 scenes, as testing.md section 6 defines.
Decision:  B: 50 scenes with 4 to 12 objects each. tests/gen_scenes.py takes --count, default 50, and --seed, default 20261208.
Why:       The metrics are defined on that set, so the doc wins.
Consequences: The generator and the metrics must both use the 50-scene default.
Revisit if: testing.md section 6 changes.

## D-69 — Scene-block version gate with a retry interval
Date:      2026-12-08
Status:    accepted
Area:      architecture
Context:   Lane's choice (L4 plan, in progress). A reader must not copy a scene block of another layout (D-35, CLAUDE.md 4.5).
Options:   Not recorded in the brief.
Decision:  A reader checks the block's version before copying anything. It logs once per refusal episode, reports unhealthy, and retries every WFS_SCENE_RETRY_MS (1000, a CONFIG-REQUEST), per technical-doc 3.4. The protected contract test tests/contracts/c_version_reject.c covers it.
Why:       Checking before copying prevents reading garbage after a layout change, and a fixed retry avoids log floods.
Consequences: The scene reports unhealthy for up to one retry interval after a change.
Revisit if: The contract test fails, or technical-doc 3.4 changes.

## D-70 — Timing tools use stdlib percentiles and a stub runner
Date:      2026-12-08
Status:    accepted
Area:      tooling
Context:   Lane's choice (L9 report). No QEMU or QNX build exists yet.
Options:   Not recorded in the brief.
Decision:  tests/timing_summary.py uses stdlib nearest-rank percentiles. tools/run_tests.sh is a stub that exits 2 until QEMU and the QNX build exist.
Why:       Nearest-rank needs no dependency, and a stub that fails loudly is safer than a silent pass.
Consequences: The stub makes `make test` fail until the QNX side exists. That failure is expected tonight.
Revisit if: QEMU and the QNX build are available.

## D-71 — Merge order and checks for lanes
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   Ten lanes must reach main without breaking it. Opus does the merges.
Options:   Not recorded in the brief.
Decision:  Lanes merge into main in the order L1, L6, L3, L4, L5, L2, L7, L9 with --no-ff, running host-test (and py-test once tests/py exists) after each merge. L8 (draft/qnx-unverified) is never merged tonight.
Why:       A fixed order puts the lowest-dependency lanes first, and host-test after each merge catches breakage at the step that caused it.
Consequences: A failing lane blocks the lanes after it. L8 stays on its branch until QNX is available.
Revisit if: A lane fails its merge check and the order must change.


## D-72 — Colour vocabulary has eleven basic names
Date:      2026-12-08
Status:    accepted
Area:      filesystem
Context:   filesystem-spec's `.color` description says "one of 11 basic colour names" and gives grey as its example. Decided by Opus on the user's behalf.
Options:   Not recorded in the brief.
Decision:  black, white, grey, red, orange, yellow, green, blue, purple, pink, brown. Used by `.color`, by `by-color/` and the coprocessor LABEL line.
Why:       One vocabulary in three places avoids a `.color` value that the label path cannot produce.
Consequences: Any colour word outside the list is refused or mapped; the coprocessor stub words must come from this list.
Revisit if: filesystem-spec's colour list changes.

## D-73 — Name suffix is a full stop
Date:      2026-12-08
Status:    accepted
Area:      filesystem
Context:   FS-7, walkthrough.md and technical-doc 3.5 use a suffix such as gear.2. An earlier lane brief used a hyphen.
Options:   A. Hyphen, as the earlier lane brief said. B. Full stop, as FS-7, walkthrough.md and technical-doc 3.5 say.
Decision:  B. This supersedes the earlier lane brief.
Why:       Three specification sources agree on it.
Consequences: Lane code and tests that use a hyphen suffix are wrong and must change.
Revisit if: FS-7 is revised.

## D-74 — Graspable refusal returns ERANGE
Date:      2026-12-08
Status:    accepted
Area:      filesystem
Context:   content.md gives EFBIG for a non-graspable object. filesystem-spec 8.1 is the errno contract.
Options:   A. EFBIG, as content.md says. B. ERANGE, as filesystem-spec 8.1 says.
Decision:  B.
Why:       The errno contract is the specification for error codes; content.md owns only the sentence.
Consequences: content.md's EFBIG for graspable is a doc nit (MORNING.md).
Revisit if: filesystem-spec 8.1 changes.

## D-75 — Referee sentences follow content.md where the two differ
Date:      2026-12-08
Status:    accepted
Area:      filesystem
Context:   filesystem-spec 8.3 and content.md 4.2 word some referee refusals differently.
Options:   A. filesystem-spec 8.3 wording. B. content.md 4.2 wording.
Decision:  B. The master rule is that user-facing strings come from content.md.
Why:       content.md is the single source for user-facing text.
Consequences: filesystem-spec 8.3 differs from the sentences the user sees; the difference is a doc nit.
Revisit if: content.md is revised.

## D-76 — The referee request carries four state flags, added to IPC later
Date:      2026-12-08
Status:    accepted
Area:      architecture
Context:   The referee needs the act, stopped, hand-present and busy states to judge a request.
Options:   Not recorded in the brief.
Decision:  referee_request_t in qnx/referee/checks.h carries act, stopped, hand_present and busy. Planned for the end-of-night header batch: ipc.h judge-request flag bits WFS_REQ_F_ACT, WFS_REQ_F_STOPPED, WFS_REQ_F_HAND_PRESENT and WFS_REQ_F_BUSY, with an IPC version bump. Lane L8 glue maps them.
Why:       The flags must cross the process boundary, so they belong in ipc.h; the header batch keeps the frozen header changes in one place.
Consequences: Until the batch lands, the flags exist only in the referee struct; the glue cannot yet send them.
Revisit if: The batch changes the IPC version rules.

## D-77 — Payload check uses flat limits, then torque with reach
Date:      2026-12-08
Status:    accepted
Area:      safety
Context:   The linear derating stand-in cannot show whether the arm can lift a payload at full reach. Lane L5 is implementing this (in progress).
Options:   A. Linear derating stand-in. B. Flat limit with margins, then the torque-with-reach check of technical-doc 5.10.
Decision:  B. The flat limit with margins (technical-doc 5.9) comes first. Then the torque-with-reach check runs at the object point and the destination point, using IK and the Jacobian, minus the arm's own gravity load. It replaces the stand-in.
Why:       Torque depends on reach, so a flat limit alone passes loads the arm cannot hold at full extension.
Consequences: The check costs IK and Jacobian calls per request, within the planning budget.
Revisit if: The torque check proves too slow or too conservative on the warehouse payloads.

## D-78 — Containers get a gripper-width check; a container destination skips stability
Date:      2026-12-08
Status:    accepted
Area:      safety
Context:   No rim-grasp design exists. A top-down grasp closes across the object.
Options:   Not recorded in the brief.
Decision:  Containers get the gripper-width check. A container destination skips the stability check.
Why:       The gripper closes across the object, so width is the limit that applies; a destination container is not lifted, so stability does not apply.
Consequences: A container wider than the gripper is refused even when it could be grasped at the rim; that is accepted.
Revisit if: A rim-grasp design is added.

## D-79 — An approved verdict has an empty check and an empty why
Date:      2026-12-08
Status:    accepted
Area:      filesystem
Context:   `.wfs/why` reports the last refusal. After a success it must not show a stale refusal.
Options:   Not recorded in the brief.
Decision:  An approved verdict carries an empty check and an empty why. `.wfs/why` is empty after a success.
Why:       A reader must not see a refusal that the last operation did not produce.
Consequences: `.wfs/why` is empty whenever the last request succeeded.
Revisit if: filesystem-spec's `why` description changes.

## D-80 — Perception rules for planes, boxes, cylinders and points
Date:      2026-12-08
Status:    accepted
Area:      perception
Context:   Lane L3 needed rules that keep false supports and wrong shapes out of the scene.
Options:   Not recorded in the brief.
Decision:
 - a plane is a support only with a solid area (7-cell window of 5 cm cells, 80% filled);
 - box yaw by minimum-area enclosing rectangle;
 - cylinders by Kåsa circle fit on wall points;
 - a round shape must beat the box by WFS_FIT_BOX_BIAS;
 - float points;
 - plane scoring on a subsample, refined on the full cloud.
Why:       Lane's choice (L3 report). The solid-area rule stops a few noisy points from creating a support; the bias stops noise from turning a box into a cylinder.
Consequences: Thin or sparse supports are missed by design.
Revisit if: Real camera noise shows the thresholds are wrong.

## D-81 — Self-collision skips adjacent and near-home pairs
Date:      2026-12-08
Status:    accepted
Area:      motion
Context:   Lane's choice (L2 report). Self-collision over every pair is slow, and adjacent links always touch.
Options:   Not recorded in the brief.
Decision:
 - a pair is skipped when it is adjacent, model-excluded, or within WFS_COLLISION_MARGIN_M at the home keyframe; link5-link7 and link5-hand are therefore unchecked. Risk accepted for top-down poses.
 - the held object is a minimal bounding capsule in the tool frame, checked against obstacles only.
Why:       These pairs stay clear in every top-down pose the planner uses, so checking them costs time without catching anything.
Consequences: A non-top-down pose could bring link5 into link7 or the hand unseen.
Revisit if: The planner gets non-top-down poses, or a self-collision is seen on the arm.

## D-82 — Tree logic rules from lane L6
Date:      2026-12-08
Status:    accepted
Area:      filesystem
Context:   Lane's choice (L6 report).
Options:   Not recorded in the brief.
Decision:
 - root gets X only if some execute bit is set;
 - the queue allows DONE only from VERIFYING; a terminal state frees the slot;
 - the resolver skips ST_LOST objects;
 - control bytes in log fields become '?';
 - the name table saves through a temp file plus rename (not atomic on the Windows host only);
 - conf returns CONF_E_SIZE instead of truncating.
Why:       Each rule closes a case where the tree would show a state the user cannot act on, or would lose data silently.
Consequences: The name-table rename is atomic on QNX but not on the Windows host; host tests cannot prove atomicity.
Revisit if: A QNX test shows a rename or queue case the rules miss.

## D-83 — Dashboard is loopback-only and display-only
Date:      2026-12-08
Status:    accepted
Area:      scope
Context:   Lane's choice (L1 report). The dashboard must not become a control surface.
Options:   Not recorded in the brief.
Decision:  Loopback only, display only. It parses both the content.md and the filesystem-spec status formats. Offline mode is labelled in the header, footer and title.
Why:       A display cannot move the arm, and labelling offline data stops a walkthrough from passing it off as live.
Consequences: Two status formats are parsed until the docs agree (see the format nit in MORNING.md).
Revisit if: The user asks for control from the browser, which needs its own decision.

## D-84 — Opus merges the approved commit, not the branch tip
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   Lanes L3 and L4 moved on to new work after approval.
Options:   A. Merge the branch tip. B. Merge the approved commit.
Decision:  B. L3 at 863b07e, L4 at 06a2abd.
Why:       Only reviewed code reaches main; later unreviewed commits stay on the lane branch.
Consequences: The lane branch and main differ until the later work is approved.
Revisit if: A lane's later work is approved and must merge.

## D-85 — Extra lanes L11 to L13, at the user's request
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   The user asked at 23:19 IST for "at least 10 agents running", with no compromise on quality.
Options:   Not recorded in the brief.
Decision:
 - L11 filesystem conformance scripts (tests/fs/, NOT RUN until QNX);
 - L12 host chain test (tests/unit/test_chain_*.c);
 - L13 read-only security review.
Why:       The user's instruction. L11 is written now and run only on QNX; L12 adds host coverage across modules; L13 reviews without changing code.
Consequences: L11 results are unverified until QNX exists. L13 findings go to Opus, not into code.
Revisit if: The user changes the agent count.


## D-86 — Own baseline JPEG decoder for wfs-eyes
Date:      2026-12-08
Status:    accepted
Area:      perception
Context:   The colour image arrives as JPEG. Lane L14 writes the decoder. technical-doc 6.4 names a 16-bit PNG depth path; the plant sends raw uint16 depth (camera.py), not PNG.
Options:   A. QNX's image library (unverified in SDP 8.0). B. Our own baseline decoder, pure C, host-tested against Pillow.
Decision:  B. QNX's image library stays a later alternative (VERIFY).
Why:       Nothing unverified sits on the warehouse path, and the decoder is testable on the host today.
Consequences: The decoder must be maintained; technical-doc 6.4 needs the raw-depth update (doc update pending).
Revisit if: SDP 8.0 is verified to ship a suitable library, or the decoder fails a real camera frame.

## D-87 — One sanitiser gates every coprocessor label
Date:      2026-12-08
Status:    accepted
Area:      perception
Context:   The reply parser returns labels as received. Labels become file names.
Options:   Not recorded in the brief.
Decision:  The parser returns labels verbatim. The wfs-eyes glue passes every label through sanitize_make_name before it becomes a name.
Why:       One reviewed, protected sanitiser is the single gate; the parser stays simple and cannot bypass it.
Consequences: Any new path that turns a label into a name must also go through sanitize_make_name.
Revisit if: A second name source appears.

## D-88 — Object size convention and the coprocessor extents
Date:      2026-12-08
Status:    accepted
Area:      architecture
Context:   wfs_object_t.size stores shape dimensions. The model prompt reads bounding extents as dimensions.
Options:   Not recorded in the brief.
Decision:  wfs_object_t.size stays box w,d,h; cylinder r,r,h; sphere r,r,r. The coprocessor LABEL line carries full bounding extents (cylinder 2r,2r,h). coproc_proto converts between them.
Why:       The object record keeps its geometry form; the model gets the extents it expects.
Consequences: Conversion lives in one place (coproc_proto); a second conversion would double-count.
Revisit if: The coprocessor prompt changes its dimension convention.

## D-89 — Colour naming by HSV rules, one rule for all callers
Date:      2026-12-08
Status:    accepted
Area:      perception
Context:   Lane's choice (L3 report). L6 used a nearest-RGB rule in props_color_name.
Options:   A. Nearest RGB. B. HSV rules with thresholds.
Decision:  B. All 11 words are reachable. Thresholds are CONFIG-REQUESTs in color.h. Pink is pale red or purple; brown is dark red or orange; cyan reads as blue. Pixels at depth edges (8-neighbour step over 15 mm) are skipped. props_color_name is replaced by color_name_rgb, so there is one colour rule.
Why:       HSV separates hue from lightness, so a dark red is not called brown by accident; one rule avoids two colour names for one object.
Consequences: L6's colour function changes when its replacement lands.
Revisit if: Real camera colours fall outside the thresholds.

## D-90 — Dashboard ownership moves to lane L15; offline numbers are marked
Date:      2026-12-08
Status:    accepted
Area:      scope
Context:   The user saw the offline dashboard and wants a polished look. Lane L1 built the first version, merged at b5290e3.
Options:   Not recorded in the brief.
Decision:  Ownership moves from lane L1 to lane L15 (design pass) after the merge at b5290e3. In offline mode, every measurement-like number carries the word OFFLINE on its own line.
Why:       A separate design pass improves the look; the OFFLINE marking stops invented numbers passing as measurements.
Consequences: L15 changes the dashboard's look, not its loopback or display-only rules (D-83).
Revisit if: The redesign breaks the display-only rule.

## D-91 — Night runs 15 or more lanes at the user's request
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   The user asked at 23:29 IST: "make 15 subagents and give them heavy work".
Options:   Not recorded in the brief.
Decision:  The night runs 15 or more lanes: L11 filesystem scripts, L12 chain test, L13 security review, L14 JPEG decoder and frame record, L15 dashboard pass, L16 photoreal scene assets.
Why:       The user's instruction; each lane has a separate deliverable and merge gate.
Consequences: More merges to check; the merge order in D-71 is extended by each approval, not reordered.
Revisit if: The user changes the count.

## D-92 — Payload limit: the flat limit binds for this arm
Date:      2026-12-08
Status:    accepted
Area:      safety
Context:   Lane L5 measured the payload path on the host.
Options:   Not recorded in the brief.
Decision:
 - The flat limit binds for this arm. Measured on the host: the torque limit is at least 3.000 kg over a 227-point reachable grid, and the uncapped minimum is 3.25 kg over 200k configurations. The torque path stays as a guard if the arm limits change.
 - With busy = 0 the busy sentence prints "(job 0)": content.md has no no-job wording (open).
Why:       Lane's measurement (L5 report). The flat limit is the tighter bound, so the torque path cannot make the result less safe.
Consequences: "(job 0)" is user-visible until content.md gains the no-job wording.
Revisit if: The arm limits change, or content.md adds the no-job sentence.

## D-93 — IK step damping and 64 restarts
Date:      2026-12-08
Status:    accepted
Area:      motion
Context:   Lane L1 measured the IK path on the host; BUG-001 was open.
Options:   Not recorded in the brief.
Decision:
 - Step acceptance: a step that does not shrink the error is retried with 4x damping.
 - WFS_IK_RESTARTS 64, measured on the host: the unreachable worst case is 18 ms against 15 ms before.
 - BUG-001 is mitigated: 18 misses become 1 in 120,000 targets (LCG seeds 1 to 120). Seed 83 case 930 still misses.
Why:       Retrying with more damping recovers most near-singular steps; 64 restarts lower the miss rate at a measured time cost.
Consequences: The worst case is 18 ms on the host, over the 15 ms earlier figure; QNX time is not measured.
Revisit if: The planning budget cannot absorb 18 ms, or seed 83 case 930 matters in the walkthrough.

## D-94 — Warehouse scene visuals: realistic meshes for display only
Date:      2026-12-08
Status:    accepted
Area:      scope
Context:   Lane L16 makes the warehouse scene look real. Physics, perception and the 50-scene set must not change.
Options:   Not recorded in the brief.
Decision:
 - Realistic meshes for visual geoms only. Collision stays the primitive shapes, so physics, perception truths and the 50-scene set are unchanged.
 - Unbranded objects only: no trademark may appear in the video.
 - Assets come from scripts (Blender headless or Python) or from Google Scanned Objects (CC BY 4.0, per datasets.md), with download sizes stated first. Large files stay out of git.
Why:       Visual realism costs nothing in the physics the tests check; script-generated or licensed sources keep the assets reproducible and legal.
Consequences: Asset downloads are a user-visible size cost; the video must avoid brand names.
Revisit if: A download is too large for the machine, or a licence changes.

## D-95 — QNX bring-up needs the user's SDP installation and a WSL2 Ubuntu host
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   The user made a QNX account at 23:41 IST. On this machine WSL has only the docker-desktop distro, which has no /dev/kvm.
Options:   Not recorded in the brief.
Decision:
 - Installing SDP 8.0 is the user's step, because it needs their licence acceptance.
 - The recommended QEMU host is an Ubuntu distro in WSL2.
Why:       The licence must be accepted by the user; QEMU needs /dev/kvm for timing, which the docker-desktop distro lacks.
Consequences: No QNX build or QEMU run happens until the user installs SDP and Ubuntu is set up.
Revisit if: The user installs QNX another way, or KVM becomes available in the current distro.


## D-96 — Views fail with EROFS for every change
Date:      2026-12-08
Status:    accepted
Area:      filesystem
Context:   FS-89 says views are read-only, but the rows that cover changes inside them named EPERM or no error. A user removing an entry from a view sees `rm` print "Read-only file system" only if the errno is EROFS.
Options:   A. Keep each fixed row as it was. B. Make every change inside a view fail with EROFS, and keep the fixed-directory rows for the view directory itself.
Decision:  B. Inside a view (below /world/by-class/ or /world/by-color/), every change fails with EROFS: create, symlink, mkdir, rmdir, unlink, rename from or into, chmod, chown. link() keeps EMLINK everywhere (FS-65, FS-93). The view directory itself keeps the fixed-directory rows (rmdir EPERM, FS-29). Amended in FS-25, FS-29, FS-54, FS-62, FS-63 and FS-89.
Why:       FS-89's "views are read-only" is the rule a user meets, and the errno should say so.
Consequences: Section 8.1 is not changed; tests/contracts/c_errno_map.c is unaffected.
Revisit if: A tool needs a different errno inside a view.

## D-97 — A stop is never refused: estop write accepted when stale
Date:      2026-12-08
Status:    accepted
Area:      safety
Context:   FS-117 refuses all writes with ESTALE when the scene is stale. FS-81 says any write of 1 to estop is accepted.
Options:   A. FS-117 wins: a stale scene refuses the stop. B. FS-81 wins: a write of 1 is accepted.
Decision:  B. FS-117 is amended: "except a write of 1 to estop (FS-81)".
Why:       A stop must never be refused, and a stale scene is the case where a stop matters most.
Consequences: An estop write can succeed while every other write fails with ESTALE.
Revisit if: A stop path is found that a stale scene can make unsafe.

## D-98 — Hosted providers: Gemini for vision, Claude for language
Date:      2026-12-08
Status:    accepted (the Firebase clause is superseded by D-101; keys are read by reference, D-103)
Area:      AI
Context:   The user has Google, Claude, Nebius and Firebase accounts, but no NVIDIA key. datasets.md 5.5 names Gemini as the common-sense fallback.
Options:   A. NVIDIA for common sense, as earlier docs said. B. Gemini for vision and common sense, Claude for language.
Decision:  B. Vision (LABEL naming plus physical common sense) is the Gemini API. Language (ASK) is the Claude Messages API, model claude-opus-5-5 with server-side refusal fallback. HTTP uses the standard library per DEP-13, so no new package. NVIDIA, Nebius and Firebase are not used. Lane L17 implements it.
Why:       Accounts the user already holds, no new dependency, and a named fallback in datasets.md.
Consequences: The NVIDIA rows in datasets.md and the setup list are marked not used. Keys go into .env as WFS_VLM_* and WFS_LLM_*; the user supplies them.
Revisit if: The user provides an NVIDIA key or the Gemini fallback fails the walkthrough.

## D-99 — Control-file choices where the spec is silent (lane L6)
Date:      2026-12-08
Status:    accepted
Area:      filesystem
Context:   Lane L6 needed errno choices for control-file writes that the spec does not cover.
Options:   Not recorded in the brief.
Decision:
 - EACCES for non-operator writes and for writes to read-only control files.
 - EINVAL for malformed or oversize control writes, and for a NUL in rules.
 - Empty rules mean zero rules. Trailing blanks are accepted. Absolute plan paths are accepted.
 - Log read access is decided by the glue.
Why:       Lane's choice (L6 report), made so each refusal has one errno and one meaning.
Consequences: These choices are not in the spec until a later amendment; they are recorded here.
Revisit if: The spec is amended to cover them.

## D-100 — Pure cores of ctrl, armdrv and safety move to main
Date:      2026-12-08
Status:    accepted
Area:      process
Context:   Lane L1 (ctrl, armdrv) and lane L6 (safety) kept their pure logic on the draft branch.
Options:   A. Keep everything on the draft branch until QNX exists. B. Move the pure cores to main now.
Decision:  B. The pure cores move to main with host tests and Opus line review. Glue stays on draft/qnx-unverified.
Why:       Pure logic runs on the host, so host tests can verify it now; glue needs QNX and stays unverified.
Consequences: Main carries pure protected-module code before QNX verification; the glue remains draft.
Revisit if: A pure core is found to depend on a QNX behaviour.

## D-101 — Cloud mirror: one-way, read-only, and never the source of truth
Date:      2026-12-09
Status:    accepted (in progress: lane L18; no cloud resource exists yet). The Storage clause is superseded by D-112
Area:      architecture
Context:   The user directed on 2026-12-09: "start using firebase ai for auth, storage, vision models and database and claude for text". constraints.md section 2 says "No database" and design-doc section 25 lists a database and a cloud service as out of scope. D-98 said Firebase is not used. The user's other live apps share the Firebase project `omnicult-app`, so a mistake could damage them.
Options:   A. Refuse and keep everything local. B. Make the cloud the source of truth. C. A one-way, read-only mirror of the `/world` files for a hosted dashboard that needs a sign-in.
Decision:  C.
 - The `/world` files stay the only source of truth.
 - Firestore (named database `worldfs`) and Storage (bucket `omnicult-app-worldfs`) hold a copy that a host-side process writes. Nothing flows back to `/world`, and nothing on QNX talks to the cloud.
 - Firebase Auth gates the hosted dashboard. That page is display-only, like the local one (D-83).
 - Every resource is new and isolated. No existing database, bucket, rule, auth setting or key of the user's other apps is read or changed.
 - Lane L18 builds it in phases. Opus must approve the exact resource list before the first cloud write (phase gate).
Why:       The user asked for it, and a one-way copy keeps the tree honest (principle 2) and the safety path off the network (principle 3, constraints.md section 2 last row). New and isolated resources keep the blast radius to the new names.
Consequences:
 - Conflict to resolve: constraints.md wins over this log (CLAUDE.md header), and it still says "No database" and "No framework or build step for the dashboard" (the hosted page loads the Firebase SDK, DEP-21). The user must amend those two rows. Until then this entry is a user-directed exception. Agents may not edit constraints.md.
 - D-98's clause "Firebase is not used" is superseded by this entry. D-98's other clauses stand.
 - The mirror is optional. Replay mode and the local dashboard still work with no account and no network, so "No paid service as a requirement" holds.
 - Unknown, checked at the L18 gate: the project's billing plan, and whether App Check enforcement (D-102) also covers Firestore and Storage reads from the hosted page.
 - Open for Opus at the gate: whether real-camera frames (D-104) may be copied to Storage. Default: no.
Revisit if: The mirror cannot be made read-only with security rules, an existing app of the user's is affected, or the user withdraws the directive.

## D-102 — Vision uses the Gemini API directly, not Firebase AI Logic
Date:      2026-12-09
Status:    accepted
Area:      AI
Context:   The user's directive (D-101) named "firebase ai ... vision models". Firebase AI Logic is a client SDK, and the project enforces App Check. A live call measured on 2026-12-09 returned HTTP 401 "Firebase App Check token is invalid". A direct Gemini API call with the model `gemini-robotics-er-2-preview` returned HTTP 200 with correct labelled boxes on the warehouse frame. It took about 10 s of wall time on the host for one 640x480 frame, measured once.
Options:   A. Firebase AI Logic. B. The Gemini API directly. C. A local detector (datasets.md 5.3).
Decision:  B, with the model `gemini-robotics-er-2-preview`. Text (`wfs ask`) stays on the Claude Messages API with the model `claude-opus-5-5`, which a live call confirmed on 2026-12-09 (D-98). Lane L17 implements both in `--mode hosted`.
Why:       A returned 401 and would need an App Check set-up inside a project that hosts other apps (D-101 isolation). B worked when measured, and it uses the standard library, so there is no new package (DEP-13).
Consequences:
 - One call took about 10 s, which is longer than `WFS_COPROC_TIMEOUT_MS` (5000, config.h). The 10 s figure is one measurement on one frame, not a latency claim. Before the walkthrough, decide how a slow hosted answer is handled; recorded answers (replay) stay the default for filming (R-07).
 - The model name is a preview name and may change (datasets.md 5.2).
 - datasets.md and handover.md carry the measured facts. U-09 (free tier) stays open: a 200 response shows the model is usable, not that the call was free.
Revisit if: App Check is turned off or the page is allowed to use a client SDK, the preview model is withdrawn, or the 10 s figure proves typical and the walkthrough needs live naming.

## D-103 — Keys are read by reference at run time, never copied
Date:      2026-12-09
Status:    accepted
Area:      process
Context:   The user pasted keys in chat on 2026-12-09 and asked that they be used. D-98 had planned to put keys in `.env` as `WFS_VLM_*` and `WFS_LLM_*`.
Options:   A. Copy each key into `.env`. B. Read each key from where it already lives, at run time.
Decision:  B. These are the locations on this machine, by file and variable name only:
 - Gemini key: `C:/Users/ASUS/.omnicult/google.env`, variable `GEMINI_API_KEY`.
 - Claude key: the functions secret file `.secret.local` of the user's other project (Kalam), variable `KALAM_ANTHROPIC_API_KEY`.
 - Firebase service account: a JSON file named `omnicult-app-firebase-adminsdk-*.json` in the user's Downloads folder.
 - The code is given a file path and a variable name through environment variables (`WFS_VLM_KEY_FILE` and `WFS_VLM_KEY_VAR`, and the `WFS_LLM_*` pair, in lane L17's `hosted.py`). It reads the file at run time. It never copies, prints, logs or commits a key.
Why:       A copy in `.env` is a second place for a key to leak, and a rotated key would silently go stale. The pre-commit hook scans for key patterns, but not every pattern.
Consequences:
 - These paths are local to this machine. Keep them out of the README, the Devpost text and the video. In anything public, say "a local env file outside the repository". This entry and `env.template.md` are the only places that may name them.
 - The user pasted a service-account key and a Claude user token in chat. Both should be rotated (handover, user to-do). Until then they count as exposed.
 - No key value appears in any document, test or log. A test that needs a key must be skipped, not given a made-up one.
Revisit if: The keys move, are rotated, or the repository is cloned to a machine without these files (then the user supplies `.env` there).

## D-104 — Real-camera segment: observe only (option A)
Date:      2026-12-09
Status:    accepted (user-approved; in progress: lanes L19, L14, L17, L5)
Area:      scope
Context:   MORNING.md item (g) asked how to make the walkthrough concrete. The options were a real-camera segment, a real arm, or neither. The user approved the real-camera segment, observe only.
Options:   A. A real webcam watches a real desk, and nothing moves. B. A low-cost real arm (P1). C. Neither.
Decision:  A.
 - A real webcam looks at a real desk. Objects appear under `/world/desk`. Each carries the note "position estimated from the camera, size unknown".
 - The simulated arm cannot reach the desk, so a move from or to `/world/desk` is refused with an honest `why`.
 - Frames use the same 104-byte header (D-38) with a JPEG and no depth (`depth_len` is 0).
 - Lanes: L19 host camera source (`host/camera/`), L14 eyes path that places objects on the table plane from a JPEG alone, L17 coprocessor DETECT request (there is no depth to find objects with), L5 referee refusal for the desk.
Why:       It shows the idea on real objects with little risk to the core walkthrough (principle 6), and the labels stay honest: real camera, simulated arm.
Consequences:
 - The new refusal sentence needs an entry in `content.md` (L5 proposes it; L10 records it).
 - Hosted mode sends frames of a real desk to a cloud model. Do not point the camera at people or screens.
 - The video and README must say "real camera, simulated arm". No claim that a real robot moved anything (CLAUDE.md section 6, rank 1).
 - Sizes are unknown, so a desk object has no measured size. Its `.size` must say so rather than show a made-up number.
 - ffmpeg is used by L19 as an external program (DEP-22).
Revisit if: The camera cannot be calibrated well enough to place objects, or the user chooses option B.

## D-105 — SEC-03: `.class` and `.fragile` are writable by operator only
Date:      2026-12-09
Status:    accepted
Area:      filesystem
Context:   Security review finding SEC-03 (lane L13). filesystem-spec 5.2 let the owner of an object write `.class`, and `.fragile` was writable too. The referee decides on class and fragility: a rule such as "deny move class=solvent" and the payload and placement checks read them.
Options:   A. Keep owner-writable. B. Operator-only. C. Keep owner-writable and have the referee re-check the class against the camera.
Decision:  B. Writes to `.class` and `.fragile` need membership of `operator`. Any other caller is refused like any other write the caller may not make (FS-76: `EACCES`). filesystem-spec 5.2 is amended. Section 8.1 is not changed.
Why:       With A, an owner could relabel a solvent as "gear" and slip past a deny rule. B removes that with one permission check (principle 9). C needs a second perception path and is not worth it for a check that one rule closes.
Consequences:
 - Lane L6 changes the property write check and adds a test.
 - Feature C7 ("Correct the model", `echo cog > gear/.class`) and AT-C7 must run as an operator. features.md and testing.md still read as if any owner may do it; they need a note (Opus decides the wording).
 - The `.mass` write rule is unchanged: operator only for `source=measured`.
 - The spec version is not bumped: the spec is still Draft 1 and nothing is implemented yet.
Revisit if: A real workflow needs a non-operator to relabel an object, in which case add an explicit, audited rule rather than reopening the property.

## D-106 — UI gate: three independent judges must score the dashboard 8 of 10
Date:      2026-12-09
Status:    accepted
Area:      process
Context:   The user was not satisfied with the dashboard's look (D-90) and set a quality gate.
Options:   Not recorded in the brief.
Decision:  The dashboard ships only when each of three independent judge agents gives an overall score of at least 8 of 10, and no single criterion scores below 7.
 - A judge is a fresh agent with no stake in the build. It sees screenshots and the running page, never the builder's notes.
 - The six criteria are: visual craft, the walkthrough moment, finished product, honest labels, legibility and access, distinctiveness.
 - A judge below the bar returns concrete fixes to lane L15. A new panel of three judges then scores the next round.
 - The rubric is `UI-JUDGE-RUBRIC.md` in the orchestrator folder (`D:/Development/AI ML/WorldFS-wt/`). It is outside the repository.
Why:       The user's instruction. Independent judges with no knowledge of the build cannot grade their own work (principle 1: tell the truth).
Consequences:
 - Each round costs tokens and time. The dashboard is not merged as final until a panel passes.
 - The rubric is not in git. If the repository should carry it, copy it into `ui-design.md` (Opus decides).
 - The hosted dashboard (D-101) falls under the same gate.
Revisit if: The user changes the bar or the number of judges.

## D-107 — Model routing, user directive: Sonnet implements, Opus plans and reviews
Date:      2026-12-09
Status:    accepted
Area:      process
Context:   CLAUDE.md section 5.1 routes planning and review to Opus, code to Sonnet and bookkeeping to Haiku. On 2026-12-09 the user directed: Sonnet implements, and Opus plans, reviews and handles hard discussions.
Options:   A. Keep Haiku for tools and records lanes. B. Follow the directive for all new lane work.
Decision:  B. Lanes started on or after 2026-12-09 (the L9 clean-clone check, this records batch, L17, L18, L19) run on Sonnet. Opus plans, reviews every merge, and takes the hard discussions with the user. Haiku is not used for new lanes.
Why:       The user's instruction.
Consequences:
 - CLAUDE.md section 5.1 rule 5 ("Haiku does the bookkeeping") no longer matches practice. CLAUDE.md is unchanged, because it may only be edited with the user's yes.
 - The attribution log in models.md names the model that did each lane.
Revisit if: The token budget runs short and the user wants Haiku back for small tasks.

## D-108 — JPEG decoder: chroma is replicated, not interpolated
Date:      2026-12-09
Status:    accepted
Area:      perception
Context:   Lane L14's choice. D-86 chose our own baseline JPEG decoder. JPEG stores colour at a lower resolution than brightness, so the decoder must enlarge the colour planes.
Options:   A. Interpolate the colour planes (smoother edges). B. Replicate each colour sample (simpler, cheaper).
Decision:  B. Chroma is replicated.
Why:       Colour names come from region averages (D-89), so a blurred or blocky chroma edge does not change a name. B needs no multiply per pixel and is easy to test.
Consequences: A pixel-exact match with other decoders is not claimed. Output differs at colour edges.
Revisit if: Naming misreads small or thin coloured parts, or a real camera frame shows visible colour bleed.

## D-109 — Stacking: FS-54 wins over design-doc 11.2 check 13 in P0
Date:      2026-12-09
Status:    accepted
Area:      filesystem
Context:   design-doc 11.2 check 13 asks the referee whether an object will rest stably where it is put, which reads as if an object may rest on another object. FS-54 says the destination parent must be a place or a container object, otherwise `ENOTDIR`.
Options:   A. Let the referee judge stacking on any object. B. The tree refuses a destination that is an object but not a container, before the referee is asked.
Decision:  B for P0. A destination that is an object but not a container gets `ENOTDIR` from `wfs-tree`, before the referee. The referee's stability check applies to surfaces and containers.
Why:       The filesystem spec is the contract (filesystem-spec header), and one refusal point keeps the tree honest (principle 2).
Consequences:
 - Nothing stacks on a plain object in P0. The warehouse's ball-bearing row (walkthrough.md 1.2, "nothing stacks on a sphere") now ends in `ENOTDIR`, not a stability sentence. Check the wording in content.md.
 - design-doc 11.2 check 13 is narrower than its table reads. design-doc is not edited here.
Revisit if: Stacking on objects becomes a P1 feature.

## D-110 — Rules fail closed (security findings SEC-01, 02, 04, 05, 06)
Date:      2026-12-09
Status:    accepted (Opus decision from the L13 review)
Area:      safety
Context:   Lane L13 found that a `class=` deny rule is skipped for a low-confidence or NaN label (SEC-01), and several other ways a rule can silently not apply (SEC-02, 04, 05, 06). config-thresholds said class rules skip labels below WFS_LABEL_CONF_MIN. MORNING.md had asked the user for a decision and recommended fail closed.
Options:   A. Keep failing open: an unsure label skips the rule. B. Fail closed everywhere a rule cannot be applied with certainty.
Decision:  B.
 - An uncertain or NaN label fails closed for deny, limit and slow rules.
 - A closed zone covers its subtree, matched on path components, not on a string prefix.
 - The rules parser rejects non-canonical paths.
 - A rules file that fails to load means the referee refuses every move, with a `why` that names the file and line. This is different from an empty file, which means zero rules (D-99).
 - `WFS_RULE_TEXT_LEN` goes from 96 to 256. It is a CONFIG-REQUEST; `config.h` is changed only in the batch pass.
Why:       A refusal that should not have happened costs one retry; an approval that should not have happened moves the arm (principle 3, keep the arm safe).
Consequences:
 - Lane L5 changes the parser and the rule matching; lane L8 changes the boot glue. Both add tests. BUG-006 to BUG-011 track the work.
 - config-thresholds.md and the rules documentation must say that a low-confidence label no longer skips a rule (L10 updates them when L5 lands).
 - Some legitimate moves will be refused until the label is confirmed. That is the intended trade.
Revisit if: Refusals from low-confidence labels make the walkthrough unusable. Then raise the confidence of the labels, not the rule's tolerance.

## D-111 — Perception uses the site's known support places as priors
Date:      2026-12-09
Status:    accepted
Area:      perception
Context:   Lane L12's chain test showed that plane discovery alone never finds the 12 cm shelf tops or the tote floors.
Options:   A. Discover every support plane from depth alone. B. Start from the site's known place layout (footprint and height) as support-plane priors, and discover only as the fallback.
Decision:  B.
Why:       Discovery alone never finds those planes (L12's chain test), and on a fixed bench the layout is known.
Consequences: `wfs-eyes` needs the place layout at start-up. Where it is read from is the glue's choice and is not recorded yet.
Revisit if: The camera watches a place that is not in the layout (the real desk, D-104, is the first case).

## D-112 — Cloud mirror: no Storage bucket; resources only after the user approves (amends D-101)
Date:      2026-12-09
Status:    accepted
Area:      architecture
Context:   D-101 named a Storage bucket (`omnicult-app-worldfs`) for camera frames. In this shared project a bucket can only be gated by "any signed-in user", and that would expose the frames to the users of the user's other apps.
Options:   A. Keep the bucket. B. No bucket: mirror the camera frame as a Firestore document, readable only through the viewers rule.
Decision:  B.
 - The mirror uses Firestore (database `worldfs`) and a Firebase Hosting site (`worldfs-qnx`). Both are new and touch nothing that exists.
 - Cloud resources are created only after the user approves them. The steps are in `cloud/MORNING-CLOUD.md`, written by lane L18.
Why:       The viewers rule can name who may read a frame; a bucket in this project cannot (D-101's isolation goal).
Consequences:
 - D-101's Storage clause and its open question about real-camera frames in Storage are closed: frames, if mirrored, go to Firestore behind the viewers rule.
 - A Firestore document has a size limit, so a mirrored frame must be small. L18 chooses how.
 - If the user approves, two authorised domains must be added in the Firebase Console (MORNING.md).
Revisit if: The viewers rule cannot be made to work, or the frames are not worth mirroring.

## D-113 — The depth-less plane code is `plane_ray`, and a camera below the desk is refused
Date:      2026-12-09
Status:    accepted
Area:      perception
Context:   Lane L14 needs a footprint for objects seen by a camera with no depth (D-104). Lane L3 owns `qnx/eyes/plane.c`.
Options:   A. Add the code to `plane.c`. B. A new file with its own name.
Decision:  B. The files are `qnx/eyes/plane_ray.c` and `plane_ray.h`. `PLANE_E_BELOW` refuses a camera that is not above the desk.
Why:       Ownership: one lane per file.
Consequences: Two plane files exist in `qnx/eyes/`. A reader should look in `plane_ray.*` for the desk footprint.
Revisit if: The two plane files are merged under one owner.

## D-114 — The walkthrough script was rehearsed against the referee, and its contradictions were fixed
Date:      2026-12-09
Status:    accepted
Area:      scope
Context:   Lane L16 ran every `mv`, `cp` and `rm` of the walkthrough through the referee in script order (report; commit 9318cdb). It found that scene 4b, `pack.sh` rows 5.1 and 5.4, and the scene 7 fallback contradicted the scene.
Options:   Not recorded in the brief.
Decision:  walkthrough.md is amended as follows.
 - Scene 3 is `mv /world/shelf/upper/gear /world/orders/1042/`, matching CLAUDE.md.
 - The shelf holds `gear`, `gear.2` and `gear.3`.
 - Scene 4b (`gear.2` into 1042) is refused with `ENOSPC`, because tote 1042 is full after scene 3.
 - `pack.sh` packs the first free instance of each order line's class: `gear.2` into 1043 and `gear.3` into 1044. The point to make on camera: it is an ordinary shell script using `ls` and `mv`.
 - The solvent is 100 mm tall, so sam's scene-7 move fits.
Why:       A script that contradicts its own scene fails on camera. A paper rehearsal against the real referee finds that before QNX exists.
Consequences:
 - This is a paper rehearsal of the referee's answers. It does not show that the moves succeed in physics: the dry run of the walkthrough move currently fails (BUG-026). Do not claim otherwise.
 - The `pack.sh` text in walkthrough.md is intended, not yet run.
Revisit if: The dry run in physics shows that a scene needs a different order or a different object.
Extension (2026-12-09, D-121): the `pack.sh` bullet above is superseded in part. The script packs order 1043 only (`gear.2`, `bracket`, `sensor-box`); `gear.3` is left for scene 7, where the AI packs order 1044. The first-free-instance rule stands.

## D-115 — filesystem-spec and content.md reconciled: content.md wins on wording and formats, the spec wins on errno and behaviour
Date:      2026-12-09
Status:    accepted
Area:      filesystem
Context:   The two documents disagreed in several places. Lane L11 (filesystem scripts) listed ten conflicts; L10 could not find that list in git, so the rulings below are the coordinator's and the amendments were found by comparing the two documents, the code on main (`qnx/tree/props.c`, `events.h`, `audit.h`) and L11's script comments.
Options:   A. Keep both texts and let each reader choose. B. Settle each difference by one rule, and amend the loser.
Decision:  B, by these rulings (relayed by the coordinator).
 - content.md wins on wording and formats: the property files (`.pos`, `.size`, `.mass`, `.class`, `.color`, `.conf`, `.fragile`, `.state`, `.seen`; the spec keeps `.pose`, `.shape`, `.confidence`), the status, events and timing formats (content.md 6.1, 7.1, 6.6), the audit line (content.md 7.2 replaces FS-121) and the `why` sentences (D-75; filesystem-spec 8.3 now points to content.md 4.2).
 - filesystem-spec wins on errno and behaviour: views give `EROFS` (D-96; FS-25, 29, 54, 62, 63, 89); FS-44 stays `EACCES`; moving into itself is `EINVAL` (FS-55); a parent that is not a place is `ENOTDIR` (FS-54); a not-graspable object is `ERANGE` (D-74); the payload limit is `EFBIG`; a stop is accepted while the camera is stale (D-97, FS-117).
 - The `refused` event kind is added to content.md 7.1, and content.md 4.2's `EFBIG` for "Too big for the gripper" is corrected to `ERANGE`.
Why:       content.md is the single source for what the user sees (D-75), and the spec is the contract for what the filesystem does (D-74). The code on main (`props.c`, `events.c`, `audit.c`) already follows content.md for the property, event and audit formats.
Consequences:
 - The amendments are listed by FS id in `diff.md`. The specification version stays 1 (section 13 of the spec says so); whether to bump it is the user's call.
 - Open, recorded as OP-7 and OP-8 in the spec: the kinds `low`, `short`, `stale`, `fresh` are in no content.md table and no code; `status` has no line for process health or the degraded flag; `timing` has no key for work time.
 - `qnx/tree/events.h` has no `refused` kind yet, so FS-111 is not met in code (BUG-028).
 - technical-doc 3.6 now shows the content.md audit line. flow.md, features.md (W4) and testing.md still use the old capital event names `LOW`, `SHORT`, `LEAVE`, `REFUSED`: not changed here.
 - L11's full list of ten conflicts was not seen. Any conflict outside the rulings above is not settled by this record.
Revisit if: The user wants the spec's formats, or the audit line with uid and pid, back; or L11's list shows a conflict these rulings miss.

## D-116 — rmdir on an object is EPERM in P0; rm -r is not a discard path (closes OP-9, FS-29 wins)
Date:      2026-12-09
Status:    accepted (Opus ruling, relayed by the coordinator)
Area:      filesystem
Context:   FS-29 says rmdir on an object fails with EPERM. The note under FS-62 said unlink and rmdir on an empty object directory discard it, so that `rm -r` works. Lane L11 listed the two as conflict 5; `tests/fs/fs_dir.sh` follows FS-29.
Options:   A. The note: rmdir on an empty object discards it, so `rm -r` works. B. FS-29: rmdir on an object is EPERM; discard goes through one explicit command.
Decision:  B, for P0.
 - `rmdir` on an object fails with `EPERM` (FS-29 stands).
 - FS-59 stays: `unlink` on an object is a move to `/world/bin`.
 - In P0 the documented discard commands are `wfs rm <object>` and `mv <object> /world/bin/`. `rm -r` is not a discard path.
 - OP-9 is closed. OP-1 (how the QNX `rm` utility walks our tree) stays open and is P1.
 - FS-59 gets a VERIFY marker: whether the resource manager can tell `rmdir()` from `unlink()` in the connect unlink handler. If it cannot, both are `EPERM` on an object in P0.
Why:       A recursive walk of /world cannot be made safe until we have seen how the QNX rm utility walks our tree (OP-1). A typo such as `rm -r /world/shelf` must never bin a shelf of objects one by one. Discard keeps the same physical meaning through one explicit command.
Consequences:
 - The note under FS-62 is rewritten and the `rm` row of the spec's commands table (section 11) now reads `wfs rm object` / `mv object /world/bin/`.
 - `tests/fs/fs_dir.sh` needs no change.
 - The `wfs` helper has no `rm` command yet: it is not in `qnx/tools/man/wfs.1`, in ui-design.md or in code on main (checked at d4726df). It must be added for P0. features.md B6 and AT-B6 still say plain `rm /world/bench/wrapper`, which standard `rm` refuses for a directory; they need the same change.
 - If the VERIFY answer is that the handler cannot tell `rmdir()` from `unlink()`, then plain `unlink` on an object is `EPERM` too, and `mv` to the bin and `wfs rm` are the only discard paths.
Revisit if: OP-1 shows that the QNX `rm` walks the tree safely, or the user wants `rm -r` as a discard path (P1).

## D-117 — The scene block is version 2 (height_unknown); `.size` shows "unknown" for an unknown height
Date:      2026-12-09
Status:    accepted (coordinator instruction); extended to `.pos` and `.pose` by the two Extension paragraphs below
Area:      filesystem, scene
Context:   A camera without depth sees where an object stands and how wide it is, not how tall. Lane L4 added an explicit flag, `height_unknown`, to the scene object and bumped `WFS_SCENE_VERSION` to 2 (`qnx/common/shm.h`, lane/L4 commit d3a632f; main still has version 1 at the time of writing). When the flag is 1, `size[2]` holds the largest height the system recognises, not a measurement, and `pose.p[2]` is the bottom plus half of that.
Options:   A. `.size` prints the stand-in height. B. `.size` prints the word `unknown` for the height.
Decision:  B. Spec line FS-124: when `height_unknown` is 1, `.size` MUST show `unknown` in place of the third value, for example `0.060 0.060 unknown`. Routed to L6, who own `qnx/tree/props.c`.
Why:       A user or a program that reads `.size` must not take a conservative bound for a measured height. The refusal checks already treat the bound conservatively on their own (L4's comment in `shm.h`).
Consequences:
 - `props.c` and its host test change in L6 (handover next action 14). `.size` then has two shapes, which a program that parses three numbers must expect.
 - content.md section 5 still shows only `x y z`. Content.md wins formats (D-115), so its `.size` row needs the same sentence; this record changes the spec only.
 - The spec does not say what `.pos` shows for the third value when the flag is set (the centre is not a measurement either). Not ruled; not changed here.
 - Any reader of the scene block must know version 2. A reader that does not must not map it (the existing version gate, D-35).
Revisit if: a camera with depth makes the flag rare, or the user prefers a different spelling than `unknown`.
Extension (2026-12-09, coordinator ruling, after the entry above was written): when `height_unknown` is 1, the z of the centre is unknown too, so `.pos` shows `x y unknown` in the same form as `.size`. FS-124 now covers both files, content.md section 5 carries the form as an example line (it wins formats, D-115), and handover next action 14 routes both to L6. This supersedes the bullet above that says `.pos` was not ruled. `.pose` also has a z value and is not ruled (OP-11).
Extension 2 (2026-12-09, coordinator ruling on OP-11): wherever the tree shows the object's centre z, `.pose` included, it shows `unknown` when `height_unknown` is set: `z=unknown` in `.pose`. The orientation fields (`roll`, `pitch`, `yaw`) are unchanged. FS-124 is widened to say so and OP-11 is closed. Handover next action 14 routes `.size`, `.pos` and `.pose` to L6 together. This supersedes the last sentence of Extension 1.

## D-118 — EHOSTUNREACH covers both planning failures, no grasp and no collision-free path (closes OP-10)
Date:      2026-12-09
Status:    accepted (coordinator ruling)
Area:      filesystem, referee
Context:   content.md 4.2 gives `EHOSTUNREACH` for "No grasp" (`No safe way to grip {obj} was found from {n} candidates.`). Spec 8.1 mapped `EHOSTUNREACH` only to "no collision-free path" (FS-100), and no FS id said which errno a failed grasp search returns (OP-10).
Options:   A. `EHOSTUNREACH` for both. B. A different errno for no grasp, and a change to content.md 4.2.
Decision:  A. Spec 8.1 gets FS-125: `EHOSTUNREACH`: the planner found no grasp, or no collision-free path; the `why` names which. The 8.1 table row now reads "No collision-free path; no grasp found", with FS-100 and FS-125. OP-10 is closed.
Why:       Both are the planner failing to find a way, and the `why` sentence tells them apart (coordinator ruling). content.md 4.2 already gives this errno, so nothing there changes.
Consequences:
 - An object too wide for the gripper is a different refusal and stays `ERANGE` (FS-99, D-74; content.md 4.2 "Too big for the gripper"). FS-125 says so, because both sound like grasp problems. That distinction is my reading of content.md 4.2's separate rows; it was not part of the ruling.
 - A program that reads only the errno cannot tell the two planning failures apart. It must read `why` (FS-112).
 - glossary.md's `EHOSTUNREACH` row now names both.
 - Whether the code and the tests already do this was not checked.
Revisit if: a program needs to tell the two failures apart without reading text.

## D-119 — A fragile object heavier than 0.5 kg is refused; the gentle grip stays low
Date:      2026-12-09
Status:    accepted (coordinator ruling)
Area:      referee, control
Context:   A fragile object is held with a gentle grip of `WFS_ARM_GRIP_FORCE_FRAGILE_N` (8 N per finger). Raising that force with the object's mass would crush fragile things. L1's rig `tests/py/grip_margin.py` measured, in simulation only, how much mass the plant's gripper holds at a given per-finger force: at the fragile-move acceleration it holds 1.10 kg.
Options:   A. Raise the grip force with mass. B. Keep the gentle grip and refuse a fragile object above a mass cap.
Decision:  B. The referee refuses a fragile object heavier than `WFS_FRAGILE_MASS_MAX_KG`, 0.5 kg (`qnx/common/config.h`, section 6). The gentle grip stays at 8 N per finger on purpose. L5 implements the check and its `why`.
Why:       The cap leaves a margin of 1.10 / 0.5 = 2.2 times over what the simulated plant holds. The warehouse vial is 0.018 kg, far below the cap.
Consequences:
 - The 1.10 kg figure is simulation only (MuJoCo plant, host). It is not measured on a real arm, and the margin is only as good as the simulated friction.
 - The errno and the `why` sentence for this refusal were not ruled. content.md 4.2 and spec 8.1 have no row for it; the "Too heavy" row is the payload limit (D-92). OP-12 records the gap. L5 owns the wording and must add a row to content.md 4.2 through the records lane.
 - A fragile object between 0.5 kg and the payload limit used to be movable and now is not. `config-thresholds.md` section 6 says so under "Too high".
 - Handover next action 15 routes the check to L5.
Revisit if: a measurement on real hardware gives a different holding mass, or a fragile warehouse object heavier than 0.5 kg is wanted.

## D-120 — Scene 7 packs order 1044, not 1043
Date:      2026-12-09
Status:    accepted (coordinator ruling). The `gear.2` in Scene 7 is superseded by D-121: Scene 7's gear is `gear.3`
Area:      walkthrough
Context:   `docs/walkthrough.md` scene 7 typed `wfs ask "pack order 1043"`. The coordinator's ruling: order 1043 is packed by hand in scene 5, and the replay stub holds order 1044 with `gear.2`, `oil-bottle` and `vial`. L17 is switching its golden test to 1044.
Options:   A. Scene 7 asks for 1043. B. Scene 7 asks for 1044.
Decision:  B. Scene 7 types `wfs ask "pack order 1044"` and its expected output is three `mv` lines into `/world/orders/1044/`: `gear.2`, `oil-bottle` and `vial`.
Why:       The stub entry for 1044 already holds exactly those three moves (`data/cache/agent.json`, read on main), and `gear` is taken by scene 3.
Consequences:
 - The stub answers are hand-written: the file has `"stub": true` and its `_meta` says "hand-written stub, not model output". They will be regenerated when real model answers are recorded.
 - The stub's other pack entry, "pack order 1043", still names `gear`, which scene 3 takes. Nothing in the walkthrough script asks for it now.
 - Conflict found while editing, not ruled: scene 5 in `docs/walkthrough.md`, as written, packs both order 1044 (`gear.3`, `oil-bottle`, `vial`) and order 1043 with the script. If it does, `oil-bottle` and `vial` are already in tote 1044 when scene 7 runs. walkthrough.md carries a note under scene 7. The coordinator's ruling says 1043 is packed by hand in scene 5, which does not match what scene 5 says.
 - L17's golden test follows 1044 (coordinator's report; not read here).
Revisit if: scene 5 is rewritten, or real model answers differ from the stub.
Extension (2026-12-09, D-121): the conflict bullet above is resolved. Scene 5 packs order 1043 only, so Scene 7 packs order 1044 with `gear.3`, `oil-bottle` and `vial`; the `gear.2` in this entry's Decision line is superseded. The hand-written stub's 1044 entry still names `gear.2` and has to be changed to `gear.3` (see D-121).

## D-121 — Scenes 5 and 7 agree: the script packs 1043, the AI packs 1044
Date:      2026-12-09
Status:    accepted (coordinator ruling)
Area:      walkthrough
Context:   D-120 found that scene 5 of `docs/walkthrough.md`, as written, packed both orders (`data/orders.csv` had six lines), so `oil-bottle` and `vial` would already be in tote 1044 when scene 7 ran. D-120 left the conflict open.
Options:   Not recorded in the ruling.
Decision:  Scene 5 packs order 1043 only; scene 7 packs order 1044.
 - `data/orders.csv` becomes the header plus three lines: `1043,gear`, `1043,bracket`, `1043,sensor-box`.
 - The script takes the first free gear. That is `gear.2`, because scene 3 put the bare `gear` into tote 1042. Scene 5 then checks `cat /world/orders/1043/.status`, which reads `complete`.
 - Scene 7 packs order 1044 from its `.picklist` with `wfs ask "pack order 1044"`. The three moves are `gear.3`, `oil-bottle` and `vial`, all into `/world/orders/1044/`. `gear.3` is the only gear left on the shelf by then.
 - The story line: the script packs the order that came in as a CSV export; the AI packs the next one from a sentence.
Why:       The scenes must agree before the rehearsal (D-120). The ruling states the story line below; the reasons beyond that were not stated.
Consequences:
 - `docs/walkthrough.md` scenes 5 and 7, the checklist line for `orders.csv`, `docs/datasets.md` section 7.5 and the AT-W2 wording in `docs/features.md` are updated. The D-120 conflict note in walkthrough.md is removed.
 - D-120's `gear.2` is superseded (Scene 7 is `gear.3`); D-114's `pack.sh` bullet is superseded in part. Both carry a mark.
 - Not done in this record, because they are not documents: the file `data/orders.csv` and the replay stub `data/cache/agent.json`. The stub is hand-written (`stub: true`) and its "pack order 1044" entry names `gear.2`; it has to name `gear.3` until real model answers are recorded. L17's golden test follows the stub and must change with it. Neither file was edited here.
 - Scene 8 types `cat gear.2/.seen`, and by then `gear.2` is in tote 1043. That was already true before this ruling and is not changed here.
 - The scene 5 run time (1:05 to 1:32 in the plan) was planned for a longer job; with three moves instead of six the raw take is shorter. Not re-timed.
Revisit if: the rehearsal shows the order of the scenes should change, or the warehouse scene gets a fourth gear.
Extension (2026-12-09, coordinator ruling after 7b94fe1 was approved): scene 8 in `docs/walkthrough.md` types `cat /world/orders/1043/gear.2/.seen` twice and `mv /world/orders/1043/gear.2 /world/orders/1044/` (refused while eyes is down, then works), which matches L16's dry script. This replaces the bullet above that left scene 8's `gear.2/.seen` unchanged. Action 16 (the data files `data/orders.csv` and `data/cache/agent.json`) goes to L17; `data/` is not edited by the records lane.

## D-122 — A fragile object over the mass cap is refused with EFBIG (closes OP-12)
Date:      2026-12-09
Status:    accepted (coordinator ruling)
Area:      referee, filesystem
Context:   D-119 makes the referee refuse a fragile object heavier than `WFS_FRAGILE_MASS_MAX_KG` (0.5 kg) but gave no errno and no sentence (OP-12).
Options:   Not recorded in the ruling.
Decision:  `EFBIG`. The `why` sentence is: "<name> is fragile and weighs about <g> g; the gentle grip carries fragile parts only up to 500 g." The spec gets FS-126 and a row in section 8.1; content.md 4.2 gets a row ("Fragile, over the fragile mass cap"). OP-12 is closed. L5 implements the check and the `why`.
Why:       Not stated in the ruling. The sentence says "fragile" and gives both masses in grams, which tells it from the payload refusal that shares the errno.
Consequences:
 - In content.md the sentence is a pattern, `{obj} is fragile and weighs about {g} g; the gentle grip carries fragile parts only up to {limit_g} g.` The ruling writes 500; that is `WFS_FRAGILE_MASS_MAX_KG` times 1000, so the pattern takes the number from the config instead of a literal, and a change to the cap changes the sentence. L5 should confirm that reading.
 - Both refusals share `EFBIG`, so a program that reads only the errno cannot tell them apart. It reads `why` (FS-112). glossary.md's `EFBIG` row names both.
 - The place of this check in the fixed order of FS-110 was not ruled. It is not set here. L5 chooses and records it; the natural neighbour is the payload check, but that is a suggestion.
 - Handover next action 15 is updated: the errno and the sentence are known. Nothing was run; no code was read to see whether the check exists.
Revisit if: a program needs to tell the two `EFBIG` causes apart without reading text.
Extension (2026-12-09, coordinator ruling after 7b94fe1 was approved): (1) `{limit_g}` is confirmed: the sentence takes the cap from the config, in grams. (2) The fragile-mass check comes immediately after the payload-limit check, both `EFBIG` (the payload family); FS-110 now says so. This replaces the consequence above that left the place of the check unruled. `docs/constraints.md` 3.1 step 4 still reads `payload -> graspable -> clear to lift`; that file is not edited by the records lane, so it needs the line `payload -> fragile mass -> graspable -> clear to lift` from whoever owns it, and `docs/checklist.md` B8 compares `checks.c` against it.

## D-123 — The overhead camera's fovy is 55 degrees, not 45
Date:      2026-12-09
Status:    accepted (coordinator ruling)
Area:      perception, plant
Context:   D-67 set the overhead camera at (0.32, 0, 1.1) m with a fovy of 45 degrees. Lane L7 measured in renders that at 45 the shelf row and the bench corners fall outside the frame.
Options:   Not recorded in the ruling.
Decision:  The fovy is 55 degrees. This extends D-67; the position, the axes, the principal point, the depth range and the frames in D-67 are unchanged. The intrinsics come from the frame header, not from a constant.
Why:       The whole scene must be in view (L7, measured in renders).
Consequences:
 - `data/warehouse_scene.xml` on main still reads `fovy="45"` (checked with `git grep` on main). It is not a document and is not edited here; L7 owns the change.
 - A consumer must read `fx`, `fy`, `cx`, `cy` from the frame header and must not hard-code them. `host/plant/camera.py` derives `fy` from the model's `fovy` (read on main), so the header follows the scene file once that file changes.
 - D-67 carries a status mark and an Extension that point here.
 - Nothing was run; the render measurement is L7's and was not repeated.
Revisit if: the camera's pose changes, or an object that must be seen is still out of frame.

---

## D-124 — /world/.wfs/timing gains where= and window_max_us
Date:      2026-12-09
Status:    accepted (coordinator ruling)
Area:      tree, dashboard, docs
Context:   The dashboard (L15, 437f72f) reads `/world/.wfs/timing`. Its honest labels need two facts the file did not carry: where the numbers were measured, and the worst lateness in the window since the last read.
Options:   Not recorded in the ruling.
Decision:  Two keys are added to the timing file. `where` is host, qemu or target. `window_max_us` is the worst lateness since the previous read of the file. If `where` is absent, the dashboard says "origin not stated" and never "measured". The format is in content.md 6.6 and filesystem-spec 6.3.
Why:       The judges' rubric requires honest labels for every timing number (coordinator ruling). A trace of windows shows recent behaviour; the since-start maximum does not.
Consequences:
 - wfs-tree computes `window_max_us` from the timing ring on read. wfs-ctrl (protected) is unchanged.
 - The implementation owner is L6 (tree), later. Until it lands, the file lacks both keys and the dashboard shows "origin not stated".
 - Nothing was run on the new keys. No value of `window_max_us` has been measured.
Revisit if: the timing file gets a second writer, or a judge asks for a per-process trace.

---

## D-125 — Unnamed objects are `unknown.<id>`; limits on places, labels and class names
Date:      2026-12-09
Status:    accepted (L4 change, coordinator ruling)
Area:      scene, tree, coproc
Context:   D-60 named unnamed scene objects `obj<id>` as a stand-in until the name table was wired in.
Options:   Not recorded in the ruling.
Decision:
 - The stand-in for an unnamed object is `unknown.<id>`, replacing `obj<id>`. This supersedes the name in D-60; D-60's stand-in status otherwise stands.
 - A place list longer than WFS_MAX_PLACES is refused, not cut.
 - Class names are limited to WFS_LABEL_MAX (32).
 - Class-table header names must be spelt exactly.
 - Scene block version 3 makes WFS_CLASS_LEN 36.
Why:       A cut list or a cut name would silently change what a user's command refers to (coordinator ruling).
Consequences:
 - Any text that still says `obj<id>` is out of date. MORNING.md line 18 is updated with this entry. filesystem-spec.md does not mention the stand-in.
 - Scene block version 3 changes the layout. Not verified on QNX; the host results are in diff.md.
Revisit if: the name table lands and gives unnamed objects real names.

---

## D-126 — The repository licence is MIT (user, 2026-12-09)
Date:      2026-12-09
Status:    accepted (user decision)
Area:      docs, licence
Context:   D-25 chose Apache-2.0. The user said "we use the MIT license in all the projects".
Options:   A. Keep Apache-2.0 (D-25). B. MIT (the user's choice). C. GPL (not considered).
Decision:  The repository is MIT. `LICENSE` is the unmodified MIT text, with the copyright line "Copyright (c) 2026 WorldFS contributors". `NOTICE` is deleted, because MIT needs none. Third-party licences stay in `docs/assets.md`, `docs/datasets.md` and `assets/LICENSES/`. MuJoCo (Apache-2.0) and the arm model (BSD-3-Clause) keep their own licences. Both are compatible with an MIT repository. This supersedes D-25.
Why:       The user's instruction.
Consequences:
 - `docs/constraints.md` lines 84 and 181 still say Apache-2.0. Agents may not edit it; the user must change those two lines (MORNING.md, user to-do 7).
 - `CLAUDE.md` row "Repository licence" now says MIT. The user's instruction covers that one cell only.
 - Docs that state our licence now say MIT: `README.md`, `docs/assets.md`, `docs/checklist.md`, `docs/competition-rules.md`, `docs/submission.md`, `docs/datasets.md` (line 507), `docs/dependencies.md`, `docs/technical-doc.md`.
 - Not verified: GitHub's licence detection of the new `LICENSE`. Check the repository page after the next push.
Revisit if: the user changes the licence again, or a dependency is found whose licence MIT cannot distribute.

---

## D-127 — Amendment to D-61: the tool point is 0.2099 m from link 7
Date:      2026-12-09
Status:    proposed in lane L2; not merged. Decision text recorded here; D-61 is not edited
Area:      plan
Context:   D-61 put the tool point at the midpoint between the fingertips, 0.219258 m from link 7.
Options:   Not recorded in the lane report beyond the change.
Decision:  The tool point is 0.2099 m from link 7, the middle of the finger pad in the model. This amends D-61; D-61's hand-frame axes are unchanged.
Why:       The lane L2 report (not merged) gives this point as the grasp contact, from the model's finger pads.
Consequences:
 - Grasp and approach numbers that use the tool point change when L2 merges. Their measured values are L2's, not this note's.
 - Until L2 merges, main still uses 0.219258 m.
Revisit if: L2's merge changes the value again, or the grasp tests fail after the merge.

## D-128 — The arm model licence is Apache-2.0 (corrects D-48 and datasets.md)
Date:      2026-12-09
Status:    accepted (coordinator ruling; the vendored file is the truth)
Area:      docs, licence
Context:   D-48 and datasets.md gave the arm model's licence as BSD-3-Clause. The vendored LICENSE file is Apache-2.0 text.
Options:   Not recorded in the ruling.
Decision:  The Menagerie franka_emika_panda model is Apache-2.0. The vendored file `assets/LICENSES/franka_emika_panda-LICENSE` comes from the pinned Menagerie commit (526cc49), so it is the truth. This corrects D-48; D-48 is left as written.
Why:       The file in the repository, from the pinned commit, is the licence the model ships under.
Consequences:
 - datasets.md line 94 now says Apache-2.0.
 - Apache-2.0 is compatible with an MIT repository (D-126). The licence text stays in `assets/LICENSES/`.
Revisit if: the Menagerie commit is changed or re-pinned.

---

## D-129 — All P1 features are in scope for this build (user, 2026-12-09)
Date:      2026-12-09
Status:    accepted (user decision, in chat at 17:26 IST)
Area:      docs, scope
Context:   features.md lists 29 P1 features (P1-1 to P1-29). The user asked for every P0, P1 and P2 feature, and for the project to match the documents one to one.
Options:   A. P0 only. B. P0 and P1 in scope, P0 first (chosen). C. Everything, with no order.
Decision:  All P1 features (P1-1 to P1-29) are in scope for this build. The P0 core still goes first in review and merge order. Moving a feature between P0 and P1 is a decision record (features.md), and this is that record.
Why:       The user's instruction. The "lost priorities" risk in features.md is handled by ordering the merges, not by dropping P1.
Consequences:
 - Lanes build P1 only after the P0 items they depend on have merged.
 - Nothing here marks a P1 feature as done. Each still needs its own test and its own evidence line.
Revisit if: the deadline (features.md, roadmap.md) no longer fits the P0 core plus P1.

## D-130 — The cloud mirror is allowed, one way and read-only (user, 2026-12-09)
Date:      2026-12-09
Status:    accepted (user decision, in chat at 17:26 IST: "you can use cloud"). Supersedes the "No database" rule of constraints.md 2 (edited in d9c8a14, user-authorised)
Area:      docs, host/cloud, cloud
Context:   constraints.md said "No database". D-101 and D-112 plan a Firestore mirror of the /world state for a sign-in-gated hosted dashboard.
Options:   A. Keep "No database" and drop the hosted dashboard. B. Allow the one-way mirror under conditions (chosen).
Decision:  The cloud mirror is allowed under these conditions:
 1. One way and read-only. Nothing on QNX reads from the cloud or talks to it. The /world files stay the only source of truth.
 2. Firebase project `omnicult-app`. The database is `worldfs` and the hosting site is `worldfs-qnx`. Both are new and touch nothing that exists.
 3. Isolated resources only. Nothing of the user's other app (Kalam) is read, changed or deployed.
 4. Every deploy names its target with `--only`.
 5. Keys are read by reference from local files outside the repo (D-103). No key value is written to any file, log or commit.
 6. The honest-claims rules stay. The hosted page says what is measured, where, and when; it never shows simulated numbers as real ones.
 7. Cloud resources are created only after the user approves them (cloud/MORNING-CLOUD.md).
Why:       The user's instruction, with the conditions above so the mirror cannot reach the robot or the other apps.
Consequences:
 - constraints.md row "No database" now names this one exception.
 - D-112 (no Storage bucket) and D-101 stand under these conditions.
 - Nothing is deployed by this decision. No cloud resource has been created by it.
Revisit if: a judge's rule or the user's other apps need the mirror to be shared, or a condition above cannot be kept.

---

## D-131 — Inventory and report CSV formats; the order credit rule; the cookbook folder (coordinator ruling, 2026-12-09)
Date:      2026-12-09
Status:    accepted (coordinator ruling on lane L10 batch, 2026-12-09)
Area:      docs, host, tools
Context:   The inventory and report exports were described differently in ui-design, content and the features list. The order credit for the report was not defined. The cookbook had no fixed folder.
Options:   A. Leave the formats per document. B. Fix one format and one credit rule (chosen).
Decision:  1. `wfs inventory` writes CSV with the header `place,name,class,mass_g,state,x_m,y_m,z_m`. Any cell that begins with `=`, `+`, `-` or `@` is prefixed with a single quote so a spreadsheet does not run it as a formula.
 2. `wfs report` writes CSV with the columns `moves,refused,failed,orders`. An order is credited to the user whose last `ok` `mv` into that order today left its `.status` as `complete`.
 3. The cookbook lives in `qnx/tools/cookbook/`. It serves features H2 and H7.
Why:       One column list and one credit rule can be checked by a test and by a judge reading the file.
Consequences:
 - ui-design 2.1 and 2.6 and content.md 8 list `inventory` and `report` with these rules.
 - The formula guard and the credit rule need host tests before the features are marked done.

---

## D-132 — `.status` latch, `low` re-arm, malformed writes refused, thumbnails (coordinator ruling, 2026-12-09)
Date:      2026-12-09
Status:    accepted (coordinator ruling on lane L24, 2026-12-09). Amends flow.md 7.3 "nothing cached"
Area:      docs, tree, eyes, shm
Context:   flow.md 7.3 said status was never cached, so a tote that had been complete and lost a part looked the same as one never complete. OP-7 asked for the `low` and `short` kinds.
Options:   A. Stateless status: `short` never appears. B. A one-bit "was complete" latch per order (chosen).
Decision:  1. `.status` keeps a "was complete" latch. A missing part after `complete` gives `short`; a missing part before it gives `open`. The latch is the only state kept across reads.
 2. `low` re-arms when the bin count is `.min` or more. Until then it does not fire again.
 3. A malformed property write is refused with `EINVAL`. It is not repaired.
 4. An object counts as in a tote unless it is marked lost.
 5. Thumbnails are at most 128 px on the long side and 8 KB. They move through a seqlock shared-memory block. The shared-memory request is pending.
Why:       `short` must differ from `open` to mean anything to the operator. Refusing a bad write keeps the errno contract (filesystem-spec 8.1) honest.
Consequences:
 - content.md 7.1 has the `low` and `short` kinds (closes OP-7 in part; `stale` and `fresh` remain open).
 - The shm request for the thumbnail block is pending, so the thumbnail path is not built yet.

---

## D-133 — Undo reads `.history`; thumbnail object id; tracker pose rules (coordinator ruling, 2026-12-09)
Date:      2026-12-09
Status:    accepted (coordinator ruling, 2026-12-09)
Area:      docs, tree, eyes, scene
Context:   From lane L21 (43b7f5e). Flow 7.8 and the man pages did not say which line undo reverses. Thumbnails and the tracker had open questions about identity and bad poses.
Options:   Not recorded in the lane report. The choices are below.
Decision:  1. Undo reverses the newest `.history` line in any object, not the audit log. There is no uid filter. The tree's permission check decides. The tie refusal (two lines in the newest second) is ours.
 2. Thumbnail object id: eyes matches a detection to the one published object within WFS_TRACK_GATE_M. If none or more than one matches, there is no thumbnail. No IPC change.
 3. Tracker: a bad release pose still detaches (the arm has let go). The tracker keeps the last good pose. A bad attach pose is refused. Only a non-finite confidence is rejected.
Why:       Not stated in the lane report. The spec has no uid filter for undo, so the tree's permissions must do that job. A thumbnail must never show the wrong object.
Consequences:
 - flow.md 7.8 and worldfs(7) now match rule 1 (commit a9d3a67).
 - Test coverage for rules 2 and 3 is not confirmed in this batch.

---

## D-134 — Straight plan stages use a sample-spacing slack; trajectory buffer 40000; WFS_TRAJ_VERSION 2 (coordinator ruling, 2026-12-09)
Date:      2026-12-09
Status:    accepted (coordinator ruling, 2026-12-09). This is the D-39 update.
Area:      plan, shm
Context:   From lanes L2 (3b834c7, 8d6af67) and L8 (draft 2cec30a). The D-39 update is routed here.
Options:   Not recorded in the lane report.
Decision:  1. Straight plan stages use a slack derived from sample spacing: at most 1.0 mm, refined to 2 mm displacement.
 2. RRT, carry, home and single-pose worlds keep the fixed 3 mm. This is unproven and is a follow-up.
 3. The trajectory buffer holds 40000 samples. WFS_TRAJ_VERSION is 2.
Why:       Not stated in the lane report.
Consequences:
 - D-39's text is not edited in this batch.
 - bugs.md BUG-004 still quotes WFS_TRAJ_MAX_SAMPLES = 20000 (D-39). It is left as is and needs a check against this decision.

---

## D-135 — The pure-files contract stays add-only; QNX glue goes in named files (coordinator ruling, 2026-12-09)
Date:      2026-12-09
Status:    accepted (coordinator ruling, 2026-12-09)
Area:      docs, qnx, tests
Context:   From lanes L2 (3b834c7, 8d6af67) and L8 (draft 2cec30a). Pure files are checked against an include contract.
Options:   Not recorded in the lane report.
Decision:  1. The pure-files contract stays add-only. No new exemptions.
 2. QNX glue ported to main puts its OS calls in main.c, io.c, loop.c, queue.c or connect.c, or in the glue folders.
Why:       Not stated in the lane report.
Consequences:
 - AT-N8 (features.md) is not met on main. Its move_gate is drafted and host-tested on the draft branch only. Dry run and simulate mode are plan-only.

---

## D-136 — M1 drag-and-drop is cut (coordinator ruling, 2026-12-09)
Date:      2026-12-09
Status:    accepted (coordinator ruling, 2026-12-09)
Area:      docs, scope
Context:   M1 (drag an object's folder onto a tote's folder in a file manager) is listed P0 in features.md and used in warehouse scene 6. It is first in the cut order (features.md section 12; roadmap.md 2.3).
Options:   A. Build M1. B. Cut M1; scene 6 uses a terminal file manager or a short Python script (chosen).
Decision:  M1 is cut from this build. features.md and roadmap.md mark it as cut.
Why:       Budget. P0 and the walkthrough come first (D-129). M1 is P0, so this is a P0 cut. D-129 covers P1 scope only.
Consequences:
 - Scene 6 is less visual (roadmap.md 2.3).
 - U-03 (technical-doc.md, the unknowns table) is not needed for the build.
 - walkthrough.md 218 still lists M1 as proved by the walkthrough. Not edited in this batch.
Revisit if: P0 and the walkthrough are finished with time to spare.

---

## D-137 — The DS-08 local detector is cut (coordinator ruling, 2026-12-09)
Date:      2026-12-09
Status:    accepted (coordinator ruling, 2026-12-09)
Area:      docs, host/coproc
Context:   DS-08 is the local detector: the fallback in datasets.md 5.3 with a weights download step (datasets.md step 9). The coprocessor modes are replay, local and hosted (CLAUDE.md section 3). DS-08 is not an ID in features.md or roadmap.md, so the cut is recorded here only.
Options:   A. Build the local detector as a fallback. B. Cut it; the local mode is not built for this build (chosen).
Decision:  DS-08 is cut. The local detector is not built.
Why:       Budget. P0 and the walkthrough come first (D-129).
Consequences:
 - datasets.md 5.3, its fallback row (line 213) and step 9 (line 422) still describe the local detector. Not edited in this batch.
 - features.md and roadmap.md have no DS-08 row, so no status change there.

---

## D-138 — The QNX port that needs a separate toolchain lives in `ports/`, never in `qnx/`

Date:      2026-12-10
Status:    accepted (user, in chat, 2026-12-09 17:40: "MuJoCo port approved"; Opus review of lane L31, 2026-12-10 02:22)
Area:      build, plant
Context:   Lane L31 ported MuJoCo 4.1.0 (C++) to QNX so that the arm model runs in the guest. CLAUDE.md section 3 (tech stack) says `qnx/` has no C++.
Options:   A. Put the port in `qnx/`, against the rule. B. Put it in `ports/`, outside the C11 core (chosen).
Decision:  Third-party ports (C++, a pinned tag, checksummed CMake) live in `ports/`. Nothing under `qnx/` is C++.
Why:       The core stays C11 with no third-party code (CLAUDE.md 3.1 and 4.1). The port is a build of someone else's library, not our code.
Consequences:
 - `ports/mujoco-qnx/` holds the patches, toolchain file and test. No binaries are committed.
 - The dependency rows are in `docs/dependencies.md`.

---

## D-139 — The aarch64le guest boots from a RAM image, because the SDP has no `devb-virtio`

Date:      2026-12-10
Status:    accepted in the work of lane L31 (approved by Opus at 06:02 and 09:20 on 2026-12-10); no separate ruling is recorded in the log
Area:      build, QEMU
Context:   The SDP 8.0 install has no `devb-virtio`, so a disk-backed aarch64le image cannot be built from it (BUG-045).
Options:   A. Wait for a disk driver. B. A RAM image: `io-sock`, `devs-vtnet_mmio`, fixed guest address 10.0.2.15 (chosen for the aarch64le test).
Decision:  The aarch64le QEMU test uses the RAM image. The x86_64 image keeps its disk path.
Why:       The test needs the network and the arm model, not a disk. The RAM image runs both.
Consequences:
 - Timing numbers from the aarch64le guest run under TCG (no KVM). They are QEMU numbers and not a claim about hardware.
Revisit if: a disk driver for the SDP is found, or the Raspberry Pi 5 path is taken.

---

## D-140 — `wfs-plant` is a C11 prototype in `ports/`, speaking the plant's protocol

Date:      2026-12-10
Status:    accepted in the work of lane L31 (approved by Opus at 06:02 and 09:20 on 2026-12-10); no separate ruling is recorded in the log
Area:      plant, ports
Context:   The Python plant (`host/plant/`) runs on the laptop. A guest-side plant tests the arm model on QNX.
Options:   A. Port the whole plant. B. A prototype `wfs-plant` in C11 that speaks the plant.py protocol, in `ports/` (chosen).
Decision:  `wfs-plant` is a prototype in `ports/`. It is not a process of the nine-process core and it is not a replacement for `host/plant/`.
Why:       It proves the arm model on QNX (1000 ticks; host and guest agree to 1.3e-11 in one run, recorded by L31). The Python plant stays the reference.
Consequences:
 - Measured numbers are QEMU numbers. Do not present them as QNX guarantees.
 - Per D-138, C++ stays out of `qnx/`.

---

## D-141 — Imagination glue: lane L25's proposals (whatif plan on open, `/past` read-only, imagine in the rename)

Date:      2026-12-10
Status:    proposed (lane L25, round 2, 2026-12-10; the glue list is in the lane's task output, not in the repository)
Area:      tree, plant
Context:   Lane L25 built `/whatif` and `/past` in the tree, and the imagination service (`host/plant/imagine_link.py`, UDP 47006). Its report proposes how the tree should use them.
Options:   Proposed in the lane report. Not decided.
Decision:  Not decided. The proposals are: a `/whatif` plan is made when the directory is opened; `/past` is read-only (EROFS for writes); the imagination service joins the rename pass after approval.
Why:       Lane L25's reasoning, as given in its report.
Consequences:
 - Opus to rule. Until then, the behaviour is as the lane built it.

---

## D-142 — The audit quota: a 16th check returns EACCES; EDQUOT is the alternative

Date:      2026-12-10
Status:    proposed (lane L26, 2026-12-10 06:07; the user or Opus decides; open at the log's last entry)
Area:      tree, audit, ACL
Context:   Lane L26 adds per-user quotas. The referee has 15 checks; a quota is a 16th.
Options:   A. Quota failure is `EACCES` (the user may not write). B. `EDQUOT` (the disk-quota errno), which the shell's error table may not know.
Decision:  Not decided. The lane proposes A, and names B as the alternative.
Why:       The lane's reasoning. `EACCES` is in the shell's table already; `EDQUOT` would need a new row in `wfs`'s error table.
Consequences:
 - Until ruled, the quota check is not wired to a user-visible error.

---

## D-143 — Actuator hook: a refused command leaves the scene unchanged; the default bind is 127.0.0.1

Date:      2026-12-10
Status:    accepted (Opus review of lane L27 round 2, approved with nits at 08:30 on 2026-12-10)
Area:      plant, tree, actuator
Context:   Lane L27 lets the tree send actuator commands for `.door` and `.power` to the plant through `host/plant/actuate_cmd.py`.
Options:   The lane's design is the only one recorded.
Decision:  A refused command (EINVAL, ENOENT or EBUSY) changes no scene; a twin-world test proves it. The plant's actuator port listens on 127.0.0.1 by default. The protocol's size and layout are guarded in `actuate_msg.h` (24 B, 24 B, 528 B).
Why:       Refusal must not move the world. Loopback limits who can command the simulator.
Consequences:
 - The stand-in markers in the lane's files stay. A wording change (9e46033) had replaced the markers; Opus reverted it (aa48e9b).
 - Port 47005 is in D-148.

---

## D-144 — Hardware link (lane L30): position mode only, no clamping, fault latch cleared by an operator

Date:      2026-12-10
Status:    proposed (lane L30 report, 2026-12-10 04:28); the 7-joint or 5-joint question is open with the user (BUG-074)
Area:      armdrv hardware link, datasets
Context:   Lane L30 adds the serial link to the real arm (`--hw`, `WFS_ARM_TTY`, `WFS_ARM_CAL`). The design is in its report.
Options:   Proposed in the lane report. The alternatives were not recorded.
Decision:  Proposed: position mode only; no clamping (an out-of-range goal is refused, not cut to a limit); a fault latches the link until an operator clears it.
Why:       Lane L30's reasoning. Clamping hides a bad goal from the operator; a latch stops a fault from clearing itself.
Consequences:
 - Not yet approved. The real-arm joint count is open with the user (datasets.md and BUG-074).

---

## D-145 — The second `D-31` heading is a worked example, not a decision

Date:      2026-12-10
Status:    proposed (lane L30 report, 2026-12-10; the numbering is not yet ruled)
Area:      docs
Context:   The file has two headings `## D-31`. Both sit in section 8, the worked example on how to record a decision. Neither is a decision of the project. No real D-31 entry is in this file.
Options:   A. Renumber the example headings. B. Leave them, and say so here (chosen, for now). The file is append-only, so renumbering would rewrite history.
Decision:  Proposed: leave the two example headings as they are. Real decisions never reuse an id. New entries continue from the next free number (after D-148).
Why:       The rule "append only" in the header of this file. The example headings are not cited as decisions anywhere.
Consequences:
 - Search for `D-31` finds the example headings too. Read section 8 before citing D-31.

---

## D-146 — Judge request v2: `ipc.h` carries the judge request with the active-job fields, and bridges use version 2

Date:      2026-12-10
Status:    accepted (Opus, 2026-12-10 05:35; committed as cb697e0 under a one-shot protected allow, which was then revoked)
Area:      ipc, tree, referee, plant
Context:   The judge request needed the active job id, the caller pid, the e-stop time and four flags (ACT, STOPPED, HAND_PRESENT, BUSY). The change needed a global `WFS_IPC_VERSION` bump to 2.
Options:   A. Bump the global version and leave `bridges.py` at version 1: this breaks the plant link (rejected). B. Set `bridges.py` `IPC_VERSION` to 2 as well (chosen).
Decision:  Option B. The judge request is 88 bytes, version 2. `bridges.py` `IPC_VERSION` is 2. The version test is re-pinned, and a version mutation now sends an older peer.
Why:       Option A would have broken the plant link (a near miss, recorded in `bugs.md` section 8).
Consequences:
 - Lane L34 fills the new judge fields in the port.
 - Any new peer must check the version.

---

## D-147 — The `rt-startup-only` waiver: `printf`-family calls are allowed before the loops only

Date:      2026-12-10
Status:    accepted (Opus, 2026-12-10 06:00; committed as 6f6aaf4 on `ai/port-rt`, approved with lane L36)
Area:      ctrl, safety, armdrv, tests
Context:   The contract `c_rt_forbidden_calls` bans `printf`-family calls in the real-time modules. Start-up messages in `main()` are useful and cannot hurt the loop, but the scan cannot tell them apart (BUG-058).
Options:   A. Exclude whole files from the scan. B. A waiver marker, `rt-startup-only`, on a line, allowed only in `main()` before the loops start (chosen).
Decision:  Option B. The waiver is a marker on the line, checked by the contract. Runtime paths log through slog2 and never through stdio.
Why:       A file exclusion would also hide the runtime calls. A marker keeps the rule and the reviewable exception together.
Consequences:
 - The contract's exceptions are listed by the marker only; there is no file-level exclusion for the real-time modules.

---

## D-148 — Ports 47005 (plant actuators) and 47006 (imagination)

Date:      2026-12-10
Status:    accepted (Opus review: 47005 approved with lane L27 round 2 at 08:30; 47006 set by Opus at 08:45 after a collision)
Area:      plant, tree, config
Context:   Lane L27 chose 47005 for the actuator port. Lane L25 chose 47005 for imagination. They collided.
Options:   A. Move the actuator port. B. Move the imagination port (chosen).
Decision:  `WFS_PLANT_ACTUATE_PORT` is 47005 (env `WFS_PLANT_ACTUATE_PORT`, default in `host/plant/actuate_cmd.py`). `WFS_IMAGINE_PORT` is 47006 (`qnx/imagine/imagine.h`, env override).
Why:       The log records the collision and the fix, not a longer reason. The actuator port is the one approved in L27 round 2.
Consequences:
 - Both are UDP or loopback-only defaults; see D-143 and `env.template.md`.

---

# 8. Worked example: recording a decision well

**Situation.** On 2026-12-09 the first loop test shows torque control oscillating in the simulator, and position control working at once.

Poor entry:

```
## D-31 — Use position control
Decision: position control.
Why: it works better.
```

It does not say what was tried, what is given up or when to come back.

Good entry:

```
## D-31 — Position targets at the driver for P0
Date:      2026-12-09
Status:    accepted
Area:      motion
Context:   Torque control with gravity compensation oscillated on joints 4 and 6
           in the plant at 1 kHz with the first gain set. Position targets to the
           plant's built-in servos tracked within 0.5 degrees immediately.
Options:   A. Tune torque gains (unknown time).
           B. Position targets; the 1 kHz loop still samples the trajectory and
              writes a command every tick.
Decision:  B for P0.
Why:       Principle 6 (finish). The timing claim is unchanged: the loop still
           runs at 1 kHz and is still measured.
Consequences: law.c is a pass-through plus limits. "Gravity compensation" must
           be removed from the README and the technical doc until it is real.
Revisit if: Real hardware (P1-13), or spare time after MS-5.
```

Note the "consequences" line: a decision that changes what we may truthfully claim must say so.

---

# 8b. Decisions and the claims they allow

Some decisions exist mainly so that a public sentence is true. If one of these is reversed, the sentence must go.

| Public sentence | Depends on | If reversed |
| --- | --- | --- |
| "The command returns only when the camera confirms it" | D-07 | Remove from the narration |
| "No robotics framework" | D-14, D-21 | Remove from the closing line |
| "Nine QNX processes" | D-09, D-10 | Change the number if the referee is merged |
| "Runs with no API key and no GPU" | D-18 | Remove from the README |
| "It passes the same permissions and physics as everyone else" (the agent) | D-19 | Remove scene 7's last sentence |
| "You cannot copy stock" | D-06 | Remove scene 4d |
| "Five independent layers" | D-16 | Recount |
| "Starts read-only and stopped" | D-30 | Remove from the safety description |
| "Nothing on QNX talks to the cloud; the hosted view is a read-only copy" | D-101 | Remove from the architecture text and the video |
| "A real camera, a simulated arm" | D-104 | Remove the desk segment from the video |
| "A rules file that cannot be read stops every move" | D-110 | Remove from the safety description |

Before reversing any decision in the left-hand "depends on" column, search the README, `walkthrough.md` and `submission.md` for the sentence.

---

# 9. Instructions for AI agents

- Search this file before changing behaviour that looks deliberate.
- Append; never edit past entries except to mark one superseded.
- Number sequentially. Do not reuse a number.
- If your change contradicts a decision here, stop and tell the user.
- If a decision changes what public text may claim, update `submission.md`, `walkthrough.md` and the README in the same session, and say so in the entry's consequences.
- Haiku may format an entry. Only Opus or the user decides.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `design-doc.md` | The design these decisions produced |
| `technical-doc.md` | The implementation choices in detail |
| `architecture.md` | Open architecture questions AQ-1 to AQ-5 |
| `filesystem-spec.md` | Open points OP-1 to OP-6 |
| `constraints.md` | Rules that decisions may not break without the user |
| `roadmap.md` | Scope and date changes |
| `bugs.md` | Problems that led to decisions |
