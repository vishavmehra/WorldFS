"""The hardware back end (qnx/armdrv/hw_bus.c) against the emulated servo board.

EMULATED DEVICE, HOST. The driver code is the real C (through tests/py/hw_shim.c); the servos and
the wire are the Python emulator of host/hwemu/. Nothing here touched a real servo or a real serial
port. Three groups:

  * start-up: a failure of any kind leaves torque off and puts no motion on the wire;
  * faults while running: the driver publishes no state from a damaged reply, stops sending goals,
    and a dead bus ends in "hold the last goal with torque on", never in motion;
  * commands: garbage, a torque command, a count outside the calibration, all refused before one
    byte reaches the line;
  * end to end: servo pulses drive the MuJoCo arm of host/plant/, and the arm ends where the
    command said.
"""
import shutil
import sys
import types

import pytest

import hw_driver as hd
import servo_emu as se
from plant_sink import NullSink

pytestmark = pytest.mark.skipif(shutil.which("gcc") is None, reason="needs gcc")

import cfg  # noqa: E402  (host/plant is on sys.path through hw_driver)

HOME = list(cfg.get_array("WFS_ARM_PARK_Q"))
F_FAULT = 0x4
F_GRIP_CONTACT = 0x8
E_ARG, E_MODE, E_NONFINITE, E_RANGE, E_IO, E_NOSERVO, E_REPLY, E_CAL, E_STATE, E_FAULT, E_LINK = (
    -1, -2, -3, -4, -5, -6, -7, -8, -9, -10, -11)
FAIL_MAX = 5                     # WFS_HW_FAIL_MAX in qnx/armdrv/hw_bus.h
GOAL_REG = 42                    # hw.reg.goal_pos of the example calibration
MODE_TORQUE = 0


@pytest.fixture()
def truth():
    return se.TruthCal.load(hd.CAL_EXAMPLE)


def make(truth, cal_text=None, **kw):
    board = se.build_board(truth, HOME, 0.04, sink=NullSink(), **kw)
    return board, hd.HwDriver(board, cal_text)


def started(truth, **kw):
    board, drv = make(truth, **kw)
    assert drv.start() == hd.HW_OK, drv.info("bad_ch")
    return board, drv


def goals_sent(board, since=0):
    """Goal broadcasts that reached the board after request number `since`."""
    return sum(1 for _, _, ins, par in board.requests[since:]
               if ins == se.INSTR_SYNC_WRITE and par[:1] == bytes([GOAL_REG]))


def torque_on(board):
    return [s.torque for s in board.servos.values()]


def positions(board):
    return {i: s.pos for i, s in board.servos.items()}


def hold_cmd(drv, delta=0.0, tick=0, **kw):
    q = list(HOME)
    q[2] += delta
    return hd.cmd(q, tick=tick, **kw)


def ramp_cmd(q0, q1, seconds, grip=0.04, force=5.0):
    """Commands for HwDriver.run: a straight ramp, one command per 5 ms bus cycle."""
    def fn(t):
        f = min(1.0, t / seconds)
        return hd.cmd([a + (b - a) * f for a, b in zip(q0, q1)], grip_m=grip, force_n=force,
                      tick=int(round(t * 1000)))
    return fn


# ---- start-up --------------------------------------------------------------------------------

def test_start_on_a_clean_bus_does_not_jump_the_arm(truth):
    """The power-up goal of every servo is 0, nowhere near where the arm is: the order of the
    start-up (goal = position, read back, then torque) is what keeps it from lunging."""
    board, drv = make(truth)
    assert drv.start() == hd.HW_OK
    assert drv.info("state") == hd.BUS_READY
    assert all(torque_on(board))
    assert [s.jump_events for s in board.servos.values()] == [0] * 8
    assert all(abs(s.goal - round(s.pos)) <= 3 for s in board.servos.values())


@pytest.mark.parametrize("ch", [0, 4, 7])
def test_start_with_a_silent_servo_leaves_torque_off(truth, ch):
    board, drv = make(truth)
    board.servo(truth.ch[ch]["id"]).silent = True
    assert drv.start() == E_NOSERVO
    assert drv.info("bad_ch") == ch and drv.info("state") == hd.BUS_NEW
    assert not any(torque_on(board))
    assert goals_sent(board) == 0
    # and a command is refused: nothing may move a bus that did not start
    assert drv.command(hold_cmd(drv)) == E_STATE
    assert drv.cycle()[0] == E_STATE


