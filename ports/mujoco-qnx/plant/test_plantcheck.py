"""Checks for the pose parts of plantcheck.py and their agreement with pose_msg.h.

    python -m pytest ports/mujoco-qnx/plant/test_plantcheck.py

Needs only the standard library and host/plant/bridges.py (no mujoco, no plant running).
"""
import math
import re
import struct
import sys
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import plantcheck as pc  # noqa: E402

HEADER = (HERE / "pose_msg.h").read_text()


def test_formats_and_type_code_match_the_header():
    code = re.search(r"WFS_MSG_POSE_REQ\s+\(WFS_MSG_BASE \+ (0x[0-9a-f]+)u\)", HEADER).group(1)
    assert 0x0400 + int(code, 16) == pc.MSG_POSE_REQ
    sizes = {m.group(1): int(m.group(2))
             for m in re.finditer(r"sizeof\((wfs_pose_\w+)\) == (\d+)", HEADER)}
    assert struct.calcsize(pc.POSE_REQ_FMT) == sizes["wfs_pose_req_t"] == 40
    assert struct.calcsize(pc.POSE_REPLY_FMT) == sizes["wfs_pose_reply_t"] == 72
    assert re.search(r"WFS_POSE_NAME_LEN\s+32\b", HEADER)


def reply(req_id=7, err=0, tick=5, pos=(1.0, 2.0, 3.0), quat=(1.0, 0.0, 0.0, 0.0),
          typ=pc.MSG_POSE_REQ | pc.MSG_REPLY_BIT, ver=pc.bridges.IPC_VERSION):
    return struct.pack(pc.POSE_REPLY_FMT, typ, ver, req_id, err, tick, *pos, *quat)


def test_request_layout():
    raw = pc.pose_request("gear", 9)
    typ, ver, rid, name = struct.unpack(pc.POSE_REQ_FMT, raw)
    assert (typ, ver, rid) == (pc.MSG_POSE_REQ, pc.bridges.IPC_VERSION, 9)
    assert name == b"gear" + b"\0" * 28


def test_reply_round_trip():
    assert pc.pose_unpack(reply(), 7) == (0, 5, (1.0, 2.0, 3.0), (1.0, 0.0, 0.0, 0.0))
    assert pc.pose_unpack(reply(err=2), 7)[0] == 2


@pytest.mark.parametrize("raw", [reply(req_id=8), reply(ver=99), reply(typ=0x0444), reply()[:-1]])
def test_reply_that_is_not_ours_is_refused(raw):
    with pytest.raises(SystemExit):
        pc.pose_unpack(raw, 7)


def test_quat_angle_of_a_known_rotation():
    half = 0.05
    about_z = (math.cos(half), 0.0, 0.0, math.sin(half))
    assert pc.quat_angle(about_z, (1.0, 0.0, 0.0, 0.0)) == pytest.approx(0.1, rel=1e-12)
    assert pc.quat_angle(about_z, about_z) == 0.0
    assert pc.quat_angle(about_z, tuple(-c for c in about_z)) == pytest.approx(0.0, abs=1e-12)


def test_compare_poses_reports_distance_and_rotation(tmp_path, capsys):
    a, b = tmp_path / "a.txt", tmp_path / "b.txt"
    a.write_text(pc.pose_line("gear", 2800, (0.0, 0.0, 0.2), (1.0, 0.0, 0.0, 0.0)) + "\n")
    b.write_text(pc.pose_line("gear", 2800, (0.0003, 0.0004, 0.2), (1.0, 0.0, 0.0, 0.0)) + "\n")
    pc.compare_poses(str(a), str(b))
    out = capsys.readouterr().out
    assert "|d| 5.000e-04 m" in out and "rotation difference 0.000e+00 rad" in out
