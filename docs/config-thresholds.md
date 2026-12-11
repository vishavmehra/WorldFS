# WorldFS — Configuration and Thresholds

| Field | Value |
| --- | --- |
| Document | `docs/config-thresholds.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. **Every value is a starting guess. None has been tuned on a running system** |
| Owner / authority | The user. The code's `qnx/common/config.h` must match this file |
| Edit policy | Change on request only. Every change gets a row in the change log (section 12). Haiku never changes a value |
| Related | `technical-doc.md`, `performance.md`, `constraints.md`, `testing.md`, `filesystem-spec.md` |

---

# 0. Purpose

## 0.1 Why this document exists

WorldFS has about a hundred numbers that decide how it behaves: how close is "touching", how long is "stale", how hard the arm may push. If they are scattered through the code:

- A number is tuned in one place and contradicted in another.
- Nobody knows what happens if it is doubled.
- A model "fixes" a failing test by nudging a threshold, and something else breaks a day later.
- A judge asks "why 2 seconds?" and there is no answer.

This file lists every tunable number with its value, safe range, what it controls, and what goes wrong if it is too high or too low.

## 0.2 Rules

| Rule | Why |
| --- | --- |
| Every tunable number lives in `qnx/common/config.h` and is listed here | One place to look |
| A value changes only on request, with a reason and a before-and-after measurement | Tuning without measurement is guessing |
| A value stays inside its safe range unless the user widens the range | The range is the tested region |
| Changing a value in the **protected** tables (control, safety, driver) needs an Opus review | They hold the safety and timing claims |
| Tests use the constants, not copies of the numbers | A change propagates |
| Site policy is not here | It belongs in the rules file (`data/site.rules`) |

## 0.3 How to read the tables

| Column | Meaning |
| --- | --- |
| Name | The constant in `config.h` |
| Value | Current value with unit |
| Safe range | Values believed to work; outside it, expect trouble |
| Controls | What it decides |
| Too high → | The symptom |
| Too low → | The symptom |

---

# 1. Control loop (protected)

| Name | Value | Safe range | Controls | Too high → | Too low → |
| --- | --- | --- | --- | --- | --- |
| `WFS_CTRL_PERIOD_US` | 1000 | 1000 to 4000 | Loop period | Sluggish tracking; weaker timing story | Overruns if the platform cannot keep up |
| `WFS_CTRL_OVERRUN_US` | 1000 | = period | When a tick counts as overrun | Overruns hidden | False overruns |
| `WFS_CTRL_KP[7]` | 600, 600, 600, 600, 250, 150, 50 | ×0.3 to ×2 | Position stiffness per joint | Oscillation, buzzing | Lag; droop under load |
| `WFS_CTRL_KD[7]` | 50, 50, 50, 50, 30, 25, 15 | ×0.3 to ×2 | Damping per joint | Sluggish; noise amplified | Overshoot, ringing |
| `WFS_CTRL_TRACK_ERR_RAD` | 0.087 (5°, top of the range) in QEMU on the laptop, where the simulated servo lags the command by about 0.1 s so the error is about 0.1 times the joint speed. Hardware design value 0.035 (2°) | 0.017 to 0.087 | Tracking error that triggers a controlled stop | Bad tracking tolerated | Nuisance stops |
| `WFS_CTRL_SETTLE_MS` | 150 | 50 to 500 | Time at the final pose before "done" | Slow moves | Verification sees a still-moving arm |
| `WFS_CTRL_HEARTBEAT_TICKS` | 1 | 1 to 5 | Ticks between heartbeats | Slower detection of a hung loop | — |
| `WFS_CTRL_TIMING_RING` | 65536 | 4096 to 1,048,576 | Lateness samples kept | Memory | Short history |
| `WFS_CTRL_SLEW_MARGIN` | 0.95 | not measured | A torque command moves by at most this fraction of the step the driver accepts per tick (`WFS_ARM_CMD_RATE_FRAC` of `TAU_MAX`), so a command at the edge is not rejected by rounding | — | — |

Gains are the simulator model's suggested values as a starting point; they must be re-tuned on the first loop test. If position control is used instead of torque (decision Q-3), `KP` and `KD` are unused.

## 1.1 Reasoning: why 1 kHz

One kilohertz is the conventional rate for arm joint control: fast enough that a human sees smooth motion and that contact events are caught within a millimetre at typical speeds. It is also a round, checkable claim. At 0.5 m/s, one tick is 0.5 mm of travel.

If the platform cannot hold 1 kHz (U-05), run at 500 Hz, say so, and change `WFS_CTRL_PERIOD_US` here with a decision record. Do not misreport the rate.

---

# 2. Safety monitor (protected)

| Name | Value | Safe range | Controls | Too high → | Too low → |
| --- | --- | --- | --- | --- | --- |
| `WFS_SAFE_HEARTBEAT_TIMEOUT_MS` | 100 (QEMU on the laptop). Hardware design value 2 | 2 to 100 | Time without a controller heartbeat before wfs-safety stops. The ticks below follow from it | Slower reaction to a hung controller | Nuisance stops from jitter |
| `WFS_SAFE_MISSED_HEARTBEATS` | 100 (derived: timeout ÷ heartbeat period of 1 ms; outside the old range of 2 to 5 because wfs-ctrl in QEMU on the laptop runs 570 to 750 ticks a second and its heartbeats stall for tens of ms under host load). Hardware design value 2 | 2 to 100 | Missed heartbeats before a stop | Slower reaction to a hung controller | Nuisance stops from jitter |
| `WFS_SAFE_JOINT_MARGIN_RAD` | 0.05 | 0.02 to 0.15 | Margin inside the hard joint limits | Lost workspace | Arm reaches a hard stop |
| `WFS_SAFE_VEL_LIMIT_FRAC` | 0.8 | 0.3 to 0.95 | Fraction of rated joint speed allowed | Faster, less margin | Slow moves |
| `WFS_SAFE_WORKSPACE_MIN[3]` | −0.2, −0.7, 0.0 m | — | Lower corner of the allowed gripper box | Arm can leave the cell | Legitimate poses refused |
| `WFS_SAFE_WORKSPACE_MAX[3]` | 0.9, 0.7, 0.9 m | — | Upper corner | Same | Same |
| `WFS_SAFE_SLOW_DIST_M` | 0.30 | 0.15 to 0.60 | Distance to an intruder at which speed drops | Frequent slow-downs | Late reaction |
| `WFS_SAFE_SLOW_FRAC` | 0.25 | 0.1 to 0.5 | Speed fraction when slowed | Less protective | Very slow |
| `WFS_SAFE_PAUSE_DIST_M` | 0.10 | 0.05 to 0.25 | Distance at which motion pauses | Frequent pauses | Too close |
| `WFS_SAFE_INTRUDER_MIN_PTS` | 1500 | 500 to 5000 | Blob size that counts as an intruder | Small hands missed | Objects trigger it |
| `WFS_SAFE_DRV_SILENCE_MS` | 100 (QEMU on the laptop, top of the range). Hardware design value 20 | 5 to 100 | Driver brakes if it hears no monitor for this long | Late braking if the monitor dies | Nuisance braking |
| `WFS_SAFE_STALL_MS` | 10 (the same on hardware) | 5 to 50 | A monitor poll later than this after the previous one means wfs-safety or the whole machine was not running, so the heartbeat window is given the stalled time back instead of stopping the arm. A dead controller is still stopped, one window later. QEMU on the laptop stalls for 50 ms to about 1 s when the host is at full load | A real controller hang of up to this long is not counted | Stalls are forgiven too eagerly or too rarely |
| `WFS_SAFE_STOP_BUDGET_US` | 2000 | — | Target: stop request to brake command | (a target, not a control) | — |

The intruder behaviour is a heuristic, not a safety function. Say so wherever it is described.

---

# 3. Arm driver limits (protected)

Copied from the arm model by `tests/gen_kin.py`, then reduced by the margins above. Never typed by hand.

| Name | Value | Source | Controls |
| --- | --- | --- | --- |
| `WFS_ARM_NJOINTS` | 7 | Model | — |
| `WFS_ARM_Q_MIN[7]`, `WFS_ARM_Q_MAX[7]` | From the model | Model | Joint position limits |
| `WFS_ARM_QD_MAX[7]` | From the model | Model | Joint speed limits |
| `WFS_ARM_QDD_MAX[7]` | From the model, or 10 rad/s² if absent | Model / guess | Acceleration limits |
| `WFS_ARM_QDDD_MAX[7]` | 100 rad/s³ | Guess | Jerk limits |
| `WFS_ARM_TAU_MAX[7]` | From the model | Model | Torque limits |
| `WFS_ARM_CMD_RATE_MAX` | 0.5 × limit per tick | Guess | Largest allowed change in command per tick |
| `WFS_ARM_GRIP_MAX_M` | 0.08 | Model | Gripper opening |
| `WFS_ARM_GRIP_MIN_M` | 0.005 | Guess | Smallest graspable width |
| `WFS_ARM_GRIP_FORCE_N` | 20 | Guess; range 5 to 60 | Closing force |
| `WFS_ARM_GRIP_FORCE_FRAGILE_N` | 8 | Guess; range 3 to 15 | Closing force for fragile objects |
| `WFS_ARM_PAYLOAD_KG` | 3.0 | Model's rated payload | Rated payload at the flange |
| `WFS_ARM_LINK_TIMEOUT_MS` | 10 | 3 to 50 | No state from the serial servos for this long → fault |
| `WFS_ARM_SIM_LINK_TIMEOUT_MS` | 500 (QEMU on the laptop) | 50 to 500 | The same limit for the simulated arm over UDP. The state's age was 20 to 200 ms in a fifth of the samples and reached 376 ms with the laptop at full load (measured in QEMU on the laptop, 2026-12-10), so 10 ms latched a driver fault every few seconds |
| `WFS_ARMDRV_TICK_GAP_MAX` | 10 ticks | Not recorded | Largest gap, in ticks, between two commands that still counts as one stream for the rate and speed checks. Past it the next command is compared with the measured state |

| If a limit is… | Then |
| --- | --- |
| Looser than the model | The simulated arm may do what a real one cannot; the walkthrough misleads |
| Tighter than needed | Legitimate moves are refused or slow |

---

# 4. Perception: geometry

| Name | Value | Safe range | Controls | Too high → | Too low → |
| --- | --- | --- | --- | --- | --- |
| `WFS_CAM_W`, `WFS_CAM_H` | 640, 480 | 320×240 to 1280×720 | Frame size | Slow pipeline | Small objects lost |
| `WFS_CAM_FPS` | 15 | 5 to 30 | Frame rate | CPU load | Laggy tree; slow verification |
| `WFS_DEPTH_MIN_M`, `WFS_DEPTH_MAX_M` | 0.3, 2.0 | — | Valid depth range | Noise admitted | Scene clipped |
| `WFS_PLANE_ITERS` | 200 | 50 to 1000 | RANSAC iterations per plane | Slow | Wrong plane |
| `WFS_PLANE_TOL_M` | 0.004 | 0.002 to 0.010 | Inlier distance to a plane | Thin objects eaten by the table | Table points left as clutter |
| `WFS_PLANE_MAX` | 4 | 1 to 8 | Planes removed | Shelf boards missed if too low | Object tops removed if too high |
| `WFS_PLANE_NORMAL_DEG` | 10 | 5 to 20 | How far from horizontal a support may be | Tilted object faces taken as supports | Slightly tilted shelves missed |
| `WFS_PLANE_MIN_PTS` | 3000 | 1000 to 20000 | Smallest plane accepted | Small shelves missed | Large flat objects taken as supports |
| `WFS_VOXEL_M` | 0.005 | 0.003 to 0.010 | Clustering grid | Nearby objects merge | Objects fragment; slow |
| `WFS_CLUSTER_MIN_PTS` | 80 | 30 to 300 | Smallest blob kept | Small objects ignored | Noise becomes objects |
| `WFS_CLUSTER_MAX_PTS` | 60000 | — | Largest blob kept | — | Large objects dropped |
| `WFS_FIT_BOX_BIAS` | 1.15 | 1.0 to 1.5 | A cylinder or sphere must beat a box by this factor | Round things called boxes | Boxes called cylinders |
| `WFS_OBJ_MIN_M`, `WFS_OBJ_MAX_M` | 0.02, 0.25 | — | Size limits for an object | Furniture becomes an object | Small parts ignored |
| `WFS_ARMMASK_PAD_M` | 0.02 | 0.01 to 0.05 | Padding when removing arm points | Held object's edges removed | Arm fragments become objects |
| `WFS_PLANE_REFINE_PASSES` | 3 | not measured | Refits of a plane on its inliers after RANSAC | — | — |
| `WFS_PLANE_CELL_M` | 0.05 | not measured | Cell of the 64 x 64 grid over a plane (3.2 m) | — | — |
| `WFS_PLANE_FILL` | 0.8 | not measured | Share of a window wider than an object that must be covered for a plane to count as a support | — | — |
| `WFS_PLANE_SCORE_PTS` | 16384 | not measured | RANSAC candidates are scored on about this many points, so cost does not grow with the image | — | — |
| `WFS_FIT_RIM_BINS` | 72 | not measured | Angular bins of an object's outline (5 degrees) | — | — |
| `WFS_FIT_YAW_STEP_DEG` | 1.0 | not measured | Coarse yaw step of the box search, in degrees; refined ten times finer around the best | — | — |
| `WFS_FIT_TOP_BAND_FRAC` | 0.25 | not measured | Top band of an object, as a fraction of `WFS_PLANE_TOL_M`, that sets its height | — | — |
| `WFS_FRAME_VOX_CAP` | 131072 (1u << 17) | not measured | Voxel table entries per frame | — | — |
| `WFS_COLOR_BLACK_V` | 0.18 | not measured | Value below this is black (HSV colour cuts of D-72, `qnx/eyes/color.h`) | — | — |
| `WFS_COLOR_GREY_S` | 0.18 | not measured | Saturation below this is achromatic | — | — |
| `WFS_COLOR_WHITE_V` | 0.85 | not measured | Achromatic and at least this value is white | — | — |
| `WFS_COLOR_PINK_V` | 0.70 | not measured | Pink needs at least this value | — | — |
| `WFS_COLOR_PINK_S` | 0.60 | not measured | Pale red or purple has less saturation than this | — | — |
| `WFS_COLOR_BROWN_V` | 0.62 | not measured | Dark red or orange below this value is brown | — | — |
| `WFS_COLOR_HUE_ORANGE_DEG` | 15.0 | not measured | Hue where red ends and orange begins | — | — |
| `WFS_COLOR_HUE_YELLOW_DEG` | 45.0 | not measured | Hue where orange ends and yellow begins | — | — |
| `WFS_COLOR_HUE_GREEN_DEG` | 70.0 | not measured | Hue where yellow ends and green begins | — | — |
| `WFS_COLOR_HUE_BLUE_DEG` | 165.0 | not measured | Hue where green ends and blue begins (cyan counts as blue) | — | — |
| `WFS_COLOR_HUE_PURPLE_DEG` | 255.0 | not measured | Hue where blue ends and purple begins | — | — |
| `WFS_COLOR_HUE_ROSE_DEG` | 315.0 | not measured | Hue from which bright rose and magenta-red read as pink | — | — |
| `WFS_COLOR_HUE_RED_DEG` | 345.0 | not measured | Hue where red begins (wraps through 0) | — | — |
| `WFS_COLOR_EDGE_DEPTH_M` | 0.015 | not measured | Neighbour depth jump that counts as a depth edge | — | — |

## 4.1 Reasoning: voxel size and separation

Two objects are separate clusters only if there is a gap of more than about one voxel diagonal between them: with 5 mm voxels and 26-neighbour connectivity, roughly 9 mm. That is why the warehouse scene keeps parts at least 2 cm apart, and why "touching objects merge" is a stated limit.

Halving the voxel to 2.5 mm would separate closer objects but quadruples the occupied cells in each layer and can fragment sparse surfaces at 640 × 480. Change it only with the scene set's detection and false-object rates measured before and after.

---

# 5. Perception: tracking and relations

| Name | Value | Safe range | Controls | Too high → | Too low → |
| --- | --- | --- | --- | --- | --- |
| `WFS_TRACK_GATE_M` | 0.08 | 0.03 to 0.20 | Farthest a blob may be from a track to match | Identity swaps between neighbours | Identity lost when nudged |
| `WFS_TRACK_W_DIST` | 1.0 | — | Cost weight: distance | — | — |
| `WFS_TRACK_W_SIZE` | 0.5 | 0 to 2 | Cost weight: size difference | Size noise breaks matches | Different-sized neighbours swap |
| `WFS_TRACK_W_COLOR` | 0.3 | 0 to 2 | Cost weight: colour difference | Lighting changes break matches | Same-shape, different-colour objects swap |
| `WFS_TRACK_CONFIRM_HITS` | 5 | 2 to 15 | Frames before an object is real | Slow to appear | Ghost objects |
| `WFS_TRACK_LOST_S` | 5.0 | 2 to 30 | Unseen with a clear view before removal | Removed objects linger | Flicker removes real objects |
| `WFS_TRACK_OCCL_MAX_S` | 120 | 10 to 600 | Longest an occluded object is kept | Stale objects | Objects behind the arm vanish |
| `WFS_TRACK_Q_POS` | 1e-6 m² | 1e-7 to 1e-4 | Kalman process noise | Jittery poses | Slow to follow a nudge |
| `WFS_TRACK_R_POS` | 4e-6 m² | 1e-6 to 1e-4 | Kalman measurement noise | Sluggish | Jittery |
| `WFS_MOVE_THRESH_M` | 0.01 | 0.003 to 0.03 | Movement that updates `st_mtime` and emits a `nudged` event | Small moves unreported | Noise reported as moves |
| `WFS_STILL_S` | 0.5 | 0.2 to 2.0 | Stillness before `moving` → `resting` | Slow | State flaps |
| `WFS_ON_TOL_M` | 0.008 | 0.003 to 0.02 | Vertical gap for "on" | Floating things counted as supported | Slightly raised things go to `lost+found` |
| `WFS_ON_OVERLAP_FRAC` | 0.5 | 0.3 to 0.8 | Footprint overlap for "on" | Overhanging objects orphaned | Neighbours counted as supported |
| `WFS_NAME_RETRY_S` | 10 | 3 to 60 | Wait before asking again to name an unknown blob | Slow to name after a timeout | Quota burned |

## 5.1 Reasoning: the gate

A nudge by a person moves an object a few centimetres between frames at most. Eight centimetres covers that. The warehouse parts are at least 6 cm across and 2 cm apart, so centres are at least 8 cm apart: the gate just avoids reaching a neighbour's centre. If parts were placed closer, the gate would need to shrink or the size and colour weights would need to rise. This coupling between scene layout and gate is why the scene file states a minimum spacing.

---

# 6. Referee

| Name | Value | Safe range | Controls | Too high → | Too low → |
| --- | --- | --- | --- | --- | --- |
| `WFS_STALE_LIMIT_NS` | 2,000,000,000 (2 s) | 0.5 to 10 s | Scene age beyond which writes are refused | Acting on old data | Refusals during brief hiccups |
| `WFS_POSVAR_MAX_M2` | 1e-4 (1 cm std) | 2.5e-5 to 4e-4 | Position uncertainty beyond which a move is refused | Grasps miss | Needless refusals |
| `WFS_LABEL_CONF_MIN` | 0.5 | 0.2 to 0.9 | Confidence below which a label counts as uncertain. On main today a class rule skips an uncertain object. Decided (D-110): an uncertain or NaN label fails closed, so deny, limit and slow rules apply to it | More labels count as uncertain, so more refusals (D-110) | Weak labels are trusted: a wrong-class rule can match |
| `WFS_MASS_MARGIN_MEASURED` | 1.2 | 1.05 to 1.5 | Payload margin for measured mass | Overload | Refuses liftable objects |
| `WFS_MASS_MARGIN_ESTIMATED` | 1.5 | 1.2 to 2.5 | Payload margin for estimated mass | Overload on a bad guess | Refuses liftable objects |
| `WFS_CLEARANCE_M` | 0.010 | 0.005 to 0.03 | Gap kept around a placed object | Less fits | Objects touch and merge in vision |
| `WFS_GRID_M` | 0.005 | 0.0025 to 0.01 | Placement grid | Coarse placement | Slow search |
| `WFS_PLACE_ORIENTS` | 4 | 1 to 8 | Orientations tried | Slow | Misses a fit |
| `WFS_EDGE_SCORE_CAP_M` | 0.05 | — | Edge distance beyond which more is no better | — | — |
| `WFS_STAB_MIN_M` | 0.005 | 0.002 to 0.02 | Minimum support margin | Refuses fine placements | Things tip |
| `WFS_STAB_HEIGHT_K` | 0.15 | 0.05 to 0.4 | Extra margin per metre of height | Tall things refused everywhere | Tall things tip |
| `WFS_STACK_AREA_FRAC` | 1.0 | 0.8 to 1.5 | Support top area ÷ footprint needed to stack | Stacking rarely allowed | Overhanging stacks |
| `WFS_CONTAINER_RIM_M` | 0.005 | 0 to 0.02 | Contents must sit this far below the rim to be carried | Loaded totes refused | Contents spill |
| `WFS_LOADED_SPEED_FRAC` | 0.5 | 0.2 to 1.0 | Speed when carrying a loaded container | Spills | Slow |
| `WFS_LOADED_TILT_MAX_RAD` | 0.087 (5°) | 0.03 to 0.26 | Tilt allowed when loaded | Spills | Paths not found |
| `WFS_FRAGILE_SPEED_FRAC` | 0.25 | 0.1 to 0.6 | Default speed for fragile objects | Breakage (notionally) | Slow |
| `WFS_FRAGILE_MASS_MAX_KG` | 0.5 | not measured | Heaviest fragile object the referee lets move (D-119); over it the referee answers `EFBIG` (D-122). Simulation only: the plant holds 1.10 kg at the fragile-move acceleration, so 0.5 kg leaves a 2.2x margin (`tests/py/grip_margin.py`) | Heavy fragile things slip in the gentle grip | Fragile objects of a few hundred grams refused |
| `WFS_REFEREE_BUDGET_MS` | 50 | 10 to 200 | Time allowed for all checks | Tree threads held | Spurious timeouts |
| `WFS_VERIFY_TOL_M` | 0.02 | 0.01 to 0.05 | Distance from planned pose that counts as verified | Misplacement accepted | Good placements fail |
| `WFS_VERIFY_FRAMES` | 1 | 1 to 5 | Fresh frames needed to verify | Slow | Verifying on a frame taken mid-release |
| `WFS_VERIFY_TIMEOUT_MS` | 1500 | 500 to 5000 | Give up verifying | Long waits | False `EIO` |
| `WFS_CLASS_TABLE_MAX` | 128 | not measured | Rows the class table can hold (`qnx/scene/mass.h`; about 60 rows are planned, datasets.md 7.1) | — | — |
| `WFS_MASS_UNKNOWN_DENSITY` | 1000.0 kg/m^3 | not measured | Density in the conservative row for an unknown class, used when the table has no row named "unknown" | — | — |
| `WFS_MASS_UNKNOWN_FILL` | 0.50 | not measured | Fraction of the bounding box that is solid, in the same row | — | — |
| `WFS_MASS_UNKNOWN_FRAGILE` | 1 | not measured | 1: an unknown thing is treated as fragile | — | — |
| `WFS_MASS_DENSITY_MIN_KG_M3` | 1.0 kg/m^3 | not measured | Lowest density a class-table row may have (SEC-69). Below it the row is a typo or an attack | A density of 1e-320 gives a prior mass of 0 kg, so the payload check never fails | Lightest real foam refused |
| `WFS_MASS_DENSITY_MAX_KG_M3` | 30000.0 kg/m^3 | not measured | Highest density a class-table row may have (SEC-69). Above osmium (22600) | A density of 1e308 gives a mass no arm can lift | No real part refused |
| `WFS_MASS_FILL_MIN` | 0.01 | not measured | Smallest solid fraction of a bounding box a row may have (SEC-69): a very thin shell | A near-zero fill gives a near-zero mass | Thin parts refused |
| `WFS_MASS_FILL_MAX` | 1.0 | not measured | Largest solid fraction (SEC-69): a solid block | Above 1 the mass is over the box's own volume | — |
| `WFS_MASS_HEADER_MAX_FIELDS` | 16 | not measured | Columns of a class table's header that are read. A wider header is refused, because the reader would never see some columns (SEC-69) | Columns silently ignored | Real tables refused |
| `WFS_RULE_TEXT_LEN` | 256 | not measured | Bytes of one site rule's text, kept for the sentence that quotes it (D-110). `WFS_RULE_LINE_MAX` is 255 | A longer line would be cut in the sentence | Long rules cut short |

**Low-confidence labels (D-110, security finding SEC-01).** Until now a `class=` rule skipped an object whose label confidence was below `WFS_LABEL_CONF_MIN`, so a solvent with a low-confidence label escaped "deny move class=solvent". D-110 reverses that: an uncertain or NaN label fails closed for deny, limit and slow rules. The change is in lane L5 (BUG-006); `qnx/referee/rules.c` on main still skips the rule (line 404 at d4726df). Expect some legitimate moves to be refused until the label is confirmed; that is the intended trade. If refusals make the walkthrough unusable, raise the label's confidence, not the rule's tolerance.

## 6.1 Reasoning: the two-second staleness limit

At 15 frames per second, two seconds is 30 missed frames: clearly a fault, not a hiccup. A person can move an object a long way in two seconds, so acting on older data is unsafe. Shorter than about half a second would refuse writes whenever the laptop stutters. Two seconds is also long enough to see `.seen` climbing in the walkthrough before the refusal.

## 6.2 Reasoning: the estimated-mass margin

The class table's fill factors are tuned to within about 20% on known warehouse objects. Unknown objects, or a wrong label, can be off by much more. A 1.5 margin means an object estimated at 2.0 kg is treated as 3.0 kg: at the rated payload. Worked example:

| Object | Estimate | Source | Margin | Treated as | Limit at reach | Verdict |
| --- | --- | --- | --- | --- | --- | --- |
| Gear | 0.14 kg | prior | 1.5 | 0.21 kg | 2.2 kg | Allowed |
| Solvent | 0.25 kg | prior | 1.5 | 0.38 kg | 2.2 kg | Allowed (by physics; refused by permission) |
| Motor | 3.10 kg | prior | 1.5 | 4.65 kg | 2.2 kg | Refused, "File too large" |
| Motor, if measured | 3.10 kg | measured | 1.2 | 3.72 kg | 2.2 kg | Still refused |

---

# 7. Planner

| Name | Value | Safe range | Controls | Too high → | Too low → |
| --- | --- | --- | --- | --- | --- |
| `WFS_IK_LAMBDA` | 0.05 | 0.01 to 0.3 | Damping | Slow convergence; position error near limits | Unstable near singularities |
| `WFS_IK_MAX_ITERS` | 200 | 50 to 1000 | Iteration cap | Slow failures | Reachable poses reported unreachable |
| `WFS_IK_POS_TOL_M` | 0.0005 | 0.0002 to 0.002 | Position convergence | Imprecise grasps | Fails to converge |
| `WFS_IK_ROT_TOL_RAD` | 0.0087 (0.5°) | 0.003 to 0.03 | Orientation convergence | Tilted grasps | Fails to converge |
| `WFS_IK_NULL_GAIN` | 0.1 | 0 to 1 | Pull toward mid-range | Fights the task | Joints drift to limits |
| `WFS_APPROACH_M` | 0.08 | 0.03 to 0.15 | Height above the grasp to approach from | Slow | Collides with neighbours |
| `WFS_TRANSIT_CLEAR_M` | 0.06 | 0.03 to 0.15 | Clearance above the tallest thing on the route | Unreachable heights | Clips objects |
| `WFS_RETREAT_M` | 0.08 | 0.03 to 0.15 | Lift after release | Slow | Knocks the placed object |
| `WFS_COLLISION_MARGIN_M` | 0.015 | 0.005 to 0.04 | Minimum distance to anything | Paths not found | Grazes |
| `WFS_PATH_CHECK_RAD` | 0.035 (2°) | 0.01 to 0.09 | Joint-space step for collision checks | Thin obstacles missed | Slow |
| `WFS_RRT_BUDGET_MS` | 300 | 50 to 2000 | Search time | Slow refusals | Paths missed |
| `WFS_RRT_STEP_RAD` | 0.15 | 0.05 to 0.4 | Tree extension step | Misses narrow gaps | Slow |
| `WFS_RRT_SMOOTH_ITERS` | 50 | 0 to 300 | Shortcut attempts | Slow | Jerky paths |
| `WFS_TRAJ_SPEED_FRAC` | 0.2 (bottom of the range) in QEMU on the laptop, where the 1 kHz loop ran at about 0.67 of real time. Hardware design value 0.6 | 0.2 to 1.0 | Normal fraction of joint speed limits | Less margin; slips | Slow walkthrough |
| `WFS_TRAJ_ACC_FRAC` | 0.5 | 0.2 to 1.0 | Fraction of acceleration limits | Jerky | Slow |
| `WFS_PLAN_BUDGET_MS` | 2000 | 500 to 5000 | Total planning time before `EIO` | Long waits | Spurious failures |
| `WFS_GRASP_CANDIDATES` | 8 | 2 to 32 | Grasps tried | Slow | Misses a workable grasp |
| `WFS_GRASP_RETRIES` | 1 | 0 to 3 | Retries after an empty grasp | Slow failures | Gives up easily |
| `WFS_GRASP_DEPTH_FRAC` | 0.5 | 0.3 to 0.8 | How far down the object the fingers go | Fingers hit the support | Weak hold |
| `WFS_IK_RESTARTS` | 64 | not measured | Most attempts per call: seed, mid-range, then fixed pseudo-random starts inside the limits. Main's 64 won over 32 in four lane worktrees (9cdcd95) | — | — |
| `WFS_IK_STEP_MAX_RAD` | 0.3 | not measured | Largest change of one joint per iteration; the whole step is scaled down, its direction kept | — | — |
| `WFS_IK_DAMP_MIN` | 0.001 | not measured | Floor of the task damping and of the null-space projector's damping; far smaller than `WFS_IK_LAMBDA` so the projector does not leak pull into the tool motion | — | — |
| `WFS_IK_MU_UP` | 4.0 | not measured | Factor on the extra damping mu after a trial step that does not shrink the error (BUG-001); the step is thrown away | — | — |
| `WFS_IK_MU_DOWN` | 0.5 | not measured | Factor on mu after a kept step; mu never goes below 1 | — | — |
| `WFS_IK_MU_MAX` | 1.0e4 | not measured | Above this mu the attempt gives up | — | — |
| `WFS_GRASP_TILT_MAX_RAD` | 0.2 | not measured | Objects tilted more than this are not grasped top-down | — | — |
| `WFS_RRT_MAX_NODES` | 4000 | not measured | Nodes per tree: 4000 x 64 bytes = 250 KB | — | — |
| `WFS_RRT_MAX_PATH` | 512 | not measured | Waypoints the caller's path array should hold; a raw RRT-Connect path is far shorter | — | — |
| `WFS_SEG_MAX_OBSTACLES` | 128 | not measured | Obstacle boxes per request: 64 objects + 32 places, room for a five-box tote | — | — |
| `WFS_SEG_GRIP_SQUEEZE_M` | 0.010 | not measured | How much narrower than the object the gripper is told to close. Large enough that a force-limited gripper saturates at its limit while it holds, and a missed grasp shows as an opening below width minus tolerance (L2; was 0.002). PLACEHOLDER | — | — |
| `WFS_SEG_LOCAL_MAX_RAD` | 0.6 | not measured | Largest change of one joint in a straight stage; more means the IK jumped to another arm configuration | — | — |
| `WFS_TRAJ_GRIP_DWELL_MS` | 400 | not measured | How long the arm stands still while the gripper opens or closes. PLACEHOLDER, not measured | — | — |
| `WFS_ARM_PARK_Q` | PARK_A: -1.636, -0.804, 0.063, -2.823, 0.050, 2.021, -0.067 rad | 22.55 mm (host): closest link pair (link2, link5), against a 20 mm margin plus 5 mm slack. The old pose was 1.6 mm, inside the margin (PARK 1.57 mm) | The arm's rest pose between moves: IK for the tool at (0, -0.30, 0.30) in the bench frame, pointing down. 0 of 15 warehouse objects are hidden from the camera there, against 12 of 15 at HOME_Q (L12). Inside every joint limit by 0.1 rad or more (`test_arm_park_pose.c`, `tests/py/test_park_clearance.py`). Replaces the earlier pose (D-127 notes the change) | — | — |

## 7.1 Reasoning: speed fraction and the first move

The first `mv` in the walkthrough should take about eight seconds: long enough to watch, short enough not to bore. With waypoints roughly 0.9 m of total travel and 0.6 of the speed limits, the estimate is 6 to 10 s including settle and verification. If rehearsal shows slips, lower `WFS_TRAJ_SPEED_FRAC` first (to 0.4), before touching grasp force.

---

# 8. Tree and queue

| Name | Value | Safe range | Controls | Too high → | Too low → |
| --- | --- | --- | --- | --- | --- |
| `WFS_TREE_THREADS_MIN`, `_MAX` | 4, 8 | 2 to 32 | Thread pool | Memory | `ls` waits behind other requests |
| `WFS_TREE_EXEC_SLACK_S` | 30 (QEMU on the laptop). Hardware design value 10 | 5 to 60 | Time `wfs-tree` waits beyond the planned duration for the controller to report the move done | A slow controller is called a driver fault (`EIO`) | A real stall is noticed late |
| `WFS_QUEUE_MAX` | 32 | 4 to 256 | Waiting moves | Long silent waits | `EAGAIN` under bursts |
| `WFS_PARKED_MAX` | 128 | 16 to 1024 | Blocked stream readers | Memory | `tail -f` refused |
| `WFS_REFEREE_TIMEOUT_MS` | 100 | 50 to 1000 | Tree waits this long for the referee | Hung threads | Spurious `EIO` |
| `WFS_PLAN_TIMEOUT_MS` | 2500 | — | Tree waits this long for the planner | Same | Same |
| `WFS_HISTORY_LINES` | 100 | 10 to 1000 | `.history` length | Long reads | Short memory |
| `WFS_NAME_LEN` | 48 | fixed | Longest name | (struct change) | — |
| `WFS_MAX_OBJECTS` | 64 | fixed | Objects in the scene | (struct change) | — |
| `WFS_MAX_PLACES` | 32 | fixed | Places | (struct change) | — |
| `WFS_NAMETABLE_SAVE_S` | 10 | 1 to 60 | Periodic save | Loss on crash | Disk churn |
| `WFS_EVENT_RING` | 1024 | 64 to 65536 | Events kept for slow readers | Memory | A slow reader misses events |
| `WFS_LOW_REARM` | 1 | — | Count must rise this far above `.min` before a `low` event can fire again | — | Repeated alerts |

---

# 9. Coprocessor and agent

| Name | Value | Safe range | Controls | Too high → | Too low → |
| --- | --- | --- | --- | --- | --- |
| `WFS_COPROC_TIMEOUT_MS` | 5000 | 1000 to 30000 | Wait for a naming answer | Blobs unnamed for long | Slow models always time out |
| `WFS_COPROC_MAX_PER_MIN` | 20 | 1 to 40 | Calls per minute | Free-tier limits hit | Slow naming of a new scene |
| `WFS_COPROC_BATCH` | 8 | 1 to 16 | Blobs per request | Large requests | Many requests |
| `WFS_COPROC_CROP_PAD_PX` | 12 | 4 to 40 | Padding around a crop | Neighbours in the crop | Object cut off |
| `WFS_LABEL_MAX` | 32 | fixed | Longest label kept | — | — |
| `WFS_ASK_MAX_CMDS` | 20 | 1 to 100 | Commands the agent may propose | Runaway plans | Cannot pack a large order |
| `WFS_ASK_TIMEOUT_MS` | 20000 | 5000 to 60000 | Wait for the language model | Long hangs | Slow models fail |
| `WFS_COPROC_MASS_MAX_KG` | 50.0 kg | not measured | Largest `mass_kg` a coprocessor reply may state. The arm lifts `WFS_ARM_PAYLOAD_KG`, and a model may truthfully say a thing is heavier (the referee then refuses the move); 50 kg is about 16 times the payload, which keeps every honest estimate of a bench-top object and rejects garbage such as 1e9 | — | — |

## 9b. Shared memory

Added with the config batch of 2026-12-09 (`config.h` section 10).

| Name | Value | Safe range | Controls | Too high → | Too low → |
| --- | --- | --- | --- | --- | --- |
| `WFS_SEQLOCK_MAX_RETRIES` | 100000 | not measured | Reads of one shared-memory block before giving up: the writer died mid-write or was preempted inside it (`qnx/common/seqlock.h`) | — | — |
| `WFS_SCENE_RETRY_MS` | 1000 | not measured | After a wrong scene version a reader looks again only this often (technical-doc 3.4) | — | — |

## 9c. Requested, not yet applied

These are named in code or in a decision but are not in `qnx/common/config.h`. Nothing here is active as a config value until the batch pass moves it.

| Name | Value | Where it is now | Why it is requested | Status |
| --- | --- | --- | --- | --- |
| `WFS_GID_OPERATOR` | 100 | `qnx/safety/estop.h` (lane/L6 and draft/qnx-unverified) | Group id of `operator`, which may re-arm the stop. PLACEHOLDER: the real id comes from the image's `/etc/group` | Requested, not yet applied |
| `WFS_PLANE_MIN_RAY_ANGLE_RAD` | 0.05 rad (2.9°) | `qnx/eyes/plane_ray.h` (merged with L14, 37947d4) | A ray closer than this to the desk plane counts as parallel: the meeting point moves 1 / sin(angle) times as fast as the pixel, so a one-pixel error at 0.05 rad is already 20 pixels' worth of desk | Requested, not yet applied |
| `WFS_FIT_SPHERE_REST_M` | 0.01 m | `qnx/eyes/fit.c` (lane L39, fdfe0a5), marked CONFIG-REQUEST | A sphere is only a candidate shape if its centre is within this distance of one radius above its support. A flat object such as a gear (2 cm tall, 4.4 cm across) has a top that a sphere cap fits, with the centre below the plane it stands on; without this check its label key became `sphere grey` and it was named ball-bearing. Too high lets caps through again; too low rejects a real ball whose depth noise is above 1 cm | Requested, not yet applied |
| `SIZE_TOL_M` | 0.015 m | `host/coproc/replay.py` (lane L39, 57896bb), marked CONFIG-REQUEST. Python twin of `WFS_EYES_CACHE_SIZE_M`, which is already in `config.h` at the same value | The coprocessor in replay mode matches a request to a recorded answer by its three measured sizes, sorted, when the crop hash is unknown. Sizes within this distance of a recorded key count as the same object. Too high merges neighbouring objects (a bracket and a vial); too low misses an object whose measured size is off by the depth noise. Keep it equal to the C constant | Requested, not yet applied |

## 9d. Module tunables batched on 2026-12-10 (requested, patch pending)

Each row was a `CONFIG-REQUEST` define in a module header. The patch `PROTECTED-config.patch` (lane L42, for Opus to land) adds every row to `qnx/common/config.h` with the **same tokens** the module header has, so both copies can exist at once: C allows a second `#define` of a macro when the replacement lists are identical. The module copies are removed in a later pass, after the rows in 9e are decided. **Every value is a target. None was measured on QNX.** Where a value copies another (the plant, `env.template`) the Status column says so.

