"""evalkit.py: the desk-plane footprint against lane L14's C test vectors, and the scoring maths.
Pure maths, no network and no model: every detection here is made up in the test."""
import math
import sys
from pathlib import Path

import numpy as np
import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "host" / "camera"))
import evalkit as ek  # noqa: E402

# ---- the synthetic camera of tests/unit/plane_cam.h (L14) ----------------------------------------

K = (540.0, 538.0, 322.25, 238.75)            # fx != fy, off-centre, as in the C tests
TOL_M = 1e-3
Z_DESK = 0.0
S_MIN = math.sin(ek.MIN_RAY_ANGLE_RAD)


def _unit(v):
    v = np.asarray(v, float)
    return v / np.linalg.norm(v)


def quat_from_mat3(r):
    """w, x, y, z of a rotation matrix; the same branches as math3d_quat_from_mat3."""
    tr = r[0, 0] + r[1, 1] + r[2, 2]
    k, best = 3, tr
    for i in range(3):
        if r[i, i] > best:
            best, k = r[i, i], i
    o = np.zeros(4)
    if k == 3:
        s = 2.0 * math.sqrt(1.0 + tr)
        o[:] = [0.25 * s, (r[2, 1] - r[1, 2]) / s, (r[0, 2] - r[2, 0]) / s, (r[1, 0] - r[0, 1]) / s]
    else:
        i, j, l = k, (k + 1) % 3, (k + 2) % 3
        s = 2.0 * math.sqrt(1.0 + 2.0 * r[i, i] - tr)
        o[1 + i] = 0.25 * s
        o[1 + j] = (r[j, i] + r[i, j]) / s
        o[1 + l] = (r[l, i] + r[i, l]) / s
        o[0] = (r[l, j] - r[j, l]) / s
    o /= np.linalg.norm(o)
    return -o if o[0] < 0 else o


def make_cam(px, py, pz, fwd, roll=0.0):
    """Camera at (px, py, pz) looking along fwd, rolled about its axis. R columns are the
    camera's right, down and forward axes in the bench frame."""
    f = _unit(fwd)
    hint = np.array([1.0, 0, 0]) if abs(f[2]) > 0.999 else np.array([0, 0, 1.0])
    right = _unit(np.cross(f, hint))
    down = np.cross(f, right)
    r2 = math.cos(roll) * right + math.sin(roll) * down
    d2 = -math.sin(roll) * right + math.cos(roll) * down
    rot = np.column_stack([r2, d2, f])
    return {"R": rot, "pose": ([px, py, pz], list(quat_from_mat3(rot)))}


def project(c, p):
    """The pinhole on its own: camera coordinates are R^T (P - o). None when behind."""
    pc = c["R"].T @ (np.asarray(p, float) - np.array(c["pose"][0]))
    if not pc[2] > 1e-9:
        return None
    return K[0] * pc[0] / pc[2] + K[2], K[1] * pc[1] / pc[2] + K[3], pc[2]


def elev_sin(c, p):
    d = np.asarray(p, float) - np.array(c["pose"][0])
    return d[2] / np.linalg.norm(d)


def cams():
    return [("39 deg down", make_cam(-0.30, 0.00, 0.45, [1, 0, -0.8])),
            ("73 deg down", make_cam(0.20, 0.10, 0.60, [0.3, 0, -1])),
            ("top down", make_cam(0.35, -0.05, 0.70, [0, 0, -1])),
            ("rolled and yawed", make_cam(-0.20, 0.30, 0.40, [1, -0.7, -0.6], 0.26)),
            ("low", make_cam(-0.30, 0.00, 0.12, [1, 0, -0.12]))]


def ray(c, u, v):
    rc, o, d = ek.pixel_ray(K, c["pose"], u, v)
    assert rc == ek.PLANE_OK
    return o, d


# ---- plane_pixel_ray / plane_intersect_z: test_round_trip, grazing, classification, below -------

