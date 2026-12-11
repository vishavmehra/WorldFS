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
| Site policy is not here | It belongs in the rules file (`data/rules.demo`) |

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

If the platform cannot hold 1 kHz (U-05), run at 500 Hz, say so, and change `WFS_CTRL_PERIOD_US` here with a decision record. Do not fake the rate.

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
| Looser than the model | The simulated arm may do what a real one cannot; the demo misleads |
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

Two objects are separate clusters only if there is a gap of more than about one voxel diagonal between them: with 5 mm voxels and 26-neighbour connectivity, roughly 9 mm. That is why the demo scene keeps parts at least 2 cm apart, and why "touching objects merge" is a stated limit.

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

A nudge by a person moves an object a few centimetres between frames at most. Eight centimetres covers that. The demo parts are at least 6 cm across and 2 cm apart, so centres are at least 8 cm apart: the gate just avoids reaching a neighbour's centre. If parts were placed closer, the gate would need to shrink or the size and colour weights would need to rise. This coupling between scene layout and gate is why the scene file states a minimum spacing.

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

**Low-confidence labels (D-110, security finding SEC-01).** Until now a `class=` rule skipped an object whose label confidence was below `WFS_LABEL_CONF_MIN`, so a solvent with a low-confidence label escaped "deny move class=solvent". D-110 reverses that: an uncertain or NaN label fails closed for deny, limit and slow rules. The change is in lane L5 (BUG-006); `qnx/referee/rules.c` on main still skips the rule (line 404 at d4726df). Expect some legitimate moves to be refused until the label is confirmed; that is the intended trade. If refusals make the demo unusable, raise the label's confidence, not the rule's tolerance.

## 6.1 Reasoning: the two-second staleness limit

At 15 frames per second, two seconds is 30 missed frames: clearly a fault, not a hiccup. A person can move an object a long way in two seconds, so acting on older data is unsafe. Shorter than about half a second would refuse writes whenever the laptop stutters. Two seconds is also long enough to see `.seen` climbing in the demo before the refusal.

## 6.2 Reasoning: the estimated-mass margin

The class table's fill factors are tuned to within about 20% on known demo objects. Unknown objects, or a wrong label, can be off by much more. A 1.5 margin means an object estimated at 2.0 kg is treated as 3.0 kg: at the rated payload. Worked example:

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
| `WFS_TRAJ_SPEED_FRAC` | 0.2 (bottom of the range) in QEMU on the laptop, where the 1 kHz loop ran at about 0.67 of real time. Hardware design value 0.6 | 0.2 to 1.0 | Normal fraction of joint speed limits | Less margin; slips | Slow demo |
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
| `WFS_ARM_PARK_Q` | PARK_A: -1.636, -0.804, 0.063, -2.823, 0.050, 2.021, -0.067 rad | 22.55 mm (host): closest link pair (link2, link5), against a 20 mm margin plus 5 mm slack. The old pose was 1.6 mm, inside the margin (PARK 1.57 mm) | The arm's rest pose between moves: IK for the tool at (0, -0.30, 0.30) in the bench frame, pointing down. 0 of 15 demo objects are hidden from the camera there, against 12 of 15 at HOME_Q (L12). Inside every joint limit by 0.1 rad or more (`test_arm_park_pose.c`, `tests/py/test_park_clearance.py`). Replaces the earlier pose (D-127 notes the change) | — | — |

## 7.1 Reasoning: speed fraction and the first move

The first `mv` in the demo should take about eight seconds: long enough to watch, short enough not to bore. With waypoints roughly 0.9 m of total travel and 0.6 of the speed limits, the estimate is 6 to 10 s including settle and verification. If rehearsal shows slips, lower `WFS_TRAJ_SPEED_FRAC` first (to 0.4), before touching grasp force.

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

---

# 10. Automated targets that must hold before any change

Before changing any value above, run the listed test and record the result. After changing it, run again. If any target gets worse, the change is not accepted without the user's yes.

| If you change a value in | Run | Must not get worse |
| --- | --- | --- |
| Control loop | Timing test (60 s minimum); a scripted move | Worst lateness; overruns; tracking error |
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

Centres start 9 cm apart (6 cm gears, 3 cm gap). After the nudge they are 4 cm apart, which is less than a gear's width, so they overlap in the image and their clusters merge: one blob. The tracker now has two tracks and one cluster. The nearer track matches; the other goes "occluded". When someone separates them, both tracks are within the 8 cm gate of both clusters, and the size and colour costs are identical, so identities are assigned by distance alone and may swap. This is the known limit behind "do not put identical parts close together in the demo".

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
