"""Hosted mode through the line server: the same protocol and reply builders as replay, answers
from the (stubbed) hosted models, the replay cache and the "unknown" reply when a call fails, and
the start-up paths of server.py. No network: see test_coproc_hosted_stubs.py."""
import socket
import threading

import pytest

from test_coproc_hosted_stubs import (CLASSES, LLM_KEY, PNG, VLM_KEY, block_network,  # noqa: F401
                                      claude_ok, env, gem_ok, http_error, label_json, make_cfg,
                                      net, hosted, ROOT)
import server as srv  # noqa: E402
from replay import Cache  # noqa: E402

CACHE_DIR = ROOT / "data" / "cache"
LISTING = ("/world/shelf/upper/\n/world/shelf/upper/gear\n/world/shelf/upper/bracket\n"
           "/world/shelf/upper/sensor-box\n/world/orders/1043/")


@pytest.fixture
def port(net):
    cache = Cache(CACHE_DIR)
    answers = hosted.HostedAnswers(hosted.Hosted(make_cfg(), CLASSES), cache)
    server = srv.Server(("127.0.0.1", 0), cache, "hosted", answers)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    yield server.server_address[1]
    server.shutdown()
    server.server_close()
    thread.join(5)


class Client:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.f = self.sock.makefile("rb")

    def call(self, header, payload=b"", lines=1):
        self.sock.sendall(header.encode("ascii") + b"\n" + payload)
        return [self.f.readline().decode("ascii").rstrip("\n") for _ in range(lines)]

    def label(self, ident, shape="cylinder", color="grey", png=PNG):
        head = f"LABEL {ident} {shape} 0.060 0.060 0.020 {color} {len(png)}"
        return self.call(head, png)[0]

    def ask(self, sentence, lines=1):
        body = f"{LISTING}\n\nRequest: {sentence}\n".encode("ascii")
        return self.call(f"ASK alex mover {len(body)}", body, lines)

    def close(self):
        self.f.close()
        self.sock.close()


@pytest.fixture
def cli(port):
    c = Client(port)
    yield c
    c.close()


def test_ping_names_the_mode(cli):
    assert cli.call("PING") == ["PONG hosted rp1=1,rp3=1,rp4=1"]


def test_label_comes_from_the_model_in_the_replay_reply_format(cli, net):
    net.push(gem_ok(label_json("vial", 0.77, True, 0.018)))
    assert cli.label(7) == "OK 7 vial 0.77 1 0.018"
    body = net.seen[0].body["contents"][0]["parts"][1]["text"]
    assert "shape=cylinder; size=0.060 x 0.060 x 0.020 m; colour=grey" in body


def test_label_unknown_class_and_unknown_mass(cli, net):
    net.push(gem_ok(label_json("mug", 0.8, False, None)))
    assert cli.label(8) == "OK 8 unknown 0.80 1 -"


def test_label_failure_answers_from_the_cache_then_none(cli, net, capsys):
    net.push(http_error(500))
    assert cli.label(9) == "OK 9 gear 0.91 0 0.310"        # the stub for "cylinder grey"
    net.push(TimeoutError())
    assert cli.label(10, shape="box", color="pink") == "NONE 10"
    net.push(gem_ok("not json"))
    assert cli.label(11, shape="sphere", color="red") == "OK 11 apple 0.93 0 0.180"
    assert capsys.readouterr().err.splitlines() == [
        "hosted: gemini http 500", "hosted: gemini timeout", "hosted: gemini invalid"]


def test_ask_comes_from_the_model_with_the_listing(cli, net):
    net.push(claude_ok("mv /world/shelf/upper/gear /world/orders/1043/\nls /world/orders/1043"))
    assert cli.ask("Pack the gear", lines=3) == [
        "CMDS 2", "mv /world/shelf/upper/gear /world/orders/1043/", "ls /world/orders/1043"]
    content = net.seen[0].body["messages"][0]["content"]
    assert "You are user alex (groups: mover)." in content
    assert f"Listing:\nLISTING-BEGIN\n{LISTING}\nLISTING-END\n\nRequest: Pack the gear\n" in content
    assert content.count("Request:") == 1


