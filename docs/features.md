# WorldFS — Feature Catalogue

| Field | Value |
| --- | --- |
| Document | `docs/features.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. Every feature is ⏳ not started |
| Owner / authority | The user. This is the single list of feature IDs; every other doc refers to these IDs |
| Edit policy | Keep in sync. Never reuse or renumber an ID. A cut feature keeps its ID and gets 🚫 |
| Related | `design-doc.md`, `roadmap.md`, `testing.md`, `walkthrough.md`, `handover.md` |

---

# 0. Purpose

## 0.1 Why this document exists

The design doc explains systems. The roadmap explains dates. Neither is a checklist. Without one flat list of features with stable IDs:

- Two agents build the same thing under different names.
- A feature is "done" in handover but has no test that proves it.
- Nobody can answer "what exactly is in the core slice?" in one glance.

## 0.2 What goes wrong without it

| Failure | Example |
| --- | --- |
| Silent scope creep | An agent adds "voice control" because it seemed natural |
| Untestable claims | "Permissions work" with no acceptance test |
| Lost priorities | A P1 item is built while a core item is unfinished |
| Walkthrough mismatch | The video shows a feature the repo does not have |

## 0.3 How to use it

- Find a feature by ID. Read its row. Read its acceptance test in section 10.
- Before starting a feature, check its "needs" column. Do not start if a dependency is not ✅.
- When a feature is finished, change its status here **and** in `handover.md`, and name the test that passed.
- "Written" is not "done". A feature is ✅ only when its acceptance test passes on the user's machine.

## 0.4 Status icons

| Icon | Meaning |
| --- | --- |
| ✅ | Verified by its acceptance test |
| 🟡 | Partly working; say what is missing |
| ⏳ | Not started |
| ❌ | Broken |
| 🚫 | Cut (say when and why in `decisions.md`) |

## 0.5 Priority tags

| Tag | Meaning | Count |
| --- | --- | --- |
| P0-core | Must ship. The 15-feature slice | 15 |
| P0 | Full prototype. Cut only in the published order | 60 |
| P1 | Complete product. After the deadline | 29 |

## 0.6 Model routing per feature

The "model" column says who implements. Opus plans and reviews; it does not implement. See `models.md`.

| Code | Meaning |
| --- | --- |
| S | Sonnet implements; Haiku does bookkeeping |
| S+O | Sonnet implements; **Opus must review** (protected module or hard reasoning) |
| H | Haiku can do it alone (docs, scripts, boilerplate) |

---

# 1. Basic: it works at all

These make the first `mv` possible. Eleven of the thirteen are core.

| ID | Feature | What it does | Why it exists | Pri | Needs | Model | Status |
| --- | --- | --- | --- | --- | --- | --- | --- |
| B1 | Mounted world | `wfs-tree` attaches at `/world`; `ls` lists places and objects | Without a mount there is no product | P0-core | — | S+O | ⏳ |
| B2 | Property files | `.class`, `.pose`, `.size`, `.mass`, `.color`, `.state`, `.seen`, `.confidence` readable as one-line text | Standard text tools must work on object data | P0-core | B1 | S | ⏳ |
| B3 | Move by `mv` | `rename` across places triggers pick and place and blocks until verified | The headline | P0-core | B1, B8, B9, B11 | S+O | ⏳ |
| B4 | Meaningful `ls -l` | Mass as size, last-moved as time, owner and mode | Makes `find`, `du` and "File too large" coherent | P0-core | B1 | S | ⏳ |
| B5 | Rename in place | `mv cup mug` in one directory relabels with no motion | Users must be able to correct or personalise names | P0 | B1 | S | ⏳ |
| B6 | Discard by `wfs rm` (or `mv` to the bin) | `wfs rm <object>` carries the object to the bin (D-116) | Discard needs a physical meaning. Plain `rm` and `rm -r` do not discard in P0: `rmdir` on an object is `EPERM` | P0 | B3 | S | ⏳ |
| B7 | Correct error codes | Each refusal returns the errno in the spec | Scripts and tools rely on exit status | P0-core | B3 | S | ⏳ |
| B8 | Arm driver | `/dev/arm0` resource manager with read, write, `devctl` | The only door to the hardware | P0-core | — | S+O | ⏳ |
| B9 | 1 kHz control loop | Timer-pulse driven trajectory tracking with gravity compensation | The real-time claim | P0-core | B8 | S+O | ⏳ |
| B10 | Simulated plant and camera | MuJoCo arm, objects, overhead colour and depth, both bridges | Stands in for hardware | P0-core | — | S | ⏳ |
| B11 | Geometry perception | Plane removal, clustering, shape fitting, on QNX | Control and physics must not need a network | P0-core | B10 | S | ⏳ |
| B12 | Stable identity | Names survive moves and short occlusion | Scripts refer to objects by path | P0-core | B11 | S | ⏳ |
| B13 | Naming by model | New blobs named through the coprocessor | Nobody types object names | P0-core | B11 | S | ⏳ |

---

# 2. Necessary: it can be trusted

| ID | Feature | What it does | Why it exists | Pri | Needs | Model | Status |
| --- | --- | --- | --- | --- | --- | --- | --- |
| N1 | Permissions with physical effect | `chmod`, `chown` and groups decide what the arm may touch | Controlled stock and restricted zones with tools IT already has | P0-core | B3 | S+O | ⏳ |
| N2 | The referee | All 15 checks, in order, each with its own refusal | Refuse early, explain fully | P0 | B3 | S+O | ⏳ |
| N3 | Verify after every move | Success only when the camera confirms | The tree never lies | P0 | B3, B12 | S | ⏳ |
| N4 | Staleness | Writes refused with `ESTALE` when vision is behind | Acting on old data is unsafe | P0 | B11 | S | ⏳ |
| N5 | Safety monitor and emergency stop | Independent top-priority process; stop by file write | No single bug can cause runaway motion | P0-core | B8 | S+O | ⏳ |
| N6 | Audit log | Every write: who, what, verdict, outcome | Traceability is a buyer requirement | P0 | B3 | S | ⏳ |
| N7 | The `why` file | One sentence with numbers for the caller's last refusal | People need reasons, not codes | P0 | N2 | S | ⏳ |
| N8 | Three modes | `observe`, `simulate`, `act` | Safe default; test before acting | P0 | B3 | S | ⏳ |
| N9 | Request queue | One move at a time, by priority then arrival | One arm cannot do two things | P0 | B3 | S+O | ⏳ |
| N10 | Supervised restarts | High Availability Manager restarts vision, scene, planner | Uptime; the microkernel story | P0 | U-06 | S | ⏳ |
| N11 | Driver-level limits | Out-of-range commands rejected at `/dev/arm0` | A planner bug must not reach the motors | P0 | B8 | S+O | ⏳ |

---

# 3. Required: it scores on the criteria

| ID | Feature | What it does | Why it exists | Pri | Needs | Model | Status |
| --- | --- | --- | --- | --- | --- | --- | --- |
| R1 | Security policy | Typed processes; restricted attach points; nothing as root | QNX-specific technology; least privilege | P0 | U-06 | S+O | ⏳ |
| R2 | Timing evidence | `.wfs/timing` and a histogram | The real-time claim must be a number | P0-core | B9 | S | ⏳ |
| R3 | Kernel trace | A captured trace of one full `mv` | Proof of which process ran when | P0 | B3 | S | ⏳ |
| R4 | Boots into the world | Custom image ends at a mounted `/world` | Feels like a product | P0 | B1 | S | ⏳ |
| R5 | Evidence file and docs | `qnx-evidence.md`, README, licence | The organisers require the QNX link be pointed to | P0-core | all core | H | ⏳ |
| R6 | Replay coprocessor | Walkthrough runs with no key and no GPU | Judges must be able to run it | P0 | B13 | S | ⏳ |
| R7 | Test results in the repo | Scene and move sets with scores | Claims need evidence | P0 | N2 | S | ⏳ |

---

# 4. Advanced: it is technically deep

| ID | Feature | What it does | Why it exists | Pri | Needs | Model | Status |
| --- | --- | --- | --- | --- | --- | --- | --- |
| A1 | Live streams | `tail -f .pose` and `poll()` wake only on change | Monitoring without polling | P0 | B2, U-12 | S+O | ⏳ |
| A2 | Event stream | `.wfs/events` emits arrive, leave, move, appear, vanish, refused, low | Event-driven scripts | P0 | A1 | S | ⏳ |
| A3 | Site rules language | `deny`, `limit`, `keep`, `slow`, `zone` | Changeover without reprogramming | P0 | N2 | S | ⏳ |
| A4 | Dry run | Write a command to `plan`; read verdict, placement, duration | Test safely | P0 | N2 | S | ⏳ |
| A5 | Containers | Objects inside objects; a loaded tote carried level | Totes are the business case | P0 | N2 | S+O | ⏳ |
| A6 | Stacking | Stability and support checks | Shows physics is real | P0 | N2 | S | ⏳ |
| A7 | Zones | `mkdir` defines a zone; removing search permission closes it | No-go areas | P0 | N1 | S | ⏳ |
| A8 | Live views | `by-class/`, `by-color/` | Query by attribute with `ls` | P0 | B2 | S | ⏳ |
| A9 | Links that follow | A symbolic link stays valid as the object moves | Stable handles for scripts | P0 | B12 | S | ⏳ |
| A10 | Reservations | `flock` gives `EBUSY` to others | Multi-user safety | P0 | N9 | S | ⏳ |
| A11 | Urgency follows the caller | A high-priority stop overtakes a queued move | Priority inheritance, shown in a trace | P0 | N5, R3 | S+O | ⏳ |
| A12 | Path search | RRT-Connect when the straight path is blocked | Reach more of the bench | P0 | B3 | S+O | ⏳ |
| A13 | Person nearby | Slow then pause for an unknown moving blob | Basic separation | P0 | B11, N5 | S+O | ⏳ |
| A14 | Lost and found | Fallen objects appear in `/world/lost+found` | The tree stays complete | P0 | B12 | S | ⏳ |
| A15 | Recovery in motion | Slip, missed grasp, new obstacle handled | Moves fail safely | P0 | B3 | S+O | ⏳ |

---

# 5. Convenience: it is pleasant to use

| ID | Feature | What it does | Why it exists | Pri | Needs | Model | Status |
| --- | --- | --- | --- | --- | --- | --- | --- |
| C1 | Tab completion | Free, because objects are files | Zero-cost delight | P0 | B1 | — | ⏳ |
| C2 | `wfs` helper | `status`, `why`, `dry`, `undo`, `stop`, `mode`, `inventory`, `report` | Shortcuts for common reads | P0 | N7, N8 | H | ⏳ |
| C3 | Undo | Moves the last object back, from `.history` | Forgiving of mistakes | P0 | B3 | S | ⏳ |
| C4 | One-command start | `make start` | A judge's first minute | P0 | R4 | H | ⏳ |
| C5 | Manual page | `worldfs(7)` | Feels native | P0 | — | H | ⏳ |
| C6 | Dashboard | 3D view, tree, timing, log | The video needs it | P0 | B10 | S | ⏳ |
| C7 | Correct the model | `echo mug > .class` | Vision will be wrong sometimes | P0 | B13 | S | ⏳ |
| C8 | Thumbnails | `.image.jpg` in every object | File managers show what things look like | P0 | B11 | S | ⏳ |

---

# 6. Helpful: it solves real problems

| ID | Feature | What it does | Why it exists | Pri | Needs | Model | Status |
| --- | --- | --- | --- | --- | --- | --- | --- |
| H1 | Script cookbook | Sort, clear, watch an inbox, nightly tidy, restock | Shows jobs are a few lines | P0 | B3 | H | ⏳ |
| H2 | Any language | Shell, Python, C examples using only file calls | "Every program" must be shown | P0 | B3 | H | ⏳ |
| H3 | Inventory queries | `find` and `grep` recipes | Stock questions answered with standard tools | P0 | B2 | H | ⏳ |
| H4 | Inventory export | `wfs inventory` prints a CSV | Feeds spreadsheets | P0 | C2 | H | ⏳ |
| H5 | Remote operation | Operate over SSH with no client | Works from anywhere | P0 | B3 | H | ⏳ |
| H6 | Several users | Separate terminals, permissions, one fair queue | Real sites have shifts and roles | P0 | N1, N9 | S | ⏳ |
| H7 | Snapshot and compare | `tar` and `diff -r` recipes | "What changed?" | P0 | B2 | H | ⏳ |

---

# 7. Business workflows: it earns its keep

| ID | Feature | What it does | Why it exists | Pri | Needs | Model | Status |
| --- | --- | --- | --- | --- | --- | --- | --- |
| W1 | Orders as directories | `/world/orders/<id>/` with `.picklist` and `.status` | An order maps onto a tote | P0 | A5 | S | ⏳ |
| W2 | Pick-list import | A cookbook script packs orders from a CSV | The "no integrator" moment | P0 | W1 | H | ⏳ |
| W3 | Camera-checked orders | Contents compared with the pick list; mismatch sets `short` | Order accuracy is the buyer's metric | P0 | W1, N3 | S | ⏳ |
| W4 | Low-stock events | A bin with `.min` emits a `low` event | Replenishment trigger | P0 | A2 | S | ⏳ |
| W5 | Shift report | `wfs report today` from the audit log | Managers want a summary | P0 | N6 | H | ⏳ |
| W6 | Changeover without reprogramming | A new part needs a name and maybe one rule line | The core business claim | P0 | A3, C7 | S | ⏳ |

---

# 8. Signature moments: fun to watch, and why a buyer cares

These are not separate code. Each is a walkthrough beat that depends on features above. They are listed so the walkthrough and the roadmap can refer to them.

| ID | Moment | What happens | Why a buyer cares | Depends on | Pri |
| --- | --- | --- | --- | --- | --- |
| M1 | Drag and drop reality | Drag an object's folder onto a tote's folder in a file manager | No training needed | B3, C8, U-03 | Cut (D-136) |
| M2 | `chmod` stops a robot | One permission change; the arm refuses | Controlled stock with IT's own tools | N1 | P0 |
| M3 | Physics as error messages | "No space left on device", "File too large" | Mistakes are refused with a reason | N2, B7 | P0 |
| M4 | An AI that needs no robot API | `wfs ask "pack order 1044"` | Any assistant can drive the cell, under the same rules | B3, A4 | P0 |
| M5 | Kill it on camera | Kill vision; the system recovers | Uptime | N4, N10 | P0 |
| M6 | The tree is alive | `tail -f` prints a nudge at once | Live stock position | A1 | P0 |
| M7 | Matter cannot be copied | `cp` refused | The tree never shows stock that does not exist | B7 | P0 |
| M8 | Programs that never heard of robots | An unmodified script or file manager | No integration project | B3 | P0 |

---

# 9. P1: the complete product

## 9.1 Declarative reality

| ID | Feature | What it does | Why |
| --- | --- | --- | --- |
| P1-1 | Staging tree | `/whatif` is a private simulated copy; arrange it as you want the room | Describe the goal, not the steps |
| P1-2 | Commit | `wfs commit` makes `/world` match `/whatif` | Multi-step planning for free |
| P1-3 | Time travel | `/past/<time>/` read-only snapshots | "Where was it at three?" |
| P1-4 | Restore | `wfs restore <time>` | Undo a whole afternoon |
| P1-5 | Imagination | Forward physics rollout before a risky placement | Fewer failed moves |

## 9.2 More of the physical world as files

| ID | Feature | What it does | Why |
| --- | --- | --- | --- |
| P1-6 | Things that open | `echo open > cabinet/.door` | Storage beyond open shelves |
| P1-7 | Things that switch | `.power` on a lamp or machine | Machine tending |
| P1-8 | Rooms | Top-level directories as rooms, with a mobile base | Scale beyond one bench |
| P1-9 | Describe to find | `ls ".find/something to drink from"` | Query by meaning |
| P1-10 | Weigh by lifting | Joint torques give a measured mass | Trustworthy payload checks |
| P1-11 | Access control lists | Per-user grants beyond owner and group | Finer policy |
| P1-12 | Quotas | Kilograms moved per hour per user | Fair sharing |

## 9.3 More machines

| ID | Feature | What it does | Why |
| --- | --- | --- | --- |
| P1-13 | Real hardware | Raspberry Pi 5, camera, low-cost arm | The proof beyond simulation |
| P1-14 | Two arms | Workcells with a hand-off place | Larger cells |
| P1-15 | Hive | Encrypted remote worlds at `/net/<machine>/world` | Multi-site; restores a discontinued QNX capability |
| P1-16 | Mount it anywhere | `/world` on a Windows, Mac or Linux laptop | Any OS's file manager |
| P1-17 | On-target vision | A small detector on QNX via ONNX Runtime | No second machine |
| P1-18 | Plant on QNX | MuJoCo built for QNX | Fully on-target walkthrough; a port to contribute |

## 9.4 Smarter and safer

| ID | Feature | What it does | Why |
| --- | --- | --- | --- |
| P1-19 | Proper person detection | Hand and body detector | Replace the blob heuristic |
| P1-20 | Rearrangement planning | Shift blockers, then place | Fewer "no space" refusals |
| P1-21 | Learned grasping | Grasp-quality model | Odd shapes |
| P1-22 | Rule checker | `wfs lint rules` | Catch contradictions before loading |
| P1-23 | Signed audit log | Hash-chained entries | Tamper evidence |
| P1-24 | Voice | Speak a request | Hands-busy operation |

## 9.5 Around the product

| ID | Feature | What it does | Why |
| --- | --- | --- | --- |
| P1-25 | Codelab | "Mount anything" tutorial | Best Codelab prize |
| P1-26 | Bridges | REST service and ROS 2 node | Teams that prefer those |
| P1-27 | Stock reconciliation | Compare `/world` with an inventory sheet | Audits |
| P1-28 | Packaging | Installable package and Pi image | Adoption |
| P1-29 | Second scene | A kitchen from public assets | Not tuned to one table |

---

# 10. Acceptance tests

One test per P0 feature. IDs `AT-<feature>`. A feature is ✅ only when its test passes on the user's machine.

## 10.1 Core slice

| Test | Steps | Pass when |
| --- | --- | --- |
| AT-B1 | Boot; `ls /world` | Lists `shelf`, `orders`, `bench`, `bin`, `inbox`, `lost+found` |
| AT-B2 | `cat /world/shelf/gear/.pose` | One line with x, y, z within 5 mm of plant truth |
| AT-B3 | `mv /world/shelf/gear /world/orders/1042/` | Exit 0; plant shows the gear in tote 1042; `ls` agrees |
| AT-B4 | `ls -l /world/shelf` | Size column within 20% of plant mass in grams; times sensible |
| AT-B7 | Run the 80 should-refuse moves | Every errno matches `moves.yaml`; zero joint motion on any |
| AT-B8 | `cat /dev/arm0 \| head -c <size>` then a `devctl` status | A valid state record; status healthy |
| AT-B9 | Hold a pose for 10 minutes | Zero overruns; worst lateness reported |
| AT-B10 | Start the plant; view frames | 15 frames per second; arm responds to commands |
| AT-B11 | Run the 50-scene set | Median position error under 5 mm |
| AT-B12 | Run the 120 should-succeed moves | Inode unchanged across the move in 95% |
| AT-B13 | Place a new object in the plant | A named directory appears within 3 s |
| AT-N1 | As user A, `chmod a-w solvent`; as user B, `mv solvent` | "Permission denied"; zero motion |
| AT-N5 | During a move, `echo 1 > .wfs/estop` | Brake command within 2 ms; `mv` returns "Operation canceled" |
| AT-R2 | `cat .wfs/timing` | Shows median, 99.9th percentile, worst, overruns |
| AT-R5 | Open `qnx-evidence.md` | Every row's file and line exists |

## 10.2 Remaining P0

| Test | Steps | Pass when |
| --- | --- | --- |
| AT-B5 | `mv gear cog` in one directory | No motion; name persists after a move and a `wfs-scene` restart |
| AT-B6 | `wfs rm /world/bench/wrapper` (or `mv /world/bench/wrapper /world/bin/`) (D-116) | Object ends in `/world/bin` |
| AT-N2 | Run the full move set | 100% of refusals correct; 90% of should-succeed succeed |
| AT-N3 | Force a slip in the plant | `mv` returns I/O error; tree shows true location |
| AT-N4 | Pause the frame stream | Writes return "Stale file handle" within 2 s; reads still work |
| AT-N6 | Do 5 moves; read `.wfs/log` | 5 lines with user, operation, verdict |
| AT-N7 | Refuse a move; `wfs why` | A sentence naming the rule and numbers |
| AT-N8 | In `observe`, `mv`; in `simulate`, `mv` | "Read-only file system"; then tree updates with zero motion |
| AT-N9 | Two `mv` at once | Both complete, one after the other |
| AT-N10 | `kill` `wfs-eyes` | Restarted; tree fresh within 10 s |
| AT-N11 | Write an out-of-range command to `/dev/arm0` | Rejected; counter increments |
| AT-R1 | A stray process opens `/dev/arm0` | Refused by policy |
| AT-R3 | `tools/trace.sh` | A trace file with our user events |
| AT-R4 | Cold boot | `/world` is mounted with no manual step |
| AT-R6 | Run the walkthrough with network off | Works in replay mode |
| AT-R7 | `make test` | `results/summary.md` written |
| AT-A1 | `tail -f gear/.pose`; nudge the gear | A new line within 200 ms; no output otherwise |
| AT-A2 | `tail -f .wfs/events`; move an object | One `moved` line, `moved <src> -> <dst>` |
| AT-A3 | Add a `deny` line; retry a move | Refused, citing the line number |
| AT-A4 | `wfs dry mv a b` | Verdict and duration; zero motion |
| AT-A5 | `mv` a tote holding a gear | Both arrive; the gear is still in the tote |
| AT-A6 | `mv` a block onto a ball | Refused |
| AT-A7 | `chmod a-x bench/left`; move across it | Path avoids the zone or is refused |
| AT-A8 | `ls /world/by-class/gear` | Links to every gear |
| AT-A9 | `ln -s` an object; move it; read the link | Resolves to the new path |
| AT-A10 | `flock` an object; `mv` from another shell | "Device or resource busy" |
| AT-A11 | Queue a move; stop at high priority | Trace shows the stop handled first |
| AT-A12 | Put a wall between source and destination | A path around it is found |
| AT-A13 | Insert a moving blob in the workspace | Speed drops, then pauses |
| AT-A14 | Knock an object off the bench | It appears in `lost+found` |
| AT-A15 | Close the gripper on air | One retry, then I/O error |
| AT-C2 | Each `wfs` subcommand | Matches its plain-file equivalent |
| AT-C3 | Move; `wfs undo` | Object returns |
| AT-C4 | `make start` on a clean checkout | Dashboard opens; `/world` mounted |
| AT-C5 | `man worldfs` | Page renders |
| AT-C6 | Open the dashboard | Four panes live |
| AT-C7 | `echo cog > gear/.class` | Class persists |
| AT-C8 | Copy `.image.jpg` out | A valid image of the object |
| AT-H1 to H7 | Run each cookbook recipe | Does what its comment says |
| AT-W1 | `cat orders/1042/.status` before and after packing | `open` then `complete` |
| AT-W2 | Run the CSV script on `orders.csv` | Every tote the CSV names matches its pick list |
| AT-W3 | Remove an item from a packed tote in the plant | `.status` becomes `short`; event raised |
| AT-W4 | Empty a bin below `.min` | `low` event |
| AT-W5 | `wfs report today` | Counts match the log |
| AT-W6 | Add a new part type to the scene and a rule line | Packed with no C change |

---

# 11. The core slice at a glance

| # | ID | Feature |
| --- | --- | --- |
| 1 | B1 | Mounted world |
| 2 | B2 | Property files |
| 3 | B3 | Move by `mv` |
| 4 | B4 | Meaningful `ls -l` |
| 5 | B7 | Correct error codes |
| 6 | B8 | Arm driver |
| 7 | B9 | 1 kHz control loop |
| 8 | B10 | Simulated plant and camera |
| 9 | B11 | Geometry perception |
| 10 | B12 | Stable identity |
| 11 | B13 | Naming by model |
| 12 | N1 | Permissions with physical effect |
| 13 | N5 | Safety monitor and emergency stop |
| 14 | R2 | Timing evidence |
| 15 | R5 | Evidence file and docs |

**Why these fifteen:** together they give a real resource manager, a measured real-time loop, a refused move, an emergency stop and the evidence file. Those are what the technical criterion scores, and they make the first 45 seconds of the walkthrough.

---

# 12. Cut order

If time runs short, cut from the top. Never cut a core feature.

| Order | Cut | Keep instead |
| --- | --- | --- |
| 1 | M1 graphical drag and drop | A terminal file manager or a 10-line Python script |
| 2 | M4 `wfs ask` | Nothing; narrate the idea |
| 3 | N10 automatic restart | Staleness behaviour (N4) |
| 4 | B13 live naming | Replay recordings only |
| 5 | A12 path search | Straight moves at safe height |
| 6 | A1, A2 live streams | Plain reads |
| 7 | W4, W5 | W1 to W3 |
| 8 | A6, A13, A14 | — |

---

# 13. Rules for changing this list

| Rule | Why |
| --- | --- |
| A new feature needs the user's yes and a row here before any code | Scope creep is the main schedule risk |
| IDs are never reused | Old diffs and decisions refer to them |
| A cut feature stays listed with 🚫 | So nobody rebuilds it by accident |
| Moving a feature between P0 and P1 is a decision record | Priorities are promises |
| Mid-build ideas go to the "later" list in `roadmap.md` | Capture without committing |

---

# 14. Instructions for AI agents

- Before writing code, name the feature ID in your plan.
- If the task does not map to a feature ID, stop and ask.
- Do not implement a feature whose "needs" are not ✅.
- Do not mark ✅ without running the acceptance test and pasting its result into the end-of-task report.
- Do not add features. Suggest them in the "later" list.
- For a row marked S+O, an Opus plan must exist before Sonnet starts, and an Opus review must happen before merge.

---

# 15. Template: feature status update

Paste into `handover.md` when a feature changes state.

```
Feature:   <ID> <name>
Was:       ⏳ / 🟡 / ❌
Now:       🟡 / ✅ / ❌ / 🚫
Test:      <AT-id> — <pass / fail / not run>
Evidence:  <command output, one or two lines>
Missing:   <what is left, if 🟡>
Model:     <implemented by> / <reviewed by>
Date:      YYYY-MM-DD
```

Example:

```
Feature:   B1 Mounted world
Was:       ⏳
Now:       🟡
Test:      AT-B1 — fail (lost+found missing)
Evidence:  ls /world -> bench bin inbox orders shelf
Missing:   lost+found place; by-class view
Model:     Sonnet / Opus
Date:      2026-12-09
```

---

# 16. Build sequence

Features depend on each other. This is the order that never asks for something not yet built.

| Step | Features | Unlocks |
| --- | --- | --- |
| 1 | B10 (plant), B8 (driver) | Something to command |
| 2 | B9 (loop), R2 (timing) | The arm holds a pose; first timing numbers |
| 3 | B1 (static tree), B2, B4 | `ls` and `cat` work on a hard-coded scene |
| 4 | Pick and place from plant truth | The arm can move an object whose pose is given |
| 5 | B11, B12 | The tree is filled from the camera |
| 6 | B13, R6 | Objects have real names; replay works |
| 7 | B3, B7, N3 | `mv` end to end, with errors and verification |
| 8 | N1, N5, N11 | Permissions and stopping |
| 9 | N2 (rest), N4, N7, N6 | Full referee, staleness, reasons, log |
| 10 | A5, W1, W2, W3 | Totes and orders |
| 11 | N8, A4, N9, A10 | Modes, dry run, queue, reservations |
| 12 | N10, R1, R3, R4 | Restarts, policy, trace, boot image |
| 13 | A1, A2, A8, A9, C8 | Live files, views, links, thumbnails |
| 14 | C2, C6, H1 to H7, W4 to W6 | Helper, dashboard, cookbook |
| 15 | M1 (cut, D-136), M4, A3, A12, A13, A14, A15 | Walkthrough moments and depth |
| 16 | R5, R7, C4, C5 | Evidence, results, packaging |

**Why step 4 uses plant truth:** motion can be developed and tested before perception exists. Each half is debugged alone, then joined at step 5.

---

# 17. Feature to source-file map

Where each feature mainly lives. An agent given a feature ID opens these files and no others to start.

| Feature | Main files |
| --- | --- |
| B1 | `qnx/tree/main.c`, `qnx/tree/io.c` |
| B2, B4 | `qnx/tree/io.c` |
| B3 | `qnx/tree/connect.c`, `qnx/tree/queue.c` |
| B5, B6 | `qnx/tree/connect.c` |
| B7 | `qnx/common/errmap.h`, `qnx/referee/why.c` |
| B8, N11 | `qnx/armdrv/main.c`, `qnx/armdrv/limits.c` |
| B9, R2 | `qnx/ctrl/loop.c`, `qnx/ctrl/law.c`, `qnx/ctrl/timing.c` |
| B10 | `host/plant/` |
| B11 | `qnx/eyes/plane.c`, `cluster.c`, `fit.c`, `backproject.c` |
| B12 | `qnx/scene/tracker.c`, `qnx/scene/names.c` |
| B13, R6 | `qnx/eyes/coproc_client.c`, `host/coproc/` |
| N1 | `qnx/tree/perm.c` |
| N2, A5, A6 | `qnx/referee/checks.c`, `placement.c`, `stability.c` |
| N3 | `qnx/tree/queue.c`, `qnx/scene/main.c` |
| N4 | `qnx/tree/io.c`, `qnx/referee/checks.c` |
| N5, A11, A13 | `qnx/safety/` |
| N6 | `qnx/common/log.c` |
| N7 | `qnx/referee/why.c`, `qnx/tree/control.c` |
| N8, A4 | `qnx/tree/control.c` |
| N9, A10 | `qnx/tree/queue.c` |
| N10 | `qnx/supervisor/setup.c` |
| R1 | `qnx/security/worldfs.secpol` |
| R3 | `qnx/tools/trace.sh` |
| R4 | `qnx/image/` |
| A1, A2 | `qnx/tree/stream.c` |
| A3 | `qnx/referee/rules.c` |
| A7 | `qnx/tree/connect.c`, `qnx/plan/collide.c` |
| A8, A9 | `qnx/tree/views.c` |
| A12 | `qnx/plan/rrt.c` |
| A14 | `qnx/scene/relations.c` |
| A15 | `qnx/ctrl/main.c`, `qnx/plan/main.c` |
| C2, H4, W5 | `qnx/tools/wfs` |
| C6 | `host/dashboard/` |
| W1, W3, W4 | `qnx/tree/control.c`, `qnx/scene/relations.c` |
| M4 | `qnx/ask/agent.c` |

---

# 18. Feature to judging-criterion map

Which criterion each group mainly serves. Use it when deciding what to cut: do not cut the last feature that carries a criterion.

| Criterion | Carried mainly by |
| --- | --- |
| Technological implementation | B1, B3, B8, B9, N5, N9, N10, R1, R2, R3, A1, A11 |
| Design | B7, N7, N8, A4, C2, C4, C5, C6, R4 |
| Potential impact | N1, N6, A3, W1 to W6, H1 to H7 |
| Innovation and AI creativity | B3, B13, M1 (cut, D-136), M4, M7, M8 |
| Best Use of QNX-specific Technologies | B1, B8, A1, A11, N10, R1, R3 |

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `design-doc.md` | What each feature is for, in context |
| `roadmap.md` | When each feature is scheduled |
| `testing.md` | How the acceptance tests are run |
| `walkthrough.md` | Which features appear in the video |
| `handover.md` | Current status of each feature |
| `models.md` | Who implements and who reviews |
| `decisions.md` | Why features were added, moved or cut |