### Control loop (config.h section 1)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_CTRL_STACK_TOUCH_BYTES` | `65536` bytes | `qnx/ctrl/loop.h` | Stack the loop thread touches before its first tick, so no page fault comes later | target |
| `WFS_CTRL_HIST_MAX_US` | `2000` us | `qnx/ctrl/timing.h` | Lateness above this many us goes into the overflow bucket of the histogram | target |

### Safety monitor (section 2)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_SAFETY_POLLS_PER_REBRAKE` | `100u` | `qnx/safety/main.c` | While latched, tell the driver to brake again this often, in case it restarted | target |
| `WFS_RTLOG_PAGES` | `4` | `qnx/safety/rtlog.h` | 4 KB pages of the safety process's log buffer | target |
| `WFS_RTLOG_RETRIES` | `8` | `qnx/safety/rtlog.h` | Tries to get the log buffer before running without it | target |

### Arm driver and servo backend (section 3)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_ARMDRV_WD_DIV` | `4` | `qnx/armdrv/main.c` | The watchdog runs this many times per WFS_SAFE_DRV_SILENCE_MS | target |
| `WFS_HW_BAUD` | `1000000` | `qnx/armdrv/hw_backend.h` | Servo line speed; about 1 Mbit/s keeps the state fresher than the link timeout | target |
| `WFS_HW_BUS_PERIOD_US` | `5000` us | `qnx/armdrv/hw_backend.h` | Start of one servo bus cycle to the start of the next | target |
| `WFS_HW_RESTART_MS` | `500` ms | `qnx/armdrv/hw_backend.h` | Wait between start-up attempts after a dead servo link | target |
| `WFS_HW_CAL_MAX_BYTES` | `4096` bytes | `qnx/armdrv/hw_backend.h` | The calibration file must fit this many bytes | target |
| `WFS_HW_REPLY_TIMEOUT_US` | `2000` us | `qnx/armdrv/hw_bus.h` | One servo reply must start within this long of the request leaving the wire | target |
| `WFS_HW_FAIL_MAX` | `5` | `qnx/armdrv/hw_bus.h` | Bad bus cycles in a row, for any one servo, before the bus is declared dead | target |
| `WFS_HW_START_MARGIN_RAW` | `60` counts | `qnx/armdrv/hw_bus.h` | Start-up accepts a servo this many counts outside its calibrated range | target |
| `WFS_HW_GOAL_VERIFY_RAW` | `3` counts | `qnx/armdrv/hw_bus.h` | Start-up: a goal register may differ from the position by this many counts | target |
| `WFS_HW_ACCEL_RAW` | `50` counts | `qnx/armdrv/hw_bus.h` | Servo acceleration setting; tune it on hardware | target |
| `WFS_HW_GRIP_V_MAX_M_S` | `0.10` m/s | `qnx/armdrv/hw_bus.h` | The gripper's rated closing speed (the plant's GRIP_V_MAX) | target; set to match plant GRIP_V_MAX |
| `WFS_HW_GRIP_CONTACT_LOAD_FRAC` | `0.25` | `qnx/armdrv/hw_bus.h` | A stalled gripper reads at least this fraction of its torque limit as load | target |
| `WFS_HW_GRIP_STALL_SPEED_RAW` | `15` counts | `qnx/armdrv/hw_bus.h` | Speed below which a closing gripper counts as stalled | target |
| `WFS_HW_GRIP_CLOSE_TOL_M` | `0.002` m | `qnx/armdrv/hw_bus.h` | The gripper counts as closing when its target is this far below its opening | target |
| `WFS_HW_RAW_FULL` | `4095` | `qnx/armdrv/hw_cal.h` | Highest servo position count (a 12-bit servo) | target; set to match the servo model |
| `WFS_HW_TORQUE_FULL_RAW` | `1000` counts | `qnx/armdrv/hw_cal.h` | The torque-limit value that means full | target; set to match the servo model |
| `WFS_HW_GRIP_FORCE_FULL_N` | `25.0` N | `qnx/armdrv/hw_cal.h` | Gripper force at the full torque limit; measure it with a scale on hardware | target |