def test_round_trip_five_cameras():
    for ci, (name, c) in enumerate(cams()):
        recovered = 0
        for ix in range(41):
            for iy in range(21):
                p = np.array([-0.1 + 0.025 * ix, -0.5 + 0.05 * iy, Z_DESK])
                uvz = project(c, p)
                if uvz is None or not (0 <= uvz[0] <= 639 and 0 <= uvz[1] <= 479):
                    continue
                o, d = ray(c, uvz[0], uvz[1])
                assert math.isclose(np.linalg.norm(d), 1.0, abs_tol=1e-12)
                rc, hit, rng = ek.intersect_z(o, d, Z_DESK)
                s = abs(elev_sin(c, p))
                if rc == ek.PLANE_OK:
                    recovered += 1
                    assert np.linalg.norm(hit - p) < TOL_M, name
                    assert s >= S_MIN - 1e-9
                    assert hit[2] == Z_DESK
                    assert abs(rng - np.linalg.norm(p - np.array(c["pose"][0]))) < TOL_M
                else:
                    assert rc == ek.PLANE_E_PARALLEL
                    assert s <= S_MIN + 1e-9
        assert recovered > (100 if ci != 4 else 20), name      # not vacuous


def test_grazing():
    c = make_cam(0.0, 0.0, 0.10, [math.cos(0.0872664626), 0, -math.sin(0.0872664626)])
    for deg in (8.0, 6.0, 4.0, 3.2, 2.9):
        p = np.array([0.10 / math.tan(math.radians(deg)), 0.02, Z_DESK])
        u, v, _ = project(c, p)
        assert 0 <= u <= 639 and 0 <= v <= 479
        o, d = ray(c, u, v)
        rc, hit, _ = ek.intersect_z(o, d, Z_DESK)
        assert rc == ek.PLANE_OK and np.linalg.norm(hit - p) < TOL_M
    for deg in (2.8, 2.0, 1.0, 0.3):                           # under 2.865 degrees: refused
        p = np.array([0.10 / math.tan(math.radians(deg)), 0.02, Z_DESK])
        u, v, _ = project(c, p)
        o, d = ray(c, u, v)
        assert ek.intersect_z(o, d, Z_DESK)[0] == ek.PLANE_E_PARALLEL
    lim = ek.MIN_RAY_ANGLE_RAD
    o = np.array([0, 0, 0.1])
    assert ek.intersect_z(o, [1, 0, 0], Z_DESK)[0] == ek.PLANE_E_PARALLEL
    rc, hit, _ = ek.intersect_z(o, [math.cos(lim + 1e-6), 0, -math.sin(lim + 1e-6)], Z_DESK)
    assert rc == ek.PLANE_OK and abs(hit[0] - 0.1 / math.tan(lim + 1e-6)) < 1e-6
    assert ek.intersect_z(o, [math.cos(lim - 1e-6), 0, -math.sin(lim - 1e-6)],
                          Z_DESK)[0] == ek.PLANE_E_PARALLEL
    rc, hit, _ = ek.intersect_z([0, 0, 1], [0, 3, -4], Z_DESK)       # not unit length: same ray
    assert rc == ek.PLANE_OK and abs(hit[1] - 0.75) < 1e-12


def test_classification_down_the_middle_column():
    c = make_cam(0.0, 0.0, 0.30, [1, 0, -0.25])                      # the horizon is in view
    n_ok = n_par = n_behind = 0
    for v in range(480):
        o, d = ray(c, K[2], v)
        y = (v - K[3]) / K[1]
        dz = (c["R"][2, 1] * y + c["R"][2, 2]) / math.sqrt(y * y + 1.0)
        rc = ek.intersect_z(o, d, Z_DESK)[0]
        if abs(dz) < S_MIN - 1e-9:
            assert rc == ek.PLANE_E_PARALLEL
            n_par += 1
        elif abs(dz) > S_MIN + 1e-9:
            assert rc == (ek.PLANE_OK if dz < 0 else ek.PLANE_E_BEHIND)
            n_ok += dz < 0
            n_behind += dz > 0
    assert n_ok > 100 and n_par > 10 and n_behind > 10


