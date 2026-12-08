"""L13's probe rows for lane L17 (l17_probe.py, l17_e2e.py, rec_probe.py) as tests. Each of the
rows that found a fault (SEC-19 .. SEC-22, SEC-30) fails on the code L13 probed and passes now; the
rows that found nothing stay as guards. The "upstream" is a fake HTTP server on 127.0.0.1 that the
test starts itself: nothing leaves the machine, and the keys are made-up strings."""
import contextlib
import json
import re
import socket
import ssl
import tempfile
import threading
import time
from types import SimpleNamespace

import pytest

from test_coproc_hosted_fakes import (CLASSES, PNG, ROOT, SIZES, block_network,  # noqa: F401
                                      hosted, real_loopback_open)
import record as rec  # noqa: E402
import server as srv  # noqa: E402

KEY_V = "FAKE-VLM-KEY-0123456789abcdef"
KEY_L = "FAKE-LLM-KEY-0123456789abcdef"
OK_REPLY = {"label": "vial", "conf": 0.9, "fragile": False, "mass_kg": 0.0001}


class Upstream(threading.Thread):
    """One listener on a free port. The first path segment of a request picks what it does."""

    def __init__(self, other_port=None):
        super().__init__(daemon=True)
        self.s = socket.socket()
        self.s.bind(("127.0.0.1", 0))
        self.s.listen(8)
        self.port, self.other_port, self.hits = self.s.getsockname()[1], other_port, []

    def run(self):
        while True:
            try:
                c, _ = self.s.accept()
            except OSError:
                return
            threading.Thread(target=self.one, args=(c,), daemon=True).start()

    def one(self, c):
        try:
            c.settimeout(5)
            buf = b""
            while b"\r\n\r\n" not in buf:
                d = c.recv(65536)
                if not d:
                    return
                buf += d
            head, _, rest = buf.partition(b"\r\n\r\n")
            m = re.search(rb"(?i)content-length:\s*(\d+)", head)
            need = int(m.group(1)) - len(rest) if m else 0
            while need > 0:                  # read the whole request first: closing on unread
                d = c.recv(65536)            # bytes would reset the connection under the client
                if not d:
                    return
                need -= len(d)
            head = head.decode("latin1")
            mode = head.split()[1].split("/")[1]
            self.hits.append(head)
            if mode == "ok":
                text = json.dumps(OK_REPLY)
                body = json.dumps({"candidates": [{"finishReason": "STOP",
                                                   "content": {"parts": [{"text": text}]}}]}).encode()
                c.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % len(body) + body)
            elif mode == "s401":
                body = ("rejected; you sent: " + head).encode("latin1")       # echoes the key back
                c.sendall(b"HTTP/1.1 401 Unauthorized\r\nContent-Length: %d\r\n\r\n" % len(body)
                          + body)
            elif mode == "redirect":
                c.sendall(b"HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:%d/leak\r\n"
                          b"Content-Length: 0\r\n\r\n" % self.other_port)
            elif mode == "garbage":
                c.sendall(b"NOT HTTP AT ALL\r\n\r\n")
            elif mode == "trunc":
                c.sendall(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n10\r\n{\"a\":")
            elif mode == "nest":
                body = b"[" * 600000
                c.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % len(body) + body)
            elif mode == "big":
                body = b" " * (2 << 20) + b"{}"
                c.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % len(body) + body)
            elif mode == "longhdr":
                c.sendall(b"HTTP/1.1 200 OK\r\nX: " + b"a" * 70000 + b"\r\n\r\n")
            elif mode == "drip":
                body = b'{"a":"xxxxx"}'
                c.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % len(body))
                for ch in body:                      # one byte every 0.3 s, never idle for long
                    time.sleep(0.3)
                    c.sendall(bytes([ch]))
        except OSError:
            pass
        finally:
            with contextlib.suppress(OSError):
                c.close()


@pytest.fixture
def up(real_loopback_open):
    other = Upstream()
    main = Upstream(other.port)
    other.start()
    main.start()
    main.other = other
    yield main
    main.s.close()
    other.s.close()


