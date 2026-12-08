# MORNING: WorldFS overnight build, 2026-12-08

Status: in progress. Opus completes this file at the end of the run.

## VERIFIED tonight

- Main 62b6d19 (Phase 0): host-test 4 passed, 0 failed (`results/host/2026-12-08-phase0.txt`).
- Main 4fe0f74 (L1 merged): host-test 12 passed, 0 failed (`results/host/2026-12-08-2300-after-L1.txt`).

## WRITTEN BUT NOT VERIFIED

- Shared headers `qnx/common/config.h`, `ipc.h`, `shm.h`, `prio.h`: compile on the host only.
  No QNX build exists (no `qcc`, SDP 8.0 not installed).
- `qnx/common/math3d.h`, `qnx/plan/kin.h`, `qnx/plan/ik.h`: interfaces only, no implementation.

## PLACEHOLDERS

- `qnx/common/arm_limits.gen.h`: QD/QDD/QDDD max and WFS_ARM_CMD_RATE_FRAC are not in the arm model file. Replace with confirmed limits.
- `qnx/scene/scene_model.c`: objects named "obj<id>" (D-60). Replace when the name table is wired in.
- `data/cache`: stub answers, invented colour words and confidences (`"stub": true`). Replace with recorded real answers (`"stub": false`).

## SKIPPED or BLOCKED

- QNX build and QEMU run: blocked, no SDP 8.0 on this machine.
- Remote push, PR and merge: not done. Lane branches wait for Opus.

## DECISIONS made on your behalf

D-32 to D-71, see docs/decisions.md

## BUGS open

- BUG-001 IK near-singular misses (S2). BUG-002 plant realtime stall, measured on Windows (S1, fix in progress). BUG-003 RRT budget risk (S2).

## VERIFY IN QNX 8.0 checklist

- Every QNX call written in `qnx/` (none yet in Phase 0; lanes will add them).
- `resmgr_attach` and rename handling (U-01, U-02 in handover).
- Timer resolution and tick (U-05).
- Shared-memory names and sizes on aarch64le (D-35 pinned sizes are host-checked only).

## Lanes and tasks finished

| lane | task | state |
| --- | --- | --- |
| L1 | Kinematics and IK (`kin.c`, `ik.c`, `gen_kin.py`) | merged (4fe0f74) |
| L2 | Lane task per Opus plan (not in the L10 brief) | running |
| L3 | Lane task per Opus plan (not in the L10 brief) | running |
| L4 | Lane task per Opus plan (not in the L10 brief) | running |
| L5 | Lane task per Opus plan (not in the L10 brief) | running |
| L6 | Eyes sanitising (`qnx/eyes/sanitize.c`), `c_sanitize.c`, `c_reply_once.c` | running |
| L7 | Host plant (`host/plant/`) | running |
| L8 | Protected glue: ctrl, armdrv, safety, tree | running |
| L9 | Lane task per Opus plan (not in the L10 brief) | running |
| L10 | Records: decisions, bugs, diff, models, handover, MORNING | running |

## First five commands in the morning

1. `git -C "D:/Development/AI ML/WorldFS" log --oneline -10`
2. `cd "D:/Development/AI ML/WorldFS" && mingw32-make host-test`
3. `git -C "D:/Development/AI ML/WorldFS" branch --list "lane/*"`
4. `cat "D:/Development/AI ML/WorldFS/results/host/"*.txt`
5. `cat "D:/Development/AI ML/WorldFS/docs/handover.md" | head -60`

## Doc nits

- The duplicate D-31: the log has no D-31. Both "D-31" headings sit inside the section 8 worked example (one as a poor example, one as a good one). Opus to confirm.
- `docs/datasets.md` gives the arm licence as BSD-3-Clause; the fetched file says Apache-2.0 (D-48).
- `docs/glossary.md` section 12 gives `STATE_<VALUE>`; technical-doc 3.1 uses `ST_*` (D-55).
- `docs/technical-doc.md` 6.4 says "16-byte header"; the fields need 104 bytes (D-38).
- Master prompt says trapezoid; technical-doc says quintic (D-50).
- `docs/technical-doc.md` 4.2 lists HOLD_NOTIFY as a message with ack; it is a pulse (D-36).

Doc updates waiting for you: `docs/prompts.md` section 7 for the coprocessor additions (D-64); the demo-scene facts in D-66 (gear mass, ball-bearing, bench, sizes, fill factors).

## Progress log

- 2026-12-08 22:30 IST: Phase 0 done (commits 62b6d19, e643432; tag phase0). Shared headers reviewed by Opus; host-test 4 passed, 0 failed. Ten lanes dispatched.
- 23:00 IST. main 4fe0f74 (L10 records + L1 maths/kinematics merged), host-test 12 passed, 0 failed. Approved and waiting for merge order: L9, L4, L2 (steps 1-4), L7 (task 1). Running: L3, L5, L6, L8 (draft, never merged), L1 dashboard, L2 self-collision, L4 c_version_reject, L7 scene set. Open: plant realtime stall (major, fix in progress), IK near-singular misses (minor). Next merges: L6, L3, L4, L5, L2, L7, L9.
