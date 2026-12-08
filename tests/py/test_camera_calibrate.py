"""calibrate.py on a synthetic camera: known K and pose in, the same pose out. No real camera."""
import io
import json
import math
import sys
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "host" / "camera"))
import calibrate as cal  # noqa: E402
import realcam  # noqa: E402

W, H, HFOV = 640, 480, 70.0
KTRUE = cal.intrinsics_from_hfov(W, H, HFOV)
A4 = np.array(cal._a4_corners(0.40, -0.105))
# four corners plus the four edge midpoints and the centre: a realistic careful calibration
A4_MORE = np.vstack([A4, [[0.5485, -0.105], [0.697, 0.0], [0.5485, 0.105], [0.40, 0.0],
                          [0.5485, 0.0]]])


def look_at(eye, target, up=(0.0, 0.0, 1.0)):
    """Camera-to-bench rotation with OpenCV axes (x right, y down, z forward)."""
    z = np.asarray(target, float) - eye
    z /= np.linalg.norm(z)
    x = np.cross(z, up)
    x /= np.linalg.norm(x)
    y = np.cross(z, x)
    return np.column_stack([x, y, z])


def true_pose():
    eye = np.array([0.30, 0.05, 0.55])
    return look_at(eye, [0.5485, 0.0, 0.0]), eye


def synth_pixels(desk, r, p, sigma, rng):
    px = cal.project(KTRUE, r, p, desk, 0.0)
    return px + rng.normal(0.0, sigma, px.shape)


def rot_angle_deg(ra, rb):
    c = (np.trace(ra.T @ rb) - 1) / 2
    return math.degrees(math.acos(max(-1.0, min(1.0, c))))


def test_projection_roundtrip_without_noise():
    r, p = true_pose()
    px = cal.project(KTRUE, r, p, A4, 0.0)
    out = cal.calibrate(px, A4, W, H, HFOV)
    assert out["rms_px"] < 1e-6
    assert np.allclose(out["pose"]["p"], p, atol=1e-6)
    r_est = cal._rot_from_quat(out["pose"]["q"])
    assert rot_angle_deg(r_est, r) < 1e-4


def grid(x0, y0, w, h, n):
    return np.array([[x0 + w * i / (n - 1), y0 + h * j / (n - 1)] for i in range(n)
                     for j in range(n)])


def desk_error_mm(out, r, p, patch):
    """Worst desk-plane position error of desk_from_pixel over a patch of known points."""
    px = cal.project(KTRUE, r, p, patch, 0.0)
    return 1000 * max(math.hypot(*(np.array(cal.desk_from_pixel(out, u, v)) - xy))
                      for (u, v), xy in zip(px, patch))


# Points spread over the working area (0.5 x 0.35 m): the pose is then well determined.
@pytest.mark.parametrize("desk", [grid(0.30, -0.175, 0.5, 0.35, 2),
                                  grid(0.30, -0.175, 0.5, 0.35, 3)], ids=["4 corners", "3x3 grid"])
def test_pose_within_1cm_and_1deg_with_half_pixel_noise(desk):
    r, p = true_pose()
    worst_p = worst_a = 0.0
    for seed in range(40):
        px = synth_pixels(desk, r, p, 0.5, np.random.default_rng(seed))
        out = cal.calibrate(px, desk, W, H, HFOV)
        worst_p = max(worst_p, float(np.linalg.norm(np.array(out["pose"]["p"]) - p)))
        worst_a = max(worst_a, rot_angle_deg(cal._rot_from_quat(out["pose"]["q"]), r))
        assert out["rms_px"] < 3.0
    assert worst_p < 0.01, f"worst position error {worst_p * 1000:.1f} mm"
    assert worst_a < 1.0, f"worst rotation error {worst_a:.2f} deg"


def test_a4_only_gives_accurate_desk_positions_even_if_the_camera_pose_is_loose():
    """An A4 sheet is small next to the camera distance, so height and tilt are weakly
    determined (measured: worst of 40 seeds 15 mm and 1.5 deg). What the system uses is the
    plane mapping, which stays tight where the sheet is."""
    r, p = true_pose()
    patch = grid(0.42, -0.08, 0.25, 0.16, 4)           # inside the sheet
    for desk in (A4, A4_MORE):
        for seed in range(40):
            px = synth_pixels(desk, r, p, 0.5, np.random.default_rng(seed))
            out = cal.calibrate(px, desk, W, H, HFOV)
            assert desk_error_mm(out, r, p, patch) < 3.0


