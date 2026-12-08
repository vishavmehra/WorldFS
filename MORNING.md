# MORNING: WorldFS overnight build, 2026-12-08 to 09

Status: night chain landed; tag night1-cp3 pushed with main. Opus completes this file at the end.

## VERIFIED tonight
- Host-test on main (`results/host/`): c5298da 69 passed, 0 failed; py-test 115 passed. Earlier checkpoints: 0f8c7ff 53, d14b70c 67, b8d3b00 56, a239261 55 (py 73), eca5859 67 (py 115).
- Machine facts (measured): Ubuntu-24.04 installed in WSL2, 1.3 GB used; /dev/kvm present after the kvm_intel module loaded (CPU i7-10875H, vmx); `.wslconfig` memory=10GB.

## WRITTEN BUT NOT VERIFIED
- All of `qnx/` compiles on the host only. No QNX build (no `qcc`, SDP 8.0 not installed). L11 scripts have never run. Glue is on draft/qnx-unverified (L8).

## PLACEHOLDERS
- `qnx/common/arm_limits.gen.h`: QD/QDD/QDDD max and WFS_ARM_CMD_RATE_FRAC are not in the arm model file. Replace with confirmed limits.
- `qnx/scene/scene_model.c`: objects named "obj<id>" (D-60). Replace when the name table is wired in.
- `data/cache`: stub answers, invented colour words and confidences (`"stub": true`). Replace with recorded real answers (`"stub": false`).

## SKIPPED or BLOCKED
- QNX build and QEMU run: no SDP 8.0 yet (user step). Blender MCP: Blender was not running with its MCP add-on (port 9876); scripted assets used instead.

## DECISIONS made on your behalf
D-32 to D-100, see docs/decisions.md

## User to-do
- (1) QNX non-commercial licence at qnx.com/getqnx, then QNX Software Center for Linux into Windows Downloads.
- (2) Gemini key from Google AI Studio and the Claude key (or `ant auth login`), into `.env` as WFS_VLM_* and WFS_LLM_*.
- (3) Answer the open question: real-camera segment, real arm, or neither.

## Decisions waiting for you
- (a) Deny-rule bypass: config-thresholds says class rules skip labels below WFS_LABEL_CONF_MIN, so a low-confidence solvent escapes "deny move class=solvent". Recommend: fail closed.
- (b) JPEG decode: decided D-86 (own decoder); say if you prefer QNX's image library.
- (c) Status, events and timing formats differ between content.md and filesystem-spec 6.1 to 6.3.
- (d) FS-6 allows 48 characters; the name buffer holds 47.
- (e) content.md "gear-2" example (should be gear.2, D-73) and its EFBIG for graspable (D-74).
- (f) Missing content.md sentences: "would tip", locked, vanished object, fragile support.
- (g) Make the demo concrete. Options: a real-camera segment (laptop or phone camera, observe only: real objects get named and listed in /world), or the low-cost real-arm path (datasets.md 3, P1). Your choice.
- (h) Install QNX SDP 8.0 (your step: licence). Opus then builds with qcc, verifies every VERIFY marker, and boots QEMU.

## BUGS open
- BUG-001 IK near-singular (mitigated, D-93; seed 83 case 930 at 4.5 mm). BUG-002 plant realtime stall, measured on Windows (S1, fix in progress). BUG-003 RRT budget: 11 µs per check on host, QNX open. BUG-004 fragile detour overflows the trajectory buffer (L2 working on via-point blending). BUG-005 ESTALE fallback values differ (S3).

## VERIFY IN QNX 8.0 checklist
- Every QNX call written in `qnx/`; `resmgr_attach` and rename handling (U-01, U-02); timer tick (U-05).
- Shared-memory names and sizes on aarch64le (D-35 sizes are host-checked only).

## Lanes and tasks finished
| lane | task | state |
| --- | --- | --- |
| L1 | Kinematics, IK; BUG-001 mitigated; dashboard merged b5290e3; gravity torque in progress | merged (b8d3b00); gravity in progress |
| L2 | Planner: collision, RRT-Connect, quintic, grasp | merged (d14b70c, cp3) |
| L3 | Perception and colour names | merged (d949f8e) |
| L4 | Tracking, scene model, coprocessor protocol | merged (ab133c0, a239261, cp2) |
| L5 | Referee: payload, rules, placement, stability, why | merged (0f8c7ff, cp2) |
| L6 | Tree logic and eyes sanitising | merged (6440676) |
| L7 | Host plant, demo scene, 50-scene set | merged (eca5859, cp3) |
| L8 | Protected glue: ctrl, armdrv, safety, tree | draft, never merged |
| L9 | Tools, build scripts, contracts, man pages (not timing tools) | merged (c5298da, cp3) |
| L10 | Records | merged (through f5cd7c9 and later) |
| L11 | Filesystem conformance scripts, NOT RUN until QNX | new |
| L12 | Host chain test | new |
| L13 | Read-only security review | new |
| L14 | JPEG decoder and frame record | new |
| L15 | Dashboard redesign (D-90) | new |
| L16 | Photoreal scene assets (D-94) | new |

## First five commands in the morning
1. `git -C "D:/Development/AI ML/WorldFS" log --oneline -10`
2. `cd "D:/Development/AI ML/WorldFS" && mingw32-make host-test`
3. `cat "D:/Development/AI ML/WorldFS/results/host/"*.txt`

## Doc nits
- The duplicate D-31: the log has no D-31; both headings sit in the section 8 worked example.
- datasets.md (arm licence BSD-3-Clause vs Apache-2.0, D-48); glossary 12 (D-55); technical-doc 6.4 (D-38); technical-doc 4.2 (D-36); trapezoid vs quintic (D-50).
- Doc updates waiting for you: `docs/prompts.md` section 7 for D-64; the demo-scene facts in D-66; the colour list and suffix in D-72 and D-73.

## Progress log
- 2026-12-08 22:30 IST: Phase 0 done (62b6d19, e643432; tag phase0). Ten lanes dispatched.
- 23:20 IST. main ab133c0, tag night1-cp1. Merged L6, L3, L4.
- 23:50 IST. Merged L1 dashboard, L10, L3 colour+crop, then L5 (night1-cp2), L4 proto, L1 IK, L2 planner, L7 plant, L9 tools (night1-cp3). 16 lanes running. User saw the fake dashboard and wants a demo-grade, concrete look: L15 redesign, L16 photoreal assets. QNX account made; SDP install pending.
