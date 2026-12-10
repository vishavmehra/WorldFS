"""The plant's door and switch commands (host/plant/actuate_cmd.py): a command that is applied
changes the simulated scene, a command that is refused changes nothing, and the messages are the
ones qnx/referee/actuate_msg.h proposes.

"Changes the scene" is read off the model and data after the plant has stepped, never off the
reply: the reply carries what the plant measured at that moment, and a door that was told to open
has not moved yet. "Changes nothing" is checked bit for bit: the arrays a command could touch are
compared before and after, and a second world that never saw the refused datagram is stepped the
same number of ticks and must end in exactly the same state (MuJoCo is deterministic).
"""
import ctypes
import hashlib
import os
import shutil
import socket
import struct
import subprocess
import tempfile
import time
from ctypes import c_int, c_size_t
from pathlib import Path

import mujoco
import numpy as np
import pytest

import actuate
import actuate_cmd as ac
import bridges
import cfg
import plant
import worlds

ROOT = cfg.REPO
KITCHEN = worlds.out_path("kitchen")
IDS = {"cabinet": 3, "lamp": 9, "mixer": 11}
DOOR, POWER = actuate.KIND_DOOR, actuate.KIND_POWER


@pytest.fixture
def kit():
    return actuate.Cell(KITCHEN)


@pytest.fixture
def port(kit):
    return ac.CommandPort(kit.acts, IDS)


def ask(p, kind, target, state, req=1, **kw):
    return ac.unpack_reply(p.handle(ac.pack_cmd(req, target, kind, state, **kw)))


def bits(cell):
    """Everything a command could have touched."""
    m, d = cell.model, cell.data
    return [d.ctrl.copy(), d.qpos.copy(), d.qvel.copy(), m.light_active.copy(), m.geom_rgba.copy()]


def same(a, b):
    return all(np.array_equal(x, y) for x, y in zip(a, b))


def rgb_sum(cell):
    gid = mujoco.mj_name2id(cell.model, mujoco.mjtObj.mjOBJ_GEOM, "lamp_bulb")
    return float(cell.model.geom_rgba[gid][:3].sum())


def seconds(cell, s):
    cell.step(round(s / cell.dt))


# ---- the layouts are the header's ------------------------------------------------------------

@pytest.fixture(scope="module")
def hdr():
    if shutil.which("gcc") is None:
        pytest.skip("needs gcc")
    inc = [ROOT / "qnx" / "common", ROOT / "qnx" / "referee"]
    shim = ROOT / "tests" / "py" / "actuate_msg_shim.c"
    h = hashlib.sha256(shim.read_bytes())
    for d in inc:
        for f in sorted(d.glob("*.h")):
            h.update(f.name.encode() + f.read_bytes())
    out = Path(tempfile.gettempdir()) / f"worldfs_actuate_msg_{h.hexdigest()[:16]}"
    path = out / ("msg.dll" if os.name == "nt" else "msg.so")
    if not path.is_file():
        out.mkdir(parents=True, exist_ok=True)
        tmp = out / f"build_{os.getpid()}{path.suffix}"
        cmd = ["gcc", "-shared", "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror"]
        cmd += ["-static-libgcc"] if os.name == "nt" else []
        cmd += [f"-I{d}" for d in inc] + ["-o", str(tmp), str(shim)]
        r = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
        assert r.returncode == 0, r.stderr[-3000:]
        os.replace(tmp, path)
    dll = ctypes.CDLL(str(path))
    dll.msg_size.restype = dll.msg_off.restype = c_size_t
    dll.msg_size.argtypes = dll.msg_off.argtypes = [c_int]
    dll.msg_const.argtypes = [c_int]
    return dll


def test_the_struct_formats_are_the_headers_sizes_and_offsets(hdr):
    calc = struct.calcsize
    assert (ac.HDR_SIZE, ac.CMD_SIZE, ac.REPLY_SIZE, ac.STATE_SIZE) == tuple(hdr.msg_size(i) for i in range(4))
    assert [calc(ac.HDR_FMT), calc(ac.HDR_FMT + "I"), calc(ac.HDR_FMT + "II")] == \
        [hdr.msg_off(i) for i in range(3)]
    assert [calc(ac.HDR_FMT), calc(ac.HDR_FMT + "i"), calc(ac.HDR_FMT + "iI"), calc(ac.HDR_FMT + "iII")] == \
        [hdr.msg_off(i) for i in range(3, 7)]
    assert calc(ac.HDR_FMT) == hdr.msg_off(7)
    assert calc(actuate.ACTUATORS_FMT) == hdr.msg_size(3) - hdr.msg_off(7)