@pytest.mark.parametrize("fault", ["garble", "wrong_id", "trunc", "short"])
@pytest.mark.parametrize("ch", [0, 7])
def test_start_with_a_damaged_reply_leaves_torque_off(truth, fault, ch):
    board, drv = make(truth)
    setattr(board.servo(truth.ch[ch]["id"]), fault, 1)
    assert drv.start() != hd.HW_OK
    assert drv.info("state") == hd.BUS_NEW
    assert not any(torque_on(board)) and goals_sent(board) == 0
    assert all(s.jump_events == 0 for s in board.servos.values())
    # the fault was one reply long; a second start now succeeds and still does not jump
    assert drv.start() == hd.HW_OK
    assert [s.jump_events for s in board.servos.values()] == [0] * 8


def test_start_with_a_servo_that_reports_an_error_leaves_torque_off(truth):
    board, drv = make(truth)
    board.servo(3).error = se.ERR_OVERLOAD
    assert drv.start() == E_FAULT
    assert drv.info("bad_ch") == 2
    assert not any(torque_on(board)) and goals_sent(board) == 0


def test_start_with_a_servo_outside_its_calibrated_range_leaves_torque_off(truth):
    board, drv = make(truth)
    s = board.servo(1)
    s.pos = float(truth.ch[0]["max"] + 200)             # past max + the start-up margin
    assert drv.start() == E_RANGE
    assert drv.info("bad_ch") == 0
    assert not any(torque_on(board))


def test_start_when_the_goal_broadcast_is_lost_leaves_torque_off(truth):
    """A broadcast has no reply, so a lost one is silent. The read-back catches it: without it
    torque would go on with the power-up goal (0) and every servo would lunge."""
    board, drv = make(truth)
    board.drop_sync = 1
    assert drv.start() == E_REPLY
    assert board.stats["dropped_sync"] == 1
    assert not any(torque_on(board))
    assert [s.jump_events for s in board.servos.values()] == [0] * 8
    assert drv.start() == hd.HW_OK                       # the retry works and does not jump
    assert [s.jump_events for s in board.servos.values()] == [0] * 8


def test_start_on_a_dead_bus_fails_and_sends_nothing_that_moves(truth):
    board, drv = make(truth)
    board.dead = True
    assert drv.start() == E_NOSERVO
    assert not any(torque_on(board)) and board.stats["frames"] == 0


# ---- faults while running --------------------------------------------------------------------

@pytest.mark.parametrize("fault", ["garble", "wrong_id", "trunc", "short", "silent"])
def test_a_damaged_reply_publishes_nothing_and_the_next_cycle_sends_no_goal(truth, fault):
    board, drv = started(truth)
    assert drv.command(hold_cmd(drv, 0.0, tick=0)) == hd.HW_OK
    assert drv.cycle()[0] == hd.HW_OK
    n0 = len(board.requests)
    assert drv.command(hold_cmd(drv, 0.002, tick=5)) == hd.HW_OK
    if fault == "silent":
        board.servo(5).silent = True
    else:
        setattr(board.servo(5), fault, 1)
    rc, st = drv.cycle()
    assert rc == E_LINK and st is None                    # no state is made from a bad reply
    assert goals_sent(board, n0) == 1                     # the goal had gone out before the read
    board.servo(5).silent = False
    n1 = len(board.requests)
    rc, st = drv.cycle()                                  # a clean read, but the last cycle was bad
    assert rc == hd.HW_OK and st is not None
    assert goals_sent(board, n1) == 0                     # so no goal this time
    n2 = len(board.requests)
    assert drv.cycle()[0] == hd.HW_OK
    assert goals_sent(board, n2) == 1                     # and goals flow again


