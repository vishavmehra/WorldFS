"""Shared stubs for the hosted-mode tests. No test in this folder makes a network call: the
autouse fixture below makes any real HTTP attempt fail the test, and the `net` fixture replaces the
transport with a recorder that returns what the test queued. Keys here are made-up strings."""
import io
import json
import sys
import urllib.error
import urllib.request
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host" / "coproc"))

import hosted  # noqa: E402

REAL_OPEN = urllib.request.OpenerDirector.open
VLM_KEY = "gem-SECRET-key-0123456789"
LLM_KEY = "sk-" + "ant-SECRET-key-0123456789"
# The same rows as data/class_properties.csv (density kg/m3, fill factor, fragile) for these classes.
CLASSES = {"gear": hosted.ClassRow(7800, 0.70, False), "bracket": hosted.ClassRow(2700, 0.30, False),
           "ball-bearing": hosted.ClassRow(7800, 1.0, False), "vial": hosted.ClassRow(2500, 0.24, True),
           "tote": hosted.ClassRow(950, 0.08, False), "unknown": hosted.ClassRow(1000, 0.50, True)}
PNG = hosted.PNG_MAGIC + b"stub crop bytes"
SIZES = ("0.060", "0.060", "0.020")


def make_env(**over):
    env = {"WFS_VLM_MODEL": "gemini-test-1", "WFS_VLM_API_KEY": VLM_KEY,
           "WFS_LLM_API_KEY": LLM_KEY}
    env.update(over)
    return env


def make_cfg(**over):
    return hosted.Config.from_env(make_env(**over))


class Seen:
    def __init__(self, req, timeout):
        self.url, self.method, self.timeout = req.full_url, req.get_method(), timeout
        self.headers = {k.lower(): v for k, v in req.header_items()}
        self.body = json.loads(req.data)


class StubResp:
    def __init__(self, raw):
        self.raw, self.pos = raw, 0

    def __enter__(self):
        return self

    def __exit__(self, *_):
        return False

    def read(self, n=-1):
        end = len(self.raw) if n < 0 else self.pos + n
        data, self.pos = self.raw[self.pos:end], min(end, len(self.raw))
        return data

    read1 = read


class Net:
    """Stands in for OpenerDirector.open. push() queues a reply: a dict (sent as JSON), bytes, or
    an exception to raise."""

    def __init__(self):
        self.seen, self.queue = [], []

    def push(self, item):
        self.queue.append(item)

    def open(self, req, timeout):
        self.seen.append(Seen(req, timeout))
        if not self.queue:
            raise AssertionError("an unexpected call: nothing was queued for it")
        item = self.queue.pop(0)
        if isinstance(item, BaseException):
            raise item
        return StubResp(item if isinstance(item, bytes) else json.dumps(item).encode())


@pytest.fixture(autouse=True)
def block_network(monkeypatch):
    def refuse(self, *_a, **_k):
        raise AssertionError("a test tried to open a real connection")
    monkeypatch.setattr(urllib.request.OpenerDirector, "open", refuse)


@pytest.fixture
def net(monkeypatch):
    n = Net()
    monkeypatch.setattr(urllib.request.OpenerDirector, "open",
                        lambda self, req, data=None, timeout=None: n.open(req, timeout))
    return n


@pytest.fixture
def real_loopback_open(monkeypatch):
    """For the few tests that talk to a server on 127.0.0.1 that the test itself started."""
    monkeypatch.setattr(urllib.request.OpenerDirector, "open", REAL_OPEN)


def http_error(code, text="Server Error"):
    return urllib.error.HTTPError("https://example.invalid/x", code, text, {}, io.BytesIO(b""))


def gem_ok(text):
    return {"candidates": [{"content": {"parts": [{"text": text}]}, "finishReason": "STOP"}]}


def claude_ok(text):
    return {"type": "message", "stop_reason": "end_turn",
            "content": [{"type": "thinking", "thinking": "", "signature": "x"},
                        {"type": "text", "text": text}]}


def label_json(label="gear", conf=0.9, fragile=False, mass=0.31, **extra):
    return json.dumps({"label": label, "conf": conf, "fragile": fragile, "mass_kg": mass,
                       "material": "steel", **extra})


class StubClock:
    def __init__(self):
        self.t = 1000.0

    def __call__(self):
        return self.t


@pytest.fixture
def env(monkeypatch):
    """An empty, private os.environ for tests that run main(): nothing leaks in or out."""
    stub = {}
    monkeypatch.setattr("os.environ", stub)
    monkeypatch.setattr("shutil.which", lambda name: None)     # no `ant` on the path
    return stub
