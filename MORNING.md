# MORNING: WorldFS overnight build, 2026-12-08 to 09

Status: 2026-12-09 12:25 IST. Main a981852 or later. Lanes L1 to L19 running. Cloud mirror, real-camera segment and UI gate are in progress. Opus completes this file at the end.

## VERIFIED tonight
- py-test is green: 324 passed, 6 skipped, after the L14, L11 and L19 merges, measured on host (reported by the coordinator; no file for it in `results/host/` yet). It was red from 4d46d80 (BUG-024); the fix is 2d0dc52.
- Clean-clone check on c4b5db0 (`results/host/clean_clone.txt`): host-test 83 passed, 0 failed; py-test 244 passed, 6 skipped; demo-host and demo-stop pass. Nothing is recorded for the merges after it.
- Machine facts (measured): Ubuntu-24.04 installed in WSL2, 1.3 GB used; /dev/kvm present after the kvm_intel module loaded (CPU i7-10875H, vmx); `.wslconfig` memory=10GB.
- Live calls on 2026-12-09: Gemini direct HTTP 200 (about 10 s for one frame, measured once); Firebase AI Logic HTTP 401 (App Check); Claude model confirmed. See D-102.
- Vision eval on 20 rendered frames, measured on host (synthetic renders, not a real camera): recall 92.7%, precision 100%, label accuracy 73% (gear read as ball-bearing; prompt fix in L17), median latency 6.6 s.