def test_below_and_on_plane():
    down = make_cam(0.0, 0.0, -0.10, [1, 0, -1])
    behind = 0
    for v in range(20, 480, 40):
        for u in range(20, 640, 40):
            o, d = ray(down, u, v)
            rc = ek.intersect_z(o, d, Z_DESK)[0]
            assert rc in (ek.PLANE_E_BEHIND, ek.PLANE_E_PARALLEL)
            behind += rc == ek.PLANE_E_BEHIND
    assert behind > 100
    up, hits, z_ceil = make_cam(0.0, 0.0, -0.10, [1, 0, 0.6]), 0, 0.30
    for ix in range(12):
        for iy in range(9):
            p = np.array([0.4 + 0.05 * ix, -0.2 + 0.05 * iy, z_ceil])
            uvz = project(up, p)
            if uvz is None or not (0 <= uvz[0] <= 639 and 0 <= uvz[1] <= 479):
                continue
            o, d = ray(up, uvz[0], uvz[1])
            rc, hit, _ = ek.intersect_z(o, d, z_ceil)
            assert rc == ek.PLANE_OK and np.linalg.norm(hit - p) < TOL_M
            hits += 1
    assert hits > 20
    assert ek.intersect_z([0, 0, 0.5], [0.6, 0, -0.8], 0.5)[0] == ek.PLANE_E_BEHIND   # distance 0


def test_ray_arguments():
    c = make_cam(0, 0, 0.5, [1, 0, -1])
    pose = c["pose"]
    nan, inf = float("nan"), float("inf")
    assert ek.pixel_ray(K, pose, nan, 1)[0] == ek.PLANE_E_ARG
    assert ek.pixel_ray(K, pose, 1, inf)[0] == ek.PLANE_E_ARG
    for bad in ((0, K[1], K[2], K[3]), (K[0], -1, K[2], K[3]), (K[0], K[1], nan, K[3]),
                (inf, K[1], K[2], K[3])):
        assert ek.pixel_ray(bad, pose, 1, 1)[0] == ek.PLANE_E_ARG
    assert ek.pixel_ray(K, (pose[0], [0, 0, 0, 0]), 1, 1)[0] == ek.PLANE_E_ARG
    assert ek.pixel_ray(K, (pose[0], [pose[1][0], pose[1][1], nan, pose[1][3]]), 1, 1)[0] \
        == ek.PLANE_E_ARG
    assert ek.pixel_ray(K, ([0, inf, 0.5], pose[1]), 1, 1)[0] == ek.PLANE_E_ARG
    # a quaternion that is not unit is normalised: the same ray as the unit one
    r1 = ek.pixel_ray(K, pose, 100, 300)
    r2 = ek.pixel_ray(K, (pose[0], [3 * q for q in pose[1]]), 100, 300)
    assert r1[0] == r2[0] == ek.PLANE_OK and np.allclose(r1[2], r2[2], atol=1e-12)
    # a pixel so far out that (u - cx) / fx squared would overflow still gives a unit ray
    rc, _, d = ek.pixel_ray(K, pose, 1e200, 100)
    assert rc == ek.PLANE_OK and math.isclose(np.linalg.norm(d), 1.0, abs_tol=1e-12)
    assert ek.pixel_ray((1e-300, K[1], K[2], K[3]), pose, 1e300, 100)[0] == ek.PLANE_E_ARG
    ok_o, ok_d = [0, 0, 1], [0.6, 0, -0.8]
    assert ek.intersect_z(ok_o, [0, 0, 0], 0)[0] == ek.PLANE_E_ARG
    assert ek.intersect_z([0, nan, 1], [0, 0, -1], 0)[0] == ek.PLANE_E_ARG
    assert ek.intersect_z(ok_o, ok_d, nan)[0] == ek.PLANE_E_ARG
    rc, hit, _ = ek.intersect_z(ok_o, ok_d, 0)
    assert rc == ek.PLANE_OK and abs(hit[0] - 0.75) < 1e-12