### Perception (section 4)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_EYES_ARM_RADIUS_M` | `0.07` m | `qnx/eyes/arm_caps.h` | One capsule radius for the whole arm: the model has no link radii | target |
| `WFS_EYES_STACK_BYTES` | `(256u * 1024u)` bytes | `qnx/eyes/eyes.h` | Stack of the eyes pipeline thread | target |
| `WFS_EYES_CROP_MAX_BYTES` | `(128u * 1024u)` bytes | `qnx/eyes/eyes_priv.h` | Largest PNG crop sent for one object; a bigger object is not asked about | target |
| `WFS_EYES_CACHE_SLOTS` | `64` | `qnx/eyes/label_cache.h` | Answers the label cache keeps | target |
| `WFS_EYES_CACHE_POS_M` | `0.05` m | `qnx/eyes/label_cache.h` | A cached answer is reused when the object is within this distance | target |
| `WFS_EYES_CACHE_SIZE_M` | `0.015` m | `qnx/eyes/label_cache.h` | A cached answer is reused when each size differs by less than this | target |
| `WFS_EYES_RETRY_S` | `30` s | `qnx/eyes/label_cache.h` | A failed question about an object is asked again after this long | target |
| `WFS_EYES_POSE_MAX_AGE_NS` | `1000000000ULL` (1 s) | `qnx/eyes/pipeline.c` | An arm pose older than this is treated as unknown and the frame is dropped | target |
| `WFS_EYES_DESK_Z_M` | `0.0` m | `qnx/eyes/rgbrec.h` | Height of the desk plane in the bench frame; calibrate with the camera set up | target |
| `WFS_EYES_DESK_X0_M` | `0.20` m | `qnx/eyes/rgbrec.h` | Desk rectangle, x low edge, bench frame; a box outside it is dropped | target |
| `WFS_EYES_DESK_Y0_M` | `(-0.30)` m | `qnx/eyes/rgbrec.h` | Desk rectangle, y low edge, bench frame | target |
| `WFS_EYES_DESK_X1_M` | `0.70` m | `qnx/eyes/rgbrec.h` | Desk rectangle, x high edge, bench frame | target |
| `WFS_EYES_DESK_Y1_M` | `0.30` m | `qnx/eyes/rgbrec.h` | Desk rectangle, y high edge, bench frame | target |
| `WFS_EYES_CONNECT_TIMEOUT_MS` | `3000` ms | `qnx/eyes/sockio.h` | Longest wait for a connection to the camera or coprocessor to be made | target |
| `WFS_EYES_FRAME_TIMEOUT_MS` | `10000` ms | `qnx/eyes/sockio.h` | Longest a camera frame may take, and longest the stream may be silent | target |
| `WFS_KNOWN_LEVEL_M` | `(0.5 * WFS_PLANE_TOL_M)` m | `qnx/eyes/plane.c` | How far a known footprint's far edges may stand off its fitted plane to count as level | target |

