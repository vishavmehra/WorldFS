"""The plant's gripper is force-limited and speed-limited, as a real hand is.

The fingers are driven by a PD law through qfrc_applied (plant.py). Three things matter to the
walkthrough: the force a command asks for is the force the pad applies (a fragile part gets 8 N, not
20), a zero force moves nothing, and the closing speed is rated, because a finger that reaches
metres per second slams into an 18 g vial and shoves it off the pad.
"""
import numpy as np
import pytest

import bridges
import cfg
import plant

XML = cfg.REPO / "data" / "warehouse_scene.xml"
OPEN_M = cfg.get("WFS_ARM_GRIP_MAX_M")


def closing(force_n, ticks, stop_m=None):
    """Park the arm, command the gripper shut with force_n, step. Returns (plant, peak finger
    force, peak finger speed, finger position per tick) in SI units, per finger. stop_m puts a
    hard stop at that finger position, standing in for a part the pads cannot get through."""
    p = plant.Plant(XML)
    if stop_m is not None:
        for j in range(2):
            p.model.jnt_range[p.model.dof_jntid[p.fdadr[j]]] = (stop_m, OPEN_M / 2)
    p.apply_cmd(bridges.ArmCmd(mode=bridges.MODE_POSITION, val=plant.HOME_Q, grip_target_m=0.0,
                               grip_force_n=force_n))
    f_peak, v_peak, q = 0.0, 0.0, []
    for _ in range(ticks):
        p.step()
        f_peak = max(f_peak, float(np.abs(p.data.qfrc_applied[p.fdadr]).max()))
        v_peak = max(v_peak, float(np.abs(p.data.qvel[p.fdadr]).max()))
        q.append(float(p.data.qpos[p.fqadr].mean()))
    return p, f_peak, v_peak, q


def test_a_stalled_finger_pushes_with_the_force_the_command_asks_for():
    for force in (8.0, 20.0):
        p, f_peak, _, q = closing(force, 600, stop_m=0.0125)    # a 25 mm part
        assert f_peak == pytest.approx(force, abs=1e-9)    # saturates at it, never above
        assert q[-1] > 0.005                             # held up by the stop (a soft limit, not rigid)


def test_a_zero_force_command_moves_nothing():
    _, f_peak, v_peak, q = closing(0.0, 200)
    assert f_peak == 0.0 and v_peak < 1e-6
    assert q[-1] == pytest.approx(OPEN_M / 2, abs=1e-6)


def test_the_fingers_close_at_the_rated_speed_and_in_time():
    _, _, v_peak, q = closing(20.0, 600)
    assert v_peak < 1.3 * plant.GRIP_V_MAX              # the brake keeps it near the rating
    assert q[450] < 0.003                               # the planner waits about 0.4 s to close
