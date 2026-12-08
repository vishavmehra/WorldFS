"""Regression tests for the L13 security review of host/coproc: SEC-10 (no second bind on a
port), SEC-11 (connection cap and a per-request deadline) and SEC-12 (a pattern ended with `$`
accepts a trailing newline). No network beyond loopback sockets of the test's own."""
import json
import shutil
import socket
import sys
import threading
import time

import pytest

from test_coproc_hosted_fakes import ROOT, block_network, hosted  # noqa: F401
import replay  # noqa: E402
import server as srv  # noqa: E402
from prompts import PROMPT_VERSIONS  # noqa: E402

# ---- SEC-12: `$` matches before a final newline; \Z does not ----------------------------------

COMMANDS = ["mv /world/shelf/gear /world/orders/1043/", "ls /world/orders/1043",
            "cat /world/shelf/gear/.mass", "wfs plan /world/shelf/gear /world/orders/1043"]


@pytest.mark.parametrize("line", COMMANDS)
def test_a_command_with_a_trailing_newline_is_not_valid(line):
    assert replay.valid_command(line)
    for tail in ("\n", "\n\n", "\r\n", " "):
        assert not replay.valid_command(line + tail), repr(tail)


def test_a_label_with_a_trailing_newline_is_not_a_label():
    assert replay.LABEL_RE.match("ball-bearing") and not replay.LABEL_RE.match("gear\n")


def test_the_request_line_patterns_end_at_the_end_of_the_string():
    for rx, good in ((srv.INT_RE, "42"), (srv.COLOR_RE, "grey"), (srv.USER_RE, "alex"),
                     (srv.GROUPS_RE, "alex,sam"), (hosted.MODEL_RE, "claude-opus-5-5"),
                     (hosted.KEY_RE, "abcdefgh12345"), (hosted.TOKEN_RE, "abcdefgh12345")):
        assert rx.match(good) and not rx.match(good + "\n"), rx.pattern


def write_cache(tmp_path, agent_entries, label_entries=None):
    for name, kind, entries in (("labels.json", "rp1", label_entries or {}),
                                ("agent.json", "rp3", agent_entries)):
        doc = {"v": 1, "stub": True, "_meta": {"prompt_version": PROMPT_VERSIONS[kind]},
               "entries": entries}
        (tmp_path / name).write_text(json.dumps(doc), encoding="utf-8")


def test_a_cache_file_cannot_smuggle_a_newline_through_a_command(tmp_path):
    write_cache(tmp_path, {"x": {"cmds": ["ls /world/a"]}})
    replay.Cache(tmp_path)                                         # the control: this one loads
    write_cache(tmp_path, {"x": {"cmds": ["ls /world/a\nrm -rf /world"]}})
    with pytest.raises(replay.CacheError):
        replay.Cache(tmp_path)
    write_cache(tmp_path, {"x": {"cmds": ["ls /world/a\n"]}})
    with pytest.raises(replay.CacheError):
        replay.Cache(tmp_path)


def test_a_cache_label_with_a_trailing_newline_is_refused(tmp_path):
    entry = {"label": "gear\n", "conf": 0.9, "fragile": False, "mass_kg": 0.3}
    write_cache(tmp_path, {}, {"cylinder grey": entry})
    with pytest.raises(replay.CacheError):
        replay.Cache(tmp_path)