# ---- plane_box_footprint: footprint, border flags, wide box, error codes -------------------------

def box_under(c, p):
    """A box whose bottom-centre pixel is that of desk point p, 60 px wide and 90 tall."""
    uvz = project(c, p)
    if uvz is None:
        return None, False
    u, v, _ = uvz
    return (u - 30, v - 90, u + 30, v), (u > 40 and u < 600 and v > 100 and v < 470)


def test_footprint_five_cameras():
    checked = 0
    for ci, (name, c) in enumerate(cams()):
        for ix in range(12):
            for iy in range(9):
                p = np.array([0.1 + 0.05 * ix, -0.2 + 0.05 * iy, Z_DESK])
                box, ok = box_under(c, p)
                rc, f = ek.box_footprint(K, c["pose"], box, Z_DESK) if box else (None, None)
                if not ok or rc != ek.PLANE_OK:
                    assert rc in (None, ek.PLANE_OK, ek.PLANE_E_PARALLEL)
                    continue
                checked += 1
                assert np.linalg.norm(f["pos"] - p) < TOL_M, name
                assert f["pos"][2] == Z_DESK and f["height_unknown"] == 1 and f["clipped"] == 0
                assert abs(f["range_m"] - np.linalg.norm(p - np.array(c["pose"][0]))) < TOL_M
                if ci != 3:                       # no roll: a row of pixels is a line across the view
                    assert abs(f["width_m"] - 60.0 * project(c, p)[2] / K[0]) < TOL_M
                else:
                    assert f["width_m"] > 0
    assert checked > 100


def test_footprint_border_flags():
    c = make_cam(-0.30, 0.0, 0.45, [1, 0, -0.8])
    L, T, R, B = ek.CLIP_LEFT, ek.CLIP_TOP, ek.CLIP_RIGHT, ek.CLIP_BOTTOM
    cases = [((0, 100, 200, 479), L | B), ((300, 100, 639, 400), R), ((300, 0, 400, 400), T),
             ((0, 0, 639, 479), L | T | R | B), ((1, 1, 638, 478), 0), ((100, 100, 200, 478.9), 0),
             ((-10, -10, 700, 500), L | T | R | B),            # a detector may run off the edge
             ((320, 200, 320, 300), 0)]                        # zero width is a point
    for box, flags in cases:
        rc, f = ek.box_footprint(K, c["pose"], box, Z_DESK)
        assert rc == ek.PLANE_OK and f["clipped"] == flags and f["height_unknown"] == 1, box
        u, v, _ = project(c, f["pos"])                         # the point under the bottom centre
        assert abs(u - 0.5 * (box[0] + box[2])) < 1e-6 and abs(v - box[3]) < 1e-6
        assert math.isfinite(f["width_m"]) and f["width_m"] >= 0
    assert ek.box_footprint(K, c["pose"], (320, 200, 320, 300), Z_DESK)[1]["width_m"] == 0.0


def test_wide_box_corner_fails():
    c = make_cam(0.0, 0.0, 0.30, [1, 0, -0.25])
    found = 0
    for v in range(480):
        o, d = ray(c, 319.5, v)
        o2, d2 = ray(c, 0, v)
        if ek.intersect_z(o, d, Z_DESK)[0] != ek.PLANE_OK or \
                ek.intersect_z(o2, d2, Z_DESK)[0] == ek.PLANE_OK:
            continue
        found += 1
        assert ek.box_footprint(K, c["pose"], (0, v - 50.0, 639, v), Z_DESK) \
            == (ek.PLANE_E_PARALLEL, None)
        assert ek.box_footprint(K, c["pose"], (310, v - 50.0, 330, v), Z_DESK)[0] == ek.PLANE_OK
    assert found > 0