def test_the_codes_and_error_numbers_are_the_headers(hdr):
    assert (ac.MSG_ACTUATE_CMD, ac.MSG_ACTUATE_STATE, ac.MSG_REPLY_BIT, ac.MSG_BASE) == \
        tuple(hdr.msg_const(i) for i in range(4))
    assert ac.IPC_VERSION == hdr.msg_const(4) == bridges.IPC_VERSION
    assert (ac.ENOENT, ac.EBUSY, ac.EINVAL) == tuple(hdr.msg_const(i) for i in (5, 6, 7))


def test_the_codes_are_not_the_arm_links(hdr):
    assert {ac.MSG_ACTUATE_CMD, ac.MSG_ACTUATE_STATE}.isdisjoint({bridges.MSG_ARM_STATE, bridges.MSG_ARM_CMD})


# ---- a command that is applied changes the scene -------------------------------------------

def test_an_open_command_opens_the_door_and_a_close_command_shuts_it(kit, port):
    a = kit.acts
    r = ask(port, DOOR, 3, actuate.DOOR_OPEN, req=17)
    assert r == ac.Reply(17, 0, 3, DOOR, actuate.DOOR_CLOSED)       # taken in, not yet moved
    assert a.door_state("cabinet") == actuate.DOOR_CLOSED
    seconds(kit, 3.0)
    assert a.door_state("cabinet") == actuate.DOOR_OPEN
    assert a.door_angle("cabinet") == pytest.approx(worlds.DOOR_OPEN_CMD_RAD, abs=0.05)
    assert ask(port, DOOR, 3, actuate.DOOR_CLOSED, req=18).err == 0
    seconds(kit, 3.0)
    assert a.door_state("cabinet") == actuate.DOOR_CLOSED
    assert a.door_angle("cabinet") < worlds.DOOR_CLOSED_RAD


def test_a_lamp_command_switches_the_light_and_the_bulb(kit, port):
    m = kit.model
    lid = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_LIGHT, "lamp_light")
    dim = rgb_sum(kit)
    assert m.light_active[lid] == 0
    r = ask(port, POWER, 9, actuate.POWER_ON)
    assert (r.err, r.state) == (0, actuate.POWER_ON)                # a lamp has no inertia
    assert m.light_active[lid] == 1 and rgb_sum(kit) > dim + 0.3
    seconds(kit, 0.5)
    assert m.light_active[lid] == 1
    assert ask(port, POWER, 9, actuate.POWER_OFF).err == 0
    assert m.light_active[lid] == 0 and rgb_sum(kit) == pytest.approx(dim)


def test_a_mixer_command_spins_the_turntable_up_and_down(kit, port):
    dof = kit.acts._spin["mixer"][0]
    r = ask(port, POWER, 11, actuate.POWER_ON)
    assert (r.err, r.state) == (0, actuate.POWER_OFF)               # told on, not yet turning
    assert float(kit.data.qvel[dof]) == 0.0
    seconds(kit, 4.0)
    assert kit.acts.power_state("mixer") == actuate.POWER_ON
    assert float(kit.data.qvel[dof]) == pytest.approx(worlds.SPIN_CMD_RAD_S, rel=0.3)
    assert ask(port, POWER, 11, actuate.POWER_OFF).err == 0
    seconds(kit, 6.0)
    assert kit.acts.power_state("mixer") == actuate.POWER_OFF
    assert abs(float(kit.data.qvel[dof])) < 0.2


def test_a_command_that_asks_for_what_is_already_so_is_taken_and_changes_nothing(kit, port):
    before = bits(kit)
    assert ask(port, DOOR, 3, actuate.DOOR_CLOSED).err == 0
    assert ask(port, POWER, 9, actuate.POWER_OFF).err == 0
    assert ask(port, POWER, 11, actuate.POWER_OFF).err == 0
    assert same(before, bits(kit))
    assert port.applied == 3 and port.refused == 0