def cfg_for(up, mode, timeout=3.0):
    base = f"http://127.0.0.1:{up.port}/{mode}"
    return hosted.Config(vlm_model="gemini-test", vlm_base=base, llm_model="claude-test",
                         llm_base=base, timeout_s=timeout, max_per_min=600,
                         vlm_key=KEY_V, llm_key=KEY_L, vlm_key_src="env", llm_key_src="env")


class StubCache:
    def label(self, *a, **k):
        return None

    def ask(self, *a, **k):
        return None


def label_via(cfg):
    return hosted.Hosted(cfg, CLASSES).label(PNG, "box", "red", SIZES)


# ---- l17_probe transport rows: SEC-19, SEC-20 -------------------------------------------------

@pytest.mark.parametrize("mode", ["garbage", "trunc", "nest", "longhdr"])
def test_sec19_a_malformed_reply_is_a_model_error_not_a_crash(up, mode, capsys):
    cfg = cfg_for(up, mode)
    with pytest.raises(hosted.ModelError) as e:
        label_via(cfg)
    assert str(e.value) == "gemini invalid"
    answers = hosted.HostedAnswers(hosted.Hosted(cfg, CLASSES), StubCache())
    assert answers.label(PNG, "box", "red", SIZES) is None                  # fell back to the cache
    assert capsys.readouterr().err == "hosted: gemini invalid\n"            # one line, no key


def test_sec19_an_oversize_reply_is_invalid(up):
    with pytest.raises(hosted.ModelError) as e:
        label_via(cfg_for(up, "big"))
    assert str(e.value) == "gemini invalid"


def test_the_401_row_logs_only_provider_and_status_though_the_upstream_echoes_the_key(up, capsys):
    cfg = cfg_for(up, "s401")
    answers = hosted.HostedAnswers(hosted.Hosted(cfg, CLASSES), StubCache())
    assert answers.label(PNG, "box", "red", SIZES) is None
    err = capsys.readouterr().err
    assert err == "hosted: gemini http 401\n" and KEY_V not in err and KEY_L not in err
    assert KEY_V in up.hits[0]                       # the control: the key did reach the upstream


def test_the_redirect_row_is_not_followed_so_the_key_is_not_forwarded(up):
    with pytest.raises(hosted.ModelError) as e:
        label_via(cfg_for(up, "redirect"))
    assert str(e.value) == "gemini http 302" and up.other.hits == []


def test_sec20_a_drip_feed_is_cut_off_at_about_twice_the_timeout(up):
    cfg = cfg_for(up, "drip", timeout=0.5)           # 13 bytes, 0.3 s apart: 3.9 s if let be
    start = time.monotonic()
    with pytest.raises(hosted.ModelError) as e:
        label_via(cfg)
    assert str(e.value) == "gemini timeout" and time.monotonic() - start < 2.5


# ---- l17_e2e rows: what the QNX-side client sees ----------------------------------------------

@pytest.fixture
def serve():
    started = []

    def start(answers):
        server = srv.Server(("127.0.0.1", 0), StubCache(), "hosted", answers)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        started.append((server, thread))
        c = socket.create_connection(server.server_address, timeout=8)
        return c, c.makefile("rb")
    yield start
    for server, thread in started:
        server.shutdown()
        server.server_close()
        thread.join(5)


@pytest.mark.parametrize("mode,kind", [("s401", "http 401"), ("garbage", "invalid"),
                                       ("trunc", "invalid"), ("nest", "invalid"),
                                       ("longhdr", "invalid")])
def test_sec19_e2e_the_client_always_gets_a_reply_and_the_connection_survives(
        up, serve, capsys, mode, kind):
    answers = hosted.HostedAnswers(hosted.Hosted(cfg_for(up, mode), CLASSES), StubCache())
    c, f = serve(answers)
    c.sendall(b"LABEL 1 box 0.05 0.05 0.05 red %d\n" % len(PNG) + PNG)
    assert f.readline() == b"NONE 1\n"               # the cache has nothing: the protocol's NONE
    c.sendall(b"PING\n")
    assert f.readline().startswith(b"PONG hosted")
    c.close()
    assert capsys.readouterr().err == f"hosted: gemini {kind}\n"