def test_a_silent_servo_kills_the_bus_and_the_arm_holds_its_last_goal(truth):
    board, drv = started(truth)
    assert drv.command(hold_cmd(drv, 0.0, tick=0)) == hd.HW_OK
    assert drv.cycle()[0] == hd.HW_OK
    before = positions(board)
    board.servo(truth.ch[5]["id"]).silent = True
    rcs = [drv.cycle()[0] for _ in range(FAIL_MAX)]
    assert rcs == [E_LINK] * FAIL_MAX
    assert drv.info("state") == hd.BUS_DEAD
    n = len(board.requests)
    assert drv.cycle()[0] == E_STATE                      # a dead bus does nothing at all
    assert drv.command(hold_cmd(drv, 0.001, tick=30)) == E_STATE
    assert len(board.requests) == n
    board.idle_until(board.now_ns + 500_000_000)
    assert all(torque_on(board))                          # torque on: gravity cannot drop the arm
    assert all(abs(positions(board)[i] - before[i]) <= 2 for i in before)
    # the link comes back: only a successful start brings the bus back, and it does not jump
    board.servo(truth.ch[5]["id"]).silent = False
    assert drv.start() == hd.HW_OK
    assert all(s.jump_events == 0 for s in board.servos.values())


def test_a_dead_line_mid_run_ends_in_hold_not_motion(truth):
    board, drv = started(truth)
    assert drv.command(hold_cmd(drv, 0.0, tick=0)) == hd.HW_OK
    assert drv.cycle()[0] == hd.HW_OK
    before = positions(board)
    board.dead = True
    for _ in range(FAIL_MAX):
        assert drv.cycle()[0] == E_LINK
    assert drv.info("state") == hd.BUS_DEAD
    board.idle_until(board.now_ns + 500_000_000)
    assert all(abs(positions(board)[i] - before[i]) <= 2 for i in before)


def test_a_servo_error_stops_all_goals_and_is_reported(truth):
    board, drv = started(truth)
    assert drv.command(hold_cmd(drv, 0.0, tick=0)) == hd.HW_OK
    assert drv.cycle()[0] == hd.HW_OK
    board.servo(4).error = se.ERR_OVERLOAD                # the servo trips its own protection
    rc, st = drv.cycle()
    assert rc == hd.HW_OK and st.flags & F_FAULT          # the state says so
    assert drv.info("state") == hd.BUS_FAULT
    assert drv.command(hold_cmd(drv, 0.001, tick=10)) == E_FAULT
    n = len(board.requests)
    for _ in range(3):
        rc, st = drv.cycle()
        assert rc == hd.HW_OK and st.flags & F_FAULT
    assert goals_sent(board, n) == 0                      # reading goes on, goals do not
    # a restart does not clear it: only an operator action (here: the emulator) does
    assert drv.start() == E_FAULT
    board.servo(4).error = 0
    assert drv.start() == hd.HW_OK


def test_a_reply_with_an_impossible_position_is_not_a_state(truth):
    board, drv = started(truth)
    s = board.servo(2)
    s._refresh = lambda: s._store(s.prof.reg_present, b"\xff\xff\x00\x00\x00\x00\x4a\x1e")
    rc, st = drv.cycle()
    assert rc == E_LINK and st is None
    assert drv.info("bad_replies") >= 1


def test_noise_on_the_line_never_becomes_state(truth):
    """Bytes that nobody asked for arrive between requests: each cycle either gives a state that
    matches the servos, or fails. Never a state made from the noise."""
    board, drv = started(truth)
    assert drv.command(hold_cmd(drv, 0.0, tick=0)) == hd.HW_OK
    junk = [b"\xff\xff\x03\x04\x00\x10\x00\xe8", b"\xff\x00\xff\xff", b"\x00" * 7,
            b"\xff\xff\x05\x08\x00\xff\xff\xff\xff\xff\xff\x00"]
    good = bad = 0
    for k in range(40):
        board.noise(junk[k % len(junk)])
        rc, st = drv.cycle()
        if rc == hd.HW_OK:
            good += 1
            for ch in range(7):
                assert abs(drv.pos_raw(ch) - round(board.servo(truth.ch[ch]["id"]).pos)) <= 1
        else:
            assert rc == E_LINK
            bad += 1
        assert drv.info("state") in (hd.BUS_READY, hd.BUS_DEAD)
        if drv.info("state") == hd.BUS_DEAD:
            break
    assert good + bad > 0 and all(torque_on(board))


# ---- commands --------------------------------------------------------------------------------

