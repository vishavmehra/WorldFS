# data/camera

Calibration for the real-camera segment (the desk). Written by `host/camera/calibrate.py`,
read by `host/camera/realcam.py`.

| File | What it is |
| --- | --- |
| `desk_cal.json` | The calibration of the real camera against the desk plane. Created by `calibrate.py`; not present until someone calibrates |

Format (version `"v": 1`): image `width` and `height`; `K` (`fx`, `fy`, `cx`, `cy`, pixels);
`pose` (`p` metres and `q` as w,x,y,z, camera to bench, OpenCV camera axes); `desk_z_m`; `H`
(desk x, y, 1 in metres to pixel u, v, 1); `rms_px`; `n_points`; `intrinsics` (how K was chosen).

Accuracy notes: the field-of-view guess (`--hfov-deg`, default 70) moves the estimated camera
height (about 0.47 m at 80 deg and 0.65 m at 60 deg for the same photo) but barely moves the
desk-plane mapping. Points spread over the whole working area pin the pose down better than the
corners of one A4 sheet.

## Synthetic tests

The camera tests (`tests/py/test_camera_*.py`) use no real camera and no real photo. Images are
made on the fly with Pillow (random noise and flat colour); the calibration test projects known
desk points through a known camera and adds 0.5 px of noise. Nothing here records a room.

## eval/ (vision model check on rendered frames)

`data/camera/eval/` holds 20 frames rendered from the final scenes of the plant with known truth.
The hosted DETECT model's replies to them are recorded in `host/coproc/recordings/detect.json`.
No webcam and no real room: every frame is synthetic (`truth.json` says so). Made by
`host/camera/eval_frames.py`, run by `host/camera/eval_detect.py`, maths in `host/camera/evalkit.py`.

| File | What it is |
| --- | --- |
| `frame_NN_*.jpg` | 2 warehouse-scene frames (overhead, front; the realistic look with visual meshes), 6 frames of the 50-scene set (plain shapes, overhead) and 12 desk frames (the warehouse bench with the same look, 3 to 6 loose objects). The 12 desk frames share one fixed camera |
| `truth.json` | Per frame: K, pose, every object's class and its 3D box projected to pixels (from the drawn meshes where a scene has them), sha256 of the JPEG |
| `desk_cal.json` | Calibration of that fixed desk camera in the `calibrate.py` format, so `realcam.py` folder mode reads the 12 desk frames |
| `results.json` | Scores, overall, per camera group and per class (hits, misses, wrong labels, centre and desk-plane error), labelled "measured on host against rendered frames" |
| `../../host/coproc/recordings/detect.json` | The model's replies in L17's replay-cache format, keyed by sha256 of the exact JPEG bytes. Replays offline: `server.py --mode replay --detect-dir host/coproc/recordings` |

Re-score offline (no network, no key): `python host/camera/eval_detect.py`. Re-record live needs
`--live --key-file <path>`; the key is read by path and never printed. A run is capped at 25 calls,
paced by `--spacing-s` (default 6), and `results.json` records the HTTP status of each call, never a
body. The recording and `results.json` are replaced only when every frame was answered; a partial
run writes `*_partial.json` to `--partial-out` (default: the temp dir) and exits 3. `--recording`
names another recording file to read or write.