def test_rotation_is_orthonormal_and_quaternion_unit():
    r, p = true_pose()
    out = cal.calibrate(synth_pixels(A4_MORE, r, p, 0.5, np.random.default_rng(3)),
                        A4_MORE, W, H, HFOV)
    rr = cal._rot_from_quat(out["pose"]["q"])
    assert np.allclose(rr.T @ rr, np.eye(3), atol=1e-9)
    assert math.isclose(np.linalg.det(rr), 1.0, abs_tol=1e-9)
    assert math.isclose(sum(x * x for x in out["pose"]["q"]), 1.0, abs_tol=1e-9)
    assert out["pose"]["q"][0] >= 0


def test_desk_plane_height_is_handled():
    r, p = true_pose()
    z = 0.02                       # the desk surface sits 2 cm above the bench origin plane
    px = cal.project(KTRUE, r, p, A4, z)
    out = cal.calibrate(px, A4, W, H, HFOV, desk_z=z)
    assert np.allclose(out["pose"]["p"], p, atol=1e-6)


def test_rms_refusal_on_a_misread_pixel():
    r, p = true_pose()
    px = synth_pixels(A4_MORE, r, p, 0.5, np.random.default_rng(1))
    px[2] += (40.0, -35.0)         # one corner clicked far from where it is
    with pytest.raises(cal.CalibrationError, match="refusing to write"):
        cal.calibrate(px, A4_MORE, W, H, HFOV)


def test_rms_refusal_on_a_wrong_field_of_view():
    r, p = true_pose()
    px = cal.project(KTRUE, r, p, A4_MORE, 0.0)
    with pytest.raises(cal.CalibrationError, match="refusing to write"):
        cal.calibrate(px, A4_MORE, W, H, 130.0)


def test_degenerate_points_are_refused():
    line = np.array([[0.0, 0.0], [0.1, 0.0], [0.2, 0.0], [0.3, 0.0]])
    with pytest.raises(cal.CalibrationError):
        cal.calibrate(line * 1000, line, W, H)
    with pytest.raises(cal.CalibrationError, match="at least 4"):
        cal.calibrate(A4[:3], A4[:3], W, H)


def tilted_views():
    """Three more views of a sheet at other tilts, each in the sheet's own frame."""
    sheet = np.array(cal._a4_corners(0.0, 0.0)) - [0.1485, 0.105]
    views = []
    for yaw, pitch in [(25, 20), (-30, 25), (5, -35)]:
        cy, sy, cp, sp = (math.cos(math.radians(yaw)), math.sin(math.radians(yaw)),
                          math.cos(math.radians(pitch)), math.sin(math.radians(pitch)))
        r_cb = (np.array([[cp, 0, sp], [0, 1, 0], [-sp, 0, cp]])
                @ np.array([[cy, -sy, 0], [sy, cy, 0], [0, 0, 1]]))
        t = np.array([0.02, -0.01, 0.6])
        xc = sheet @ r_cb[:, :2].T + t
        uvw = xc @ cal.k_matrix(KTRUE).T
        views.append((uvw[:, :2] / uvw[:, 2:3], sheet))
    return views


def test_zhang_recovers_the_focal_length():
    rng = np.random.default_rng(7)
    views = [(px + rng.normal(0, 0.5, px.shape), xy) for px, xy in tilted_views()]
    fx, fy, cx, cy = cal.intrinsics_zhang(views, W, H)
    assert fx == fy and (cx, cy) == (KTRUE[2], KTRUE[3])
    assert abs(fx - KTRUE[0]) / KTRUE[0] < 0.03, f"fx {fx:.1f} vs {KTRUE[0]:.1f}"


