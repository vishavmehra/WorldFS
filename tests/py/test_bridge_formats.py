"""Wire formats match qnx/common/ipc.h, round-trip, and survive a UDP and a TCP exchange."""
import io
import re
import socket
import struct
import time

import numpy as np
import pytest
from PIL import Image

import bridges
import cfg
import plant

IPC_H = (cfg.REPO / "qnx" / "common" / "ipc.h").read_text()
SIZES = {"wfs_arm_state_t": bridges.ARM_STATE_SIZE, "wfs_arm_cmd_t": bridges.ARM_CMD_SIZE,
         "wfs_frame_hdr_t": bridges.FRAME_HDR_SIZE}
FORMATS = {"wfs_arm_state_t": bridges.ARM_STATE_FMT, "wfs_arm_cmd_t": bridges.ARM_CMD_FMT,
           "wfs_frame_hdr_t": bridges.FRAME_HDR_FMT}


def _defines(text):
    """Integer #defines of a C header, with simple (NAME + 0x40u) expressions evaluated."""
    raw = dict(re.findall(r"^#define\s+(\w+)\s+(\S.*?)\s*(?:/\*.*)?$", text, re.M))
    out = {}
    for name, expr in raw.items():
        expr = re.sub(r"\b(0x[0-9a-fA-F]+|\d+)[uUlL]+\b", r"\1", expr)
        try:
            out[name] = eval(expr, {"__builtins__": {}}, out)
        except Exception:   # not an integer expression (a function-like macro, a string)
            continue
    return out


@pytest.mark.parametrize("name", SIZES)
def test_struct_size_matches_ipc_h(name):
    pinned = int(re.search(rf"sizeof\({name}\)\s*==\s*(\d+)", IPC_H).group(1))
    assert struct.calcsize(FORMATS[name]) == pinned == SIZES[name]


@pytest.mark.parametrize("name", FORMATS)
def test_struct_format_matches_the_one_quoted_in_ipc_h(name):
    # (?:(?!...).)*? keeps the match inside one struct instead of running into the next
    quoted = re.search(rf"Python struct format: '([^']+)'\s*\*/\s*typedef struct \{{"
                       rf"(?:(?!Python struct format).)*?\}} {name};", IPC_H, re.S).group(1)
    assert quoted == FORMATS[name]


def test_constants_match_ipc_h():
    d = _defines(IPC_H)
    assert bridges.IPC_VERSION == d["WFS_IPC_VERSION"] == 2
    assert bridges.MSG_ARM_STATE == d["WFS_MSG_ARM_STATE"] == 0x0440
    assert bridges.MSG_ARM_CMD == d["WFS_MSG_ARM_CMD"] == 0x0441
    assert bridges.FRAME_MAGIC == d["WFS_FRAME_MAGIC"]
    assert (bridges.ENC_JPEG, bridges.ENC_DEPTH_PNG16, bridges.ENC_DEPTH_RAW16) == (
        d["WFS_FRAME_ENC_JPEG"], d["WFS_FRAME_ENC_DEPTH_PNG16"], d["WFS_FRAME_ENC_DEPTH_RAW16"])
    assert (bridges.F_ENABLED, bridges.F_BRAKED, bridges.F_FAULT, bridges.F_GRIP_CONTACT,
            bridges.F_REJECTED) == tuple(d[f"WFS_ARM_F_{n}"] for n in (
                "ENABLED", "BRAKED", "FAULT", "GRIP_CONTACT", "REJECTED"))
    assert (bridges.MODE_TORQUE, bridges.MODE_POSITION) == (
        d["WFS_ARM_MODE_TORQUE"], d["WFS_ARM_MODE_POSITION"])
    assert bridges.NJOINTS == cfg.get("WFS_ARM_NJOINTS")


def test_cmd_and_state_round_trip():
    cmd = bridges.ArmCmd(9, bridges.MODE_TORQUE, (1, -2, 3, -4, 5, -6, 7), 0.031, 12.5, req_id=77)
    raw = cmd.pack()
    assert len(raw) == 88 and struct.unpack_from("<HH", raw) == (0x0441, 2)
    assert bridges.ArmCmd.unpack(raw) == cmd
    st = bridges.ArmState(5, 0x9, tuple(range(7)), tuple(range(10, 17)), tuple(range(20, 27)),
                          0.0625, req_id=77)
    raw = st.pack()
    assert len(raw) == 192 and struct.unpack_from("<HH", raw) == (0x0440, 2)
    assert bridges.ArmState.unpack(raw) == st