def test_footprint_error_codes():
    nan, inf = float("nan"), float("inf")
    c = make_cam(0.0, 0.0, 0.30, [1, 0, -0.25])
    pose, good = c["pose"], (300, 300, 340, 400)
    assert ek.box_footprint(K, pose, good, Z_DESK)[0] == ek.PLANE_OK
    assert ek.box_footprint(K, pose, good, nan)[0] == ek.PLANE_E_ARG
    for bad in ((340, 300, 300, 400), (300, 400, 340, 300), (nan, 300, 340, 400),
                (300, inf, 340, 400), (300, 300, nan, 400), (300, 300, 340, -inf)):
        assert ek.box_footprint(K, pose, bad, Z_DESK)[0] == ek.PLANE_E_ARG, bad
    assert ek.box_footprint(K, ([0, 0, nan], pose[1]), good, Z_DESK)[0] == ek.PLANE_E_ARG
    assert ek.box_footprint(K, (pose[0], [nan] + list(pose[1][1:])), good,
                            Z_DESK)[0] == ek.PLANE_E_ARG
    assert ek.box_footprint((K[0], 0, K[2], K[3]), pose, good, Z_DESK)[0] == ek.PLANE_E_ARG
    assert ek.box_footprint(K, pose, (300, 0, 340, 10), Z_DESK)[0] == ek.PLANE_E_BEHIND   # sky
    up = make_cam(0, 0, -0.10, [1, 0, 0.6])
    assert ek.box_footprint(K, up["pose"], good, Z_DESK)[0] == ek.PLANE_E_BELOW
    on = make_cam(0, 0, Z_DESK, [1, 0, -1])
    assert ek.box_footprint(K, on["pose"], good, Z_DESK)[0] == ek.PLANE_E_BELOW
    under = make_cam(0, 0, -0.1, [1, 0, -1])
    assert ek.box_footprint(K, under["pose"], good, Z_DESK)[0] == ek.PLANE_E_BELOW
    high = make_cam(0, 0, 1.20, [1, 0, -1])
    rc, f = ek.box_footprint(K, high["pose"], good, 0.75)
    assert rc == ek.PLANE_OK and f["pos"][2] == 0.75
    assert ek.box_footprint(K, high["pose"], good, 1.30)[0] == ek.PLANE_E_BELOW


# ---- truth boxes and the pixel conventions -------------------------------------------------------

def test_edge_boxes_are_centre_boxes_shifted_by_half_a_pixel():
    # a box over pixels 100..199 inclusive is [99.5, 199.5] in centre coordinates, [100, 200] edges
    assert ek.edge_box_to_px([100, 50, 200, 150]) == (99.5, 49.5, 199.5, 149.5)
    assert ek.px_box_to_edge((99.5, 49.5, 199.5, 149.5)) == [100, 50, 200, 150]
    assert ek.edge_box_to_px([0, 0, 640, 480]) == (-0.5, -0.5, 639.5, 479.5)    # the whole image


def test_project_points_matches_the_independent_pinhole():
    for _, c in cams():
        rng = np.random.default_rng(3)
        pts = np.column_stack([rng.uniform(0.1, 0.7, 30), rng.uniform(-0.3, 0.3, 30),
                               rng.uniform(0.0, 0.1, 30)])
        got = ek.project_points(K, c["pose"], pts)
        for p, g in zip(pts, got):
            u, v, z = project(c, p)
            assert (g[0], g[1], g[2]) == pytest.approx((u, v, z), abs=1e-9)
    # the plant's own camera: straight down from (0.32, 0, 1.1), image up is +x, image right -y
    pose = ((0.32, 0.0, 1.1), (0.0, 0.7071067811865476, -0.7071067811865476, 0.0))
    f = 240 / math.tan(math.radians(22.5))
    k = (f, f, 319.5, 239.5)
    u, v, z = ek.project_points(k, pose, [[0.32, 0.0, 0.0]])[0]
    assert (u, v, z) == pytest.approx((319.5, 239.5, 1.1))
    u, v, _ = ek.project_points(k, pose, [[0.42, -0.10, 0.0]])[0]      # +x is up, -y is right
    assert u > 319.5 and v < 239.5