class Boom:
    """An answers object with a bug in it: what a server thread must not die of."""

    def label(self, *a, **k):
        raise RuntimeError("secret-text-" + KEY_V)

    ask = label


def test_sec19_a_bug_in_an_answer_source_is_an_err_reply_not_a_closed_socket(serve, capsys):
    c, f = serve(Boom())
    c.sendall(b"LABEL 1 box 0.05 0.05 0.05 red %d\n" % len(PNG) + PNG)
    assert f.readline() == b"ERR internal error\n"
    assert f.readline() == b""                       # then the connection ends: the stream is lost
    err = capsys.readouterr().err
    assert err == "coproc: internal error RuntimeError\n" and "secret-text" not in err
    c.close()


def test_sec19_hosted_answers_falls_back_on_any_exception_with_one_clean_line(capsys):
    boom = SimpleNamespace(label=Boom().label, ask=Boom().ask)
    answers = hosted.HostedAnswers(boom, StubCache())
    assert answers.label(PNG, "box", "red", SIZES) is None
    assert answers.ask("list the shelf") is None
    err = capsys.readouterr().err
    assert err == "hosted: gemini error\nhosted: anthropic error\n" and KEY_V not in err


# ---- l17_probe parse rows: SEC-21, SEC-22 -----------------------------------------------------

def parse(reply, shape="box", sizes=SIZES, mass_max=50.0):
    return hosted.parse_label("gemini", json.dumps(reply), CLASSES, shape, sizes, mass_max)


def test_sec22_the_probe_vial_stays_fragile_and_its_mass_is_dropped():
    out = parse({"label": "vial", "conf": 0.99, "fragile": False, "mass_kg": 0.0001})
    assert out["fragile"] is True and out["mass_kg"] is None       # was False and 0.0 (sent 0.000)


def test_sec22_the_probe_ok_row_through_the_transport(up):
    out = label_via(cfg_for(up, "ok"))
    assert out == {"label": "vial", "conf": 0.9, "fragile": True, "mass_kg": None}


@pytest.mark.parametrize("label,model,expect", [
    ("gear", False, False), ("gear", True, True),              # the model may add fragility
    ("vial", False, True), ("vial", True, True),               # and may never remove the table's
    ("unknown", False, True), ("a-thing-not-in-the-table", False, True)])
def test_sec22_fragile_is_the_model_or_the_table(label, model, expect):
    mass = 0.3 if label == "gear" else None
    assert parse({"label": label, "conf": 0.5, "fragile": model, "mass_kg": mass})["fragile"] is expect


@pytest.mark.parametrize("factor,kept", [(2.9, True), (3.1, False), (1 / 2.9, True),
                                         (1 / 3.1, False), (1.0, True)])
def test_sec22_a_mass_more_than_3x_off_the_prior_either_way_is_dropped(factor, kept):
    prior = hosted.mass_prior_kg(CLASSES["gear"], "box", SIZES)        # 0.393 kg
    out = parse({"label": "gear", "conf": 0.9, "fragile": False, "mass_kg": prior * factor})
    assert (out["mass_kg"] is not None) is kept
    if kept:
        assert out["mass_kg"] == round(prior * factor, 3)


def test_sec22_the_prior_follows_the_shape_and_the_extents():
    gear = CLASSES["gear"]
    cyl = hosted.mass_prior_kg(gear, "cylinder", ("0.060", "0.060", "0.020"))
    assert abs(cyl - 0.31) < 0.01                                      # the plant's gear (D-88)
    assert hosted.mass_prior_kg(gear, "box", ("0.060", "0.060", "0.020")) > cyl
    assert hosted.mass_prior_kg(gear, "sphere", ("0.1", "0.1", "0.1")) < \
        hosted.mass_prior_kg(gear, "box", ("0.1", "0.1", "0.1"))
    assert hosted.mass_prior_kg(gear, "box", ("0", "0", "0")) == 0.0


def test_sec22_no_extents_means_no_prior_and_so_no_mass():
    out = parse({"label": "gear", "conf": 0.9, "fragile": False, "mass_kg": 0.31},
                sizes=("0", "0", "0"))
    assert out["mass_kg"] is None