def test_ask_model_can_say_cannot(cli, net):
    net.push(claude_ok("CANNOT: rm is not an allowed command"))
    assert cli.ask("delete everything") == ["CANNOT rm is not an allowed command"]


def test_ask_failures_fall_back_to_the_cache_then_to_unknown(cli, net, capsys):
    net.push(http_error(429))
    assert cli.ask("pack order 1043", lines=4)[0] == "CMDS 3"          # in the stub cache
    net.push(TimeoutError())
    assert cli.ask("tidy the bench") == ["CANNOT no cached answer for this request"]
    net.push(claude_ok("rm -rf /world"))                              # hostile: whole reply goes
    assert cli.ask("tidy the bench") == ["CANNOT no cached answer for this request"]
    assert capsys.readouterr().err.splitlines() == [
        "hosted: anthropic http 429", "hosted: anthropic timeout", "hosted: anthropic invalid"]


def test_ask_refusal_is_the_normal_cannot_form(cli, net):
    refusal = {"stop_reason": "refusal", "content": []}
    net.push(refusal)
    assert cli.ask("tidy the bench") == ["CANNOT the model declined this request"]
    net.push(refusal)
    assert cli.ask("delete the apple") == ["CANNOT rm is not an allowed command"]   # cache wins


def test_the_limit_answers_from_the_cache_without_a_call(cli, net):
    cfg_per_min = 20
    for _ in range(cfg_per_min):
        net.push(gem_ok(label_json("gear")))
        cli.label(1)
    seen = len(net.seen)
    assert cli.label(2) == "OK 2 gear 0.91 0 0.310"            # the 21st: no token, cache stub
    assert len(net.seen) == seen


def test_one_failure_logs_one_line_and_the_server_keeps_answering(cli, net, capsys):
    net.push(http_error(401))
    net.push(b"\xff\xfe")
    net.push({"stop_reason": "end_turn", "content": "oops"})
    cli.label(1)
    cli.ask("x")
    cli.ask("y")
    err = capsys.readouterr().err
    assert len(err.splitlines()) == 3
    assert VLM_KEY not in err and LLM_KEY not in err
    assert cli.call("PING") == ["PONG hosted rp1=1,rp3=1,rp4=1"]


def test_a_non_png_payload_makes_no_call(cli, net):
    assert cli.label(5, png=b"GIF89a....") == "OK 5 gear 0.91 0 0.310"     # cache stub
    assert net.seen == []


# ---- start-up --------------------------------------------------------------------------------

class StubServer:
    seen = []

    def __init__(self, addr, cache, mode, answers=None, detects=None):
        StubServer.seen.append((addr, mode, answers))
        self.server_address = ("127.0.0.1", addr[1])

    def __enter__(self):
        return self

    def __exit__(self, *_):
        return False

    def serve_forever(self):
        raise KeyboardInterrupt


def run(argv, monkeypatch, tmp_path=None):
    StubServer.seen = []
    monkeypatch.setattr(srv, "Server", StubServer)
    monkeypatch.setattr(srv, "ROOT", tmp_path or ROOT / "no-such-folder")
    return srv.main(["--cache-dir", str(CACHE_DIR), "--port", "0", *argv])


def classes_file(tmp_path, monkeypatch):
    f = tmp_path / "class_properties.csv"
    f.write_text("class,density_kg_m3,fill_factor,fragile\ngear,7800,0.7,0\nunknown,1000,0.5,1\n",
                 encoding="utf-8")
    monkeypatch.setattr(hosted, "CLASS_TABLE", f)


def test_hosted_with_nothing_set_up_is_not_available(env, monkeypatch, capsys):
    assert run(["--mode", "hosted"], monkeypatch) == 2
    out, err = capsys.readouterr()
    assert out.strip() == "NOT AVAILABLE tonight: hosted needs a model or a key"
    assert "gemini: key: missing" in err and "no Claude credential" in err
    assert StubServer.seen == []


def test_local_is_still_not_available(env, monkeypatch, capsys):
    assert run(["--mode", "local"], monkeypatch) == 2
    assert capsys.readouterr().out.strip() == "NOT AVAILABLE tonight: local needs a model or a key"


