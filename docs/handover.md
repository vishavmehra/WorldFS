# WorldFS — Handover (living context)

| Field | Value |
| --- | --- |
| Document | `docs/handover.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Live. Last updated 2026-12-10 (IST), main e9d6440 |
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
| Git repository | ✅ | Phase 0 on `main` (tag `phase0` at 62b6d19). Private GitHub remote exists (D-57); only Opus pushes |
| QNX SDP 8.0 installed | ✅ | Installed by the user on 2026-12-09 (16:46 IST). WSL Ubuntu-24.04, user `qnxdev`, `~/qnx800`, `qcc` 12.2 for x86_64 and aarch64le |
| QNX boots in QEMU on this laptop | 🟡 | x86_64 boots under KVM (prompt in 3 to 11 s, measured by lane L20 on 2026-12-09). Guest to WSL and Windows TCP proven; four unit tests passed in the guest. aarch64le boots under TCG from a RAM image (D-139). Timing numbers are QEMU on the laptop, not QNX guarantees |
| MuJoCo installed on host | 🟡 | In the shared `.venv` (mujoco 4.1.0). The plant and its tests have run there on Windows |
| Any code | 🟡 | Main e9d6440 (2026-12-10 10:20): host-test 227 passed, 0 failed; py-test 2120 passed, 7 environment skips. On main: the pure logic, host glue, dashboard, coprocessor, camera tools and the QNX port of all 11 programs (ai/port-tree, 69f4472) |
| Merged lanes | 🟡 | The QNX port (L34 tree, L35 eyes, scene and ask, L36 ctrl, safety, armdrv and supervisor, L37 plan and referee), L25 (`/whatif`, `/past`, commit, restore), L26 (audit seal, ACLs, lint, weigh), L27 (door and power), L30 (hardware link, emulated), L31 (MuJoCo port, `wfs-plant`), L32 (warm-up render, BUG-024), L17, L19, L21 to L24 |
| Open | 🟡 | S1: BUG-026 (walkthrough move in physics; scene cause fixed), BUG-077 (first QEMU `mv` refused; planner fixes in ab8a860, QEMU rerun pending), BUG-002 (plant stall, under investigation). Others in `bugs.md` section 7; the list for today is section 1.2 below |
| Rulings 2026-12-09 17:26 IST (user) | 🟡 | Licence is MIT (D-126; constraints.md amended in d9c8a14). All P1 features are in scope (D-129), with P0 merged first. The cloud mirror is allowed one way, read-only, under seven conditions (D-130). Nothing is deployed. CLAUDE.md is still awaiting the user's edit |
| Any feature | ⏳ | Not recounted in this refresh. No end-to-end `mv` has passed on QNX yet |
| API keys | 🟡 | The Gemini key, the Claude key and a Firebase service account exist in local files outside the repo and are read by reference (D-103). None is in `.env`. Two were pasted in chat and must be rotated (section 5, user to-do) |
| Cloud mirror (D-101) | ⏳ | Lane L18, 6 commits ahead of main, not merged. No Storage bucket (D-112): the camera frame is a Firestore document behind the viewers rule. No cloud resource exists; the database `worldfs` and the site `worldfs-qnx` are created only after the user approves. Steps are in `cloud/MORNING-CLOUD.md` on lane/L18 (not on main). Its IAM condition text is not verified. The emulator rehearsals need Java 21 (DEP-23) |
| Real-camera segment (D-104) | 🟡 | Observe only. Host side merged: L19 (3f7fe51) and L14 (37947d4). On lanes, not merged: L17 (hosted DETECT), L14 (end-to-end chain test), L19 (a vision eval on rendered frames, which is synthetic, not a real camera). The desk refusal (L5) was not seen on main. No live capture has run |
| Dashboard UI gate (D-106) | ✅ | Passed on 2026-12-09 17:20 (pass 4): three fresh judges, each 8 overall, none below 7 on any criterion. Polish fixes merged later (L15 633b26d, a44ba6e, e96f4f9). Not re-judged after pass 5, for budget |
| Video | ⏳ | Nothing recorded |
| Devpost registration | ⏳ | Not confirmed |

Status icons: ✅ verified · 🟡 partial · ⏳ not started · ❌ broken · 🚫 cut.

## 1.1 Lanes L25 to L44 (as of 2026-12-10, main e9d6440)

Opus merges; no lane pushes. Sonnet implements (D-107). The orchestrator log (`ORCH-STATE.md`, not in git) is the source. It records lanes L20 to L37 and two waves of L28 and L29. It records no lane from L38 to L44: if any of them runs, the orchestrator must add it here.

| Lane | Branch | Doing | State |
| --- | --- | --- | --- |
| L20 | `lane/L20` | QEMU bring-up: x86_64 boots under KVM; first real `mv` reached the tree, referee and planner and was refused (BUG-077). Parked until the merged port is run | Done for now; resumes on the port |
| L25 | `lane/L25` | `/whatif`, `/past`, `wfs commit` and `wfs restore`, imagination (round 2 merged, 7c7b747). Round 3 on the tree glue and the imagination launch patch | Running (round 3) |
| L26 | `lane/L26` | Audit seal, ACLs, quotas, rules lint, `wfs audit verify`, weigh and rearrange. Quota errno is open (D-142) | Running (round 3) |
| L27 | `lane/L27` | Door and power from the tree, two-arm handoff, rooms and kitchen worlds; actuator hook merged (D-143) | Running (round 3) |
| L28 | `lane/L28` | AI features: find by meaning (P1-9), ONNX on QNX (P1-17), person detection (P1-19), learned grasp (P1-21), voice (P1-24) | Running |
| L29 | `lane/L29` | Integration: hive, mount anywhere, REST and ROS 2, reconciliation, packaging, codelab | Running |
| L30 | `lane/L30` | Hardware link on the real arm: `--hw`, `WFS_ARM_TTY`, `WFS_ARM_CAL`, timer-pulse bus thread (5612943). Round 3: `wfs-start --hw` and the emulated serial path | Running (round 3) |
| L31 | `lane/L31` | MuJoCo port on QNX (`ports/`, D-138), `wfs-plant` prototype (D-140), RAM image for aarch64le (D-139). Round 3: the cause of the torque-step divergence between platforms (in L31's report; not yet a `bugs.md` entry) and a second object | Running (round 3) |
| L32 | `lane/L32` | BUG-024 fixed (warm-up render, 3cbf988). New run: `test_folder_order_and_rate` load debug and a `start_host.sh` smoke test | Running (new run) |
| L33 | `lane/L33` | Walkthrough (`make start`, `warehouse_scene.xml`, `site.rules`, `walkthrough.md`), the visible-wording rename | Done (1d5dc6c); rename pass waits for Opus batch OB1 |
| L34 | `ai/port-tree` | Tree port: judge request v2 filled, connect and queue fixes (ee44d47, e2c7d6c) | Done; on main via the port |
| L35 | `ai/port-vision` | Eyes, scene and ask port (53a0ebe) | Done; on main via the port |
| L36 | `ai/port-rt` | Ctrl, safety, armdrv and supervisor port: lateness histogram, slog2, `rt-startup-only` waiver (D-147) | Done; on main via the port |
| L37 | `ai/port-plan-referee` | Plan and referee port, secpol, `trace_mv` (cb697e0 judge request v2, D-146) | Done; on main via the port |

Opus batch OB1 (branch `ai/opus-batch1`, 10:22): the brake hold fix (BUG-047), the hardware link (from L30), the plant actuator hook (from L27), the imagination launch (from L25), the build rules for `wfs-rules-lint`, `wfs-audit` and `wfs-lint`, and the dashboard camera fix (BUG-051). Its tests were running at the last log entry. Confirm it on main before any lane merges on top.

## 1.2 Open work (as of 2026-12-10)

1. Confirm batch OB1 is on main, then rerun the first QEMU `mv` on the merged port (BUG-077, BUG-047).
2. Fix or configure the heartbeat that counts ticks (BUG-048), the ENOSYS property writes (BUG-049) and the priorities (BUG-050).
3. Lane L33's rename pass after OB1 (every later merge needs an old-name grep).
4. Rulings: D-142 (quota errno, EACCES or EDQUOT), D-141 (imagination glue), D-144 (position mode, no clamping; BUG-074: 7 or 5 joints, the user's decision).
5. The SDP has no `devb-virtio` (BUG-045). The RAM image is the workaround.
6. Lane L31's torque-step divergence between platforms (cause unknown) and BUG-046 (start-up deadlock, `plant_probe`).
7. Walkthrough: step 4b ENOSPC beat (BUG-073), and the physics run of the walkthrough move (BUG-026).
8. Record each QEMU number as QEMU, with the load it was taken under.
9. Firebase: Auth authorised domains are a user step; the hosting deploy waits for the user's yes.

---

# 2. Honest timeline

Deadline: **2026-12-15 14:00 US Eastern = 2026-12-16 00:30 IST.** Our target: submitted by 2026-12-15 21:00 IST.

| Date (IST) | Target | Actual |
| --- | --- | --- |
| 2026-12-07 | Idea chosen; design doc | ✅ Done |
| 2026-12-08 | Toolchain and skeletons | ❌ Not done. The day went to documentation. **One build day lost** |
| 2026-12-09 | Arm driver and control loop | 🟡 In progress. Pure cores of ctrl and armdrv are on main (d4726df); there is no loop `main.c` and QNX is not installed |
| 2026-12-10 | Pick and place from plant truth | — |
| 2026-12-11 | Perception | — |
| 2026-12-12 | `mv` end to end | — |
| 2026-12-13 | Trust features | — |
| 2026-12-14 | Walkthrough moments and evidence | — |
| 2026-12-15 | Record and submit by 21:00 | — |

**Consequence of the lost day:** 2026-12-09 must cover both toolchain set-up and the driver and loop skeletons. If set-up takes more than half a day, apply the cut order in `features.md` section 12 at once rather than hoping to catch up.

**Days remaining as of this update:** 7 calendar days, of which 6 are build days and 1 is recording.

---

# 3. Access and set-up checklist

| # | Item | Needed for | Status | Notes |
| --- | --- | --- | --- | --- |
| 1 | myQNX account | Downloading the SDP | 🟡 | Free. The user made an account on 2026-12-08 (D-95). The licence step and the installer download are still to do |
| 2 | QNX Everywhere licence | Using SDP 8.0 | ⏳ | Free, non-commercial |
| 3 | QNX Software Center installed | Installing packages | ⏳ | |
| 4 | SDP 8.0 installed | Building | ⏳ | Note the install path |
| 5 | QEMU target image built with `mkqnximage` | Running | ⏳ | |
| 6 | Linux host (WSL2 or native Ubuntu) | Everything host-side | 🟡 | WSL2 Ubuntu-24.04 installed (1.3 GB). The default WSL user is root; make a non-root user |
| 7 | Hardware virtualisation for QEMU | Timing | 🟡 | `/dev/kvm` present after `kvm_intel` loaded (measured). QEMU not run yet (U-04) |
| 8 | Python 3.10+ and `mujoco` | The plant | ⏳ | |
| 9 | Offscreen rendering works | The camera | ⏳ | U-14 |
| 10 | Arm model cloned | The plant | ⏳ | |
| 11 | Scene objects chosen and vetted | The scene | ⏳ | The user vets for logos |
| 12 | Google AI Studio key | Hosted naming | 🟡 | Exists locally, read by reference (D-103). A live call returned HTTP 200 on 2026-12-09. Optional; replay works without |
| 13 | NVIDIA developer key | Hosted common sense | 🚫 | Not used (D-98) |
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
| U-04 | Can QEMU use hardware virtualisation on this laptop (WSL2 or native)? | Partly: `/dev/kvm` is present in WSL2 Ubuntu-24.04 after `kvm_intel` loads. QEMU not run yet | 2026-12-09 |
| U-05 | What 1 ms timer resolution is available, and how is the tick set in 8.0? | unknown | — |
| U-06 | Are `ham` and the security-policy tools in the free packages? | unknown | — |
| U-07 | Highest priority for a non-root process? | unknown | — |
| U-08 | Does `name_attach` need a specific ability or policy rule? | unknown | — |
| U-09 | Is the spatial-reasoning model on the free tier for this account? | Partly: the model answers (HTTP 200, 2026-12-09, `datasets.md` 5.2). Free or paid is unknown, so still open | 2026-12-09 |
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

In order. Do not skip ahead. Rows 1 to 3 are the user's.

| # | Action | Model | Done when |
| --- | --- | --- | --- |
| 1 | Sign in at the QNX download page and get the Linux QNX Software Center installer (the licence step is the user's, D-95). Opus then installs SDP 8.0 in WSL2 Ubuntu-24.04 and records the path in section 13 | The user, then Opus | `qcc -V` lists an 8.0 target |
| 2 | Create a non-root user in WSL Ubuntu-24.04. The default user is root, and the SDP tools should not run as root | The user | `whoami` in that distro prints a non-root name |
| 3 | Rotate the Firebase service-account key and the Claude user token that were pasted in chat on 2026-12-09 | The user | New keys in place; the old ones revoked. The files named in D-103 are updated |
| 4 | Run both test suites on current main and save the results (the last recorded run is the clean-clone check on c4b5db0; nothing is recorded for the merges after it), then review and merge the lanes that are ahead of main in the order of D-71 (section 1.1 lists them) | Opus reviews and merges; Sonnet fixes any red | `make host-test` and `make py-test` both pass on main, and the results are saved in `results/host/` |
| 5 | Approve the cloud mirror's exact resource list (D-101, D-112): database `worldfs` and site `worldfs-qnx`, no Storage bucket. Needs the user's yes first | Opus, with the user's yes | L18 may create the new, isolated resources, and nothing else |
| 6 | Pass the dashboard judge gate (D-106): three independent judges, each 8 of 10 or better, none below 7 on any criterion | Sonnet (L15); Opus runs the panel | Three judge reports, all with `Pass: yes` |
| 7 | Close the security findings. SEC-01, 02, 04, 05, 06 are merged (50045e0). SEC-03 (D-105) and the rest are open, with the owner lanes in `bugs.md` | Sonnet by owner lane; Opus reviews every protected-file change | BUG-006 to BUG-023 each have a fix commit and a test |
| 8 | Batch the CONFIG-REQUEST defines into `qnx/common/config.h`. Done for 44 defines (d4726df). Three requests are still open (`config-thresholds.md` 9c); `WFS_RULE_TEXT_LEN` is now 256 in `rules.h` (50045e0) but not in `config.h` | Opus plans; Sonnet | Every define is in config.h and `make host-test` still passes |
| 9 | Dry move in physics: one `mv` through the plant with no arm hardware (lane L16). FAILS today (BUG-026): the planner refuses the walkthrough move. Fixes in flight in L7 and L2 | Sonnet | Object reaches the destination in the plant; no stop |
| 10 | Finish the real-camera segment (D-104). Host side merged: L19, L14, L17 (hosted DETECT, 5905d34). Open: the desk refusal (L5), a live capture | Sonnet; Opus reviews | Objects on a real desk appear under `/world/desk`; a move is refused with an honest `why` |
| 11 | Verify the glue on QNX: build with `qcc`, check every VERIFY marker, boot QEMU | Opus | A QNX shell prompt and each VERIFY marker answered |
| 12 | Add the `refused` event kind to `qnx/tree/events.h` and `events.c` with a host test (BUG-028, FS-111). Line format: content.md 7.1, `refused bench/motor EFBIG` | Sonnet (lane L6); Opus reviews | `refused` is in `event_kind_e` and a host test formats that line |
| 13 | Make `.class` print the object's `cls`, not the shape word, and change `tests/unit/test_tree_props.c` to match (BUG-029) | Sonnet (lane L6); Opus reviews | `.class` of the warehouse gear reads `gear` in the host test |
| 14 | When the scene object's `height_unknown` is 1 (scene block version 2, merged as 2b6c475), make `.size` show `unknown` for the height, and `.pos` and `.pose` show `unknown` for the centre z (FS-124, D-117 and its two extensions), with a host test. The orientation fields do not change. L11 adds `wfs rm` (D-116) | Sonnet (lane L6; `wfs rm` is L11); Opus reviews | `.size` reads `0.060 0.060 unknown`, `.pos` reads `x y unknown` and `.pose` has `z=unknown` for such an object in the host test |
| 15 | Refuse a fragile object heavier than `WFS_FRAGILE_MASS_MAX_KG` (0.5 kg) in the referee, with a `why` (D-119). The errno is `EFBIG` and the sentence is in content.md 4.2 (D-122, FS-126; OP-12 closed). The check comes immediately after the payload-limit check (D-122 extension, FS-110); `docs/constraints.md` 3.1 step 4 does not say so yet and is not edited by the records lane | Sonnet (lane L5); Opus reviews | A host test refuses a 0.6 kg fragile object and moves the 0.018 kg vial |
| 16 | Make the warehouse data agree with D-121: `data/orders.csv` to the header plus the three 1043 lines; the "pack order 1044" entry of `data/cache/agent.json` (hand-written, `stub: true`) to `gear.3`, `oil-bottle`, `vial`; L17's Scene 7 golden test with it | Sonnet (lane L17: the stub, its golden test and `orders.csv`, per the coordinator) | `data/orders.csv` has four lines, and the golden ASK for "pack order 1044" names `gear.3` |
| 17 | **Restore the hardware watchdog values before any real board.** `WFS_SAFE_HEARTBEAT_TIMEOUT_MS` 100 back to 2 (so `WFS_SAFE_MISSED_HEARTBEATS` is 2 again), `WFS_SAFE_DRV_SILENCE_MS` 100 back to 20, and the arm driver uses `WFS_ARM_LINK_TIMEOUT_MS` (10) for the serial servos only. The 100, 100 and 500 ms values are for QEMU on the laptop, where wfs-ctrl ran 570 to 750 ticks a second and the gaps between heartbeats reached tens of ms (measured in QEMU on the laptop, 2026-12-10). Any stop-latency claim must say "within 100 ms, measured in QEMU" | Opus | `config.h` holds 2, 20, 10 on a hardware build and the Pi 5 run measures the loop at 1 kHz |
| 18 | **Restore the QEMU-only motion values before any real board (lane L38).** `WFS_TRAJ_SPEED_FRAC` 0.2 back to 0.6, `WFS_CTRL_TRACK_ERR_RAD` 0.087 back to 0.035, `WFS_TREE_EXEC_SLACK_S` 30 back to 10 (config.h), and QEMU `-smp 1` (`WFS_QEMU_CPUS`, default 1 in `tools/run_demo.sh`) back to 2 only if the host can give each vCPU a core. Why they were changed: in QEMU on the laptop the 1 kHz loop ran at about 0.67 of real time (570 to 750 ticks a second), the simulated servo lags about 0.1 s, so a 23 s plan took about 34 s and the old 10 s slack gave a false `EIO` (measured in QEMU on the laptop, 2026-12-11). All three are inside the ranges in `docs/config-thresholds.md` except the new `WFS_TREE_EXEC_SLACK_S` range 5 to 60, which is a request | Opus | `config.h` holds 0.6 and 0.035, `config.h` holds 10 for the slack, and the Pi 5 run tracks without a stop |

**If action 9 answers "no":** stop and tell the user before anything else. The fallback is `wfs mv` plus programs that call `rename` directly, and the walkthrough script changes.

## 5.1 User to-do

| # | Item | Why it matters |
| --- | --- | --- |
| 1 | Sign in at the QNX download page and get the Linux QNX Software Center installer | No QNX build or QEMU run until SDP 8.0 is installed |
| 2 | Create a non-root WSL user | The default user is root |
| 3 | Rotate the service-account key and the Claude user token pasted in chat | Both count as exposed until rotated |
| 4 | Approve or decline the Firebase resources: database `worldfs` and site `worldfs-qnx`, both new (D-112). If you approve, add the two authorised domains in the Firebase Console. Steps: `cloud/MORNING-CLOUD.md` once L18 lands it | Without your yes, L18 creates nothing and the hosted dashboard stays unbuilt |
| 5 | SEC-01 is decided as fail closed (D-110, Opus). Overrule it if you disagree | A low-confidence label would otherwise escape "deny move class=solvent" |
| 6 | Amend constraints.md for the cloud mirror (D-101): its "No database" and "No framework or build step for the dashboard" rows | constraints.md wins over decisions.md, and the two disagree |

The hosted dashboard waits for the approval in item 4 (action 5).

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
| `docs/walkthrough.md` | The video plan | Walkthrough work | ✅ |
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
| What does the user care about most? | Winning; a walkthrough that is fun and also shows business value; honest claims; maximum use of the token budget |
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
| `common/` | ✅ | ⏳ | — | ✅ | Headers, math, matrices. Layout test and the contracts run in host-test (83 passed, 0 failed at c4b5db0). Not built for QNX: no `qcc` |
| `wfs-tree` | 🟡 | ⏳ | ⏳ | 🟡 | Pure logic only: sanitize, perm, props, resolve, queue, events, audit, names, conf, logring. No resource-manager `main.c` on main |
| `wfs-referee` | 🟡 | ⏳ | ⏳ | 🟡 | The 15 checks, payload, rules (fail closed, D-110), placement, stability, `why`. 200-entry move set |
| `wfs-plan` | 🟡 | ⏳ | ⏳ | 🟡 | Collision, RRT-Connect, quintic, grasp, IK. The walkthrough move fails in physics (BUG-026) |
| `wfs-ctrl` | 🟡 | ⏳ | ⏳ | 🟡 | Pure control core (law, exec, timing, grip). No loop `main.c`. Protected |
| `wfs-armdrv` | 🟡 | ⏳ | ⏳ | 🟡 | Command limits only. Protected |
| `wfs-safety` | ⏳ | ⏳ | ⏳ | ⏳ | Nothing on main; the pure core is on lane/L6 |
| `wfs-scene` | 🟡 | ⏳ | ⏳ | 🟡 | Tracker, relations, scene model, seqlock and version gate, held objects |
| `wfs-eyes` | 🟡 | ⏳ | ⏳ | 🟡 | Geometry, colour names, JPEG decoder, frame records, `frame_find_objects`, coprocessor line protocol with DETECT |
| `wfs-ask` | ⏳ | ⏳ | ⏳ | — | Not started |
| Plant | 🟡 | — | — | 🟡 | Host only. Plant, render process, warehouse scene |
| Coprocessor | 🟡 | — | — | 🟡 | Host only. Replay and hosted modes on main (hosted merged as 5905d34); no live model call is recorded in this file |
| Dashboard | 🟡 | — | — | — | Host only. v1 on main; the remake is on lane/L15 |
| Camera (host) | 🟡 | — | — | 🟡 | Host only. Sources, calibration, frame server; no live capture |
| Conformance scripts | 🟡 | — | ⏳ | — | `tests/fs/` FS-1 to FS-123, never run: no QNX |
| Boot image | ⏳ | — | ⏳ | — | |

Updated 2026-12-09 from the contents of main. "Host unit tests" is 🟡 where tests exist and the only recorded run is the whole-suite figure at c4b5db0; no per-module count was read. Section 1 and `results/host/` hold the measured facts. Nothing here has been built for QNX.

---

# 13. Accounts, links and IDs (no secrets)

| Item | Value |
| --- | --- |
| Project folder | `D:\Development\AI ML\WorldFS` |
| Design doc (online) | "WorldFS: the physical world as a QNX filesystem", in the user's Claude artifacts |
| Hackathon page | `qnx.devpost.com` |
| Rules page | `qnx.devpost.com/rules` |
| Repository URL | Private GitHub repository (D-57); the URL is in `git remote -v` |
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

> **Goal:** get QNX installed (the user's steps in section 5.1), record a green run of both suites on current main, review and merge the lanes that are ahead of main (section 1.1), land L6's items (actions 12 to 14), and pass the dashboard judge gate (D-106).
> **Then:** build the glue with `qcc`, boot QEMU, and answer U-01 with the real resource manager.
> **Do not:** write any cloud resource before Opus approves L18's list (D-101). Do not copy, print or commit a key (D-103). Do not claim a QNX number: none has been measured.
> **Watch:** one build day was lost. The host-side code is well ahead, but QNX is not installed, so the 2026-12-09 row below is at risk. If the toolchain is not working by midday on 2026-12-09, tell the user and apply the cut order.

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
| 2026-12-09 12:10 (restart) | Haiku (lane L10, respawned) | The session restarted at about 12:10 IST. Every lane agent was respawned from its history (its brief and the messages from Opus), in its own worktree. Records pass in progress on lane L10 | Lanes resumed from their transcripts and briefs. Batch 9 merged by 12:25 IST: L9 (a60e3e3), L14 (42636f8), L8-ask (bb2e54f), L11 (2b652e0), and the L10 records commit 4147b4a (a981852). Records added: D-124, BUG-035, diff entries | Lanes that were mid-task may repeat work; check each lane's branch before merging |
| 2026-12-09 04:12 | Sonnet (lane L10) | Records pass for the night: D-116 to D-118, OP-10 and OP-11 closed, handover, attribution rows, merge entries | D-116 (`rmdir` on an object is EPERM), D-117 (`height_unknown`, `.size` `.pos` `.pose`), D-118 (`EHOSTUNREACH`); FS-124 and FS-125; features B6, DEP-23, user-testing 14c; this file brought up to date with main ae5e7f9; models rows for L1 to L19; `diff.md` entries for each merge since c5298da | Nothing was run. No result file covers the merges after c4b5db0 |
| 2026-12-09 05:11 | Sonnet (lane L10) | Rulings D-121 (scenes 5 and 7 agree) and D-122 (`EFBIG` for a fragile object over the cap, closes OP-12); accepted residuals BUG-030 (SEC-20) and BUG-031 (SEC-49); merge entries for e46b50c, 5905d34, 788a68e and e9a6c05; this file brought up to date with main e9a6c05 | FS-126; content.md 4.2 row; walkthrough.md scenes 5 and 7, datasets.md 7.5, AT-W2 wording; BUG-015 to 017 marked fixed | Nothing was run. No result file covers the merges after c4b5db0 |
| 2026-12-09 05:19 | Sonnet (lane L10) | Follow-ups to 7b94fe1: `{limit_g}` confirmed; the fragile-mass check goes immediately after the payload-limit check (FS-110, D-122 extension); scene 8 uses `/world/orders/1043/gear.2` (D-121 extension); action 16 goes to L17 | D-121 and D-122 extensions; FS-110; walkthrough.md scene 8; action 15 and 16 text | Nothing was run. `docs/constraints.md` 3.1 still shows the old step 4 |
| 2026-12-09 05:27 | Sonnet (lane L10) | Records: OP-13 (eyes detections not clamped to the safe workspace box), BUG-032 to BUG-034 (SEC-57, 61, 62), user to-do 7 (one line in `docs/constraints.md` 3.1), merge entries for a697d3e, bfc9b10 and d9e6302 | OP-13; BUG-032 to 034; MORNING.md to-do (7) | Nothing was run. SEC-58 to SEC-60 are stand-in lines: their text was not relayed |
| 2026-12-09 05:38 | Sonnet (lane L10) | Records: text for SEC-58 to SEC-60 and the `wfs_plane_t` padding (BUG-033), D-123 (fovy 55), `devctl.h` and `sys/poll.h` rows in dependencies.md 2.1, the revert of L12's merge (5b1ec08) and the L4 merge d4600df | D-123 and D-67 extension; BUG-032 to 034; DEP 2.1; L12 row | Nothing was run. `data/warehouse_scene.xml` still says fovy 45 |
| 2026-12-09 02:40 | Sonnet (lane L10) | Records batch 4 and its additions | Decisions D-101 to D-115; BUG-006 to BUG-028; spec 5.2 amended (D-105) and reconciled with content.md (D-115); prompts 7 gains DETECT; technical-doc 3.6, 6.3 and 6.4; DEP-20 to DEP-22; datasets facts; walkthrough.md (D-114); this file; MORNING.md; models rows; `diff.md` entry | Nothing in `results/host/` for the merges since c5298da. L11's list of ten conflicts not seen. No tests run by L10 (documentation only) |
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
| Build | A resource manager of about 60 lines that attaches at `/probe` as a directory, serves two stand-in sub-directories `a` and `b` each holding one stand-in entry, and logs every connect and I/O message type it receives with its path fields |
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
| If fail | Try native Ubuntu instead of WSL2; pin QEMU to cores; otherwise report honest numbers and soften the wording in `walkthrough.md` |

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
Impact:    <which feature or warehouse scene is affected>
Options:   A. <...>   B. <...>
Recommend: <A or B, and why in one sentence>
Need from you: <a decision / nothing>
```

Example:

```
PROBLEM
What:      QEMU has no hardware virtualisation under WSL2 on this laptop.
Evidence:  Timer test: worst lateness 4,100 microseconds (target 200).
Impact:    The timing claim in warehouse scene 8.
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