def test_shape_points_bound_the_shape():
    rot = ek.quat_matrix((math.cos(0.3), 0, 0, math.sin(0.3)))        # 0.6 rad of yaw
    box = ek.shape_points("box", (0.02, 0.03, 0.01), (1, 2, 3), rot)
    assert box.shape == (8, 3) and np.allclose(box.mean(axis=0), (1, 2, 3))
    assert max(np.linalg.norm(p - (1, 2, 3)) for p in box) == pytest.approx(
        math.sqrt(0.02 ** 2 + 0.03 ** 2 + 0.01 ** 2))
    cyl = ek.shape_points("cylinder", (0.03, 0.02), (0, 0, 0.5), np.eye(3))
    assert cyl[:, 2].min() == pytest.approx(0.48) and cyl[:, 2].max() == pytest.approx(0.52)
    assert np.hypot(cyl[:, 0], cyl[:, 1]).max() == pytest.approx(0.03)
    sph = ek.shape_points("sphere", (0.0375,), (0, 0, 0), np.eye(3))
    assert np.linalg.norm(sph, axis=1) == pytest.approx(np.full(len(sph), 0.0375))
    assert sph[:, 2].max() == pytest.approx(0.0375) and sph[:, 2].min() == pytest.approx(-0.0375)
    with pytest.raises(ValueError):
        ek.shape_points("torus", (1,), (0, 0, 0), np.eye(3))


def test_box_of_points_clips_and_refuses_what_is_behind_or_outside():
    c = make_cam(-0.30, 0.0, 0.45, [1, 0, -0.8])
    pts = ek.shape_points("box", (0.03, 0.03, 0.03), (0.3, 0.0, 0.03), np.eye(3))
    clip, full = ek.box_of_points(K, c["pose"], pts)
    assert clip == full and full[0] < full[2] and full[1] < full[3]
    uv = [project(c, p) for p in pts]
    assert full[0] == pytest.approx(min(u for u, _, _ in uv))
    assert full[3] == pytest.approx(max(v for _, v, _ in uv))
    # half off the left edge: the full box is kept, the clipped one stops at the image
    far_left = ek.shape_points("box", (0.03, 0.03, 0.03), (0.3, 0.30, 0.03), np.eye(3))
    got = ek.box_of_points(K, c["pose"], far_left)
    if got:
        assert got[0][0] >= -0.5 and got[0][2] <= 639.5
    assert ek.box_of_points(K, c["pose"], [[0.3, 5.0, 0.0], [0.31, 5.0, 0.0]]) is None   # outside
    assert ek.box_of_points(K, c["pose"], [[-0.5, 0.0, 0.5]]) is None       # behind the camera
    assert ek.box_of_points(K, c["pose"], [[-0.299, 0.0, 0.449]]) is None   # on the camera plane


# ---- scoring -------------------------------------------------------------------------------------

def test_iou_and_greedy_matching():
    a = (0, 0, 10, 10)
    assert ek.box_iou(a, a) == 1.0
    assert ek.box_iou(a, (20, 20, 30, 30)) == 0.0
    assert math.isclose(ek.box_iou(a, (5, 0, 15, 10)), 50 / 150)
    assert ek.box_iou((5, 5, 5, 5), (5, 5, 5, 5)) == 0.0                # zero area, no divide
    truth = [(0, 0, 10, 10), (100, 100, 110, 110)]
    dets = [(1, 0, 11, 10), (100, 100, 110, 110), (0, 0, 10, 10)]
    pairs = ek.match_boxes(truth, dets)
    assert [(t, d) for t, d, _ in pairs] == [(1, 1), (0, 2)]            # best IoU first, one to one
    assert ek.match_boxes(truth, [(50, 50, 60, 60)]) == []
    assert ek.match_boxes([(0, 0, 10, 10)], [(0, 0, 10, 4)], thr=0.5) == []        # IoU 0.4
    assert len(ek.match_boxes([(0, 0, 10, 10)], [(0, 0, 10, 5)], thr=0.5)) == 1   # exactly 0.5