def test_hosted_keeps_the_loopback_rule(env, monkeypatch, capsys):
    env["WFS_VLM_API_KEY"], env["WFS_LLM_API_KEY"] = VLM_KEY, LLM_KEY
    assert run(["--mode", "hosted", "--host", "0.0.0.0"], monkeypatch) == 2
    assert "loopback" in capsys.readouterr().out and StubServer.seen == []


def test_hosted_starts_with_keys_from_the_environment(env, monkeypatch, tmp_path, capsys):
    classes_file(tmp_path, monkeypatch)
    env["WFS_VLM_API_KEY"], env["WFS_LLM_API_KEY"] = VLM_KEY, LLM_KEY
    assert run(["--mode", "hosted"], monkeypatch) == 0
    (addr, mode, answers), = StubServer.seen
    assert addr[0] == "127.0.0.1" and mode == "hosted"
    assert isinstance(answers, hosted.HostedAnswers) and set(answers.hosted.classes) == {
        "gear", "unknown"}
    out, err = capsys.readouterr()
    assert "mode=hosted" in out
    assert VLM_KEY not in out + err and LLM_KEY not in out + err


def test_hosted_reads_dotenv_and_key_files_by_reference(env, monkeypatch, tmp_path, capsys):
    classes_file(tmp_path, monkeypatch)
    keys = tmp_path / "secret.env"
    keys.write_text(f"GEM={VLM_KEY}\nCLA={LLM_KEY}\n", encoding="utf-8")
    (tmp_path / ".env").write_text(
        f"WFS_VLM_KEY_FILE={keys}   # by reference\nWFS_VLM_KEY_VAR=GEM\n"
        f"WFS_LLM_KEY_FILE={keys}\nWFS_LLM_KEY_VAR=CLA\n", encoding="utf-8")
    assert run(["--mode", "hosted"], monkeypatch, tmp_path) == 0
    answers = StubServer.seen[0][2]
    assert (answers.hosted.cfg.vlm_key, answers.hosted.cfg.llm_key) == (VLM_KEY, LLM_KEY)
    out, err = capsys.readouterr()
    assert "hosted: gemini: key: loaded from file" in err
    assert "hosted: anthropic: key: loaded from file" in err
    assert VLM_KEY not in out + err and LLM_KEY not in out + err and str(keys) not in out + err


def test_one_provider_is_enough_to_start_and_the_other_is_reported(env, monkeypatch, tmp_path,
                                                                   capsys):
    classes_file(tmp_path, monkeypatch)
    env["WFS_LLM_API_KEY"] = LLM_KEY
    assert run(["--mode", "hosted"], monkeypatch) == 0
    err = capsys.readouterr().err
    assert "hosted: gemini: key: missing" in err and "anthropic: no Claude" not in err


def test_hosted_needs_the_class_table(env, monkeypatch, tmp_path, capsys):
    env["WFS_VLM_API_KEY"] = VLM_KEY
    monkeypatch.setattr(hosted, "CLASS_TABLE", tmp_path / "missing.csv")
    assert run(["--mode", "hosted"], monkeypatch) == 2
    assert capsys.readouterr().out.startswith("config error: cannot read missing.csv")


def test_a_bad_setting_stops_start_up_without_echoing_it(env, monkeypatch, capsys):
    env["WFS_VLM_API_KEY"] = "has a space"
    assert run(["--mode", "hosted"], monkeypatch) == 2
    out = capsys.readouterr().out
    assert out.startswith("config error:") and "has a space" not in out


def test_replay_mode_ignores_dotenv_and_hosted_settings(env, monkeypatch, tmp_path):
    name = "WFS_VLM_" + "API_KEY"          # built here so no key-shaped assignment sits in the file
    (tmp_path / ".env").write_text(f"WFS_COPROC_PORT=1\n{name}={VLM_KEY}\n", encoding="utf-8")
    assert run(["--mode", "replay"], monkeypatch, tmp_path) == 0
    (_addr, mode, answers), = StubServer.seen
    assert mode == "replay" and answers is None and name not in env