def test_the_state_messages_follow_the_physics_not_the_commands(kit, port):
    first = ac.unpack_state(port.report_due())                      # the table, once, to begin with
    assert first == (0, {(3, DOOR): 0, (9, POWER): 0, (11, POWER): 0})
    assert port.report_due() is None                                # nothing owed while nothing changes
    ask(port, DOOR, 3, actuate.DOOR_OPEN, req=41)
    req, table = ac.unpack_state(port.report_due())                 # owed after a command, tagged with it
    assert req == 41 and table[(3, DOOR)] == actuate.DOOR_CLOSED
    seen = []
    for _ in range(round(4.0 / kit.dt)):
        kit.step()
        msg = port.report_due()
        if msg:
            req, table = ac.unpack_state(msg)
            assert req == 0                                         # no command behind it
            seen.append(table[(3, DOOR)])
    assert seen == [actuate.DOOR_MOVING, actuate.DOOR_OPEN]
    port.resend()
    assert ac.unpack_state(port.report_due())[1][(3, DOOR)] == actuate.DOOR_OPEN


# ---- a command that is refused changes nothing ---------------------------------------------

BAD_VERSION = ac.pack_cmd(5, 3, DOOR, actuate.DOOR_OPEN, version=ac.IPC_VERSION + 1)
GOOD = ac.pack_cmd(5, 3, DOOR, actuate.DOOR_OPEN)
REFUSED = [
    ("a kind that is neither", ac.pack_cmd(5, 3, 7, 1), ac.EINVAL),
    ("kind none", ac.pack_cmd(5, 3, 0, 1), ac.EINVAL),
    ("a door told it is moving", ac.pack_cmd(5, 3, DOOR, actuate.DOOR_MOVING), ac.EINVAL),
    ("a door told a state it does not have", ac.pack_cmd(5, 3, DOOR, 3), ac.EINVAL),
    ("a switch told a state it does not have", ac.pack_cmd(5, 9, POWER, 2), ac.EINVAL),
    ("a state of all ones", ac.pack_cmd(5, 9, POWER, 0xFFFFFFFF), ac.EINVAL),
    ("a version that is not this one", BAD_VERSION, ac.EINVAL),
    ("a datagram one byte too long", GOOD + b"\0", ac.EINVAL),
    ("a datagram cut short", GOOD[:20], ac.EINVAL),
    ("a header and nothing else", GOOD[:ac.HDR_SIZE], ac.EINVAL),
    ("a target that is nothing", ac.pack_cmd(5, 999, DOOR, actuate.DOOR_OPEN), ac.ENOENT),
    ("target zero", ac.pack_cmd(5, 0, POWER, actuate.POWER_ON), ac.ENOENT),
    ("a lamp told to open", ac.pack_cmd(5, 9, DOOR, actuate.DOOR_OPEN), ac.ENOENT),
    ("a door told to switch on", ac.pack_cmd(5, 3, POWER, actuate.POWER_ON), ac.ENOENT),
]


@pytest.mark.parametrize("raw,err", [(r, e) for _, r, e in REFUSED], ids=[n for n, _, _ in REFUSED])
def test_a_refused_command_is_answered_and_touches_nothing(kit, port, raw, err):
    before = bits(kit)
    r = ac.unpack_reply(port.handle(raw))
    assert (r.req_id, r.err) == (5, err)
    assert same(before, bits(kit))
    assert port.refused == 1 and port.applied == 0
    assert port.report_due() is not None                            # only the table owed at start
    assert port.report_due() is None                                # and the refusal owes no more


def test_every_refusal_leaves_the_world_as_if_it_had_never_been_asked(kit):
    ref = actuate.Cell(KITCHEN)
    port = ac.CommandPort(kit.acts, IDS)
    for k in (kit, ref):                                            # the same life in both, one door open
        k.acts.set_door("cabinet", True)
        seconds(k, 1.0)
    for _, raw, _ in REFUSED:
        port.handle(raw)
    assert port.applied == 0 and port.refused == len(REFUSED)
    for k in (kit, ref):
        seconds(k, 3.0)
    assert same(bits(kit), bits(ref))


