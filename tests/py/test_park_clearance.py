"""The rest pose clears the planner's self-collision margin, measured with an independent checker.

host/plant/park_check.py repeats the planner's rule (collide_check_self over the generated capsule
table) on the plant's own kinematic frames. Two vectors are pinned here:

  - the old PARK, which the planner refuses by a hair (1.57 mm between link1 and link5, inside the
    15 mm margin), so a move that ends there cannot be planned back to it;
  - PARK_B, the replacement: 22.57 mm (link3 - link5), 7.6 mm over margin + 5 mm.

The pinned numbers are the ones the planner's own kin.c + collide.c give for the same joints, so a
disagreement between the checker and the planner shows up as a change here.
"""
import mujoco
import numpy as np
import pytest

import camera
import cfg
import park_check
import plant
import test_park_visibility as vis

OLD_PARK = (-0.563, -1.224, -0.851, -2.753, -0.788, 1.650, -0.067)
PARK_B = (-0.563, -1.224, -0.828, -2.548, -1.510, 1.650, -0.067)
PARK_A = (-1.636, -0.804, 0.063, -2.823, 0.050, 2.021, -0.067)
NEW_PARKS = {"A": (PARK_A, "link2", 0.02255), "B": (PARK_B, "link3", 0.02257)}
NEED_M = cfg.get("WFS_COLLISION_MARGIN_M") + park_check.PARK_SLACK_M
MIN_LIMIT_MARGIN_RAD = 0.1


@pytest.fixture(scope="module")
def world():
    p = plant.Plant(vis.XML)
    cam = camera.Camera(p.model)
    yield p, cam
    cam.close()


def _clearance(p, q):
    return park_check.self_clearance(p.model, p.data, q, p.qadr)


def test_the_old_park_is_inside_the_planners_margin(world):
    p, _ = world
    best, pair = _clearance(p, OLD_PARK)
    assert pair == ("link1", "link5")
    assert best == pytest.approx(0.001568, abs=2e-5)
    assert best < cfg.get("WFS_COLLISION_MARGIN_M")


@pytest.mark.parametrize("name", NEW_PARKS)
def test_a_new_park_clears_margin_plus_five_millimetres(world, name):
    p, _ = world
    q, link, clear = NEW_PARKS[name]
    best, pair = _clearance(p, q)
    assert pair == (link, "link5")
    assert best == pytest.approx(clear, abs=2e-5)
    assert best >= NEED_M


@pytest.mark.parametrize("name", NEW_PARKS)
def test_a_new_park_is_inside_every_joint_limit_by_a_tenth_of_a_radian(world, name):
    p, _ = world
    lo, hi = p.model.jnt_range[p.qadr, 0], p.model.jnt_range[p.qadr, 1]
    q = np.asarray(NEW_PARKS[name][0])
    assert float(np.min(np.minimum(q - lo, hi - q))) >= MIN_LIMIT_MARGIN_RAD


@pytest.mark.parametrize("name", NEW_PARKS)
def test_a_new_park_keeps_every_demo_object_in_clear_view(world, name):
    p, cam = world
    bodies, pose = vis._bodies_in_view(p, cam, NEW_PARKS[name][0])
    rows, cols = np.indices(bodies.shape)
    for obj in p.objects:
        b = mujoco.mj_name2id(p.model, mujoco.mjtObj.mjOBJ_BODY, obj)
        mask = bodies == b
        assert int(mask.sum()) >= vis.MIN_VISIBLE_PX, obj
        assert rows[mask].min() > 0 and cols[mask].min() > 0, obj
        assert rows[mask].max() < cam.height - 1 and cols[mask].max() < cam.width - 1, obj
    for place, xy in vis.DESTINATIONS.items():
        assert not vis._covered_by_arm(p, cam, bodies, pose, xy), place


@pytest.mark.xfail(reason="WFS_ARM_PARK_Q in config.h still holds the old 1.6 mm pose; lane L1 "
                          "sets it to PARK_A or PARK_B (config request from L7). Remove this mark then.")
def test_the_configured_park_clears_the_margin(world):
    p, _ = world
    best, _ = _clearance(p, cfg.get_array("WFS_ARM_PARK_Q"))
    assert best >= NEED_M
