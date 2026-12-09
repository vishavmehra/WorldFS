"""Doors, switches and the three extra worlds (P1-6, P1-7, P1-29; P1-8 and P1-14 load here too).

The checks are on what the plant measures: the hinge angle of a door, the light's switch, the
speed of a turntable. A command is not a state; the state follows the physics, so a door that was
told to open reads MOVING on the way and a mixer that was told to start reads OFF until it spins.
The hand-off and the base are driven by the real planner in test_handoff_sim.py; here every world
only has to load, settle and stay where it was put.
"""
import struct

import mujoco
import numpy as np
import pytest

import actuate
import bridges
import cfg
import plant
import worlds

KITCHEN = worlds.out_path("kitchen")
NAMES = list(worlds.WORLDS)
LIMIT = worlds.DOOR_LIMIT_RAD
SLACK = 0.02                    # rad: the stop is a soft contact, it gives a little under load


def lamp_rgba(cell):
    gid = mujoco.mj_name2id(cell.model, mujoco.mjtObj.mjOBJ_GEOM, "lamp_bulb")
    return cell.model.geom_rgba[gid].copy()


@pytest.fixture
def kit():
    return actuate.Cell(KITCHEN)


def test_the_world_files_are_what_the_generator_writes():
    for name in NAMES:
        path = worlds.out_path(name)
        assert path.read_text().replace("\r\n", "\n") == worlds.text_of(name), f"{path.name} is stale"


@pytest.mark.parametrize("name", NAMES)
def test_each_world_loads_and_settles(name):
    cell = actuate.Cell(worlds.out_path(name))
    before = {n: np.array(cell.object_pose(n)[0]) for n in cell.objects}
    cell.step(500)
    assert np.isfinite(cell.data.qpos).all() and np.isfinite(cell.data.qvel).all()
    assert cell.objects, "a world with nothing to move"
    for n, start in before.items():
        pos = np.array(cell.object_pose(n)[0])
        speed = np.abs(cell.data.qvel[cell.model.jnt_dofadr[cell.model.body_jntadr[
            mujoco.mj_name2id(cell.model, mujoco.mjtObj.mjOBJ_BODY, n)]]:][:6]).max()
        assert speed < 0.01, (n, speed)
        assert np.linalg.norm(pos - start) < 0.01, (n, pos, start)        # it did not roll off
    for rig in cell.rigs.values():
        assert np.abs(rig.joints() - plant.PARK_Q).max() < 0.02, rig.prefix
    assert len(cell.rigs) == (2 if name == "workcell" else 1)
    assert (cell.base is not None) == (name == "rooms")


def test_the_kitchen_objects_rest_on_the_counter(kit):
    for n, cls in (("mug", "mug"), ("jar", "jar"), ("tea-box", "tea-box")):
        z = kit.object_pose(n)[0][2]
        assert abs(z - worlds.rest_z(0.0, cls)) < 0.004, (n, z)


def test_the_kitchen_has_one_door_and_two_switches(kit):
    assert kit.acts.doors == ["cabinet"]
    assert kit.acts.powers == ["lamp", "mixer"]
    assert kit.acts.states() == [("cabinet", actuate.KIND_DOOR, actuate.DOOR_CLOSED),
                                 ("lamp", actuate.KIND_POWER, actuate.POWER_OFF),
                                 ("mixer", actuate.KIND_POWER, actuate.POWER_OFF)]


def test_the_door_opens_within_its_limits_and_closes_again(kit):
    a, seen = kit.acts, set()
    lo, hi = 0.0, 0.0

    def run(seconds):
        nonlocal lo, hi
        for _ in range(round(seconds / kit.dt)):
            kit.step()
            ang = a.door_angle("cabinet")
            lo, hi = min(lo, ang), max(hi, ang)
            seen.add(a.door_state("cabinet"))

    a.set_door("cabinet", True)
    assert a.door_state("cabinet") == actuate.DOOR_CLOSED       # asked, not yet moved
    run(3.0)
    assert a.door_state("cabinet") == actuate.DOOR_OPEN
    assert a.door_angle("cabinet") == pytest.approx(worlds.DOOR_OPEN_CMD_RAD, abs=0.05)
    assert actuate.DOOR_MOVING in seen                          # it was seen on the way
    a.set_door("cabinet", False)
    run(3.0)
    assert a.door_state("cabinet") == actuate.DOOR_CLOSED
    assert -SLACK <= lo and hi <= LIMIT + SLACK, (lo, hi)


