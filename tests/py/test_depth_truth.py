"""Rendered depth, intrinsics and camera pose agree with the simulator's own ground truth."""
import numpy as np
import pytest

import camera
import cfg
import plant
import scene

# The warehouse scene has a realistic look (meshes with a bore in the gear and holes in the bracket).
# This file checks the sensor against the physics shapes, so it builds the same scene as plain
# primitives; test_scene_visuals.py holds the look to the same shapes.
YAML = cfg.REPO / "tests" / "scenes" / "warehouse.yaml"
TOL_M = 0.005   # the brief: within 5 mm

# (object, half sizes of its top face in x and y, height of the top above the object centre)
TOPS = [("sensor-box", (0.025, 0.035), 0.02),   # box 5 x 7 x 4 cm
        ("oil-bottle", (0.02, 0.02), 0.05),     # cylinder, r 3 cm, 10 cm tall
        ("gear.5", (0.02, 0.02), 0.01),         # cylinder in a tote, r 3 cm, 2 cm tall
        ("motor", (0.02, 0.025), 0.04)]         # box 10 x 8 x 8 cm


@pytest.fixture(scope="module")
def rendered(tmp_path_factory):
    spec = scene.load_yaml(YAML)
    spec.pop("look", None)
    xml = tmp_path_factory.mktemp("primitives") / "primitives_scene.xml"
    xml.write_text(scene.build_mjcf(spec, "ARM", name="primitives_scene"), newline="\n")
    p = plant.Plant(xml)
    cam = camera.Camera(p.model)
    rgb, depth_mm, pose = cam.render(p.data)
    return p, cam, depth_mm, pose, cam.geom_ids(p.data)


def quat_to_matrix(q):
    w, x, y, z = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def project(cam, pose, point):
    """World point to (u, v, z) with the OpenCV camera and the intrinsics the frame carries."""
    p, q = pose
    xc, yc, zc = quat_to_matrix(q).T @ (np.asarray(point) - np.asarray(p))
    fx, fy, cx, cy = cam.intrinsics
    return fx * xc / zc + cx, fy * yc / zc + cy, zc


def test_pose_is_opencv_x_right_y_down_z_forward(rendered):
    _, _, _, (pos, q), _ = rendered
    r = quat_to_matrix(q)
    assert np.linalg.det(r) == pytest.approx(1.0)
    assert r[:, 2] == pytest.approx([0, 0, -1], abs=1e-9)    # looks straight down
    assert r[:, 0] == pytest.approx([0, -1, 0], abs=1e-9)    # image right is world -y
    assert r[:, 1] == pytest.approx([-1, 0, 0], abs=1e-9)    # image down is world -x
    assert pos == pytest.approx((0.32, 0.0, 1.1))


@pytest.mark.parametrize("name,half_xy,top", TOPS)
def test_depth_on_a_known_top_matches_ground_truth(rendered, name, half_xy, top):
    p, cam, depth_mm, pose, seg = rendered
    (cx, cy, cz), _ = p.object_pose(name)
    truth_z = cz + top
    hx, hy = half_xy[0] * 0.6, half_xy[1] * 0.6      # stay inside the top face
    checked = 0
    for dx, dy in [(0, 0), (hx, hy), (-hx, hy), (hx, -hy), (-hx, -hy)]:
        u, v, z_expected = project(cam, pose, (cx + dx, cy + dy, truth_z))
        row, col = int(round(v)), int(round(u))
        d = depth_mm[row, col] / 1000.0
        assert d > 0, f"{name}: no depth at ({col}, {row})"
        assert d == pytest.approx(z_expected, abs=TOL_M), name
        # back-project the pixel to the world and compare with the truth point
        fx, fy, pcx, pcy = cam.intrinsics
        ray = np.array([(col - pcx) / fx, (row - pcy) / fy, 1.0]) * d
        world = np.asarray(pose[0]) + quat_to_matrix(pose[1]) @ ray
        assert world == pytest.approx((cx + dx, cy + dy, truth_z), abs=TOL_M), name
        checked += 1
    assert checked == 5


def test_the_pixel_under_an_objects_centre_is_that_object(rendered):
    p, cam, _, pose, seg = rendered
    m = p.model
    for name, _, top in TOPS:
        (cx, cy, cz), _ = p.object_pose(name)
        u, v, _ = project(cam, pose, (cx, cy, cz + top))
        geom = int(seg[int(round(v)), int(round(u))])
        body = m.geom_bodyid[geom]
        assert m.body(body).name == name


def test_depth_is_zero_outside_the_sensor_range(rendered):
    _, _, depth_mm, _, _ = rendered
    nz = depth_mm[depth_mm > 0]
    assert nz.min() >= cfg.get("WFS_DEPTH_MIN_M") * 1000
    assert nz.max() <= cfg.get("WFS_DEPTH_MAX_M") * 1000
    assert depth_mm[0, 0] == 0                        # the corner sees the floor, 2.1 m away
