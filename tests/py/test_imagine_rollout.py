"""Imagination (P1-5), the host half: host/plant/imagine.py answers the request that
qnx/imagine/imagine.c writes, and the C verdict reads the answer.

What is checked, and where it ran:
  1. The wire layout: the struct format strings of the module are the ones imagine.h documents,
     and their sizes are the ones the C _Static_asserts pin.
  2. The physics, on requests built here: what stays put, what topples, what falls off an edge,
     what rolls, that a neighbour measured a little into its support does not count as moved,
     that a neighbour that is hit does, and that the same request gives the same numbers.
  3. The refusals of the service: every malformed request gets EINVAL and its own req_id back; an
     engine failure gets EIO; nothing raises.
  4. C and Python against each other: tests/py/imagine_shim.c is built with the REAL imagine.c;
     it writes a request for a named scenario, this module answers it, and the C code judges the
     answer. This is the only check that the two sides read the same bytes the same way.

The numbers are HOST numbers (MuJoCo on this laptop). Nothing here ran on QNX, and nothing says
how long a rollout takes there.
"""
import errno
import math
import re
import shutil
import struct
import subprocess
from pathlib import Path

import pytest

import cfg
import imagine as im

ROOT = cfg.REPO
HEADER = (ROOT / "qnx" / "imagine" / "imagine.h").read_text()
FLAT = (1.0, 0.0, 0.0, 0.0)


def tilted(deg, axis=1):
    a = math.radians(deg) / 2
    q = [math.cos(a), 0.0, 0.0, 0.0]
    q[1 + axis] = math.sin(a)
    return tuple(q)


def box(p, half, q=FLAT):
    return {"p": p, "q": q, "half": half}


def body(shape, size, p, q=FLAT, mass=0.1, ident=1):
    return {"shape": shape, "id": ident, "size": size, "p": p, "q": q, "mass": mass}


def pack_request(statics, bodies, friction=0.9, sim_s=1.5, req_id=5, dst_id=3, type_=None,
                 version=None, n_static=None, n_bodies=None):
    """A wfs_msg_imagine_req_t as bytes, the way imagine.h lays it out."""
    flat = [0.0] * (10 * im.MAX_STATIC)
    for i, s in enumerate(statics):
        flat[10 * i: 10 * i + 10] = [*s["p"], *s["q"], *s["half"]]
    rows = []
    for i in range(im.MAX_BODIES):
        if i < len(bodies):
            b = bodies[i]
            rows += [b["shape"], b["id"], *b["size"], *b["p"], *b["q"], b["mass"]]
        else:
            rows += [0, 0] + [0.0] * 11
    return struct.pack(
        im.REQ_FMT, im.MSG_REQ if type_ is None else type_,
        im.IPC_VERSION if version is None else version, req_id,
        len(statics) if n_static is None else n_static,
        len(bodies) if n_bodies is None else n_bodies, dst_id, 0, friction, sim_s, *flat, *rows)


def roll(statics, bodies, **kw):
    return im.rollout(im.parse_request(pack_request(statics, bodies, **kw)))


TABLE = box((0.0, 0.0, -0.01), (0.2, 0.2, 0.01))        # its top is at z = 0


# ---- 1. layout -------------------------------------------------------------------------------

def test_formats_are_the_ones_the_header_documents():
    fmts = re.findall(r"Python struct format: '([^']+)'", HEADER)
    assert im.REQ_FMT in fmts
    assert im.REPLY_FMT in fmts
    assert im.REQ_SIZE == 1384 and im.REPLY_SIZE == 312       # the C _Static_asserts
    assert struct.calcsize("<10d") == 80 and struct.calcsize("<II11d") == 96
    assert im.struct.calcsize("<HHIIIIIdd") == 40              # where box[0] starts, offsetof
    assert (im.MSG_REQ, im.MSG_REPLY) == (0x0444, 0x0445)
    assert im.IPC_VERSION == 2                                  # ipc.h v2 (judge request, 88 B)


def test_the_limits_are_read_from_the_header_not_typed_here():
    h = cfg.load(ROOT / "qnx" / "imagine" / "imagine.h")
    assert (im.MAX_STATIC, im.MAX_BODIES) == (h["WFS_IMAGINE_MAX_STATIC"],
                                              h["WFS_IMAGINE_MAX_BODIES"])
    assert im.SETTLE_S == h["WFS_IMAGINE_SETTLE_S"] and im.CATCH_M == h["WFS_IMAGINE_CATCH_M"]


# ---- 2. physics ------------------------------------------------------------------------------

def test_a_part_set_down_flat_stays_where_it_is():
    (m, t, d, v), = roll([TABLE], [body(0, (0.06, 0.06, 0.04), (0, 0, 0.02))])
    assert m < 1e-3 and t < 0.01 and abs(d) < 1e-3 and v < 1e-2