def nothing_moves(board, drv, c, expect):
    n, goals = len(board.requests), [s.goal for s in board.servos.values()]
    assert drv.command(c) == expect
    assert drv.cycle()[0] == hd.HW_OK
    assert goals_sent(board, n) == 0                      # not one goal frame
    assert [s.goal for s in board.servos.values()] == goals


@pytest.mark.parametrize("bad", [float("nan"), float("inf"), -float("inf")])
def test_a_command_with_a_nan_or_infinity_is_refused(truth, bad):
    board, drv = started(truth)
    assert drv.cycle()[0] == hd.HW_OK
    q = list(HOME)
    q[3] = bad
    nothing_moves(board, drv, hd.cmd(q, tick=1), hd.REFUSED_BY_LIMITS)
    assert drv.info("last_limit") == 2                    # ARMDRV_LIM_NOT_FINITE
    nothing_moves(board, drv, hd.cmd(HOME, grip_m=bad, tick=2), hd.REFUSED_BY_LIMITS)
    nothing_moves(board, drv, hd.cmd(HOME, force_n=bad, tick=3), hd.REFUSED_BY_LIMITS)
    assert drv.info("cmds_ok") == 0 and drv.info("cmds_refused") == 3


def test_a_torque_command_is_refused_by_a_position_servo_arm(truth):
    board, drv = started(truth)
    assert drv.cycle()[0] == hd.HW_OK
    nothing_moves(board, drv, hd.cmd([0.0] * 7, mode=MODE_TORQUE, tick=1), E_MODE)


def test_a_step_beyond_the_speed_limit_is_refused_before_the_wire(truth):
    board, drv = started(truth)
    assert drv.cycle()[0] == hd.HW_OK
    q = list(HOME)
    q[0] += 0.5                                           # 0.5 rad in one tick
    nothing_moves(board, drv, hd.cmd(q, tick=1), hd.REFUSED_BY_LIMITS)
    assert drv.info("last_limit") == 4                    # ARMDRV_LIM_VELOCITY


def test_a_count_outside_the_calibration_is_refused_before_the_wire(truth):
    """limits.c knows the arm's limits; the calibration knows the servos'. A command may pass the
    first and fail the second. Here joint 2's calibrated top is set at the count where it sits."""
    text = hd.CAL_EXAMPLE.read_text().replace("hw.j2.max    3957", "hw.j2.max    2089")
    assert "2089" in text
    board, drv = make(truth, cal_text=text)
    assert drv.start() == hd.HW_OK
    assert drv.cycle()[0] == hd.HW_OK
    q = list(HOME)
    q[2] += 0.002                                         # 1.3 counts: inside the arm's own limits
    assert round(truth.to_raw(2, HOME[2])) == 2089        # so the command lands on 2090
    nothing_moves(board, drv, hd.cmd(q, tick=1), E_RANGE)
    assert drv.info("last_limit") == 0                    # limits.c had no objection
    assert drv.info("cmds_refused") == 1


def test_a_calibration_with_a_missing_joint_does_not_load(truth):
    text = "\n".join(ln for ln in hd.CAL_EXAMPLE.read_text().splitlines()
                     if not ln.startswith("hw.j4."))
    board, drv = make(truth, cal_text=text)
    assert drv.init_rc == E_CAL and "j4" in drv.why


# ---- end to end: pulses move the MuJoCo arm --------------------------------------------------

@pytest.fixture(scope="module")
def plant():
    import plant as plant_mod
    return plant_mod.Plant(cfg.REPO / "data" / "warehouse_scene.xml")


@pytest.fixture()
def rig(plant, truth):
    """Driver, emulated board and the MuJoCo plant, all at the park pose with the gripper open."""
    from plant_sink import PlantSink
    plant.reset()
    st = plant.state()
    sink = PlantSink(plant, truth)
    board = se.build_board(truth, list(st.q), st.grip_m, sink=sink)
    drv = hd.HwDriver(board)
    assert drv.start() == hd.HW_OK
    return types.SimpleNamespace(board=board, drv=drv, sink=sink, plant=plant, q0=list(st.q),
                                 g0=st.grip_m)


def test_the_park_pose_is_inside_the_calibration(truth):
    for i in range(7):
        raw = truth.to_raw(i, HOME[i])
        assert truth.ch[i]["min"] < raw < truth.ch[i]["max"], i


