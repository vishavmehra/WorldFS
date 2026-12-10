# Move set result (host run, 2026-12-10)

Measured on the developer laptop (Windows, MinGW build), **on the host, not on QNX and not in
QEMU, and not against the simulated arm**. What ran is `tests/unit/test_moveset_referee.c`: it
reads the 209 entries of `tests/moves.yaml` (the move set of `docs/testing.md` section 7) and
sends each one through the real decision code the QNX processes use: the `wfs-tree` path resolver
and permission check, then `referee_judge()` and the per-check refusals. No process runs, no
message is sent, no plant moves. So these numbers say "the rules give the documented answer for
every entry". They do not say "`mv` works on the QNX guest": that is a separate result
(`results/qnx/`).

| Item | Value |
| --- | --- |
| Command | `./build/host/test_moveset_referee.exe` (built by `mingw32-make host-test NPROC=2`) |
| Date | 2026-12-10 16:42 IST |
| Commit | e9d6440 (worktree clean apart from `tools/evidence/`, which this test does not use) |
| Raw output | [`moveset_raw.txt`](moveset_raw.txt), 34 lines, exit status 0 |

## Scores against the documented expectations

`docs/testing.md` section 7 lists 120 should-succeed and 80 should-refuse entries. The file holds
209: 9 more than the table. The extra entries are four should-succeed (height-unknown-ok 2,
fragile-mass-ok 2) and five should-refuse (height-unknown 3, fragile-mass 2); the file also
splits the 10 `reach` and `path` refusals out, because `wfs-plan` judges those, not the referee.

| Question | Documented target | Result here |
| --- | --- | --- |
| Should-succeed entries approved | 90% must succeed and verify | **124 of 124** approved (the 120 of the table plus 4 extra; 10 of them are relabels the tree answers alone) |
| Should-refuse entries, right errno and right first failing check | 100% | **75 of 75** judged by the referee or the tree |
| Reach and path refusals (judged by `wfs-plan`) | 100% | The referee approves them and passes them on: **10 of 10**. The refusal itself is `wfs-plan`'s and is **not run here** |
| Approved moves end up inside their destination place | (a check of this test; the tree-matches-truth target needs the plant) | **124 of 124** |
| Rules file fails to load | every request refused (fail closed) | **186 of 186** refused, 173 of them by the rules check |
| Every check in the test file | 0 failed | **2516 checks, 0 failed** |

Pass count: 124 + 75 + 10 = 209 of 209 entries behave as documented. Refusal count: 75 refused
here (all with the expected errno) and 10 more passed to `wfs-plan`.

Per group (from `moveset_raw.txt`): shelf-to-tote 40/40, tote-to-tote 15/15, bench-to-shelf 20/20,
into-containers 15/15, loaded-containers 10/10, relabel 10/10, discard 10/10, mode 4/4 (EROFS),
existence 5/5 (ENOENT), permission 8/8 (EACCES), freshness 4/4 (ESTALE), busy 5/5 (EBUSY),
rules 6/6 (EACCES), payload 6/6 (EFBIG), graspable 5/5 (ERANGE), not-empty 5/5 (ENOTEMPTY),
capacity 6/6, load 5/5, fit 5/5, stability 6/6 (all ENOSPC), reach 5/5 (ERANGE), path 5/5
(EHOSTUNREACH), height-unknown-ok 2/2, height-unknown 3/3 (ENOSPC), fragile-mass-ok 2/2,
fragile-mass 2/2 (EFBIG).

## Not measured by this run

`docs/testing.md` also asks, per entry, for the duration, the joint motion on refusals (target:
zero), whether the tree matches plant truth afterwards, and whether the object keeps its identity.
Those need the plant and the running tree: **NOT RUN** (`sh tests/run.sh moves` still prints that
no runner exists). The median move duration (target under 10 s) is not measured either.