### Tracking, scene and relations (section 5)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_TRACK_CENTRE_MAX_M` | `10.0` m | `qnx/scene/tracker.c` | A centre beyond this is a fault upstream, not an object; keeps products finite | target |
| `WFS_TRACK_SIZE_MAX_M` | `(4.0 * WFS_OBJ_MAX_M)` m | `qnx/scene/tracker.c` | A size beyond this is a fault upstream, not an object | target |
| `WFS_SCENE_TICK_MS` | `100` ms | `qnx/scene/scene.h` | The scene process's housekeeping tick | target |
| `WFS_SCENE_PENDING_MAX` | `4` | `qnx/scene/scene.h` | Verify requests parked until the camera confirms the object | target |
| `WFS_SCENE_RELEASES_MAX` | `4` | `qnx/scene/scene.h` | Objects let go of by the arm and still awaiting verification | target |
| `WFS_SCENE_CLASSES_MAX` | `8192` | `qnx/scene/scene.h` | Bytes of the class table file that are read | target |
| `WFS_SCENE_PLACES_MAX_BYTES` | `8192` bytes | `qnx/scene/scene.h` | Bytes of the places file that are read | target |
| `WFS_SCENE_POSE_MAX_AGE_NS` | `1000000000ULL` (1 s) | `qnx/scene/scene.h` | An arm pose older than this is treated as unknown | target |
| `WFS_SCENE_OBJ_UID` | `1001` | `qnx/scene/scene.h` | Owner a new object gets (the example row of names.h) | target |
| `WFS_SCENE_OBJ_GID` | `100` | `qnx/scene/scene.h` | Group a new object gets | target |
| `WFS_SCENE_OBJ_MODE` | `0664` (octal) | `qnx/scene/scene.h` | Mode a new object gets | target |
| `WFS_SCENE_PLACE_MODE` | `0775` (octal) | `qnx/scene/scene.h` | Mode a place gets, as the tree sees it; the group is WFS_GID_OPERATOR | target |