## WRITTEN BUT NOT VERIFIED
- The demo move FAILS in physics as of 02:35 IST: the planner refuses it (BUG-026, L16's dry run). Fixes are in flight in L7 and L2; L16 re-checks. The paper rehearsal of the script against the referee (D-114) does not show it works.
- All of `qnx/` compiles on the host only. No QNX build (no `qcc`, SDP 8.0 not installed). L11 scripts have never run. Glue is on draft/qnx-unverified (L8).

## PLACEHOLDERS
- `qnx/common/arm_limits.gen.h`: QD/QDD/QDDD max and WFS_ARM_CMD_RATE_FRAC are not in the arm model file. Replace with confirmed limits.
- `qnx/scene/scene_model.c`: unnamed objects are "unknown.<id>" (D-125, replacing D-60's "obj<id>"). Replace when the name table is wired in.
- `data/cache`: stub answers, invented colour words and confidences (`"stub": true`). Replace with recorded real answers (`"stub": false`). Its "pack order 1044" entry names `gear.2`; D-121 needs `gear.3`.

## SKIPPED or BLOCKED
- QNX build and QEMU run: no SDP 8.0 yet (user step). No cloud resource exists yet: L18 waits for Opus to approve its resource list.

## DECISIONS made on your behalf
D-32 to D-123, see docs/decisions.md. New today: cloud mirror (D-101, no bucket D-112), Gemini direct (D-102), keys by reference (D-103), real camera (D-104), operator-only .class (D-105), UI gate (D-106), rules fail closed (D-110), rehearsed demo script (D-114), spec and content.md reconciled (D-115), scenes 5 and 7 agree (D-121), `EFBIG` for a heavy fragile part (D-122).

## User to-do
- (1) Sign in at the QNX download page and get the Linux QNX Software Center installer (into Windows Downloads).
- (2) Create a non-root user in WSL Ubuntu-24.04. The default user is root.
- (3) Rotate the service-account key and the Claude user token you pasted in chat.
- (4) Approve or decline the Firebase resources: database `worldfs` and hosting site `worldfs-qnx`, both new, touching nothing existing.
  - Steps: `cloud/MORNING-CLOUD.md` (merged with L18, a697d3e; nothing is deployed). NOT VERIFIED: its IAM condition text was never run; check that the Google Cloud condition editor accepts it. If you approve, add the two authorised domains in the Firebase Console.
- (5) Real camera, optional (PY = the venv python; full commands in `data/camera/README.md`): enable the camera in Windows Settings > Privacy > Camera; `PY host/camera/snap.py --list-devices`; with the A4 sheet in view snap one frame: `PY host/camera/snap.py --source ffmpeg --device "<name>" --count 1`; `PY host/camera/calibrate.py <frame> --a4 X0,Y0 --px U,V` (four times) `--probe U,V` (it refuses if the RMS is over 3 px); `PY host/camera/realcam.py --source ffmpeg --device "<name>"` on 127.0.0.1:47003 (do not run it together with the plant's frame server).
- (6) Approve one line in `docs/constraints.md` 3.1 step 4: `payload -> fragile mass -> graspable -> clear to lift` (D-122). Agents may not edit constraints.md.
- (7) Licence is MIT (D-126). `docs/constraints.md` lines 84 and 181 still say Apache-2.0; change them yourself (agents may not edit constraints.md).

## Decisions waiting for you
- (a) SEC-01: decided fail closed (D-110, Opus): an uncertain label no longer escapes "deny move class=solvent". Overrule if you disagree.
- (b) constraints.md still says "No database" and "No framework or build step for the dashboard". D-101 (cloud mirror, Firebase SDK in the hosted page) needs your amendment.
- (c) Spec and content.md are reconciled (D-115). Open in the spec: OP-7 (no kinds for low, short, stale, fresh) and OP-8 (status health lines, timing work-time keys). OP-12 is closed by D-122 (`EFBIG`; the sentence is in content.md 4.2). OP-13 needs a ruling: eyes detections are not clamped to the safe workspace box (43 of 62,766 fuzzed ones fall outside); proposed owner is the tracker (L4). OP-10 is closed by D-118 (`EHOSTUNREACH` covers no grasp and no path) and OP-11 by D-117 (`unknown` for the centre z, `.pose` included). OP-9 is closed by D-116: `rmdir` on an object is EPERM and discard is `wfs rm <object>` or `mv <object> /world/bin/` (the `wfs rm` command does not exist yet; features B6 still says plain `rm`).
- (d) FS-6 allows 48 characters; the name buffer holds 47.
- (e) content.md "gear-2" example (should be gear.2, D-73). Its EFBIG for graspable is fixed (D-115).
- (f) Missing content.md sentences: "would tip", locked, vanished object, fragile support, and the desk refusal (D-104).
- (g) Features C7 and AT-C7 (`echo cog > gear/.class`) must now run as operator (D-105).

## BUGS open
- BUG-001 IK near-singular (mitigated, D-93). BUG-002 plant realtime stall (S1, render now in its own process). BUG-003 RRT budget (host only). BUG-004 fragile detour overflows the trajectory buffer. BUG-005 ESTALE fallback values differ. BUG-024 py-test was red (fix merged; the green run above is not yet recorded). BUG-026 the demo move fails in physics (S1). BUG-028 no refused event kind in `events.h`. SEC-01, 02, 04, 05, 06 (BUG-006, 007, 009, 010, 011) were fixed by 0053e78 (merged 50045e0); not re-run by L10.
- BUG-006 to BUG-023: 18 security findings SEC-01 to SEC-18 from L13, each with an owner lane. An L6 commit cites SEC-29, so the L13 report may hold more than the 18 recorded here. SEC-10 to SEC-12 are fixed (5905d34). BUG-030 (SEC-20, header-phase drip, P0) and BUG-031 (SEC-49, dashboard bridge, P1, loopback only) are accepted residuals. BUG-032 (SEC-57, plane.c stack write, S2, L3), BUG-033 (SEC-61, L3) and BUG-034 (SEC-62, L14) are open.

## VERIFY IN QNX 8.0 checklist
- Every QNX call in `qnx/`; `resmgr_attach` and rename (U-01, U-02); timer tick (U-05); shm names and sizes on aarch64le (D-35, host-checked only).

## Lanes and tasks finished
| lane | task | state |
| --- | --- | --- |
| L1 | Kinematics, IK, gravity torque, dashboard v1, control core, armdrv limits, config batch (d4726df) | merged; grip payload and a fragile-mass config define ahead |
| L2 | Planner: collision, RRT-Connect, quintic, grasp | merged (d14b70c); contact stages, flat grasp, IK seeds ahead, needs a rebase |
| L3 | Perception, colour names, frame pipeline | merged (a104d27) |
| L4 | Tracking, scene model, coprocessor protocol, held objects | merged (2ee5d66) |
| L5 | Referee, 200-entry move set, rules SEC fixes | merged (50045e0); SEC-47 and the desk refusal (D-104) not on main |
| L6 | Tree logic and eyes sanitising | merged (6440676); EROFS views, SEC-03, safety core in progress |
| L7 | Host plant, demo scene, render process | merged (871197f latest) |
| L8 | Protected glue: ctrl, armdrv, safety, tree | draft, never merged |
| L9 | Tools, hooks (SEC-23 to 28), clean-clone check, WSL and QNX install helpers | merged through a60e3e3 |
| L10 | Records | merged through a981852 (records to 4147b4a) |
| L11, L12, L13 | Filesystem scripts (c4b5db0, NOT RUN), chain tests 1 to 5 (ae5e7f9; test 6 merge reverted, 5b1ec08), security review | L11, L12 running; L13 reported |
| L14, L15, L16 | JPEG decoder and camera frames (37947d4); dashboard remake (first judge pass failed); dry move in physics (fails today) | L14, L15, L16 running |
| L17, L18, L19 | Hosted coprocessor (merged 5905d34); cloud mirror (merged a697d3e, nothing deployed); real camera, host side (merged 3f7fe51, hardening e46b50c) | L17, L18, L19 running |

## First commands in the morning
`git -C "D:/Development/AI ML/WorldFS" log --oneline -10`, then `mingw32-make host-test` there, then `cat results/host/*.txt`.

## Doc nits
- datasets.md (arm licence BSD-3-Clause vs Apache-2.0, D-48); glossary 12 (D-55); technical-doc 4.2 (D-36); trapezoid vs quintic (D-50). Waiting for you: the demo-scene facts in D-66; the colour list and suffix in D-72 and D-73.

## Progress log
- 2026-12-08 22:30 IST: Phase 0 done (62b6d19, e643432; tag phase0). Ten lanes dispatched.
- 2026-12-09 03:12 IST. Session crashed about 00:42 when VS Code closed; all lanes resumed (BUG-025). User directed: Firebase mirror, Gemini direct, Claude for text, real-camera segment (option A), dashboard gate of three judges at 8/10, Sonnet implements and Opus reviews. New lanes L17 hosted coprocessor, L18 cloud mirror, L19 camera. L13 reported 18 findings. Demo script rehearsed on paper (D-114); the dry run in physics fails (BUG-026). Cloud mirror has no Storage bucket (D-112). Main 3f7fe51 or later.
- 2026-12-09 12:10 IST. Session restarted; lanes respawned from history. Batch 9 merged by 12:25 (L9, L14, L8-ask, L11 wfs helper, L10 records a981852). BUG-035: half-written test .exe files; delete and rerun.