def test_a_tall_post_standing_centred_stays_up():
    (m, t, d, v), = roll([TABLE], [body(0, (0.02, 0.02, 0.12), (0, 0, 0.06))])
    assert m < 1e-3 and t < 0.01 and abs(d) < 1e-3


def test_a_cylinder_stands():
    (m, t, d, v), = roll([TABLE], [body(1, (0.03, 0.03, 0.04), (0, 0, 0.02))])
    assert m < 1e-3 and t < 0.01 and abs(d) < 1e-3


def test_a_post_set_down_leaning_topples_and_lowers_its_centre():
    (m, t, d, v), = roll([TABLE], [body(0, (0.02, 0.02, 0.14), (0, 0, 0.07), tilted(20))])
    assert t > 0.175 * 4                    # far past the 10 degree limit
    assert 0.03 < d <= 0.14                 # lowered, by less than its own height: a topple
    assert v < 0.05                         # and it has come to rest


def test_a_part_with_its_centre_past_the_edge_falls_to_the_catch_plane():
    (m, t, d, v), = roll([TABLE], [body(0, (0.04, 0.04, 0.04), (0.215, 0, 0.02))])
    assert d > im.CATCH_M * 0.8             # it ended on the catch plane, under the table
    assert d > 0.04                         # more than its own height: a fall, not a topple


def test_a_sphere_on_a_flat_support_stays_and_on_a_slope_rolls():
    (m, t, d, v), = roll([TABLE], [body(2, (0.02, 0.02, 0.02), (0, 0, 0.02))])
    assert m < 1e-3 and t == 0.0 and v < 1e-2
    slope = box((0, 0, -0.01), (0.4, 0.2, 0.01), tilted(8))
    (m, t, d, v), = roll([slope], [body(2, (0.02, 0.02, 0.02), (0, 0, 0.02))])
    assert m > 0.1                          # it rolled away
    assert t == 0.0                         # whatever its own rolling did to its axes


def test_a_tote_holds_what_is_set_down_in_it():
    hx, hy, d, t = 0.15, 0.10, 0.10, 0.01
    tote = [box((0, 0, -d - t / 2), (hx, hy, t / 2)), box((hx - t / 2, 0, -d / 2), (t / 2, hy, d / 2)),
            box((-hx + t / 2, 0, -d / 2), (t / 2, hy, d / 2)),
            box((0, hy - t / 2, -d / 2), (hx - t, t / 2, d / 2)),
            box((0, -hy + t / 2, -d / 2), (hx - t, t / 2, d / 2))]
    (m, tl, dr, v), = roll(tote, [body(0, (0.06, 0.06, 0.04), (0, 0, -d + 0.02))])
    assert m < 1e-3 and tl < 0.01 and abs(dr) < 1e-3


def test_a_neighbour_a_little_into_its_support_is_not_moved_by_the_placement():
    # the nut's underside is 3 mm below the table top, as a camera can measure it
    res = roll([TABLE], [body(0, (0.06, 0.06, 0.04), (-0.1, 0, 0.02)),
                         body(0, (0.04, 0.04, 0.03), (0.1, 0, 0.012), ident=2)])
    m, t, d, v = res[1]
    assert m < 1e-3 and t < 0.01 and abs(d) < 1e-3


def test_a_topple_that_hits_a_neighbour_moves_it():
    res = roll([TABLE], [body(0, (0.02, 0.02, 0.14), (0, 0, 0.07), tilted(25), mass=1.0),
                         body(0, (0.04, 0.04, 0.10), (0.10, 0, 0.05), mass=0.02, ident=2)])
    assert res[0][1] > 0.175                # the post went over
    assert res[1][0] > 0.01 or res[1][1] > 0.10   # and the neighbour was disturbed


def test_a_rollout_is_repeatable():
    args = ([TABLE], [body(0, (0.02, 0.02, 0.14), (0, 0, 0.07), tilted(25), mass=1.0),
                      body(0, (0.04, 0.04, 0.10), (0.10, 0, 0.05), mass=0.02, ident=2)])
    assert roll(*args) == roll(*args)


def test_a_body_and_its_neighbours_come_back_in_request_order():
    res = roll([TABLE], [body(0, (0.06, 0.06, 0.04), (0, 0, 0.02)),
                         body(0, (0.04, 0.04, 0.03), (0.1, 0, 0.0151), ident=2),
                         body(2, (0.02, 0.02, 0.02), (-0.1, 0, 0.02), ident=3)])
    assert len(res) == 3 and all(len(r) == 4 for r in res)