### Referee (section 6)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_ACTUATE_MAX` | `32` | `qnx/referee/actuate.h` | Entries of one door and switch table (actuate.h calls it ACTUATE_MAX) | target |
| `WFS_ACTUATE_DEPTH_MAX` | `8` | `qnx/referee/actuate.h` | Parents followed upward when the door check looks for a closed door | target |
| `WFS_QUOTA_WINDOW_S` | `3600` s | `qnx/referee/quota.h` | The quota window: one hour | target |
| `WFS_QUOTA_BUCKET_S` | `60` s | `qnx/referee/quota.h` | One quota bucket; the window must be a whole number of buckets | target |
| `WFS_QUOTA_USERS_MAX` | `16` | `qnx/referee/quota.h` | Users with a charge in the window or their own limit at once | target |
| `WFS_REARRANGE_DEPTH_MAX` | `2` | `qnx/referee/rearrange.h` | Blockers shifted before the requested move, at most | target |
| `WFS_REARRANGE_BLOCKERS_MAX` | `4` | `qnx/referee/rearrange.h` | Blockers tried on each level of the rearrange search | target |
| `WFS_REARRANGE_PARKS_MAX` | `4` | `qnx/referee/rearrange.h` | Places tried for each blocker | target |
| `WFS_REARRANGE_JUDGES_MAX` | `300` | `qnx/referee/rearrange.h` | Referee_judge() calls in one rearrange search | target |
| `WFS_LINT_MAX` | `128` | `qnx/referee/rules_lint.h` | Findings the rules checker keeps | target |
| `WFS_LINT_CLASSES_MAX` | `64` | `qnx/tools/wfs_rules_lint.c` | Classes the rules checker reads from its -c table | target |
| `WFS_LINT_CSV_MAX` | `8192` | `qnx/tools/wfs_rules_lint.c` | Bytes of the -c table the rules checker reads | target |

### Planner (section 7)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_GRASP_FINGER_CLEAR_M` | `0.003` m | `qnx/plan/grasp.h` | How far above the surface the fingertips must stay beside it | target |
| `WFS_GRASP_RAISE_M` | `0.012` m | `qnx/plan/grasp.h` | How much higher a second pinch of a box or cylinder is | target |
| `WFS_GRASP_MIN_DEPTH_M` | `0.004` m | `qnx/plan/grasp.h` | Least depth of the object between the finger pads, from its top | target |
| `WFS_PLAN_REACH_M` | `0.855` m | `qnx/plan/main.c` | The arm's reach, written into the sentence of a failed reach; no check uses it | target |
| `WFS_PLAN_SLAB_THICK_M` | `0.03` m | `qnx/plan/obstacles.h` | Thickness of the slab under a place's top surface (the scene gives none) | target |
| `WFS_PLAN_KEEPOUT_H_M` | `0.40` m | `qnx/plan/obstacles.h` | Height of the volume over a keep-out place that the caller may not enter | target |
| `WFS_ROOMS_MAX` | `8` | `qnx/plan/rooms.h` | Rooms in the table | target |
| `WFS_ROOMS_DEPTH_MAX` | `8` | `qnx/plan/rooms.h` | Parents followed from an object up to its room | target |
| `WFS_ROOMS_COORD_MAX_M` | `50.0` m | `qnx/plan/rooms.h` | A dock may lie within this distance of the origin | target |
| `WFS_ROOMS_BASE_SPEED_MPS` | `0.25` m/s | `qnx/plan/rooms.h` | Base driving speed between docks | target |
| `WFS_ROOMS_BASE_TURN_RAD_S` | `0.6` rad/s | `qnx/plan/rooms.h` | Base turning speed | target |
| `WFS_ROOMS_TRAY_X_M` | `0.45` m | `qnx/plan/rooms.h` | Tray centre, forward of the arm base, arm frame | target |
| `WFS_ROOMS_TRAY_Y_M` | `0.0` m | `qnx/plan/rooms.h` | Tray centre, to the left of the arm base | target |
| `WFS_ROOMS_TRAY_HALF_M` | `0.10` m | `qnx/plan/rooms.h` | Tray half-width and half-depth | target |
| `WFS_ROOMS_TRAY_TOP_M` | `0.02` m | `qnx/plan/rooms.h` | Tray surface height above the base | target |
| `WFS_ROOMS_DOCK_CLEAR_M` | `0.80` m | `qnx/plan/rooms.h` | The base backs out of, and creeps into, a dock this far | target |
| `WFS_SEG_PLACE_YAWS` | `6` | `qnx/plan/segments.h` | Place yaws tried for an object that looks the same from every side | target |
| `WFS_SEG_IK_SEEDS` | `24` | `qnx/plan/segments.h` | IK seeds tried for a stage that may end anywhere | target |
| `WFS_SEG_RRT_RUNS` | `6` | `qnx/plan/segments.h` | RRT runs one request may spend over all its grasps and place yaws | target |
| `WFS_SEG_CHECK_SLACK_M` | `0.003` m | `qnx/plan/segments.h` | Obstacles are checked this much bigger on stages that are not fine straight lines | target |
| `WFS_SEG_STRAIGHT_STEP_M` | `0.002` m | `qnx/plan/segments.h` | No point of the arm moves more than this between two samples of a straight stage | target |
| `WFS_SEG_STRAIGHT_MAX_STEPS` | `2000` | `qnx/plan/segments.h` | Most samples of one straight line | target |
| `WFS_SEG_STRAIGHT_REFINES` | `8` | `qnx/plan/segments.h` | Times the sampling is made finer while the step is above its limit | target |
| `WFS_SEG_PLACE_MARGIN_M` | `0.005` m | `qnx/plan/segments.h` | Clearance on the last two straight stages: lowering onto the place, and the retreat | target |
| `WFS_SEG_PLACE_HOVERS` | `3` | `qnx/plan/segments.h` | Hover heights tried above the place, the first being the usual one | target |
| `WFS_SEG_HOVER_STEP_M` | `0.03` m | `qnx/plan/segments.h` | Each further hover is this much higher | target |
| `WFS_TRAJ_BLEND_SPEED_FRAC` | `0.8` | `qnx/plan/traj.h` | Blended segments run at this fraction of the speed limit; a heuristic | target |
| `WFS_TRAJ_VIA_VEL_SCALE` | `0.5` | `qnx/plan/traj.h` | Via velocity multiplier after a segment fails; a heuristic | target |
| `WFS_TRAJ_VIA_ZERO_FRAC` | `0.1` | `qnx/plan/traj.h` | A via velocity at most this fraction of the speed limit drops to zero | target |
| `WFS_WEIGH_QD_MAX_RAD_S` | `0.02` rad/s | `qnx/plan/weigh.h` | Largest joint speed at which a sample counts as holding still | target |
| `WFS_WEIGH_MIN_SAMPLES` | `5` | `qnx/plan/weigh.h` | Still samples needed before a mass estimate is made | target |
| `WFS_WEIGH_SENS_MIN_NM_KG` | `2.0` N*m per kg | `qnx/plan/weigh.h` | Least torque sensitivity of a pose to a payload for a weighing | target |
| `WFS_WEIGH_SIGMA_MAX_KG` | `0.10` kg | `qnx/plan/weigh.h` | A mass counts as measured only if its standard error is at most this | target |

### Tree and queue (section 8)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_TREE_THREADS_LO` | `4` | `qnx/tree/tree_ctx.h` | Tree thread pool, low water mark (see the decision table: MIN/MAX also exist) | target |
| `WFS_TREE_THREADS_HI` | `16` | `qnx/tree/tree_ctx.h` | Tree thread pool, high water mark: a blocked rename holds one thread | target |
| `WFS_TREE_WATCHES` | `16` | `qnx/tree/tree_ctx.h` | Streaming files with a poll()er at once | target |
| `WFS_TREE_STREAM_MS` | `50` ms | `qnx/tree/tree_ctx.h` | How often the watcher looks for changes | target |
| `WFS_TREE_QUEUE_MAX_WAITING` | `8` | `qnx/tree/tree_ctx.h` | Moves waiting before the queue-full sentence (see the decision table: WFS_QUEUE_MAX) | target |
| `WFS_TREE_EXEC_SLACK_S` | `10.0` s | `qnx/tree/tree_ctx.h` | Time allowed beyond the planned duration before an execution is given up | target |
| `WFS_TREE_THUMB_RETRY` | `20` | `qnx/tree/main.c` | Stream ticks between looks for wfs-eyes's thumbnail block | target |
| `WFS_ACL_MAX_ENTRIES` | `128` | `qnx/tree/acl.h` | Entries in the whole access table: 96 nodes at one grant each, room for more | target |
| `WFS_LINKS_MAX` | `32` | `qnx/tree/links.h` | User links at once | target |
| `WFS_LINKS_HOP_MAX` | `8` | `qnx/tree/links.h` | Links one path may pass | target |
| `WFS_LINKS_PATH_MAX` | `512` | `qnx/tree/links.h` | Longest absolute path | target |
| `WFS_LOCKS_MAX` | `64` | `qnx/tree/locks.h` | Open locks held at once | target |
| `WFS_PLACES_LINE_MAX` | `512` | `qnx/tree/places.h` | Longest line of the places file | target |
| `WFS_AUDIT_VERIFY_MAX_BYTES` | `(4u * 1024u * 1024u)` bytes | `qnx/tools/wfs_audit_verify.c` | Largest audit log verified whole; a longer one goes a segment at a time | target |
| `WFS_AUDIT_KEY_MAX` | `256u` | `qnx/tools/wfs_audit_verify.c` | Largest audit key file | target |

### Coprocessor and agent (section 9)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_ASK_LISTING_MAX_BYTES` | `(12 * 1024)` bytes | `qnx/ask/request.h` | Bytes of the /world listing sent to the language model | target |
| `WFS_ASK_LIST_DEPTH_MAX` | `3` | `qnx/ask/request.h` | Levels of the /world listing: places, objects, one more | target |
| `WFS_ASK_SENTENCE_MAX_BYTES` | `400` bytes | `qnx/ask/request.h` | Longest request sentence wfs-ask accepts | target |

