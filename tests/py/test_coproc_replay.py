"""The coprocessor in replay mode: PING, LABEL and ASK from the stub cache (docs/prompts.md 7).

The server is started as a subprocess on 127.0.0.1 with an ephemeral port, the way a user runs it.
"""
import copy
import hashlib
import json
import os
import re
import socket
import subprocess
import sys
import threading
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
COPROC = ROOT / "host" / "coproc"
CACHE = ROOT / "data" / "cache"
sys.path.insert(0, str(COPROC))

import prompts  # noqa: E402
from replay import Cache, CacheError, valid_command  # noqa: E402

PNG = b"\x89PNG\r\n\x1a\nnot a real image"
PING_REPLY = "PONG replay rp1=1,rp3=1,rp4=1"


def start_server(*extra):
    """Starts server.py on an ephemeral loopback port. Returns (process, port)."""
    proc = subprocess.Popen([sys.executable, str(COPROC / "server.py"), "--port", "0", *extra],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    watchdog = threading.Timer(20, proc.kill)   # a server that never announces itself
    watchdog.start()
    line = proc.stdout.readline()
    watchdog.cancel()
    m = re.match(r"LISTENING 127\.0\.0\.1:(\d+) mode=replay", line)
    if not m:
        proc.kill()
        pytest.fail(f"server did not start: {line!r}")
    return proc, int(m.group(1))


def stop(proc):
    proc.terminate()
    proc.wait(timeout=10)
    proc.stdout.close()


class Client:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.f = self.sock.makefile("rb")

    def send(self, data):
        self.sock.sendall(data if isinstance(data, bytes) else data.encode("ascii"))

    def line(self):
        return self.f.readline().decode("ascii").rstrip("\n")

    def closed(self):
        return self.f.readline() == b""

    def close(self):
        self.f.close()
        self.sock.close()


@pytest.fixture(scope="module")
def port():
    proc, p = start_server()
    yield p
    stop(proc)


@pytest.fixture
def cli(port):
    c = Client(port)
    yield c
    c.close()


def label_req(ident, shape, color, png=PNG, sizes="0.060 0.060 0.020"):
    return f"LABEL {ident} {shape} {sizes} {color} {len(png)}\n".encode("ascii") + png


# Every path the stub in data/cache/agent.json names. SEC-71: a reply may use only paths that the
# request's listing shows.
# A place ends with "/", an object does not.
STUB_LISTING = "\n".join(f"/world/{p}" for p in (
    "bench/", "bench/apple", "bench/ball-bearing", "shelf/", "shelf/upper/", "shelf/upper/gear",
    "shelf/upper/gear.2", "shelf/upper/gear.3", "shelf/upper/bracket", "shelf/upper/sensor-box",
    "shelf/lower/", "shelf/lower/oil-bottle", "shelf/lower/vial", "shelf/lower/solvent",
    "shelf/lower/motor", "orders/", "orders/1042/", "orders/1043/", "orders/1044/", "inbox/",
    "bin/"))


def ask_req(sentence, user="alex", groups="mover"):
    body = f"{STUB_LISTING}\n\nRequest: {sentence}".encode("ascii")
    return f"ASK {user} {groups} {len(body)}\n".encode("ascii") + body


def cached(name):
    return json.loads((CACHE / name).read_text(encoding="utf-8"))["entries"]


# ---- PING, LABEL, ASK ----------------------------------------------------------------------

def test_ping(cli):
    cli.send("PING\n")
    assert cli.line() == PING_REPLY


def test_label_cached_object(cli):
    e = cached("labels.json")["cylinder grey"]
    cli.send(label_req(7, "cylinder", "grey"))
    assert cli.line() == f"OK 7 {e['label']} {e['conf']:.2f} {int(e['fragile'])} {e['mass_kg']:.3f}"
    assert e["label"] == "gear"


def test_label_fragile_and_unknown_mass(cli):
    cli.send(label_req(8, "cylinder", "blue"))
    assert cli.line() == "OK 8 vial 0.84 1 0.018"
    cli.send(label_req(9, "box", "grey"))
    assert cli.line() == "OK 9 bracket 0.88 0 -"      # no mass in the docs: "-"


def test_label_every_cached_class_color(cli):
    for i, (key, e) in enumerate(cached("labels.json").items()):
        shape, color = key.split(" ")
        cli.send(label_req(i, shape, color.upper()))   # colour matching ignores case
        assert cli.line().split(" ")[:3] == ["OK", str(i), e["label"]]


def test_label_not_cached(cli):
    cli.send(label_req(11, "cylinder", "purple"))
    assert cli.line() == "NONE 11"


def test_label_crop_hash_wins(tmp_path):
    labels = json.loads((CACHE / "labels.json").read_text(encoding="utf-8"))
    labels["entries"][hashlib.sha256(PNG).hexdigest()] = {
        "label": "mug", "conf": 0.77, "fragile": True, "mass_kg": 0.25}
    (tmp_path / "labels.json").write_text(json.dumps(labels), encoding="utf-8")
    (tmp_path / "agent.json").write_text((CACHE / "agent.json").read_text(encoding="utf-8"),
                                         encoding="utf-8")
    proc, p = start_server("--cache-dir", str(tmp_path))
    try:
        c = Client(p)
        c.send(label_req(1, "cylinder", "grey"))                       # same class and colour
        assert c.line() == "OK 1 mug 0.77 1 0.250"                      # but this exact crop
        c.send(label_req(2, "cylinder", "grey", png=b"another crop"))
        assert c.line().startswith("OK 2 gear ")                        # falls back to the stub key
        c.close()
    finally:
        stop(proc)


def test_label_payload_in_pieces(cli):
    cli.send(f"LABEL 5 cylinder 0.06 0.06 0.02 grey {len(PNG)}\n")
    cli.send(PNG[:10])
    cli.send(PNG[10:])
    assert cli.line().startswith("OK 5 gear ")


def test_ask_cached_commands(cli):
    e = cached("agent.json")["pack order 1043"]
    cli.send(ask_req("Pack  order 1043"))                # case and spacing do not matter
    assert cli.line() == f"CMDS {len(e['cmds'])}"
    assert [cli.line() for _ in e["cmds"]] == e["cmds"]


def test_ask_cannot_and_miss(cli):
    cli.send(ask_req("delete the apple"))
    assert cli.line() == "CANNOT rm is not an allowed command"
    cli.send(ask_req("juggle the totes"))
    assert cli.line().startswith("CANNOT ")
    cli.send("PING\n")
    assert cli.line() == PING_REPLY                       # still in step after a multi-line reply


def test_ask_every_cached_sentence(cli):
    for sentence, e in cached("agent.json").items():
        cli.send(ask_req(sentence, groups="mover,supervisor"))
        first = cli.line()
        if "cannot" in e:
            assert first == f"CANNOT {e['cannot']}"
        else:
            assert first == f"CMDS {len(e['cmds'])}"
            assert [cli.line() for _ in e["cmds"]] == e["cmds"]


# ---- The wire lines the C side is tested with ---------------------------------------------

C_TEST = ROOT / "tests" / "unit" / "test_coproc_proto.c"
GOLDEN_RE = re.compile(r'^#define\s+GOLDEN_(\w+)\s+"((?:[^"\\]|\\n)*)"\s*$', re.M)


def golden():
    """The GOLDEN_* lines of the C test: {"REQ_GEAR": "LABEL ...\\n", "REPLY_GEAR": ..., ...}."""
    text = C_TEST.read_text(encoding="utf-8")
    return {m.group(1): m.group(2).replace("\\n", "\n") for m in GOLDEN_RE.finditer(text)}


def test_wire_lines_match_the_c_test(cli):
    """tests/unit/test_coproc_proto.c formats and parses these exact lines; the server must
    accept the requests and give the replies, or the two sides of the wire have drifted."""
    g = golden()
    names = [k[len("REQ_"):] for k in g if k.startswith("REQ_")]
    assert len(names) >= 12                              # ten warehouse objects, one miss, one error
    for name in names:
        req = g["REQ_" + name].encode("ascii")
        if req.startswith(b"LABEL "):
            req += b"x" * int(req.split()[-1])           # the crop: any bytes, n of them
        cli.send(req)
        assert cli.line() == g["REPLY_" + name].rstrip("\n"), name
    cli.send(g["PING"])
    assert cli.line() == g["PONG"].rstrip("\n")
    # every stub key is pinned by the C test
    keys = {f"{r.split()[2]} {r.split()[6]}" for r in map(g.get, [f"REQ_{n}" for n in names])
            if r.startswith("LABEL ")}
    assert set(cached("labels.json")) <= keys


# ---- The colour words the stub keys rest on --------------------------------------------------

COLOR_TEST = ROOT / "tests" / "unit" / "test_color_warehouse_materials.c"
KEY_RE = re.compile(r'^#define\s+WAREHOUSE_KEY_(\w+)\s+"([a-z]+ [a-z]+)"\s*$', re.M)
ROW_RE = re.compile(r'^\s*\{"([^"]+)",\s*\{([\d.]+), ([\d.]+), ([\d.]+)\}, "([a-z]+)"\}', re.M)
KEY_LABEL = {"GEAR": "gear", "BRACKET": "bracket", "SENSOR": "sensor-box", "OIL": "oil-bottle",
             "VIAL": "vial", "SOLVENT": "solvent", "MOTOR": "motor", "BEARING": "ball-bearing",
             "APPLE": "apple", "TOTE": "tote"}


def test_label_keys_are_the_words_color_name_rgb_gives_the_warehouse_materials():
    """tests/unit/test_color_warehouse_materials.c runs each scene.py material through the real
    color_name_rgb and holds the stub keys; the cache must carry exactly those keys, each
    answering with its class, and the rgba values in the C test must still be the scene's."""
    text = COLOR_TEST.read_text(encoding="utf-8")
    keys = {m.group(1): m.group(2) for m in KEY_RE.finditer(text)}
    assert set(keys) == set(KEY_LABEL)
    labels = cached("labels.json")
    assert set(labels) == set(keys.values())              # unique keys, none left over
    assert len(set(keys.values())) == len(keys)
    for name, key in keys.items():
        assert labels[key]["label"] == KEY_LABEL[name], key
    rows = ROW_RE.findall(text)
    assert len(rows) >= 14
    scene_text = ((ROOT / "host" / "plant" / "scene.py").read_text(encoding="utf-8")
                  + (ROOT / "tests" / "scenes" / "warehouse.yaml").read_text(encoding="utf-8"))
    for what, r, g, b, _word in rows:
        assert f"{r}, {g}, {b}, 1" in scene_text, f"{what}: rgba {r} {g} {b} is not in the scene"


# ---- Bad input: an error line, and the server keeps answering -----------------------------

@pytest.mark.parametrize("bad, expect", [
    ("FETCH everything\n", "ERR unknown request"),
    ("ping\n", "ERR unknown request"),
    ("\n", "ERR malformed request"),
    ("PING now\n", "ERR malformed request"),
    ("\xe9\xe9\n", "ERR malformed request"),
])
def test_bad_line_gets_error_and_server_keeps_answering(cli, bad, expect):
    cli.send(bad.encode("latin-1"))
    assert cli.line() == expect
    cli.send("PING\n")
    assert cli.line() == PING_REPLY                       # same connection, still served
    cli.send(label_req(3, "cylinder", "grey"))
    assert cli.line().startswith("OK 3 gear ")


@pytest.mark.parametrize("bad", [
    "LABEL 1 cylinder\n", "LABEL 1 blob 0.1 0.1 0.1 grey 3\n", "LABEL 1 box 0.1 nan 0.1 grey 3\n",
    "LABEL x box 0.1 0.1 0.1 grey 3\n", "LABEL 1 box 0.1 0.1 0.1 grey -3\n", "ASK alex\n",
    "ASK Alex mover 3\n", "ASK alex mover three\n"])
def test_a_rejected_header_gets_an_error_and_the_connection_closes(port, bad):
    c = Client(port)                                      # SEC-70; more in test_coproc_hosted_sec70_77
    c.send(bad)
    assert c.line() == "ERR malformed request"
    assert c.closed()
    c.close()


def test_oversize_requests(port):
    c = Client(port)
    c.send(b"X" * 5000 + b"\n")
    assert c.line() == "ERR line too long"
    assert c.closed()                                     # cannot resync, so it hangs up
    c.close()
    c = Client(port)
    c.send(f"LABEL 1 box 0.1 0.1 0.1 grey {1 << 24}\n")
    assert c.line() == "ERR payload too large"
    assert c.closed()
    c.close()
    c = Client(port)                                      # and the server is still up
    c.send("PING\n")
    assert c.line() == PING_REPLY
    c.close()


def test_client_hangs_up_mid_payload(port):
    c = Client(port)
    c.send("LABEL 1 box 0.1 0.1 0.1 grey 100\nshort")
    c.close()
    c = Client(port)
    c.send("PING\n")
    assert c.line() == PING_REPLY
    c.close()


def test_two_clients_at_once(port):
    a, b = Client(port), Client(port)
    a.send("PING\n")
    b.send(label_req(2, "sphere", "red"))
    assert a.line() == PING_REPLY
    assert b.line() == "OK 2 apple 0.93 0 0.180"
    a.close()
    b.close()


# ---- Modes and binding ---------------------------------------------------------------------

def test_local_mode_is_not_available():
    r = subprocess.run([sys.executable, str(COPROC / "server.py"), "--mode", "local", "--port", "0"],
                       capture_output=True, text=True, timeout=20)
    assert r.returncode == 2
    assert r.stdout.strip() == "NOT AVAILABLE tonight: local needs a model or a key"


def test_hosted_mode_without_any_key_is_not_available(monkeypatch, capsys):
    """In process, so that this machine's keys, its .env file and an installed `ant` cannot
    change the answer: all three are cleared here."""
    import shutil
    import hosted
    import server
    for name in [n for n in os.environ if n.startswith(("WFS_VLM_", "WFS_LLM_"))]:
        monkeypatch.delenv(name)
    monkeypatch.setattr(hosted, "load_dotenv", lambda *_a, **_k: 0)    # whatever .env there is
    monkeypatch.setattr(shutil, "which", lambda *_a, **_k: None)       # and no `ant` on the PATH
    assert server.main(["--mode", "hosted", "--port", "0"]) == 2
    assert capsys.readouterr().out.strip() == "NOT AVAILABLE tonight: hosted needs a model or a key"


def test_refuses_to_bind_beyond_loopback():
    r = subprocess.run([sys.executable, str(COPROC / "server.py"), "--host", "0.0.0.0",
                        "--port", "0"], capture_output=True, text=True, timeout=20)
    assert r.returncode == 2
    assert "loopback" in r.stdout


def test_bad_cache_stops_the_server(tmp_path):
    r = subprocess.run([sys.executable, str(COPROC / "server.py"), "--port", "0",
                        "--cache-dir", str(tmp_path)], capture_output=True, text=True, timeout=20)
    assert r.returncode == 1
    assert r.stdout.startswith("cache error:")


# ---- The cache files and the prompt texts --------------------------------------------------

def test_committed_cache_is_labelled_stub_and_loads():
    for name in ("labels.json", "agent.json"):
        doc = json.loads((CACHE / name).read_text(encoding="utf-8"))
        assert doc["v"] == 1
        assert doc["stub"] is True
        assert "hand-written" in doc["_meta"]["model"]
    assert "hand-written stubs, not model output" in (CACHE / "README.md").read_text("utf-8")
    c = Cache(CACHE)
    warehouse = {"gear", "bracket", "sensor-box", "oil-bottle", "vial", "solvent", "motor",
            "ball-bearing", "apple", "tote"}
    assert {e["label"] for e in c.labels.values()} == warehouse


def _copy_cache(tmp_path, mutate_labels=None, mutate_agent=None):
    for name, mutate in (("labels.json", mutate_labels), ("agent.json", mutate_agent)):
        doc = json.loads((CACHE / name).read_text(encoding="utf-8"))
        if mutate:
            mutate(doc)
        (tmp_path / name).write_text(json.dumps(doc), encoding="utf-8")
    return tmp_path


@pytest.mark.parametrize("name, mutate", [
    ("version from the future", lambda d: d["_meta"].update(prompt_version=2)),
    ("version zero", lambda d: d["_meta"].update(prompt_version=0)),
    ("version as text", lambda d: d["_meta"].update(prompt_version="1")),
    ("no meta", lambda d: d.update(_meta=None)),
    ("format", lambda d: d.update(v=2)),
    ("stub flag", lambda d: d.pop("stub")),
    ("label slash", lambda d: d["entries"].update({"box red": {
        "label": "../etc", "conf": 0.9, "fragile": False, "mass_kg": None}})),
    ("label caps", lambda d: d["entries"].update({"box red": {
        "label": "Gear", "conf": 0.9, "fragile": False, "mass_kg": None}})),
    ("conf range", lambda d: d["entries"].update({"box red": {
        "label": "gear", "conf": 1.5, "fragile": False, "mass_kg": None}})),
])
def test_bad_labels_cache_is_rejected(tmp_path, name, mutate):
    with pytest.raises(CacheError):
        Cache(_copy_cache(tmp_path, mutate_labels=mutate))


@pytest.mark.parametrize("cmds", [
    ["rm /world/bench/apple"],
    ["mv /world/bench/apple /world/bin"],                  # destination must end in /
    ["mv /world/bench/apple /world/bin/ ; ls /world"],
    ["cat /world/.wfs/log"],
    ["ls /world/../etc"],
    ["mv /world/bench/apple /tmp/"],
    ["ls /world/bench > /tmp/x"],
    [],
    ["ls /world/bench"] * 21,
])
def test_bad_agent_cache_is_rejected(tmp_path, cmds):
    def add(d):
        d["entries"]["tidy up"] = {"cmds": cmds}
    with pytest.raises(CacheError):
        Cache(_copy_cache(tmp_path, mutate_agent=add))


@pytest.mark.parametrize("line", [
    "mv /world/shelf/upper/gear /world/orders/1043/", "ls /world/bench",
    "cat /world/bench/apple/.pos", "wfs plan /world/shelf/upper/gear /world/orders/1043"])
def test_whitelist_accepts_the_four_forms(line):
    assert valid_command(line)


def test_prompt_texts_match_the_document():
    """docs/prompts.md section 1 is the source; prompts.py must equal it word for word (R-8)."""
    text = (ROOT / "docs" / "prompts.md").read_text(encoding="utf-8")
    sec = text[text.index("# 1. Runtime prompts"):text.index("## 1.5 Runtime prompt rules")]
    blocks = re.findall(r"```\n(.*?)```", sec, re.S)
    assert blocks == [prompts.RP1_SYSTEM, prompts.RP1_USER, prompts.RP3_SYSTEM,
                      prompts.RP3_USER, prompts.RP4_TEMPLATE, prompts.DETECT_SYSTEM,
                      prompts.DETECT_USER]
    # PONG reports PROMPT_VERSIONS and the QNX parser pins its three keys; RP-5 has its own version
    assert prompts.PROMPT_VERSIONS == {"rp1": 1, "rp3": 1, "rp4": 1}
    assert prompts.DETECT_VERSION == 2
    assert copy.deepcopy(prompts.RP3_SYSTEM).format(max_cmds=20)   # the one str.format field
    assert prompts.DETECT_USER.format(classes="- gear: a disc\n- tote") == (
        "Classes (name: description):\n- gear: a disc\n- tote\n\n"
        "Detect the objects on the workbench.\n")