def test_a_door_driven_past_its_stop_is_held_by_the_joint_limit(kit):
    m, d, a = kit.model, kit.data, kit.acts
    act = a._door["cabinet"][1]
    m.actuator_ctrllimited[act] = 0                  # ask the servo for far more than the hinge allows
    d.ctrl[act] = 3.0
    kit.step(3000)
    assert LIMIT - SLACK <= a.door_angle("cabinet") <= LIMIT + SLACK
    d.ctrl[act] = -1.0                                # and far below zero: the carcass is the stop
    kit.step(3000)
    assert -SLACK <= a.door_angle("cabinet") <= SLACK


def test_the_lamp_switch_round_trips(kit):
    a = kit.acts
    off_rgba = lamp_rgba(kit)
    a.set_power("lamp", True)
    assert a.power_state("lamp") == actuate.POWER_ON
    assert lamp_rgba(kit)[:3].sum() > off_rgba[:3].sum() + 0.3          # the bulb looks lit
    kit.step(200)
    assert a.power_state("lamp") == actuate.POWER_ON                    # and it stays on
    a.set_power("lamp", False)
    assert a.power_state("lamp") == actuate.POWER_OFF
    assert lamp_rgba(kit) == pytest.approx(off_rgba)
    a.set_power("lamp", True)
    a.reset()                                                           # a reset shuts and switches off
    assert a.states()[1][2] == actuate.POWER_OFF and a.door_state("cabinet") == actuate.DOOR_CLOSED


def test_the_mixer_reads_what_it_does_not_what_it_was_told(kit):
    a = kit.acts
    a.set_power("mixer", True)
    assert a.power_state("mixer") == actuate.POWER_OFF                  # told on, not yet turning
    kit.step(2000)
    assert a.power_state("mixer") == actuate.POWER_ON
    speed = float(kit.data.qvel[a._spin["mixer"][0]])
    assert speed == pytest.approx(worlds.SPIN_CMD_RAD_S, rel=0.3)
    a.set_power("mixer", False)
    kit.step(3000)
    assert a.power_state("mixer") == actuate.POWER_OFF
    assert abs(float(kit.data.qvel[a._spin["mixer"][0]])) < 0.2


def test_the_table_packs_as_the_header_says(kit):
    kit.acts.set_power("lamp", True)
    ids = {"cabinet": 11, "lamp": 12, "mixer": 13}
    raw = kit.acts.pack(ids)
    assert len(raw) == struct.calcsize(actuate.ACTUATORS_FMT) == 8 + 16 * actuate.ACTUATE_MAX
    n, _pad, *flat = struct.unpack(actuate.ACTUATORS_FMT, raw)
    assert n == 3
    assert flat[:12] == [11, actuate.KIND_DOOR, actuate.DOOR_CLOSED, 0,
                         12, actuate.KIND_POWER, actuate.POWER_ON, 0,
                         13, actuate.KIND_POWER, actuate.POWER_OFF, 0]
    assert not any(flat[12:])                                           # unused rows are zero
    with pytest.raises(KeyError):
        kit.acts.pack({"cabinet": 1})                                   # a name the scene has no id for


def test_the_plant_steps_a_world_with_a_door_as_it_is():
    p = plant.Plant(KITCHEN)
    a = actuate.ActuatorSet(p.model, p.data)
    a.reset()
    a.set_door("cabinet", True)
    a.set_power("mixer", True)
    p.step(2500)
    assert a.door_state("cabinet") == actuate.DOOR_OPEN
    assert a.power_state("mixer") == actuate.POWER_ON
    p.apply_cmd(bridges.ArmCmd(mode=bridges.MODE_POSITION, val=plant.HOME_Q, grip_target_m=0.04,
                               grip_force_n=cfg.get("WFS_ARM_GRIP_FORCE_N")))
    p.step(200)
    assert a.door_state("cabinet") == actuate.DOOR_OPEN             # the plant's own commands still work
    assert np.abs(p.data.qpos[p.qadr] - plant.HOME_Q).max() < 0.05   # and its arm holds where it was put