### Process start-up and supervision (new section 11)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_SRV_CONNECT_TRIES` | `60` | `qnx/common/srv_glue.h` | Tries to find a server by name at start-up (shared glue) | target |
| `WFS_SRV_CONNECT_WAIT_S` | `1` s | `qnx/common/srv_glue.h` | Wait between those tries | target |
| `WFS_CTRL_CONNECT_RETRY_S` | `1` s | `qnx/ctrl/main.c` | Wfs-ctrl: wait between tries to find armdrv and safety | target |
| `WFS_CTRL_CONNECT_TRIES` | `30` | `qnx/ctrl/main.c` | Wfs-ctrl: tries to find armdrv and safety | target |
| `WFS_SAFETY_CONNECT_RETRY_S` | `1` s | `qnx/safety/main.c` | Wfs-safety: wait between tries to find armdrv | target |
| `WFS_SAFETY_CONNECT_TRIES` | `30` | `qnx/safety/main.c` | Wfs-safety: tries to find armdrv | target |
| `WFS_TREE_WAIT_TRIES` | `60` | `qnx/tree/main.c` | Wfs-tree: tries to find its servers at start-up | target |
| `WFS_TREE_WAIT_S` | `1` s | `qnx/tree/main.c` | Wfs-tree: wait between those tries | target |
| `WFS_EYES_RECONNECT_S` | `2` s | `qnx/eyes/eyes.h` | Wfs-eyes: wait between connection attempts | target |
| `WFS_HA_READY_TRIES` | `30` | `qnx/supervisor/supervisor.c` | Supervisor: seconds to wait for a process to report ready | target |
| `WFS_SUP_RESTARTS_MAX` | `5` | `qnx/supervisor/restart_policy.h` | Restarts of one process inside the window before the supervisor gives up on it | target |
| `WFS_SUP_WINDOW_S` | `60` s | `qnx/supervisor/restart_policy.h` | The window those restarts are counted in | target |
| `WFS_SUP_DELAY_STEP_MS` | `500` ms | `qnx/supervisor/restart_policy.h` | Delay before a restart grows by this much for each recent restart | target |
| `WFS_SUP_DELAY_MAX_MS` | `4000` ms | `qnx/supervisor/restart_policy.h` | Longest delay before a restart | target |

### What-if, past, commit and imagination (new section 12)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_COMMIT_PATH_MAX` | `192` | `qnx/whatif/commit.h` | One path of a commit plan, NUL included | target |
| `WFS_COMMIT_TEXT_MAX` | `8192` | `qnx/whatif/commit.h` | Bytes of the plan text a read of .wfs/commit may return | target |
| `WFS_COMMIT_FLOOR_M` | `0.01` m | `qnx/whatif/commit.h` | Thickness of the planner's box for a tote floor; the plant's FLOOR_T | target; set to match plant FLOOR_T |
| `WFS_COMMIT_WALL_M` | `0.01` m | `qnx/whatif/commit.h` | Wall of the tote boxes the planner is given (scene.py) | target; set to match plant wall |
| `WFS_COMMIT_REACH_M` | `0.85` m | `qnx/whatif/commit.h` | The arm's reach, in the sentence for a step the planner could not reach | target |
| `WFS_PAST_MAX` | `128` | `qnx/whatif/past.h` | Snapshots kept for /past | target |
| `WFS_WHATIF_USERS` | `4` | `qnx/whatif/whatif.h` | What-if overlays, one per user, at once | target |
| `WFS_IMAGINE_MAX_STATIC` | `6` | `qnx/imagine/imagine.h` | Static boxes in an imagination request: a tote's floor and four walls, one over | target |
| `WFS_IMAGINE_MAX_BODIES` | `9` | `qnx/imagine/imagine.h` | Bodies in an imagination request: the object and up to eight neighbours | target |
| `WFS_IMAGINE_RADIUS_M` | `0.30` m | `qnx/imagine/imagine.h` | Neighbours farther than this from the object are left out of the run | target |
| `WFS_IMAGINE_SIM_S` | `1.5` s | `qnx/imagine/imagine.h` | Seconds simulated after the object is set down | target |
| `WFS_IMAGINE_FRICTION` | `0.9` | `qnx/imagine/imagine.h` | Sliding friction; the plant's own (scene.py FRICTION) | target; set to match plant FRICTION |
| `WFS_IMAGINE_SLAB_M` | `0.02` m | `qnx/imagine/imagine.h` | Thickness of the slab a surface's top stands for | target |
| `WFS_IMAGINE_FLOOR_M` | `0.01` m | `qnx/imagine/imagine.h` | A tote's floor, as the plant builds it | target; set to match plant floor |
| `WFS_IMAGINE_WALL_M` | `0.01` m | `qnx/imagine/imagine.h` | A tote's walls, as the plant builds them | target; set to match plant wall |
| `WFS_IMAGINE_SETTLE_S` | `0.3` s | `qnx/imagine/imagine.h` | Neighbours rest this long first (host side) | target |
| `WFS_IMAGINE_SIM_MAX_S` | `5.0` s | `qnx/imagine/imagine.h` | The longest run a request may ask for (host side) | target |
| `WFS_IMAGINE_CATCH_M` | `0.30` m | `qnx/imagine/imagine.h` | A catch plane this far under the lowest support (host side) | target |
| `WFS_IMAGINE_WAIT_MS` | `2000` ms | `qnx/imagine/imagine.h` | The asker waits this long, then approves as it was | target |
| `WFS_IMAGINE_ASPECT` | `2.0` | `qnx/imagine/imagine.h` | Risk: height over the narrower side of the footprint | target |
| `WFS_IMAGINE_EDGE_FACTOR` | `3.0` | `qnx/imagine/imagine.h` | Risk: the geometric margin is under this times what it needs | target |
| `WFS_IMAGINE_MOVED_M` | `0.02` m | `qnx/imagine/imagine.h` | Verdict: the object slid more than this | target |
| `WFS_IMAGINE_TILT_RAD` | `0.175` rad | `qnx/imagine/imagine.h` | Verdict: it ended tilted more than this (10 degrees) | target |
| `WFS_IMAGINE_DROP_M` | `0.03` m | `qnx/imagine/imagine.h` | Verdict: it ended lower than it started by more than this | target |
| `WFS_IMAGINE_SPEED_MPS` | `0.05` m/s | `qnx/imagine/imagine.h` | Verdict: it was still moving at this speed when the run ended | target |
| `WFS_IMAGINE_NEIGHBOUR_M` | `0.01` m | `qnx/imagine/imagine.h` | Verdict: a neighbour slid more than this | target |
| `WFS_IMAGINE_NEIGHBOUR_RAD` | `0.10` rad | `qnx/imagine/imagine.h` | Verdict: a neighbour tilted more than this | target |

### Ports, host defaults and default paths (new section 13)

| Name | Value | Defined now in | Controls | Status |
| --- | --- | --- | --- | --- |
| `WFS_ARM_PLANT_CMD_PORT` | `47001` | `qnx/armdrv/sim_backend.h` | UDP port of the plant's command socket | target; set to match env.template |
| `WFS_ARM_PLANT_STATE_PORT` | `47002` | `qnx/armdrv/sim_backend.h` | UDP port the driver listens on for the plant's state replies | target; set to match env.template |
| `WFS_IMAGINE_PORT` | `47006` | `qnx/imagine/imagine.h` | UDP port of the imagination service on the host | target; set to match the imagination service |
| `WFS_EYES_CAMERA_PORT_DEFAULT` | `47003` | `qnx/eyes/main.c` | TCP port of the plant's frame server (env.template camera_port) | target; set to match env.template |
| `WFS_EYES_COPROC_PORT_DEFAULT` | `47004` | `qnx/eyes/main.c` | TCP port of the coprocessor (env.template coproc_port) | target; set to match env.template |
| `WFS_ASK_PORT_DEFAULT` | `47004` | `qnx/ask/request.h` | TCP port of the coprocessor, as wfs-ask asks it (env.template coproc_port) | target; set to match env.template |
| `WFS_EYES_HOST_DEFAULT` | `"10.0.2.2"` | `qnx/eyes/main.c` | Host address the QEMU guest reaches the laptop on (env.template host_addr) | target; set to match env.template |
| `WFS_ASK_HOST_DEFAULT` | `"10.0.2.2"` | `qnx/ask/request.h` | Same host address, as wfs-ask asks for it (env.template host_addr) | target; set to match env.template |
| `WFS_SCENE_NAMES_PATH` | `"/var/worldfs/names"` | `qnx/scene/scene.h` | Name table file (env.template 4.1) | target; set to match env.template |
| `WFS_SCENE_PLACES_PATH` | `"/etc/worldfs.places"` | `qnx/scene/scene.h` | Places file (env.template 4.1) | target; set to match env.template |
| `WFS_SCENE_CLASSES_PATH` | `"/etc/worldfs.classes"` | `qnx/scene/scene.h` | Class table file (the csv) | target |
| `WFS_REFEREE_RULES_FILE_DEFAULT` | `"/var/worldfs/rules"` | `qnx/referee/main.c` | Rules file the referee loads (env.template 4.1) | target; set to match env.template |
| `WFS_TREE_AUDIT_DEFAULT` | `"/var/log/worldfs.log"` | `qnx/tree/main.c` | Audit log the tree writes by default | target |
| `WFS_HW_TTY_DEFAULT` | `"/dev/ser1"` | `qnx/armdrv/hw_backend.h` | Servo serial device a runbook may override | target |
| `WFS_HW_CAL_DEFAULT` | `"/etc/worldfs-hw.cal"` | `qnx/armdrv/hw_backend.h` | Servo calibration file a runbook may override | target |
| `WFS_HA_BIN_DIR_DEFAULT` | `"/usr/local/bin"` | `qnx/supervisor/supervisor.c` | Where the image puts the wfs programs | target |
| `WFS_PLANT_ACTUATE_PORT` | `47005` | `host/plant/actuate_cmd.py` | UDP port of the plant's door and switch socket | target; set to match the plant's actuator socket |

## 9e. Requests that do not go into `config.h`, and requests already there

| Name | Value | Goes to | Why |
| --- | --- | --- | --- |
| `WFS_PULSE_CTRL_FAULT` | 6 | `ipc.h`, next to `WFS_PULSE_HOLD` | Pulse code, ctrl to safety: no safe command to send. In `PROTECTED-ipc.patch` |
| `WFS_SAFETY_SHM_NAME` | `"/wfs_safety"` | `shm.h`, next to the other `*_SHM_NAME` | Name of the safety status block. In `PROTECTED-ipc.patch` (one hunk in `shm.h`) |
| `WFS_ERR_QUOTA` | `EACCES` | `errmap.h` (not protected) | The errno of a quota refusal needs `<errno.h>`, which `errmap.h` already includes. Lane L26 owns `quota.h`, so it is left to that lane: one line, same tokens |
| `WFS_GID_OPERATOR` | 100 | already in `config.h` section 2 | The marker in `qnx/safety/estop.h` is stale |
| `WFS_CTL_CALLERS_MAX`, `WFS_CTL_PATH_MAX`, `WFS_CTL_PLAN_TEXT_MAX` | 16, 256, 768 | already in `config.h` section 8 | The markers in `qnx/tree/control_logic.h` are stale; the values are identical |

## 9f. Duplicates and conflicts that need a decision

The patch adds each name as the module has it, so none of these blocks it. Each row is one quantity with more than one name, or with more than one value.

