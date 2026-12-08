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
