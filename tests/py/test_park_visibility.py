"""At the park pose the arm leaves the overhead camera a clear view of every warehouse object.

Counted from a real segmentation render of the warehouse scene (not from capsules), so a change to the
pose, the camera or the layout that hides something fails here.
"""
import mujoco
import numpy as np
import pytest

import camera
import cfg
import plant

XML = cfg.REPO / "data" / "warehouse_scene.xml"

# Fewest pixels an object may show at the park pose. The geometry stage drops any cluster under
# WFS_CLUSTER_MIN_PTS (80) depth points, and silhouette pixels often have no valid depth, so an
# object that shows less than 1.5 times that can vanish from the world model. The smallest warehouse
# object, the vial, shows about 170 pixels in a clear view: 120 passes it while it is at most
# about 30 percent covered, and fails if the arm hides more.
MIN_VISIBLE_PX = 120

# Where moves put things: the tote centres, the inbox and the bin (x, y of the placement).
DESTINATIONS = {"orders/1042": (0.36, 0.36), "orders/1043": (0.36, 0.0),
                "orders/1044": (0.36, -0.36), "inbox": (0.0, 0.45), "bin": (0.0, -0.45)}
PLACING_Z = 0.05      # an object put down there has its top about this high


@pytest.fixture(scope="module")
def world():
    p = plant.Plant(XML)
    cam = camera.Camera(p.model)
    yield p, cam
    cam.close()


def _quat_to_matrix(q):
    w, x, y, z = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def _bodies_in_view(p, cam, q):
    """Body id under every pixel (-1 for none) with the arm in the joint pose q."""
    d = mujoco.MjData(p.model)
    d.qpos[:] = p.data.qpos
    d.qpos[p.qadr] = q
    mujoco.mj_forward(p.model, d)
    seg = cam.geom_ids(d)
    return np.where(seg >= 0, p.model.geom_bodyid[np.clip(seg, 0, None)], -1), cam.pose(d)


def _arm_bodies(p):
    m = p.model
    return {b for b in range(m.nbody)
            if (mujoco.mj_id2name(m, mujoco.mjtObj.mjOBJ_BODY, b) or "").startswith("arm_")}


def _covered_by_arm(p, cam, bodies, pose, xy):
    pos, q = pose
    xc, yc, zc = _quat_to_matrix(q).T @ (np.array([*xy, PLACING_Z]) - np.asarray(pos))
    fx, fy, cx, cy = cam.intrinsics
    row, col = int(round(fy * yc / zc + cy)), int(round(fx * xc / zc + cx))
    return int(bodies[row, col]) in _arm_bodies(p)


def test_the_plant_starts_at_the_park_pose(world):
    p, _ = world
    assert np.allclose(p.state().q, plant.PARK_Q, atol=0.02)
    assert plant.HOME_Q == plant.PARK_Q


def test_every_warehouse_object_is_clearly_visible_at_park(world):
    p, cam = world
    bodies, _ = _bodies_in_view(p, cam, plant.PARK_Q)
    rows, cols = np.indices(bodies.shape)
    for name in p.objects:
        b = mujoco.mj_name2id(p.model, mujoco.mjtObj.mjOBJ_BODY, name)
        mask = bodies == b
        n = int(mask.sum())
        assert n >= MIN_VISIBLE_PX, f"{name}: {n} visible pixels, need {MIN_VISIBLE_PX}"
        # inside the picture: an object cut by the image edge is seen half and fitted wrong
        r, c = rows[mask], cols[mask]
        assert r.min() > 0 and c.min() > 0, name
        assert r.max() < cam.height - 1 and c.max() < cam.width - 1, name


def test_the_arm_covers_no_place_where_a_move_lands_at_park(world):
    p, cam = world
    bodies, pose = _bodies_in_view(p, cam, plant.PARK_Q)
    for place, xy in DESTINATIONS.items():
        assert not _covered_by_arm(p, cam, bodies, pose, xy), place


def test_the_old_centred_pose_does_cover_tote_1043(world):
    """The check can fail: with the arm at the old pose its hand is over tote 1043."""
    p, cam = world
    bodies, pose = _bodies_in_view(p, cam, plant.OLD_HOME_Q)
    assert _covered_by_arm(p, cam, bodies, pose, DESTINATIONS["orders/1043"])