def test_friction_changes_the_outcome_as_it_should():
    # a block on a slope of 25 degrees: friction 0.9 holds it (tan 25 = 0.47), 0.2 does not
    slope = box((0, 0, -0.01), (0.5, 0.2, 0.01), tilted(25))
    rest = body(0, (0.06, 0.06, 0.04), (0.0, 0.0, 0.0232), tilted(25), mass=0.2)
    held, = roll([slope], [rest], friction=0.9)
    slid, = roll([slope], [rest], friction=0.2)
    assert held[0] < 0.01 and slid[0] > 0.1


# ---- 3. the service --------------------------------------------------------------------------

GOOD = pack_request([TABLE], [body(0, (0.06, 0.06, 0.04), (0, 0, 0.02))], req_id=41)


def test_answer_echoes_the_request_and_counts_the_bodies():
    req_id, err, t_sim, res = im.parse_reply(im.answer(GOOD))
    assert (req_id, err, t_sim) == (41, 0, 1.5)
    assert len(res) == 1
    assert len(im.answer(GOOD)) == im.REPLY_SIZE


@pytest.mark.parametrize("name,buf", [
    ("empty", b""),
    ("short", GOOD[:-1]),
    ("long", GOOD + b"\0"),
    ("not a request", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05))], type_=0x0445)),
    ("other version", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05))], version=im.IPC_VERSION - 1)),
    ("no body", pack_request([TABLE], [], n_bodies=0)),
    ("too many bodies", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05))],
                                     n_bodies=im.MAX_BODIES + 1)),
    ("too many statics", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05))],
                                      n_static=im.MAX_STATIC + 1)),
    ("friction zero", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05))], friction=0.0)),
    ("friction huge", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05))], friction=50.0)),
    ("friction nan", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05))],
                                  friction=float("nan"))),
    ("run of zero", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05))], sim_s=0.0)),
    ("run too long", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05))],
                                  sim_s=im.SIM_MAX_S + 0.1)),
    ("position nan", pack_request([TABLE], [body(0, (.1, .1, .1), (float("nan"), 0, .05))])),
    ("position far", pack_request([TABLE], [body(0, (.1, .1, .1), (1e6, 0, .05))])),
    ("no attitude", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05), q=(0, 0, 0, 0))])),
    ("unknown shape", pack_request([TABLE], [body(7, (.1, .1, .1), (0, 0, .05))])),
    ("no size", pack_request([TABLE], [body(0, (.1, 0.0, .1), (0, 0, .05))])),
    ("no mass", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05), mass=0.0)])),
    ("heavy", pack_request([TABLE], [body(0, (.1, .1, .1), (0, 0, .05), mass=1e4)])),
    ("static without size", pack_request([box((0, 0, 0), (0.1, 0.0, 0.1))],
                                         [body(0, (.1, .1, .1), (0, 0, .05))])),
    ("static nan", pack_request([box((0, float("nan"), 0), (0.1, 0.1, 0.1))],
                                [body(0, (.1, .1, .1), (0, 0, .05))])),
])
def test_a_request_that_is_not_a_placement_gets_einval_and_its_own_id(name, buf):
    req_id, err, t_sim, res = im.parse_reply(im.answer(buf))
    assert err == errno.EINVAL, name
    assert res == [] and t_sim == 0.0
    if len(buf) >= 8:
        assert req_id == struct.unpack_from("<HHI", buf)[2]
    else:
        assert req_id == 0


def test_the_engine_failing_is_eio_and_a_diverged_run_is_eio(monkeypatch):
    def broken(req):
        raise im.mujoco.FatalError("the engine gave up")

    monkeypatch.setattr(im, "rollout", broken)
    assert im.parse_reply(im.answer(GOOD))[:2] == (41, errno.EIO)
    monkeypatch.setattr(im, "rollout", lambda req: [(0.0, float("nan"), 0.0, 0.0)])
    assert im.parse_reply(im.answer(GOOD))[:2] == (41, errno.EIO)


def test_a_reply_that_is_not_one_is_refused_by_the_reader():
    ok = im.make_reply(1, 0, [(0.0, 0.0, 0.0, 0.0)], 1.5)
    with pytest.raises(ValueError):
        im.parse_reply(ok[:-1])
    with pytest.raises(ValueError):
        im.parse_reply(struct.pack("<H", 1) + ok[2:])


def test_the_biggest_request_is_answered():
    ring = [body(0, (0.03, 0.03, 0.03), (0.08 * math.cos(a), 0.08 * math.sin(a), 0.0151), ident=i)
            for i, a in enumerate(2 * math.pi * k / 8 for k in range(8))]
    buf = pack_request([TABLE] * im.MAX_STATIC,
                       [body(0, (0.02, 0.02, 0.02), (0, 0, 0.0101), ident=99)] + ring)
    assert im.parse_reply(im.answer(buf))[1:2] == (0,)
    assert len(im.parse_reply(im.answer(buf))[3]) == im.MAX_BODIES