def make_truth(cam, objects, desk_z=Z_DESK, furniture=()):
    return {"file": "frame_x.jpg", "K": K, "pose": {"p": cam["pose"][0], "q": cam["pose"][1]},
            "desk_z": desk_z, "objects": objects, "furniture": [{"box": f} for f in furniture]}


def desk_object(cam, name, cls, xy, half=0.02, height=0.04, **kw):
    """An object standing on the desk at xy: its truth box is the projection of a cuboid."""
    pts = ek.shape_points("box", (half, half, height / 2), (xy[0], xy[1], height / 2), np.eye(3))
    box = ek.box_of_points(K, cam["pose"], pts)[0]
    return {"name": name, "class": cls, "box": box, "on_desk": True, "center": [xy[0], xy[1]], **kw}


def det(label, px_box, conf=0.9):
    """A DETECT entry for a box given in centre coordinates: integer edges, as L17 writes them."""
    return {"label": label, "conf": conf, "box": ek.px_box_to_edge(px_box)}


def test_score_frame_perfect_detections():
    cam = make_cam(-0.30, 0.0, 0.45, [1, 0, -0.8])
    objs = [desk_object(cam, "g1", "gear", (0.20, 0.05)), desk_object(cam, "b1", "bolt",
                                                                       (0.35, -0.08))]
    dets = [det("gear", objs[0]["box"]), det("bolt", objs[1]["box"])]
    rec = ek.score_frame(make_truth(cam, objs), dets)
    assert (rec["tp"], rec["fp"], rec["fn"]) == (2, 0, 0)
    assert all(m["label_ok"] for m in rec["matches"])
    assert all(m["centre_err_px"] < 0.8 for m in rec["matches"])       # whole-pixel rounding only
    assert all(m["iou"] > 0.9 for m in rec["matches"])
    assert len(rec["plane"]) == 2 and rec["plane_failures"] == 0
    for p in rec["plane"]:
        # the detector adds almost nothing to the method's own floor; what is left is the
        # bottom-centre of a box versus the middle of a footprint, a few centimetres
        assert p["det_m"] < 0.005
        assert abs(p["err_m"] - p["floor_m"]) < 0.005
        assert p["floor_m"] < 0.05


def test_score_frame_errors_are_counted():
    cam = make_cam(-0.30, 0.0, 0.45, [1, 0, -0.8])
    objs = [desk_object(cam, "g1", "gear", (0.20, 0.05)), desk_object(cam, "b1", "bolt",
                                                                       (0.35, -0.08)),
            desk_object(cam, "hid", "gear", (0.45, 0.10), ignore=True)]
    far = (10.0, 10.0, 30.0, 30.0)
    truth = make_truth(cam, objs, furniture=[far])
    b = objs[0]["box"]
    dets = [det("gear", (b[0] + 5, b[1], b[2] + 5, b[3])),          # found, 5 px off
            det("unknown", objs[1]["box"]),                         # found, not named
            det("gear", objs[2]["box"]),                            # the hidden one
            det("tote", far),                                       # furniture
            det("gear", (580, 440, 630, 470))]                      # nothing there
    rec = ek.score_frame(truth, dets)
    assert (rec["tp"], rec["fn"]) == (2, 0)
    assert (rec["on_ignored"], rec["on_furniture"], rec["fp"]) == (1, 1, 1)
    assert rec["n_truth"] == 2 and rec["n_ignored"] == 1 and rec["n_det"] == 5
    by = {m["name"]: m for m in rec["matches"]}
    assert by["b1"]["label"] == "unknown" and not by["b1"]["label_ok"]
    assert by["g1"]["label_ok"] and 4 < by["g1"]["centre_err_px"] < 6
    p = next(p for p in rec["plane"] if p["name"] == "g1")
    assert 0.002 < p["det_m"] < 0.1