@pytest.mark.parametrize("mutate", ["short", "type", "version", "mode", "nan"])
def test_bad_cmd_is_refused(mutate):
    raw = bytearray(bridges.ArmCmd(val=(0.0,) * 7).pack())
    if mutate == "short":
        raw = raw[:-1]
    elif mutate == "type":
        struct.pack_into("<H", raw, 0, 0x0440)
    elif mutate == "version":
        struct.pack_into("<H", raw, 2, 1)   # a peer still speaking version 1
    elif mutate == "mode":
        struct.pack_into("<I", raw, 12, 5)   # mode follows hdr(8) and tick(4)
    else:
        struct.pack_into("<d", raw, 24, float("nan"))
    with pytest.raises(ValueError):
        bridges.ArmCmd.unpack(bytes(raw))


def test_frame_round_trip_and_length_check():
    jpeg, depth = b"\xff\xd8jpegbytes", b"\x01\x00\x02\x00"
    raw = bridges.pack_frame(3, 123456789, 4, 2, (1.5, 2.5, 3.5, 4.5),
                             ((0.1, 0.2, 0.3), (0.0, 1.0, 0.0, 0.0)), jpeg, depth)
    assert raw[:4] == b"WFSF"
    f = bridges.unpack_frame(raw)
    assert (f["seq"], f["t_ns"], f["width"], f["height"]) == (3, 123456789, 4, 2)
    assert f["encoding"] == bridges.ENC_JPEG | bridges.ENC_DEPTH_RAW16
    assert f["intrinsics"] == (1.5, 2.5, 3.5, 4.5)
    assert f["pose"] == ((0.1, 0.2, 0.3), (0.0, 1.0, 0.0, 0.0))
    assert (f["jpeg"], f["depth"]) == (jpeg, depth)
    with pytest.raises(ValueError):
        bridges.unpack_frame(raw + b"x")


@pytest.fixture
def world():
    p = plant.Plant(cfg.REPO / "data" / "warehouse_scene.xml", settle_s=0.05)
    client = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    client.bind(("127.0.0.1", 0))
    client.settimeout(2.0)
    link = bridges.ArmLink("127.0.0.1", 0, client.getsockname()[1])
    yield p, link, client
    link.close()
    client.close()


def test_udp_exchange_in_lockstep(world):
    p, link, client = world
    to_plant = ("127.0.0.1", link.port)
    assert not plant.lockstep_once(p, link, timeout=0.05) and p.tick == 0   # no command, no tick
    client.sendto(b"garbage", to_plant)   # not trusted: counted and dropped
    for i in range(1, 6):
        cmd = bridges.ArmCmd(tick=i, mode=bridges.MODE_POSITION, val=plant.HOME_Q,
                             grip_target_m=0.08, grip_force_n=20.0, req_id=100 + i)
        client.sendto(cmd.pack(), to_plant)
        assert plant.lockstep_once(p, link, timeout=2.0)
        st = bridges.ArmState.unpack(client.recvfrom(2048)[0])
        assert (st.tick, st.req_id) == (i, 100 + i) == (p.tick, 100 + i)
        assert st.flags & bridges.F_ENABLED
        assert np.allclose(st.q, plant.HOME_Q, atol=0.02)
    assert link.bad == 1


def test_frame_over_tcp(world):
    p, _, _ = world
    server = bridges.FrameServer("127.0.0.1", 0)
    try:
        c = socket.create_connection(("127.0.0.1", server.port), timeout=5)
        for _ in range(100):
            if server.client_count():
                break
            time.sleep(0.02)
        plant.FramePump(p, server).tick()   # sim time 0: the first frame is due
        head = b""
        while len(head) < bridges.FRAME_HDR_SIZE:
            head += c.recv(bridges.FRAME_HDR_SIZE - len(head))
        color_len, depth_len = struct.unpack_from("<II", head, 24)
        body = b""
        while len(body) < color_len + depth_len:
            body += c.recv(color_len + depth_len - len(body))
        f = bridges.unpack_frame(head + body)
        w, h = cfg.get("WFS_CAM_W"), cfg.get("WFS_CAM_H")
        assert (f["width"], f["height"], f["seq"], f["t_ns"]) == (w, h, 0, 0)
        assert Image.open(io.BytesIO(f["jpeg"])).size == (w, h)
        assert len(f["depth"]) == w * h * 2
        c.close()
    finally:
        server.close()