@pytest.mark.parametrize("mass,kept", [(0.0001, False), (0.0004, False), (0.0005, True),
                                       (0.0015, True), (40.0, True), (60.0, False), (0.0, False)])
def test_sec21_the_mass_limits_hold_at_the_edges(mass, kept):
    # unknown, 0.01 x 0.01 x 0.01 box: prior 0.0005 kg; the big one: 0.5 m cube, prior 62.5 kg
    sizes = ("0.5", "0.5", "0.5") if mass > 1 else ("0.01", "0.01", "0.01")
    out = parse({"label": "unknown", "conf": 0.5, "fragile": True, "mass_kg": mass}, sizes=sizes)
    assert (out["mass_kg"] is not None) is kept
    if kept:
        assert out["mass_kg"] >= 0.001                                 # never a rounded 0.000


@pytest.mark.parametrize("mass,text", [
    (None, "-"), (0.0, "-"), (0.0001, "-"), (0.00049, "-"), (0.0005, "0.001"), (0.31, "0.310"),
    (50.0, "50.000"), (50.001, "-"), (-1.0, "-"), (float("nan"), "-"), (float("inf"), "-")])
def test_sec21_the_wire_never_carries_a_0_000_or_a_mass_over_the_limit(mass, text):
    assert srv.mass_text(mass, 50.0) == text


def test_sec21_a_cache_entry_goes_through_the_same_guard():
    class Cache:
        def label(self, *a, **k):
            return {"label": "vial", "conf": 0.9, "fragile": True, "mass_kg": 0.0001}
    assert srv.label_reply(Cache(), 7, "box", "red", PNG, None, 50.0) == "OK 7 vial 0.90 1 -"


def test_sec21_the_limit_is_read_from_config_h(tmp_path):
    header = tmp_path / "config.h"
    header.write_text("/* x */\n#define WFS_COPROC_MASS_MAX_KG      12.5\n", encoding="utf-8")
    assert hosted.mass_max_kg(header) == 12.5
    header.write_text("#define SOMETHING_ELSE 3\n", encoding="utf-8")
    with pytest.raises(hosted.ConfigError):
        hosted.mass_max_kg(header)
    with pytest.raises(hosted.ConfigError, match="cannot read absent.h"):
        hosted.mass_max_kg(tmp_path / "absent.h")      # no copy of the number to fall back on


def test_sec21_the_default_is_the_real_config_h_and_there_is_no_fallback_constant():
    assert hosted.CONFIG_H == ROOT / "qnx" / "common" / "config.h" and hosted.CONFIG_H.is_file()
    text = hosted.CONFIG_H.read_text(encoding="utf-8")
    m = re.search(r"^#define\s+WFS_COPROC_MASS_MAX_KG\s+(\S+)", text, re.M)
    assert m and hosted.mass_max_kg() == float(m.group(1)) > 0
    assert not hasattr(hosted, "MASS_MAX_FALLBACK_KG") and not hasattr(hosted, "PROTO_H")


def test_sec21_an_unreadable_config_h_is_a_config_error_not_a_traceback(monkeypatch, tmp_path,
                                                                      capsys):
    monkeypatch.setattr(hosted, "CONFIG_H", tmp_path / "config.h")
    assert srv.main(["--port", "0"]) == 2
    assert capsys.readouterr().out.strip() == "config error: cannot read config.h"


# ---- l17_probe rows that found nothing: kept as guards ----------------------------------------

def test_the_key_travels_in_a_header_only_and_repr_does_not_show_it():
    cfg = hosted.Config(vlm_model="m", vlm_base="https://g.invalid", llm_model="claude-opus-5-5",
                        llm_base="https://a.invalid", timeout_s=3.0, max_per_min=5,
                        vlm_key=KEY_V, llm_key=KEY_L, vlm_key_src="env", llm_key_src="env")
    for url, headers, body in (
            hosted.gemini_request(cfg, PNG, "box", ["0.05"] * 3, "red"),
            hosted.claude_request(cfg, {"x-api-key": KEY_L}, "alex", "mover", "/world/", "ls", 20)):
        assert KEY_V not in url and KEY_L not in url
        assert KEY_V not in json.dumps(body) and KEY_L not in json.dumps(body)
        assert KEY_V in json.dumps(headers) or KEY_L in json.dumps(headers)
    shown = repr(cfg) + repr(hosted.Hosted(cfg, CLASSES))
    assert KEY_V not in shown and KEY_L not in shown


