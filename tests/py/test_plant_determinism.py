"""The plant is deterministic in lock-step, and its two command modes do what the docs say."""
import copy
import math

import numpy as np
import pytest

import bridges
import camera
import cfg
import plant
import scene

XML = cfg.REPO / "data" / "warehouse_scene.xml"
YAML = cfg.REPO / "tests" / "scenes" / "warehouse.yaml"
TICKS = 1000


def cmd_at(i):
    """A fixed command sequence: position moves with the gripper closing, then torques, then
    position again. Pure function of the tick, so every run sees the same inputs."""
    if i < 400:
        val = tuple(q + 0.2 * math.sin(2 * math.pi * i / 400 + k)
                    for k, q in enumerate(plant.HOME_Q))
        return bridges.ArmCmd(i, bridges.MODE_POSITION, val, 0.02, 20.0)
    if i < 700:
        val = tuple(3.0 * math.sin(i / 50 + k) for k in range(7))
        return bridges.ArmCmd(i, bridges.MODE_TORQUE, val, 0.08, 10.0)
    return bridges.ArmCmd(i, bridges.MODE_POSITION, plant.HOME_Q, 0.08, 20.0)


def run(n=TICKS, cam=None, seq=cmd_at):
    p = plant.Plant(XML)
    for i in range(n):
        p.apply_cmd(seq(i))
        p.step()
        if cam and i % 67 == 0:   # a frame every 1/15 s of 1 ms ticks
            cam.capture(copy.copy(p.data), i, i)
    return p


def test_same_inputs_give_the_same_state_hash():
    a, b = run(), run()
    assert a.tick == b.tick == TICKS
    assert a.state_hash() == b.state_hash()
    assert a.state() == b.state()


def test_the_sequence_really_moves_the_arm():
    moved = run()
    still = run(seq=lambda i: bridges.ArmCmd(i, bridges.MODE_POSITION, plant.HOME_Q, 0.08, 20.0))
    assert moved.state_hash() != still.state_hash()
    assert run(500).state_hash() != moved.state_hash()


def test_rendering_frames_does_not_change_the_run():
    plain = run()
    cam = camera.Camera(plain.model)
    assert run(cam=cam).state_hash() == plain.state_hash()


def test_objects_settle_where_the_yaml_puts_them():
    p = plant.Plant(XML)
    for o in scene.resolve_objects(scene.load_yaml(YAML)):
        (x, y, z), _ = p.object_pose(o["name"])
        assert (x, y) == pytest.approx(o["pos"][:2], abs=0.01), o["name"]
        assert z == pytest.approx(o["pos"][2], abs=0.003), o["name"]


def test_torque_mode_neutralises_the_servos_and_applies_torque_directly():
    p = plant.Plant(XML)
    p.apply_cmd(bridges.ArmCmd(mode=bridges.MODE_TORQUE, val=(0,) * 7, grip_target_m=0.08,
                               grip_force_n=20))
    p.step(100)
    assert np.allclose(p.state().tau, 0.0)          # nothing but the commanded zero
    p.apply_cmd(bridges.ArmCmd(mode=bridges.MODE_TORQUE, val=(2.0,) + (0,) * 6,
                               grip_target_m=0.08, grip_force_n=20))
    p.step(1)
    assert p.state().tau[0] == pytest.approx(2.0)
    p.apply_cmd(bridges.ArmCmd(mode=bridges.MODE_TORQUE, val=(1e6,) + (0,) * 6,
                               grip_target_m=0.08, grip_force_n=20))
    p.step(1)
    assert p.state().tau[0] == pytest.approx(87.0)  # clipped to the actuator force range


def test_position_mode_holds_a_target_and_comes_back_from_torque_mode():
    p = plant.Plant(XML)
    target = (0.3, -0.5, 0.2, -2.0, 0.1, 1.8, 0.5)
    p.apply_cmd(bridges.ArmCmd(mode=bridges.MODE_POSITION, val=target, grip_target_m=0.03,
                               grip_force_n=20))
    p.step(1500)
    s = p.state()
    assert np.allclose(s.q, target, atol=0.02)      # gravity sag of a P-only servo, a few mrad
    assert s.grip_m == pytest.approx(0.03, abs=0.002)
    p.apply_cmd(bridges.ArmCmd(mode=bridges.MODE_TORQUE, val=(0,) * 7))
    p.step(300)
    assert not np.allclose(p.state().q, target, atol=0.1)   # the servos really are off
    p.apply_cmd(bridges.ArmCmd(mode=bridges.MODE_POSITION, val=plant.HOME_Q, grip_target_m=0.08,
                               grip_force_n=20))
    p.step(2500)
    assert np.allclose(p.state().q, plant.HOME_Q, atol=0.02)
