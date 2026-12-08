# MORNING: WorldFS overnight build, 2026-12-08

Status: in progress. Opus completes this file at the end of the run.

## VERIFIED tonight
- Main 62b6d19 (Phase 0): host-test 4 passed. Main 4fe0f74 (L1): 12 passed. Main 6440676 (L6): 24 passed. Main a935ef1 (L3): 31 passed. Main ab133c0 (L4): 39 passed, 0 failed; py-test 51 passed. Logs: `results/host/`.

- Machine facts (measured): Ubuntu-24.04 installed in WSL2, 1.3 GB used; /dev/kvm present inside it after the kvm_intel module loaded (CPU i7-10875H, vmx); `.wslconfig` memory=10GB.

## WRITTEN BUT NOT VERIFIED
- Headers, interfaces and lane code compile on the host only. No QNX build (no `qcc`, SDP 8.0 not installed). L11 scripts have never run.

## PLACEHOLDERS
- `qnx/common/arm_limits.gen.h`: QD/QDD/QDDD max and WFS_ARM_CMD_RATE_FRAC are not in the arm model file. Replace with confirmed limits.
- `qnx/scene/scene_model.c`: objects named "obj<id>" (D-60). Replace when the name table is wired in.
- `data/cache`: stub answers, invented colour words and confidences (`"stub": true`). Replace with recorded real answers (`"stub": false`).

## SKIPPED or BLOCKED
- QNX build and QEMU run: no SDP 8.0 on this machine. Remote push and merge: Opus only (D-57).

## DECISIONS made on your behalf
D-32 to D-85, see docs/decisions.md

## Decisions waiting for you
- (a) Deny-rule bypass: config-thresholds says class rules skip labels below WFS_LABEL_CONF_MIN, so a low-confidence solvent escapes "deny move class=solvent". Recommend: fail closed for deny and limit rules.
- (b) JPEG decode on QNX for wfs-eyes: libimg if SDP 8.0 has it, raw RGB frames (ipc.h change), or our own decoder.
- (c) Status, events and timing formats differ: content.md 6.1/6.6/7.1 vs filesystem-spec 6.1 to 6.3; content.md has no per-process health.
- (d) FS-6 allows 48 characters; the name buffer holds 47.
- (e) content.md example "gear-2" (should be gear.2, D-73) and its EFBIG for graspable (D-74).
- (f) Missing content.md sentences: "would tip" (now reported as overhang), locked, vanished object, fragile support.

## User to-do
- (1) QNX non-commercial licence at qnx.com/getqnx, then QNX Software Center for Linux into Windows Downloads.
- (2) Gemini key from Google AI Studio and the Claude key (or `ant auth login`), into `.env` as WFS_VLM_* and WFS_LLM_*.
- (3) Answer the open question: real-camera segment, real arm, or neither.

## BUGS open
- BUG-001 IK near-singular misses (S2). BUG-002 plant realtime stall, measured on Windows (S1, fix in progress). BUG-003 RRT budget: 11 µs per check on host, QNX open (S2). BUG-004 fragile detour overflows the trajectory buffer (S2). BUG-005 ESTALE fallback values differ (S3).

## VERIFY IN QNX 8.0 checklist
- Every QNX call written in `qnx/`; `resmgr_attach` and rename handling (U-01, U-02); timer tick (U-05).
- Shared-memory names and sizes on aarch64le (D-35 sizes are host-checked only).

## Lanes and tasks finished
| lane | task | state |
| --- | --- | --- |
| L1 | Kinematics, IK; dashboard (D-83) | merged (4fe0f74) |
| L2 | Planning: path, RRT, collision, self-collision | approved, waiting for order |
| L3 | Perception (D-80) | merged (a935ef1) |
| L4 | Tracking, relations, scene model, version gate | merged (ab133c0) |
| L5 | Payload torque model, container grasp, c_errno_map | in rework |
| L6 | Tree logic and eyes sanitising (D-82) | merged (6440676) |
| L7 | Host plant: tasks 1 and 2 | approved, waiting for order |
| L8 | Protected glue: ctrl, armdrv, safety, tree | draft, never merged |
| L9 | Timing tools | approved, waiting for order |
| L10 | Records | merged (4fe0f74 and later) |
| L11 | Filesystem conformance scripts, NOT RUN until QNX (D-85) | new |
| L12 | Host chain test (`tests/unit/test_chain_*.c`) | new |
| L13 | Read-only security review | new |

## First five commands in the morning
1. `git -C "D:/Development/AI ML/WorldFS" log --oneline -10`
2. `cd "D:/Development/AI ML/WorldFS" && mingw32-make host-test`
3. `cat "D:/Development/AI ML/WorldFS/results/host/"*.txt`

## Doc nits
- The duplicate D-31: the log has no D-31; both headings sit in the section 8 worked example. Opus to confirm.
- datasets.md (arm licence BSD-3-Clause, file says Apache-2.0, D-48); glossary 12 (`STATE_<VALUE>` vs `ST_*`, D-55); technical-doc 6.4 ("16-byte header", D-38); technical-doc 4.2 (HOLD_NOTIFY is a pulse, D-36); master prompt trapezoid vs technical-doc quintic (D-50).
- Doc updates waiting for you: `docs/prompts.md` section 7 for D-64; the demo-scene facts in D-66; the colour list and suffix in D-72 and D-73.

## Progress log
- 2026-12-08 22:30 IST: Phase 0 done (commits 62b6d19, e643432; tag phase0). Shared headers reviewed by Opus; host-test 4 passed, 0 failed. Ten lanes dispatched.
- 23:00 IST. main 4fe0f74 (L10 records + L1 maths/kinematics merged), host-test 12 passed, 0 failed. Approved and waiting for merge order: L9, L4, L2 (steps 1-4), L7 (task 1). Open: plant realtime stall (major, fix in progress), IK near-singular misses (minor). Next merges: L6, L3, L4, L5, L2, L7, L9.
- 23:20 IST. main ab133c0, tag night1-cp1. Merged L6, L3, L4 (host-test 39/0, py-test 51 passed). 13 agents running (L11 fs scripts, L12 chain test, L13 security review added). L5 in rework (payload torque model, container grasp, c_errno_map). Next: L5 then tag night1-cp2; L2, L7, L9 then night1-cp3.