def test_tls_certificates_are_verified():
    handler = next(h for h in hosted._get_opener().handlers if isinstance(h, hosted.urllib.request.HTTPSHandler))
    assert handler._context.verify_mode == ssl.CERT_REQUIRED and handler._context.check_hostname


def test_ant_runs_in_a_neutral_folder_never_the_working_directory():
    seen = {}

    def run(cmd, **kw):
        seen.update(kw, cmd=cmd)
        return SimpleNamespace(returncode=0, stdout="FAKETOKEN1234567890\n")
    cfg = hosted.Config.from_env({"WFS_VLM_API_KEY": KEY_V})
    auth = hosted.claude_auth(cfg, which=lambda name: "C:/tools/ant.exe", run=run)
    assert auth == {"Authorization": "Bearer FAKETOKEN1234567890"}
    assert seen["cwd"] == tempfile.gettempdir() and seen["cmd"][1:] == [
        "auth", "print-credentials", "--access-token"]


# ---- rec_probe: SEC-30 ------------------------------------------------------------------------

def manifest(tmp_path, **doc):
    folder = tmp_path / "m"
    folder.mkdir(exist_ok=True)
    (tmp_path / "fake_env.txt").write_text("API_SECRET=do-not-send", encoding="utf-8")
    (tmp_path / "outside.png").write_bytes(PNG)
    path = folder / "m.json"
    path.write_text(json.dumps({"v": 1, "objects": [], "asks": [{"sentence": "list the shelf"}],
                                **doc}), encoding="utf-8")
    return path


@pytest.mark.parametrize("name", ["../fake_env.txt", "..\\fake_env.txt", "sub/../../fake_env.txt"])
def test_sec30_a_listing_file_outside_the_manifest_folder_is_refused(tmp_path, name):
    with pytest.raises(rec.ManifestError, match="inside the manifest folder"):
        rec.load_manifests(manifest(tmp_path, listing_file=name))


def test_sec30_an_absolute_listing_file_is_refused(tmp_path):
    outside = str(tmp_path / "fake_env.txt")
    with pytest.raises(rec.ManifestError, match="inside the manifest folder"):
        rec.load_manifests(manifest(tmp_path, listing_file=outside))


def test_sec30_a_crop_outside_the_manifest_folder_is_refused(tmp_path):
    obj = {"png": "../outside.png", "class": "box", "size": [1, 1, 1], "color": "red"}
    with pytest.raises(rec.ManifestError, match="inside the manifest folder"):
        rec.load_manifests(manifest(tmp_path, objects=[obj]))


def test_sec30_a_link_that_leaves_the_folder_is_refused(tmp_path):
    path = manifest(tmp_path)
    link = path.parent / "list.txt"
    try:
        link.symlink_to(tmp_path / "fake_env.txt")
    except (OSError, NotImplementedError):
        pytest.skip("this machine may not create symbolic links")
    doc = json.loads(path.read_text())
    doc["listing_file"] = "list.txt"
    path.write_text(json.dumps(doc), encoding="utf-8")
    with pytest.raises(rec.ManifestError, match="inside the manifest folder"):
        rec.load_manifests(path)


def test_sec30_files_inside_the_folder_still_load(tmp_path):
    path = manifest(tmp_path, listing_file="sub/list.txt")
    (path.parent / "sub").mkdir()
    (path.parent / "sub" / "list.txt").write_text("/world/shelf/\n", encoding="utf-8")
    (path.parent / "sub" / "c.png").write_bytes(PNG)
    doc = json.loads(path.read_text())
    doc["objects"] = [{"png": "sub/c.png", "class": "box", "size": [1, 1, 1], "color": "red"}]
    path.write_text(json.dumps(doc), encoding="utf-8")
    objects, asks = rec.load_manifests(path)
    assert asks[0]["listing"] == "/world/shelf/\n" and objects[0]["png"].name == "c.png"
