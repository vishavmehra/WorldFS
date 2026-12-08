"""The hold-margin rig (grip_margin.py) measures what it says: the force limit the plant is given
is the normal force the object sees, per finger, and a trial is repeatable. The margin numbers
themselves are printed by `python tests/py/grip_margin.py`; they are not asserted here because
they move with the plant's friction."""
import pytest

import grip_margin


@pytest.fixture(scope="module")
def rig():
    return grip_margin.Rig()


@pytest.mark.parametrize("force_n", [8.0, 20.0])
def test_the_force_limit_is_the_normal_force_on_the_object(rig, force_n):
    held, slip_m, normal_n = rig.trial(0.1, force_n, 0.0)
    assert normal_n == pytest.approx(force_n, rel=0.05)
    assert held and slip_m < grip_margin.SLIP_LIMIT_M


def test_a_trial_gives_the_same_answer_twice(rig):
    assert rig.trial(1.0, 8.0, 0.0) == rig.trial(1.0, 8.0, 0.0)