def test_a_moving_door_refuses_a_new_command_and_goes_on_as_it_was(kit, port):
    ref = actuate.Cell(KITCHEN)
    for k in (kit, ref):
        k.acts.set_door("cabinet", True)
    for _ in range(3000):
        if kit.acts.door_state("cabinet") == actuate.DOOR_MOVING:
            break
        kit.step()
        ref.step()
    assert kit.acts.door_state("cabinet") == actuate.DOOR_MOVING
    before = bits(kit)
    r = ask(port, DOOR, 3, actuate.DOOR_CLOSED, req=23)
    assert r == ac.Reply(23, ac.EBUSY, 3, DOOR, actuate.DOOR_MOVING)
    assert same(before, bits(kit)) and kit.data.ctrl[kit.acts._door["cabinet"][1]] == worlds.DOOR_OPEN_CMD_RAD
    for k in (kit, ref):
        seconds(k, 3.0)
    assert same(bits(kit), bits(ref))
    assert kit.acts.door_state("cabinet") == actuate.DOOR_OPEN
    assert ask(port, DOOR, 3, actuate.DOOR_CLOSED).err == 0         # and once it has stopped it is taken


def test_a_switch_is_taken_while_the_door_moves(kit, port):
    kit.acts.set_door("cabinet", True)
    while kit.acts.door_state("cabinet") != actuate.DOOR_MOVING:
        kit.step()
    assert ask(port, POWER, 9, actuate.POWER_ON).err == 0


@pytest.mark.parametrize("raw", [b"", b"\x42", b"\x42\x04\x01\x00\x00", bridges.ArmCmd().pack(),
                                 struct.pack(ac.CMD_FMT, ac.MSG_ACTUATE_CMD | ac.MSG_REPLY_BIT, 1, 1, 3, 1, 1, 0),
                                 struct.pack(ac.HDR_FMT, ac.MSG_ACTUATE_STATE, 1, 1)],
                         ids=["empty", "one byte", "shorter than a header", "an arm command",
                              "a reply", "a state message"])
def test_what_is_not_a_command_gets_no_answer_and_touches_nothing(kit, port, raw):
    before = bits(kit)
    assert port.handle(raw) is None
    assert same(before, bits(kit))
    assert (port.dropped, port.refused, port.applied) == (1, 0, 0)


def test_two_doors_on_one_target_are_refused_when_the_port_is_built(kit):
    with pytest.raises(ValueError):
        ac.CommandPort(kit.acts, {"cabinet": 3, "lamp": 3, "mixer": 3})      # a door and a switch may share
    with pytest.raises(KeyError):
        ac.CommandPort(kit.acts, {"cabinet": 3, "lamp": 9})                  # a switch with no id


def test_ids_are_read_from_name_equals_number_lists():
    assert ac.parse_ids("cabinet=3, lamp=9,mixer=11") == IDS
    assert ac.parse_ids("") == {}
    for bad in ("cabinet", "cabinet=", "=3", "cabinet=0", "cabinet=-3", "cabinet=x", "a=1,a=2", "a=1.5"):
        with pytest.raises(ValueError):
            ac.parse_ids(bad)


# ---- over a socket -------------------------------------------------------------------------

@pytest.fixture
def link(kit, port):
    srv = ac.CommandSocket(port, port=0)
    clients = []

    def client():
        c = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        c.bind(("127.0.0.1", 0))
        c.settimeout(2.0)
        clients.append(c)
        return c

    yield srv, client
    srv.close()
    for c in clients:
        c.close()


def send(c, srv, raw):
    c.sendto(raw, ("127.0.0.1", srv.port))


def test_a_command_over_the_socket_opens_the_door_and_the_state_comes_back(kit, link):
    srv, client = link
    c = client()
    send(c, srv, ac.pack_cmd(31, 3, DOOR, actuate.DOOR_OPEN))
    assert srv.poll() == 1
    assert ac.unpack_reply(c.recv(2048)) == ac.Reply(31, 0, 3, DOOR, actuate.DOOR_CLOSED)
    assert ac.unpack_state(c.recv(2048))[1][(3, DOOR)] == actuate.DOOR_CLOSED
    seen = []
    for _ in range(round(4.0 / kit.dt)):                            # the loop a plant runs
        srv.poll()
        kit.step()
    c.settimeout(0.2)
    while True:
        try:
            seen.append(ac.unpack_state(c.recv(2048))[1][(3, DOOR)])
        except socket.timeout:
            break
    assert seen == [actuate.DOOR_MOVING, actuate.DOOR_OPEN]
    assert kit.acts.door_state("cabinet") == actuate.DOOR_OPEN