| # | Quantity | The names and values | What to decide |
| --- | --- | --- | --- |
| 1 | Wait for servers at start-up | `WFS_SRV_CONNECT_TRIES` 60 and `_WAIT_S` 1 (shared glue); `WFS_TREE_WAIT_TRIES` 60 and `_WAIT_S` 1; `WFS_CTRL_CONNECT_TRIES` 30 and `_RETRY_S` 1; `WFS_SAFETY_CONNECT_TRIES` 30 and `_RETRY_S` 1 | One pair for all, or keep four? Two say 60 s and two say 30 s for the same job. ctrl and safety are protected; their values stay unless Opus says so |
| 2 | Age at which an arm pose is unknown | `WFS_EYES_POSE_MAX_AGE_NS` and `WFS_SCENE_POSE_MAX_AGE_NS`, both 1000000000 ns | Same value, two names. One name such as `WFS_ARM_POSE_MAX_AGE_NS`? |
| 3 | The arm's reach shown in a sentence | `WFS_PLAN_REACH_M` 0.855 (wfs-plan) and `WFS_COMMIT_REACH_M` 0.85 (commit plan); `content.md` 4.3 shows 0.85 | Two values for one number. Pick one name and one value. No check uses either; both only fill a sentence |
| 4 | Tote floor and wall thickness | `WFS_COMMIT_FLOOR_M` and `WFS_COMMIT_WALL_M` 0.01 m; `WFS_IMAGINE_FLOOR_M` and `_WALL_M` 0.01 m; the plant builds them | Same values, two names each. One pair, kept equal to the plant |
| 5 | Thickness of the slab under a place's top | `WFS_PLAN_SLAB_THICK_M` 0.03 m (planner); `WFS_IMAGINE_SLAB_M` 0.02 m (imagination) | Two values for one slab. May be on purpose (the planner is cautious); if so say so in `config.h` |
| 6 | Tree thread pool | `WFS_TREE_THREADS_LO` 4 and `_HI` 16, used by `qnx/tree/main.c`; `WFS_TREE_THREADS_MIN` 4 and `_MAX` 8, in `config.h` and section 8 of this file, used nowhere | The code runs up to 16 threads, the document says 8. Which is the number? The unused pair should go |
| 7 | Moves waiting before "queue full" | `WFS_TREE_QUEUE_MAX_WAITING` 8 (tests `waiting >= 8`); `WFS_QUEUE_MAX` 32 (live jobs); `queue.c` line 526 prints 32 as both the count and the limit | Is the limit 8 or 32? The sentence says "{n} moves are waiting. The limit is {max}." |
| 8 | Group of a new object | `WFS_SCENE_OBJ_GID` 100; `WFS_GID_OPERATOR` 100 (already in `config.h`) | Same number, two names. Should a new object's group follow `WFS_GID_OPERATOR`? |
| 9 | Where the coprocessor is | `WFS_EYES_HOST_DEFAULT` and `WFS_ASK_HOST_DEFAULT` `"10.0.2.2"`; `WFS_EYES_COPROC_PORT_DEFAULT` and `WFS_ASK_PORT_DEFAULT` 47004 | Same values, two names each. `env.template` has one key for each (`host_addr`, `coproc_port`) |
| 10 | Default audit log | `WFS_TREE_AUDIT_DEFAULT` `"/var/log/worldfs.log"` (the tree writes it); `qnx/tools/wfs_audit_verify.c` `DEFAULT_LOG` and `env.template` `audit_file` `"/var/worldfs/audit.log"` (the verifier reads it). Not a request, but the same file | With no flag, `wfs audit verify` reads a file the tree never wrote. One path |
| 11 | Longest path | `WFS_LINKS_PATH_MAX` 512; `WFS_CTL_PATH_MAX` 256; `WFS_ASK_PATH_MAX` 256; `WFS_COMMIT_PATH_MAX` 192; `WFS_TREE_AUDIT_PATH_MAX` 128 (not a request); `WFS_HISTORY_PATH_MAX` 72 | A path can pass one part and be cut by another. Is that fine, or one `WFS_PATH_MAX`? |
| 12 | Users at once | `WFS_QUOTA_USERS_MAX` 16; `WFS_CTL_CALLERS_MAX` 16 (the quota header says "the same reason"); `WFS_WHATIF_USERS` 4 | One bench user count, or three limits? |
| 13 | Ports | 47001 plant commands, 47002 plant state, 47003 camera, 47004 coprocessor, 47005 door and switch, 47006 imagination | Checked: all distinct, none repeated. `WFS_PLANT_ACTUATE_PORT` (47005) existed only as a comment in `host/plant/actuate_cmd.py`; the patch makes it a define. No decision, only the port map in `config.h` section 13 |
| 14 | Names that break `WFS_<AREA>_<NAME>` | `ACTUATE_MAX` 32 and `ACTUATE_DEPTH_MAX` 8 in `qnx/referee/actuate.h` | The patch adds `WFS_ACTUATE_MAX` and `WFS_ACTUATE_DEPTH_MAX`. `actuate.h` is lane L27's today, so it keeps the old names until a later pass defines them from the new ones |

---

# 10. Automated targets that must hold before any change

Before changing any value above, run the listed test and record the result. After changing it, run again. If any target gets worse, the change is not accepted without the user's yes.

| If you change a value in | Run | Must not get worse |
| --- | --- | --- |
| Control loop | Timing test (60 s minimum); a fixed-sequence move | Worst lateness; overruns; tracking error |
| Safety | Contract tests `c_estop_latch`, resilience tests for `ctrl` and `safety` | Stop latency; no unsafe motion |
| Driver limits | `c_driver_limits`; the move set | Zero rejected commands on valid moves |
| Geometry | Scene set | Detection, false objects, position error |
| Tracking | Scene set; move set identity metric | Identity preserved |
| Referee | Move set | 100% correct refusals; success rate |
| Planner | Move set; unit tests for IK, RRT, trajectory | Success rate; median duration; limits never exceeded |
| Tree and queue | Filesystem conformance; `c_reply_once` | All pass |
| Coprocessor | Scene set naming metric (hosted and replay) | Naming accuracy; calls per minute |

---

# 11. Tuning playbook: symptom to knob

| Symptom | First look at | Then |
| --- | --- | --- |
| Arm oscillates at rest | `WFS_CTRL_KP` down 30%, or `KD` up | Check the loop is really 1 kHz |
| Arm lags the trajectory | `KP` up; `WFS_TRAJ_SPEED_FRAC` down | Tracking error threshold |
| Object slips in transit | `WFS_TRAJ_ACC_FRAC` down; `WFS_ARM_GRIP_FORCE_N` up | Grasp depth |
| Grasp closes on air | Position error from the scene set; `WFS_APPROACH_M` | Camera calibration |
| Arm clips a neighbour | `WFS_TRANSIT_CLEAR_M`, `WFS_COLLISION_MARGIN_M` up | Shape fitting error |
| Two parts show as one | Space the scene; `WFS_VOXEL_M` down | `WFS_CLEARANCE_M` up so placements keep a gap |
| One part shows as two | `WFS_VOXEL_M` up; `WFS_CLUSTER_MIN_PTS` up | Depth noise |
| Names jump between neighbours | `WFS_TRACK_GATE_M` down; size and colour weights up | Scene spacing |
| Object vanishes when the arm passes | `WFS_ARMMASK_PAD_M` down; `WFS_TRACK_OCCL_MAX_S` | Occlusion test |
| Ghost objects appear | `WFS_CLUSTER_MIN_PTS` up; `WFS_TRACK_CONFIRM_HITS` up | Arm mask |
| "No space" when there is space | `WFS_CLEARANCE_M` down; `WFS_PLACE_ORIENTS` up | Occupancy grid correctness |
| Placed objects tip | `WFS_STAB_MIN_M`, `WFS_STAB_HEIGHT_K` up | Release height |
| "Stale" too often | Frame rate; host load; then `WFS_STALE_LIMIT_NS` | Never above 10 s |
| Verification fails on good placements | `WFS_VERIFY_TOL_M` up to 0.03; `WFS_CTRL_SETTLE_MS` up | Release disturbance |
| "No route" in open space | `WFS_RRT_BUDGET_MS` up; `WFS_COLLISION_MARGIN_M` down | Collision model |
| Moves are slow | `WFS_TRAJ_SPEED_FRAC` up; `WFS_APPROACH_M`, `WFS_RETREAT_M` down | Verify frames |
| Loop late | Not a knob. Host virtualisation, core pinning, what else is running | `performance.md` |

**Rule:** change one knob at a time, and measure.

---

# 12. Change log

Every change to a value. Append only.

| Date | Name | From | To | Why | Measured before | Measured after | By | Reviewed |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 2026-12-08 | all | — | initial | First draft; starting guesses | — | — | Opus | — |
| 2026-12-09 | 44 names in sections 1, 3, 4, 6, 7, 9 and 9b | defined in 13 module headers | defined in `qnx/common/config.h` | CONFIG-REQUEST batch (lane L1, 9cdcd95): same names and values; the IK value on main won | — | — | Sonnet (lane L1) | merged as d4726df |
| 2026-12-09 | `WFS_SEG_GRIP_SQUEEZE_M`, `WFS_RULE_TEXT_LEN`, `WFS_FRAGILE_MASS_MAX_KG`, `WFS_ARM_PARK_Q` | 0.002; 96 in `rules.h`; —; — | 0.010; 256 in `config.h`; 0.5; the park pose | The squeeze is L2's value so a force-limited gripper saturates while it holds; the rule text length is D-110; the fragile cap is D-119; the park pose keeps the arm out of the camera's view (L12) | not measured | not measured | lane L1 (6672ddb; lands on main with post8) | Opus (pending) |
| 2026-12-09 | `WFS_ARM_PARK_Q` | -0.563, -1.224, -0.851, -2.753, -0.788, 1.650, -0.067 rad (old park pose) | PARK_A: -1.636, -0.804, 0.063, -2.823, 0.050, 2.021, -0.067 rad | The old pose had link1 and link5 1.6 mm apart, inside the collision margin; PARK_A has its closest pair 22.55 mm apart on the host (lane L1, merged 9e7f88d) | not measured (old pose 1.57 mm) | 22.55 mm (host) | lane L1 (9e7f88d) | Opus |
| 2026-12-09 | `WFS_MASS_DENSITY_MIN_KG_M3`, `WFS_MASS_DENSITY_MAX_KG_M3`, `WFS_MASS_FILL_MIN`, `WFS_MASS_FILL_MAX`, `WFS_MASS_HEADER_MAX_FIELDS` | — (new) | 1.0; 30000.0; 0.01; 1.0; 16 | Class-table bounds (SEC-69): a row outside the density and fill ranges, or a header wider than 16 columns, is refused | not measured | not measured | lane L1 (9e7f88d) | Opus |
| 2026-12-10 | 171 names (section 9d) | defined in module headers | proposed for `config.h` in `PROTECTED-config.patch` | Batches the CONFIG-REQUEST defines, same tokens, so both copies can exist. Nothing changes in behaviour | not measured | not measured | Sonnet (lane L42) | Opus (pending) |

Template:

```
| YYYY-MM-DD | WFS_<NAME> | <old> | <new> | <symptom or request> | <metric = value> | <metric = value> | <model> | <model/user> |
```

---

# 13. Numbers users never see, and numbers they do

| Users see (in files or messages) | Source |
| --- | --- |
| Mass in grams | Estimate; margin is not shown except in `why` |
| "last seen" seconds | Scene age |
| Loop statistics | Measured |
| Limits quoted in `why` | From this file |

| Users never see | Why it still matters |
| --- | --- |
| Gate, voxel, RANSAC settings | They decide whether names are stable |
| Gains | They decide whether the first move looks smooth |
| Budgets and timeouts | They decide whether a failure is fast and clear or slow and confusing |

---

# 13b. Starting `config.h`

The header as it should first be written. Values match the tables above. Arrays marked "from model" are filled by `tests/gen_kin.py`.