def test_holding_moves_nothing(rig):
    r = rig
    results = r.drv.run(0.5, cmd_fn=lambda t: hd.cmd(r.q0, grip_m=r.g0, tick=int(round(t * 1000))))
    assert all(rc == hd.HW_OK for rc, _ in results)
    # the plant's own position actuators sag a few mrad under gravity (about 6 mrad measured)
    assert max(abs(a - b) for a, b in zip(r.q0, r.plant.state().q)) < 0.01
    assert abs(r.plant.state().grip_m - r.g0) < 0.002
    assert r.sink.steps > 100                              # the plant really ran


def test_pulses_move_the_mujoco_arm_to_the_commanded_pose(rig):
    r = rig
    delta = [0.30, 0.10, 0.0, 0.20, 0.0, -0.30, 0.20]
    q1 = [a + d for a, d in zip(r.q0, delta)]
    n = len(r.board.requests)
    peak = [0.0]
    fn = ramp_cmd(r.q0, q1, 0.4, grip=r.g0)

    def watched(t):
        peak[0] = max(peak[0], max(abs(s.vel) for s in r.board.servos.values()))
        return fn(t)

    results = r.drv.run(2.5, cmd_fn=watched)
    assert all(rc == hd.HW_OK for rc, _ in results), [rc for rc, _ in results if rc]
    assert goals_sent(r.board, n) >= 400                   # the goals really went over the wire
    arm = list(r.plant.state().q)
    err = [round(a - b, 4) for a, b in zip(arm, q1)]   # measured: at most 6.5 mrad (plant sag)
    assert max(abs(e) for e in err) < 0.01, err
    rc, st = r.drv.cycle()                                 # the driver's state agrees with the arm
    assert rc == hd.HW_OK
    assert max(abs(st.q[i] - arm[i]) for i in range(7)) < 0.01
    assert r.board.stats["dropped_gap"] == 0
    assert all(s.jump_events == 0 for s in r.board.servos.values())
    assert 300 < peak[0] < 1800     # it moved, and stayed under the speed limit the driver set


def test_the_arm_never_overshoots_the_commanded_end_point(rig):
    r = rig
    q1 = [a + d for a, d in zip(r.q0, [0.30, 0.0, 0.0, 0.20, 0.0, 0.0, 0.0])]
    worst = 0.0
    for rc, _ in r.drv.run(1.5, cmd_fn=ramp_cmd(r.q0, q1, 0.4, grip=r.g0)):
        assert rc == hd.HW_OK
        arm = r.plant.state().q
        for j in (0, 3):
            past = (arm[j] - q1[j]) * (1 if q1[j] > r.q0[j] else -1)
            worst = max(worst, past)
    assert worst < 0.02                                    # never 0.02 rad past the end point


def test_the_gripper_pulses_close_the_simulated_gripper(rig):
    r = rig
    results = r.drv.run(1.5, cmd_fn=ramp_cmd(r.q0, r.q0, 1.0, grip=0.02, force=8.0))
    assert all(rc == hd.HW_OK for rc, _ in results)
    assert abs(r.plant.state().grip_m - 0.02) < 0.003
    assert not results[-1][1].flags & F_GRIP_CONTACT       # closed on nothing: no contact


def test_a_closing_gripper_held_by_an_obstacle_is_reported_as_contact(rig):
    """The plant says the pads touch an object; the emulated servo then cannot close, loads up and
    stops, and the driver must report contact. The contact is forced through the plant's own
    contact test, because no object sits between the pads at the park pose."""
    r = rig
    r.drv.run(0.3, cmd_fn=ramp_cmd(r.q0, r.q0, 1.0, grip=0.025, force=8.0))   # closing, moving
    r.plant._gripping = lambda: True
    results = r.drv.run(0.6, cmd_fn=lambda t: hd.cmd(r.q0, grip_m=0.025, force_n=8.0,
                                                     tick=300 + int(round(t * 1000))))
    assert all(rc == hd.HW_OK for rc, _ in results)
    assert results[-1][1].flags & F_GRIP_CONTACT
    assert r.sink.contact


if __name__ == "__main__":
    sys.exit(pytest.main([__file__, "-q"]))
