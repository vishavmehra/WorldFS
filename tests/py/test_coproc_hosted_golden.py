"""The golden ASK exchanges in host/coproc/golden/, for the QNX side of wfs-ask (lane L8).

One exchange per `wfs ask "..."` line of docs/walkthrough.md (plus one CANNOT, which is not a walkthrough
question): the request bytes wfs-ask sends and the reply bytes the coprocessor sends back, recorded
through the replay cache. These tests replay the stored request over a loopback socket and compare
the reply byte for byte. No network, no model."""
import re

import pytest

from test_coproc_hosted_stubs import ROOT, block_network  # noqa: F401
import golden  # noqa: E402
import server as srv  # noqa: E402
import replay  # noqa: E402
from replay import normalize_sentence, valid_command  # noqa: E402

FILES = sorted(golden.GOLDEN.glob("ask-*.req"))
NAMES = [f.stem for f in FILES]


def parts(req):
    """(header line, payload) of a request, split on the first newline only."""
    head, _, payload = req.partition(b"\n")
    return head.decode("ascii"), payload


def listing_of(payload):
    return payload.decode("ascii").rpartition("Request: ")[0]


def sentence(req):
    return srv.sentence_of(parts(req)[1])


def test_the_golden_questions_are_the_ones_the_walkthrough_script_asks():
    """Fails when docs/walkthrough.md and golden.WALKTHROUGH_ASKS disagree: change the one that is wrong, then
    run `python host/coproc/golden.py --write`."""
    assert golden.WALKTHROUGH_ASKS, "nothing to pin"
    assert golden.walkthrough_asks() == list(golden.WALKTHROUGH_ASKS)
    for s in golden.WALKTHROUGH_ASKS:
        for ext in ("req", "rep"):
            assert (golden.GOLDEN / f"ask-{golden.slug(s)}.{ext}").is_file(), (s, ext)


def test_there_is_no_golden_pair_for_a_question_the_walkthrough_does_not_ask():
    wanted = {golden.slug(s) for s in golden.WALKTHROUGH_ASKS + golden.EXTRA_ASKS}
    on_disk = {f.name[4:].rsplit(".", 1)[0] for f in golden.GOLDEN.glob("ask-*.*")}
    assert on_disk == wanted


def test_every_request_has_a_reply_and_the_files_are_never_converted():
    for f in FILES:
        assert f.with_suffix(".rep").is_file()
    for f in golden.GOLDEN.iterdir():
        assert b"\r" not in f.read_bytes(), f.name
    attrs = (golden.GOLDEN / ".gitattributes").read_text(encoding="ascii")
    assert re.search(r"^\* -text$", attrs, re.M)


@pytest.mark.parametrize("name", NAMES)
def test_replaying_the_stored_request_gives_the_stored_reply_byte_for_byte(name):
    req = (golden.GOLDEN / f"{name}.req").read_bytes()
    rep = (golden.GOLDEN / f"{name}.rep").read_bytes()
    assert golden.replay(req) == rep


@pytest.mark.parametrize("name", NAMES)
def test_the_files_are_what_the_generator_writes_now(name):
    """Fails when data/cache/agent.json, the walkthrough script or the listing changed: run
    `python host/coproc/golden.py --write`, then read the diff before committing it."""
    fresh = {slug: (req, rep) for slug, req, rep in golden.exchanges()}[name[4:]]
    assert fresh == ((golden.GOLDEN / f"{name}.req").read_bytes(),
                     (golden.GOLDEN / f"{name}.rep").read_bytes())


@pytest.mark.parametrize("name", NAMES)
def test_the_request_is_framed_as_the_line_protocol_says(name):
    head, payload = parts((golden.GOLDEN / f"{name}.req").read_bytes())
    fields = head.split(" ")
    assert fields[0] == "ASK" and len(fields) == 4
    assert srv.parse_ask(fields) == len(payload)         # the byte count is exact
    assert payload.endswith(b"\n") and not payload.endswith(b"\n\n")
    last = payload.decode("ascii").splitlines()[-1]
    assert last.startswith("Request: ")
    assert golden.slug(last[len("Request: "):]) == name[4:]
    objects, places = replay.listing_entries(listing_of(payload))
    assert objects and places                             # the listing is above the sentence


@pytest.mark.parametrize("name", NAMES)
def test_the_reply_is_cmds_with_that_many_valid_lines_or_one_cannot(name):
    rep = (golden.GOLDEN / f"{name}.rep").read_bytes()
    assert rep.endswith(b"\n")
    lines = rep.decode("ascii").split("\n")[:-1]
    if lines[0].startswith("CMDS "):
        assert re.fullmatch(r"CMDS [1-9][0-9]*", lines[0])
        assert len(lines) == 1 + int(lines[0].split()[1])
        assert all(valid_command(c) for c in lines[1:])
    else:
        assert len(lines) == 1 and re.fullmatch(r"CANNOT [^\r\n]+", lines[0])


@pytest.mark.parametrize("name", NAMES)
def test_every_path_in_the_commands_is_in_the_request_listing(name):
    """What wfs-ask checks before it runs anything (docs/prompts.md section 10, step 6): sources are
    listed objects, destinations listed places, ls and cat arguments listed entries (SEC-71)."""
    payload = parts((golden.GOLDEN / f"{name}.req").read_bytes())[1]
    rep = (golden.GOLDEN / f"{name}.rep").read_bytes().decode("ascii").split("\n")
    cmds = [c for c in rep[1:] if c]
    assert replay.cmds_fit_listing(cmds, listing_of(payload)) is True


@pytest.mark.parametrize("name", NAMES)
def test_the_sentence_alone_on_the_last_line_gives_the_same_reply(name):
    req = (golden.GOLDEN / f"{name}.req").read_bytes()
    bare = golden.request(sentence(req), bare=True)
    assert golden.replay(bare) == (golden.GOLDEN / f"{name}.rep").read_bytes()


@pytest.mark.parametrize("name", NAMES)
def test_case_and_spacing_of_the_sentence_do_not_change_the_reply(name):
    req = (golden.GOLDEN / f"{name}.req").read_bytes()
    odd = "  " + sentence(req).upper().replace(" ", "   ") + " "
    assert normalize_sentence(odd) == normalize_sentence(sentence(req))
    assert golden.replay(golden.request(odd)) == (golden.GOLDEN / f"{name}.rep").read_bytes()


def test_a_sentence_the_cache_does_not_hold_is_cannot_not_a_guess():
    assert golden.replay(golden.request("juggle the gear")) == \
        b"CANNOT no cached answer for this request\n"


def test_the_check_fails_when_the_cache_answer_changes(tmp_path):
    """The comparison is not vacuous: a cache with another answer gives other bytes."""
    import json
    doc = json.loads((ROOT / "data" / "cache" / "agent.json").read_text(encoding="utf-8"))
    doc["entries"]["pack order 1044"] = {"cmds": ["ls /world/shelf/upper"]}
    (tmp_path / "agent.json").write_text(json.dumps(doc), encoding="utf-8")
    (tmp_path / "labels.json").write_bytes((ROOT / "data" / "cache" / "labels.json").read_bytes())
    got = golden.replay(golden.request("pack order 1044"), cache_dir=tmp_path)
    assert got == b"CMDS 1\nls /world/shelf/upper\n"
    assert got != (golden.GOLDEN / "ask-pack-order-1044.rep").read_bytes()