```c
/* qnx/common/config.h — every tunable number in WorldFS.
 * PROTECTED. Change on request only. Keep docs/config-thresholds.md in sync.
 * Units are SI unless the name carries a suffix.
 */
#ifndef WFS_CONFIG_H
#define WFS_CONFIG_H

/* ---- 1. Control loop ------------------------------------------------- */
#define WFS_CTRL_PERIOD_US          1000
#define WFS_CTRL_OVERRUN_US         1000
#define WFS_CTRL_TRACK_ERR_RAD      0.035
#define WFS_CTRL_SETTLE_MS          150
#define WFS_CTRL_HEARTBEAT_TICKS    1
#define WFS_CTRL_TIMING_RING        65536
static const double WFS_CTRL_KP[7] = { 600, 600, 600, 600, 250, 150, 50 };
static const double WFS_CTRL_KD[7] = {  50,  50,  50,  50,  30,  25, 15 };

/* ---- 2. Safety monitor ----------------------------------------------- */
#define WFS_SAFE_HEARTBEAT_TIMEOUT_MS 100   /* QEMU on the laptop; hardware design value 2 */
#define WFS_SAFE_MISSED_HEARTBEATS  ((WFS_SAFE_HEARTBEAT_TIMEOUT_MS * 1000) / (WFS_CTRL_HEARTBEAT_TICKS * WFS_CTRL_PERIOD_US))
#define WFS_SAFE_JOINT_MARGIN_RAD   0.05
#define WFS_SAFE_VEL_LIMIT_FRAC     0.8
#define WFS_SAFE_SLOW_DIST_M        0.30
#define WFS_SAFE_SLOW_FRAC          0.25
#define WFS_SAFE_PAUSE_DIST_M       0.10
#define WFS_SAFE_INTRUDER_MIN_PTS   1500
#define WFS_SAFE_DRV_SILENCE_MS     100     /* QEMU on the laptop; hardware design value 20 */
static const double WFS_SAFE_WORKSPACE_MIN[3] = { -0.2, -0.7, 0.0 };
static const double WFS_SAFE_WORKSPACE_MAX[3] = {  0.9,  0.7, 0.9 };

/* ---- 3. Arm driver limits (arrays generated from the arm model) ------ */
#define WFS_ARM_NJOINTS             7
#define WFS_ARM_GRIP_MAX_M          0.08
#define WFS_ARM_GRIP_MIN_M          0.005
#define WFS_ARM_GRIP_FORCE_N        20.0
#define WFS_ARM_GRIP_FORCE_FRAGILE_N 8.0
#define WFS_ARM_PAYLOAD_KG          3.0
#define WFS_ARM_LINK_TIMEOUT_MS     10      /* the serial servos */
#define WFS_ARM_SIM_LINK_TIMEOUT_MS 500     /* the plant over UDP, QEMU on the laptop */
#include "arm_limits.gen.h"   /* Q_MIN, Q_MAX, QD_MAX, QDD_MAX, TAU_MAX */

/* ---- 4. Perception: geometry ----------------------------------------- */
#define WFS_CAM_W                   640
#define WFS_CAM_H                   480
#define WFS_CAM_FPS                 15
#define WFS_DEPTH_MIN_M             0.3
#define WFS_DEPTH_MAX_M             2.0
#define WFS_PLANE_ITERS             200
#define WFS_PLANE_TOL_M             0.004
#define WFS_PLANE_MAX               4
#define WFS_PLANE_NORMAL_DEG        10.0
#define WFS_PLANE_MIN_PTS           3000
#define WFS_VOXEL_M                 0.005
#define WFS_CLUSTER_MIN_PTS         80
#define WFS_CLUSTER_MAX_PTS         60000
#define WFS_FIT_BOX_BIAS            1.15
#define WFS_OBJ_MIN_M               0.02
#define WFS_OBJ_MAX_M               0.25
#define WFS_ARMMASK_PAD_M           0.02

/* ---- 5. Tracking and relations --------------------------------------- */
#define WFS_TRACK_GATE_M            0.08
#define WFS_TRACK_W_DIST            1.0
#define WFS_TRACK_W_SIZE            0.5
#define WFS_TRACK_W_COLOR           0.3
#define WFS_TRACK_CONFIRM_HITS      5
#define WFS_TRACK_LOST_S            5.0
#define WFS_TRACK_OCCL_MAX_S        120.0
#define WFS_TRACK_Q_POS             1e-6
#define WFS_TRACK_R_POS             4e-6
#define WFS_MOVE_THRESH_M           0.01
#define WFS_STILL_S                 0.5
#define WFS_ON_TOL_M                0.008
#define WFS_ON_OVERLAP_FRAC         0.5
#define WFS_NAME_RETRY_S            10

/* ---- 6. Referee ------------------------------------------------------ */
#define WFS_STALE_LIMIT_NS          2000000000ULL
#define WFS_POSVAR_MAX_M2           1e-4
#define WFS_LABEL_CONF_MIN          0.5
#define WFS_MASS_MARGIN_MEASURED    1.2
#define WFS_MASS_MARGIN_ESTIMATED   1.5
#define WFS_CLEARANCE_M             0.010
#define WFS_GRID_M                  0.005
#define WFS_PLACE_ORIENTS           4
#define WFS_STAB_MIN_M              0.005
#define WFS_STAB_HEIGHT_K           0.15
#define WFS_STACK_AREA_FRAC         1.0
#define WFS_CONTAINER_RIM_M         0.005
#define WFS_LOADED_SPEED_FRAC       0.5
#define WFS_LOADED_TILT_MAX_RAD     0.087
#define WFS_FRAGILE_SPEED_FRAC      0.25
#define WFS_REFEREE_BUDGET_MS       50
#define WFS_VERIFY_TOL_M            0.02
#define WFS_VERIFY_FRAMES           1
#define WFS_VERIFY_TIMEOUT_MS       1500

/* ---- 7. Planner ------------------------------------------------------ */
#define WFS_IK_LAMBDA               0.05
#define WFS_IK_MAX_ITERS            200
#define WFS_IK_POS_TOL_M            0.0005
#define WFS_IK_ROT_TOL_RAD          0.0087
#define WFS_IK_NULL_GAIN            0.1
#define WFS_APPROACH_M              0.08
#define WFS_TRANSIT_CLEAR_M         0.06
#define WFS_RETREAT_M               0.08
#define WFS_COLLISION_MARGIN_M      0.015
#define WFS_PATH_CHECK_RAD          0.035
#define WFS_RRT_BUDGET_MS           300
#define WFS_RRT_STEP_RAD            0.15
#define WFS_RRT_SMOOTH_ITERS        50
#define WFS_TRAJ_SPEED_FRAC         0.6
#define WFS_TRAJ_ACC_FRAC           0.5
#define WFS_PLAN_BUDGET_MS          2000
#define WFS_GRASP_CANDIDATES        8
#define WFS_GRASP_RETRIES           1
#define WFS_GRASP_DEPTH_FRAC        0.5

/* ---- 8. Tree and queue ----------------------------------------------- */
#define WFS_TREE_THREADS_MIN        4
#define WFS_TREE_THREADS_MAX        8
#define WFS_QUEUE_MAX               32
#define WFS_PARKED_MAX              128
#define WFS_REFEREE_TIMEOUT_MS      100
#define WFS_PLAN_TIMEOUT_MS         2500
#define WFS_HISTORY_LINES           100
#define WFS_NAMETABLE_SAVE_S        10
#define WFS_EVENT_RING              1024

/* ---- 9. Coprocessor and agent ---------------------------------------- */
#define WFS_COPROC_TIMEOUT_MS       5000
#define WFS_COPROC_MAX_PER_MIN      20
#define WFS_COPROC_BATCH            8
#define WFS_COPROC_CROP_PAD_PX      12
#define WFS_LABEL_MAX               32
#define WFS_ASK_MAX_CMDS            20
#define WFS_ASK_TIMEOUT_MS          20000

#endif /* WFS_CONFIG_H */
```

---

# 13c. Derived quantities

Not tunable themselves; they follow from the constants. Listed so nobody hard-codes them.

| Quantity | Formula | With current values |
| --- | --- | --- |
| Loop rate | 1e6 / `WFS_CTRL_PERIOD_US` | 1,000 Hz |
| Travel per tick at 0.5 m/s | speed × period | 0.5 mm |
| Frame interval | 1 / `WFS_CAM_FPS` | 66.7 ms |
| Frames in the staleness limit | limit × fps | 30 |
| Frames to confirm a new object | `WFS_TRACK_CONFIRM_HITS` | 5 frames = 0.33 s |
| Smallest separable gap | about `WFS_VOXEL_M` × √3 | about 9 mm |
| Bench occupancy grid | (1.2 / 0.005) × (0.8 / 0.005) | 240 × 160 cells |
| Heartbeat timeout | missed × ticks × period | 2 ms |
| Treated mass of an estimated 2.0 kg object | × `WFS_MASS_MARGIN_ESTIMATED` | 3.0 kg |
| Support margin for a 6 cm tall vial | max(0.005, 0.15 × 0.06) | 9 mm |
| Support margin for a 12 cm tall bottle | max(0.005, 0.15 × 0.12) | 18 mm |
| Worst-case trajectory buffer | 7 joints × 3 values × 8 bytes × samples | 168 bytes per ms; 1.7 MB for 10 s |

---

# 13d. Worked scenarios

## Scenario 1: the vial near the shelf edge

The vial is 2.5 cm across and 6 cm tall. Its footprint radius is 12.5 mm. The stability margin is 9 mm (table above), so its centre must be at least 12.5 + 9 = 21.5 mm from any edge, plus the 10 mm clearance from neighbours. On a 25 cm deep shelf that leaves a 20.7 cm band. If the upper shelf's free space is only within 2 cm of the front edge, the referee refuses with "No space left on device", and the `why` file cites the support margin. Raising `WFS_STAB_HEIGHT_K` to 0.4 would push the margin to 24 mm and refuse far more placements; lowering it to 0.05 would give the 5 mm minimum and allow the vial 17.5 mm from the edge.

## Scenario 2: vision hiccups for 1.5 seconds

At 15 frames per second that is about 22 missed frames. Scene age reaches 1.5 s, under the 2 s limit, so writes are still accepted. Objects behind the arm stay "occluded". Nothing is refused. If the limit were 1 s, a script running during the hiccup would have received "Stale file handle" for no real reason.

## Scenario 3: two gears 3 cm apart, one is nudged 5 cm toward the other

Centres start 9 cm apart (6 cm gears, 3 cm gap). After the nudge they are 4 cm apart, which is less than a gear's width, so they overlap in the image and their clusters merge: one blob. The tracker now has two tracks and one cluster. The nearer track matches; the other goes "occluded". When someone separates them, both tracks are within the 8 cm gate of both clusters, and the size and colour costs are identical, so identities are assigned by distance alone and may swap. This is the known limit behind "do not put identical parts close together in the walkthrough".

---

# 14. Instructions for AI agents

- Do not change any value without a request naming it.
- Haiku does not change values at all.
- A change to sections 1, 2 or 3 needs an Opus review and the user's yes.
- When you add a new tunable, add it to `config.h` **and** to the right table here in the same change, with a safe range and both failure directions.
- Never put a threshold literal in a `.c` file. The review will send it back.
- When asked to "make it work", do not reach for a threshold first. Find the cause.
- Record every change in section 12 with before-and-after measurements.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `technical-doc.md` | The algorithms these numbers drive |
| `performance.md` | Budgets and measurement method |
| `testing.md` | The tests named in section 10 |
| `constraints.md` | Why `config.h` is protected |
| `filesystem-spec.md` | The behaviour these numbers produce |
| `decisions.md` | Choices about what to tune and why |
