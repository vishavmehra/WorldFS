# Test results: move set and scene set (host runs, 2026-12-10)

| Set | Command | Result against `docs/testing.md` | Files |
| --- | --- | --- | --- |
| Move set (section 7) | `./build/host/test_moveset_referee.exe` | 124/124 should-succeed approved, 75/75 should-refuse right errno and check, 10/10 reach and path passed to `wfs-plan`, 2516 checks 0 failed. **Meets** the documented rules, on the host | `moveset_raw.txt`, section 1 below |
| Scene set (section 6) | `python tests/scoring/score_scenes.py` | Detection **68.1%** (target 98%): **does not meet**. False objects 2.8% (target under 2%): does not meet. Position, size and shape meet. Name, mass, parent NOT RUN | `scenes.csv`, `scenes_summary.json`, `scenes_raw.txt`, section 2 below |

Both are host runs: not QNX, not QEMU. Nothing was tuned to make a number pass.

## 1. Move set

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

---

## 2. Scene set (50 scenes), geometry stage only

What ran: `tests/scoring/score_scenes.py`. It loads each of the 50 scenes `tests/scenes/scene_NN.xml`
in the plant (arm at home, objects settled), renders one frame with the plant's own overhead depth
camera, runs the repository's `frame_find_objects()` (`qnx/eyes`, built with gcc into a temporary
library by `tests/scoring/scene_shim.c`) on it, and scores the detections against the objects the
plant reports. The input is what `wfs-eyes` gives that call (`qnx/eyes/pipeline.c`: no place table,
no colour, the arm's joint angles for the arm mask). Date: 2026-12-10 about 19:40 IST, commit fe18f7d plus
the new files, Windows laptop, host venv (mujoco 4.1.0), Python 3.12. The scoring rules (matching
radius, per-dimension size error) are written at the top of the script and in
`tests/py/test_score_scenes.py` (6 tests, pass). Raw output: [`scenes_raw.txt`](scenes_raw.txt); one
row per object per scene and per false detection: [`scenes.csv`](scenes.csv).

| Metric (testing.md section 6) | Target | Result | Meets |
| --- | --- | --- | --- |
| Detection | 98% | **68.1%** (275 of 404 objects, 129 missed) | no |
| False objects | under 2% | **2.8%** (8 of 283 detections) | no |
| Position error, median | 5 mm | 0.13 mm | yes |
| Position error, 95th percentile | 12 mm | 5.0 mm | yes |
| Size error, median per dimension | 4 mm | 0.13, 0.13, 0.10 mm (w, d, h) | yes |
| Shape | 90% | 99.3% (273 of 275 matched) | yes |
| Parent | 98% | NOT RUN: needs the running `wfs-scene` place table | |
| Name | 90% | NOT RUN: needs the coprocessor's label | |
| Mass | 85% within 20% | NOT RUN: comes from the label's class | |

Read these with the limits in mind. The depth image is the simulator's, with no sensor noise, so
the position and size figures are best case; they say the geometry is exact on a clean image, not
that a real camera gives 0.13 mm. The two figures that miss are the real result.

Where the 129 misses are (matched / truth objects, from `scenes.csv`):

| Parent place | Found |
| --- | --- |
| shelf/upper | **0 of 38** |
| shelf/lower | **0 of 34** |
| bin | 49 of 68 |
| orders/1043 | 43 of 53 |
| orders/1042 | 50 of 61 |
| orders/1044 | 57 of 66 |
| inbox | 56 of 64 |
| bench | 20 of 20 |

Every object standing on a shelf is missed (72 of the 129): for scene 02 the nearest detection to
the two shelf objects is 0.40 and 0.42 m away, so the frame holds no cluster there. Nothing in
this run says why (the support plane search with no place table is the first thing to look at in
`qnx/eyes/plane.c`; not investigated here). The other 57 misses are in the totes, bin and inbox,
about 18% of the objects there (57 of 312), where objects stand close together; not investigated either. For
the false objects, 7 of the 8 lie on the line y = 0.548 m at a height of 0.02 m, which looks like
fixed scene geometry and not random clutter. The scene set was not curated, per testing.md 6.1.