def test_a_refusal_over_the_socket_is_answered_and_the_scene_is_untouched(kit, link):
    srv, client = link
    c = client()
    before = bits(kit)
    send(c, srv, ac.pack_cmd(32, 999, DOOR, actuate.DOOR_OPEN))
    srv.poll()
    assert ac.unpack_reply(c.recv(2048)) == ac.Reply(32, ac.ENOENT, 999, DOOR, 0)
    assert same(before, bits(kit))


def test_a_new_sender_is_given_the_whole_table(kit, link):
    srv, client = link
    a, b = client(), client()
    send(a, srv, ac.pack_cmd(1, 9, POWER, actuate.POWER_ON))
    srv.poll()
    a.recv(2048)
    a.recv(2048)
    send(b, srv, ac.pack_cmd(2, 3, DOOR, actuate.DOOR_CLOSED))
    srv.poll()
    assert ac.unpack_reply(b.recv(2048)).req_id == 2
    assert ac.unpack_state(b.recv(2048))[1][(9, POWER)] == actuate.POWER_ON


def test_junk_gets_no_answer_and_does_not_hold_up_the_loop(kit, link):
    srv, client = link
    c = client()
    t0 = time.perf_counter()
    assert srv.poll() == 0                                          # nothing waiting: it returns
    assert time.perf_counter() - t0 < 0.5
    send(c, srv, b"\x00\x01\x02")
    assert srv.poll() == 1
    c.settimeout(0.2)
    with pytest.raises(socket.timeout):
        c.recv(2048)
    assert srv.peer is None                                         # a stranger is not a peer


def test_a_burst_is_taken_a_few_at_a_time(kit, link):
    srv, client = link
    c = client()
    for i in range(ac.MAX_PER_POLL + 5):
        send(c, srv, ac.pack_cmd(i, 9, POWER, i % 2))
    time.sleep(0.05)
    assert srv.poll() == ac.MAX_PER_POLL
    assert srv.poll() == 5


def test_a_sender_that_has_gone_does_not_stop_the_loop(kit, link):
    srv, client = link
    gone, c = client(), client()
    send(gone, srv, ac.pack_cmd(1, 9, POWER, actuate.POWER_ON))
    srv.poll()
    gone.close()
    send(c, srv, ac.pack_cmd(2, 9, POWER, actuate.POWER_OFF))
    srv.poll()                                                      # the answer to c, whatever happened to gone
    srv.poll()
    assert ac.unpack_reply(c.recv(2048)).req_id == 2


def test_the_plants_own_stepping_takes_commands_between_ticks_and_still_serves_its_arm():
    """The hook the plant's run loops need: poll the command socket, then step."""
    p = plant.Plant(KITCHEN)
    acts = actuate.ActuatorSet(p.model, p.data)
    acts.reset()
    srv = ac.CommandSocket(ac.CommandPort(acts, IDS), port=0)
    c = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    c.bind(("127.0.0.1", 0))
    c.settimeout(2.0)
    try:
        send(c, srv, ac.pack_cmd(1, 3, DOOR, actuate.DOOR_OPEN))
        send(c, srv, ac.pack_cmd(2, 11, POWER, actuate.POWER_ON))
        send(c, srv, ac.pack_cmd(3, 999, DOOR, actuate.DOOR_OPEN))
        p.apply_cmd(bridges.ArmCmd(mode=bridges.MODE_POSITION, val=plant.HOME_Q, grip_target_m=0.04,
                                   grip_force_n=cfg.get("WFS_ARM_GRIP_FORCE_N")))
        for _ in range(round(4.0 / p.dt)):
            srv.poll()
            p.step()
        assert [ac.unpack_reply(c.recv(2048)).err for _ in range(3)] == [0, 0, ac.ENOENT]
        assert acts.door_state("cabinet") == actuate.DOOR_OPEN
        assert acts.power_state("mixer") == actuate.POWER_ON
        assert np.abs(p.data.qpos[p.qadr] - plant.HOME_Q).max() < 0.05
        assert p.tick == round(4.0 / p.dt)
    finally:
        srv.close()
        c.close()