def test_score_frame_misses_and_plane_refusal():
    cam = make_cam(-0.30, 0.0, 0.45, [1, 0, -0.8])
    obj = desk_object(cam, "g1", "gear", (0.20, 0.05))
    rec = ek.score_frame(make_truth(cam, [obj]), [])
    assert (rec["tp"], rec["fp"], rec["fn"], rec["matches"]) == (0, 0, 1, [])
    # a detection whose bottom edge is in the sky is matched but cannot be placed on the desk
    horizon = make_cam(0.0, 0.0, 0.30, [1, 0, -0.25])          # the horizon is in view
    sky = desk_object(horizon, "s", "gear", (0.50, 0.0))
    sky["box"] = (300.0, 0.0, 340.0, 10.0)
    rec = ek.score_frame(make_truth(horizon, [sky]), [det("gear", sky["box"])])
    assert rec["tp"] == 1 and rec["plane_failures"] == 1 and rec["plane"][0]["err_m"] is None
    # an object not on the desk is scored for the box and not for the plane
    air = desk_object(cam, "a", "gear", (0.20, 0.05), on_desk=False)
    rec = ek.score_frame(make_truth(cam, [air]), [det("gear", air["box"])])
    assert rec["tp"] == 1 and rec["plane"] == []


def test_aggregate_numbers():
    cam = make_cam(-0.30, 0.0, 0.45, [1, 0, -0.8])
    frames = []
    for k in range(4):
        o = desk_object(cam, f"o{k}", "gear", (0.20 + 0.02 * k, 0.0))
        d = [det("gear" if k else "bolt", o["box"])]
        if k == 3:
            d = []                                                       # one miss
        if k == 2:
            d.append(det("gear", (580, 440, 630, 470)))                  # one false positive
        frames.append(ek.score_frame(make_truth(cam, [o]), d))
    agg = ek.aggregate(frames, [1.0, 2.0, 9.0, 4.0])
    assert (agg["frames"], agg["truth_objects"], agg["tp"], agg["fp"], agg["fn"]) == (4, 4, 3, 1, 1)
    assert agg["recall"] == 0.75 and agg["precision"] == 0.75
    assert math.isclose(agg["label_accuracy"], 2 / 3)
    assert agg["matched"] == 3 and agg["plane_objects"] == 3
    assert agg["latency_s"] == {"n": 4, "median": 3.0, "max": 9.0}
    assert agg["centre_error_px"]["n"] == 3 and agg["plane_error_mm"]["n"] == 3
    empty = ek.aggregate([])
    assert empty["recall"] is None and empty["precision"] is None and empty["latency_s"] is None
    assert empty["centre_error_px"] is None


def test_class_table_counts_hits_misses_wrong_labels_and_errors_per_class():
    cam = make_cam(-0.30, 0.0, 0.45, [1, 0, -0.8])
    frames = []
    for k in range(3):                                  # three gears: right, wrong, missed
        o = desk_object(cam, f"g{k}", "gear", (0.20 + 0.05 * k, 0.0))
        d = [det(["gear", "bracket", None][k], o["box"])] if k < 2 else []
        frames.append(ek.score_frame(make_truth(cam, [o]), d))
    air = desk_object(cam, "b", "bolt", (0.20, 0.10), on_desk=False)       # off the desk: no plane
    frames.append(ek.score_frame(make_truth(cam, [air]), [det("bolt", air["box"])]))
    table = ek.class_table(frames)
    assert list(table) == ["bolt", "gear"]              # sorted by class
    g, b = table["gear"], table["bolt"]
    assert (g["truth"], g["hits"], g["misses"], g["wrong_label"]) == (3, 2, 1, 1)
    assert g["labels"] == {"gear": 1, "bracket": 1}
    assert g["centre_error_px"]["n"] == 2 and g["plane_error_mm"]["n"] == 2
    assert (b["truth"], b["hits"], b["misses"], b["wrong_label"]) == (1, 1, 0, 0)
    assert b["labels"] == {"bolt": 1} and b["plane_error_mm"] is None
    assert ek.class_table([]) == {}
    # the table adds up to the aggregate: every scored object is a hit or a miss
    agg = ek.aggregate(frames)
    assert sum(r["hits"] for r in table.values()) == agg["tp"]
    assert sum(r["misses"] for r in table.values()) == agg["fn"]