# ---- 4. the C side and the Python side against each other ------------------------------------

SHIM_SOURCES = ["tests/py/imagine_shim.c", "qnx/imagine/imagine.c", "qnx/referee/stability.c",
                "qnx/referee/why.c"]


@pytest.fixture(scope="module")
def shim(tmp_path_factory):
    if shutil.which("gcc") is None:
        pytest.skip("needs gcc")
    exe = tmp_path_factory.mktemp("imagine") / "imagine_shim.exe"
    cmd = ["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-Iqnx/common",
           "-Itests/unit", "-o", str(exe), *SHIM_SOURCES, "-lm"]
    done = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    assert done.returncode == 0, done.stderr
    return exe


def run_shim(shim, *args):
    done = subprocess.run([str(shim), *map(str, args)], capture_output=True, text=True)
    assert done.returncode == 0, done.stderr
    return dict(line.split("=", 1) for line in done.stdout.splitlines() if "=" in line), done.stdout


def through_the_service(shim, tmp_path, scenario):
    """C builds the request, Python answers it, C judges the answer. Returns (request, reply
    results, C's verdict as a dict, the sentence)."""
    req_file, rp_file = tmp_path / "req.bin", tmp_path / "rp.bin"
    out, _ = run_shim(shim, "build", scenario, req_file)
    assert out["build"] == "0"
    raw = req_file.read_bytes()
    assert len(raw) == im.REQ_SIZE
    reply = im.answer(raw)
    rp_file.write_bytes(reply)
    verdict, text = run_shim(shim, "judge", scenario, req_file, rp_file)
    why = text.split("why=", 1)[1] if "why=" in text else ""
    return im.parse_request(raw), im.parse_reply(reply), verdict, why


def test_c_writes_what_python_reads(shim, tmp_path):
    req, (req_id, err, t_sim, res), _, _ = through_the_service(shim, tmp_path, "flat")
    assert req["req_id"] == 77 and req_id == 77 and err == 0
    assert req["dst_id"] == 4                       # W_BENCH
    assert len(req["statics"]) == 1 and req["statics"][0]["half"][:2] == [0.25, 0.20]
    assert req["friction"] == cfg.load(ROOT / "qnx" / "imagine" / "imagine.h")["WFS_IMAGINE_FRICTION"]
    assert req["sim_s"] == 1.5 and t_sim == 1.5
    assert [b["id"] for b in req["bodies"]] == [10, 30]   # the gear, then the bolt on the bench
    assert req["bodies"][0]["size"] == [0.06, 0.06, 0.04]
    assert req["bodies"][0]["mass"] == pytest.approx(0.2)


def test_a_part_set_down_flat_is_approved_end_to_end(shim, tmp_path):
    _, _, verdict, _ = through_the_service(shim, tmp_path, "flat")
    assert verdict["result"] == "0" and verdict["err"] == "0" and verdict["check"] == ""


def test_a_leaning_post_is_refused_as_tipping_over(shim, tmp_path):
    _, (_, _, _, res), verdict, why = through_the_service(shim, tmp_path, "leaning")
    assert verdict["result"] == "1" and verdict["err"] == str(errno.ENOSPC)
    assert verdict["check"] == "stability"
    assert why.startswith("bolt would tip over on bench. A simulated placement tilted it ")
    assert why.endswith(" degrees.\n")


def test_a_part_past_the_edge_is_refused_as_falling_off(shim, tmp_path):
    _, _, verdict, why = through_the_service(shim, tmp_path, "overhang")
    assert verdict["result"] == "1" and verdict["check"] == "stability"
    assert why.startswith("gear would fall off shelf. A simulated placement dropped it ")


def test_a_placement_that_shoves_a_neighbour_is_refused_for_it(shim, tmp_path):
    req, (_, _, _, res), verdict, why = through_the_service(shim, tmp_path, "crowded")
    assert [b["id"] for b in req["bodies"]] == [10, 20, 30]   # the nut, 3 cm off, comes first
    assert res[1][0] > 0.01                          # the nut was pushed out of the way
    assert res[0][0] < 0.02 and res[0][1] < 0.175    # while the gear itself stayed
    assert verdict["result"] == "1" and verdict["check"] == "stability"
    assert why == "Placing gear on bench would disturb nut in a simulated placement.\n"


def test_the_risk_of_each_scenario_is_what_the_service_is_for(shim):
    flat, _ = run_shim(shim, "risk", "flat")
    leaning, _ = run_shim(shim, "risk", "leaning")
    overhang, _ = run_shim(shim, "risk", "overhang")
    assert flat["risk"] == "0"                       # an ordinary part is not sent
    assert int(leaning["risk"]) & 0x01               # IMAGINE_RISK_THIN
    assert int(overhang["risk"]) & 0x02              # IMAGINE_RISK_EDGE