def test_zhang_needs_two_views_and_refuses_flat_ones():
    with pytest.raises(cal.CalibrationError, match="at least 2"):
        cal.intrinsics_zhang([tilted_views()[0]], W, H)
    sheet = np.array(cal._a4_corners(0.0, 0.0))
    flat = [(sheet * 1000 + (320 + 80 * i, 240), sheet) for i in range(2)]   # facing the camera
    with pytest.raises(cal.CalibrationError, match="Zhang failed"):
        cal.intrinsics_zhang(flat, W, H)


def test_calibrate_with_zhang_views_gives_a_pose_near_the_truth():
    r, p = true_pose()
    rng = np.random.default_rng(11)
    px = synth_pixels(A4_MORE, r, p, 0.5, rng)
    extra = [(q + rng.normal(0, 0.5, q.shape), xy) for q, xy in tilted_views()]
    out = cal.calibrate(px, A4_MORE, W, H, extra_views=extra)
    assert out["intrinsics"].startswith("zhang, 4 views")
    assert np.linalg.norm(np.array(out["pose"]["p"]) - p) < 0.03


def test_desk_from_pixel_inverts_the_projection():
    r, p = true_pose()
    out = cal.calibrate(cal.project(KTRUE, r, p, A4_MORE, 0.0), A4_MORE, W, H, HFOV)
    u, v = cal.project(KTRUE, r, p, np.array([[0.62, 0.04]]), 0.0)[0]
    x, y = cal.desk_from_pixel(out, u, v)
    assert abs(x - 0.62) < 1e-5 and abs(y - 0.04) < 1e-5


def jpeg_bytes(w=W, h=H):
    buf = io.BytesIO()
    Image.new("RGB", (w, h), (90, 90, 90)).save(buf, "JPEG")
    return buf.getvalue()


def test_cli_writes_a_file_that_realcam_loads(tmp_path, capsys):
    r, p = true_pose()
    px = synth_pixels(A4_MORE, r, p, 0.3, np.random.default_rng(5))
    img = tmp_path / "desk.jpg"
    img.write_bytes(jpeg_bytes())
    out = tmp_path / "sub" / "desk_cal.json"
    argv = [str(img), "--a4", "0.40,-0.105", "--out", str(out), "--probe", "320,240"]
    argv += [a for u, v in px[:4] for a in ("--px", f"{u:.2f},{v:.2f}")]
    for (u, v), (x, y) in zip(px[4:], A4_MORE[4:]):
        argv += ["--px", f"{u:.2f},{v:.2f}", "--desk", f"{x},{y}"]
    assert cal.main(argv) == 0
    data = json.loads(out.read_text())
    assert data["v"] == 1 and data["width"] == W and data["height"] == H
    assert data["rms_px"] < 1.0
    loaded = realcam.load_cal(out)
    assert loaded.intrinsics[0] == pytest.approx(KTRUE[0], rel=1e-9)
    assert np.allclose(loaded.pose[0], p, atol=0.01)
    assert "desk x=" in capsys.readouterr().out


def test_cli_refuses_and_writes_nothing_when_rms_is_high(tmp_path, capsys):
    r, p = true_pose()
    px = synth_pixels(A4_MORE, r, p, 0.3, np.random.default_rng(5))
    px[0] += (60.0, 60.0)
    img = tmp_path / "desk.jpg"
    img.write_bytes(jpeg_bytes())
    out = tmp_path / "desk_cal.json"
    argv = [str(img), "--a4", "0.40,-0.105", "--out", str(out)]
    argv += [a for u, v in px[:4] for a in ("--px", f"{u:.2f},{v:.2f}")]
    for (u, v), (x, y) in zip(px[4:], A4_MORE[4:]):
        argv += ["--px", f"{u:.2f},{v:.2f}", "--desk", f"{x},{y}"]
    assert cal.main(argv) == 2
    assert not out.exists()
    assert "refusing to write" in capsys.readouterr().err


def test_cli_rejects_mismatched_point_counts(tmp_path, capsys):
    img = tmp_path / "desk.jpg"
    img.write_bytes(jpeg_bytes())
    argv = [str(img), "--a4", "0.4,0", "--out", str(tmp_path / "o.json")]
    argv += [a for _ in range(5) for a in ("--px", "100,100")]
    assert cal.main(argv) == 2
    assert "5 pixel points but 4 desk points" in capsys.readouterr().err
